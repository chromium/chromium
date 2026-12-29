// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/signin/public/browser/google_web_account_alignment_recorder.h"

#include <algorithm>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/check.h"
#include "base/functional/bind.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "base/task/sequenced_task_runner.h"
#include "base/time/time.h"
#include "components/google/core/common/google_util.h"
#include "components/metrics/profile_metrics_service.h"
#include "components/prefs/pref_registry_simple.h"
#include "components/prefs/pref_service.h"
#include "components/signin/public/base/consent_level.h"
#include "components/signin/public/base/persistent_repeating_timer.h"
#include "components/signin/public/base/signin_pref_names.h"
#include "components/signin/public/browser/account_preview_data_service.h"
#include "components/signin/public/identity_manager/account_info.h"
#include "components/signin/public/identity_manager/accounts_in_cookie_jar_info.h"
#include "components/signin/public/identity_manager/identity_manager.h"
#include "google_apis/gaia/gaia_auth_util.h"
#include "google_apis/gaia/gaia_id.h"
#include "net/base/url_util.h"
#include "url/gurl.h"
#include "url/url_constants.h"

namespace signin {

namespace {

constexpr int kRollingWindowDays = 28;
// Stored as an `int` in prefs, so the bitmask must fit in a non-negative `int`.
static_assert(kRollingWindowDays > 0 &&
              kRollingWindowDays <= std::numeric_limits<int>::digits);
constexpr uint32_t kMask28Days = (1u << kRollingWindowDays) - 1u;
constexpr int kActiveDaysHistogramExclusiveMax = kRollingWindowDays + 1;
constexpr base::TimeDelta kDailyMetricsInterval = base::Hours(24);
// RFC 5321 maximum email address length, bounding untrusted `authuser=` values
// before email canonicalization and cookie-jar comparison.
constexpr size_t kMaxAuthuserEmailLength = 254;

// Result of classifying a URL for Google web account alignment metrics.
struct GoogleWebUrlClassification {
  enum class Type {
    kIgnored,
    kUnparameterizedNonSearch,
    kExplicitAccount,
  };

  static GoogleWebUrlClassification Ignored() {
    return GoogleWebUrlClassification();
  }

  static GoogleWebUrlClassification UnparameterizedNonSearch() {
    GoogleWebUrlClassification classification;
    classification.type = Type::kUnparameterizedNonSearch;
    return classification;
  }

  static GoogleWebUrlClassification ExplicitAccount(GaiaId gaia_id) {
    CHECK(!gaia_id.empty());
    GoogleWebUrlClassification classification;
    classification.type = Type::kExplicitAccount;
    classification.gaia_id = std::move(gaia_id);
    return classification;
  }

  Type type = Type::kIgnored;
  // Populated iff `type == Type::kExplicitAccount`.
  GaiaId gaia_id;
};

// Rolling 28-day UTC active-day bitmask anchored at `last_active_day` (UTC
// midnight), where bit 0 represents `last_active_day` and bit `k` represents
// `last_active_day - k` days.
struct ActiveDayWindow {
  uint32_t bitmask = 0;
  base::Time last_active_day;
};

// Returns the updated window after recording activity at `now` (normalized to
// UTC midnight), or `std::nullopt` if no write is needed (already recorded
// today or the system clock moved backwards).
std::optional<ActiveDayWindow> AdvanceActiveDayWindow(
    const ActiveDayWindow& current,
    base::Time now) {
  if (now.is_null()) {
    return std::nullopt;
  }
  const base::Time today = now.UTCMidnight();
  if (current.last_active_day.is_null()) {
    return ActiveDayWindow{.bitmask = 1u, .last_active_day = today};
  }

  const base::Time last_day = current.last_active_day.UTCMidnight();
  if (today < last_day) {
    // System clock moved backwards; leave stored history untouched.
    return std::nullopt;
  }

  const uint32_t masked_bitmask = current.bitmask & kMask28Days;
  if (today == last_day) {
    if ((masked_bitmask & 1u) != 0) {
      return std::nullopt;
    }
    return ActiveDayWindow{.bitmask = (masked_bitmask | 1u) & kMask28Days,
                           .last_active_day = today};
  }

  const int64_t delta_days = (today - last_day).InDays();
  if (delta_days >= kRollingWindowDays) {
    return ActiveDayWindow{.bitmask = 1u, .last_active_day = today};
  }

  const uint32_t updated_bitmask =
      ((masked_bitmask << delta_days) | 1u) & kMask28Days;
  return ActiveDayWindow{.bitmask = updated_bitmask, .last_active_day = today};
}

// Counts the active days in `[today - 27 days, today]`, where `today` is `now`
// normalized to UTC midnight.
int CountActiveDaysInWindow(const ActiveDayWindow& window, base::Time now) {
  if (window.last_active_day.is_null() || now.is_null()) {
    return 0;
  }

  const uint32_t masked_bitmask = window.bitmask & kMask28Days;
  const base::Time today = now.UTCMidnight();
  const base::Time last_day = window.last_active_day.UTCMidnight();
  if (today <= last_day) {
    // Preserve stored history on same-day reads or backwards clock skew.
    return std::popcount(masked_bitmask);
  }

  const int64_t delta_days = (today - last_day).InDays();
  if (delta_days >= kRollingWindowDays) {
    return 0;
  }

  return std::popcount((masked_bitmask << delta_days) & kMask28Days);
}

bool IsAllAsciiDigits(std::string_view value) {
  return !value.empty() && std::ranges::all_of(value, [](char c) {
    return base::IsAsciiDigit(c);
  });
}

GoogleWebUrlClassification ResolveAccountIndexSegment(
    std::string_view index_segment,
    const IdentityManager& identity_manager) {
  size_t index = 0;
  if (!base::StringToSizeT(index_segment, &index)) {
    return GoogleWebUrlClassification::Ignored();
  }
  // Use `GetAllAccounts()` to preserve multi-login `/u/<index>` and
  // `authuser=<N>` slot numbering in the cookie-jar account list (which
  // includes signed-out entries), then filter out signed-out entries when
  // resolving a match.
  const AccountsInCookieJarInfo accounts_in_cookie_jar =
      identity_manager.GetCachedAccountsInCookieJar();
  const std::vector<gaia::ListedAccount>& accounts =
      accounts_in_cookie_jar.GetAllAccounts();
  if (index >= accounts.size() || accounts[index].signed_out ||
      accounts[index].gaia_id.empty()) {
    return GoogleWebUrlClassification::Ignored();
  }
  return GoogleWebUrlClassification::ExplicitAccount(accounts[index].gaia_id);
}

GoogleWebUrlClassification ResolveAuthuserSelector(
    std::string_view authuser_value,
    const IdentityManager& identity_manager) {
  if (authuser_value.empty()) {
    return GoogleWebUrlClassification::Ignored();
  }
  if (IsAllAsciiDigits(authuser_value)) {
    return ResolveAccountIndexSegment(authuser_value, identity_manager);
  }
  // Require `@` before calling `gaia::AreEmailsSame()` because
  // `gaia::SanitizeEmail()` appends `@gmail.com` to bare strings without `@`.
  // Also bound length before scanning the cookie jar with `AreEmailsSame()`.
  if (authuser_value.size() > kMaxAuthuserEmailLength ||
      !authuser_value.contains('@')) {
    return GoogleWebUrlClassification::Ignored();
  }
  const AccountsInCookieJarInfo accounts_in_cookie_jar =
      identity_manager.GetCachedAccountsInCookieJar();
  for (const gaia::ListedAccount& account :
       accounts_in_cookie_jar.GetAllAccounts()) {
    if (!account.signed_out && !account.email.empty() &&
        !account.gaia_id.empty() &&
        gaia::AreEmailsSame(authuser_value, account.email)) {
      return GoogleWebUrlClassification::ExplicitAccount(account.gaia_id);
    }
  }
  return GoogleWebUrlClassification::Ignored();
}

// Extracts the `<digits>` segment from the first anchored `/u/<digits>` path
// segment (followed by `/` or end of path), if present.
std::optional<std::string_view> ExtractPathAccountIndexSegment(
    std::string_view path) {
  constexpr std::string_view kPrefix = "/u/";
  size_t pos = 0;
  while ((pos = path.find(kPrefix, pos)) != std::string_view::npos) {
    const size_t segment_start = pos + kPrefix.size();
    const size_t segment_end = path.find('/', segment_start);
    const std::string_view segment =
        segment_end == std::string_view::npos
            ? path.substr(segment_start)
            : path.substr(segment_start, segment_end - segment_start);
    if (IsAllAsciiDigits(segment)) {
      return segment;
    }
    // Resume at the trailing `/` of `kPrefix` so overlapping paths like
    // `/u/u/0` still match the following `/u/0`.
    pos += kPrefix.size() - 1;
  }
  return std::nullopt;
}

// Classifies `url` for Google web account alignment metrics, reading cached
// cookie-jar accounts from `identity_manager` only when an explicit selector
// needs resolution.
//
// Intentionally matches all HTTPS `*.google.<tld>` hosts (excluding
// `accounts.google.com`, non-standard ports, and unparameterized Search /
// Homepage) rather than restricting to an explicit Workspace host allowlist so
// other Google web services such as Photos and Maps are also covered. Known
// trade-off: lower-affinity Google subdomains that rely less heavily on the
// primary account (e.g. `news.google.com`, `translate.google.com`, and
// borderline `maps.google.com`) are also counted, particularly in
// `kUnparameterizedNonSearch`.
//
// 1. Checks `authuser=` (non-negative index or case-insensitive email match),
//    taking precedence over `/u/<index>`.
// 2. Checks `/u/<index>` path segments (non-negative index).
//    Unresolved, signed-out, or out-of-range explicit selectors return
//    `kIgnored` without falling back to index 0 or `kUnparameterizedNonSearch`.
// 3. Returns `kUnparameterizedNonSearch` when no explicit selector is present,
//    excluding Google Search and Google Homepage URLs (which return
//    `kIgnored`).
GoogleWebUrlClassification ClassifyGoogleWebUrl(
    const GURL& url,
    const IdentityManager& identity_manager) {
  // Fast-reject non-Google and non-HTTPS URLs before `IsGoogleDomainUrl()`
  // checks command line switches or queries the Public Suffix List. Custom
  // `--google-base-url` overrides without "google" in the host are
  // intentionally not matched.
  if (!url.is_valid() || !url.SchemeIs(url::kHttpsScheme) ||
      !url.host().contains("google")) {
    return GoogleWebUrlClassification::Ignored();
  }

  if (!google_util::IsGoogleDomainUrl(
          url, google_util::ALLOW_SUBDOMAIN,
          google_util::DISALLOW_NON_STANDARD_PORTS) ||
      gaia::HasGaiaHost(url)) {
    return GoogleWebUrlClassification::Ignored();
  }

  // TODO(crbug.com/593406164): Evaluate observing
  // `enterprise_connectors::ContentAreaAccountTabHelper` once launched to also
  // cover Google pages that omit explicit URL account selectors.
  // `authuser=` takes precedence over `/u/<index>`.
  std::string authuser_value;
  if (net::GetValueForKeyInQuery(url, "authuser", &authuser_value)) {
    return ResolveAuthuserSelector(authuser_value, identity_manager);
  }

  if (std::optional<std::string_view> path_index =
          ExtractPathAccountIndexSegment(url.path())) {
    return ResolveAccountIndexSegment(*path_index, identity_manager);
  }

  if (google_util::IsGoogleSearchUrl(url) ||
      google_util::IsGoogleHomePageUrl(url)) {
    return GoogleWebUrlClassification::Ignored();
  }

  return GoogleWebUrlClassification::UnparameterizedNonSearch();
}

}  // namespace

GoogleWebAccountAlignmentRecorder::GoogleWebAccountAlignmentRecorder(
    PrefService& pref_service,
    IdentityManager& identity_manager,
    AccountPreviewDataService* account_preview_data_service,
    const metrics::ProfileMetricsService& profile_metrics_service,
    base::RepeatingClosure before_emit_callback)
    : pref_service_(pref_service),
      signin_prefs_(pref_service),
      identity_manager_(identity_manager),
      account_preview_data_service_(account_preview_data_service),
      profile_metrics_service_(profile_metrics_service),
      before_emit_callback_(std::move(before_emit_callback)) {
  identity_manager_observation_.Observe(&identity_manager_.get());
  MaybeStartDailyMetricsTimer();
}

GoogleWebAccountAlignmentRecorder::~GoogleWebAccountAlignmentRecorder() =
    default;

// static
void GoogleWebAccountAlignmentRecorder::RegisterProfilePrefs(
    PrefRegistrySimple* registry) {
  registry->RegisterTimePref(prefs::kGoogleWebAccountAlignmentLastRecordedTime,
                             base::Time());
  registry->RegisterIntegerPref(
      prefs::kGoogleWebUnparameterizedActiveDaysBitmask, 0);
  registry->RegisterTimePref(prefs::kGoogleWebUnparameterizedLastActiveDay,
                             base::Time());
}

void GoogleWebAccountAlignmentRecorder::RecordUrlInteraction(const GURL& url) {
  if (!identity_manager_->HasPrimaryAccount(ConsentLevel::kSignin)) {
    return;
  }

  const GoogleWebUrlClassification classification =
      ClassifyGoogleWebUrl(url, *identity_manager_);
  switch (classification.type) {
    case GoogleWebUrlClassification::Type::kIgnored:
      return;
    case GoogleWebUrlClassification::Type::kExplicitAccount:
      RecordAccountActiveDay(classification.gaia_id, base::Time::Now());
      return;
    case GoogleWebUrlClassification::Type::kUnparameterizedNonSearch:
      RecordUnparameterizedActiveDay(base::Time::Now());
      return;
  }
}

int GoogleWebAccountAlignmentRecorder::GetActiveDaysLast28Days(
    const GaiaId& gaia_id) const {
  return GetActiveDaysLast28Days(gaia_id, base::Time::Now());
}

int GoogleWebAccountAlignmentRecorder::
    GetUnparameterizedNonSearchActiveDaysLast28Days() const {
  return GetUnparameterizedNonSearchActiveDaysLast28Days(base::Time::Now());
}

void GoogleWebAccountAlignmentRecorder::Shutdown() {
  identity_manager_observation_.Reset();
  account_preview_data_service_ = nullptr;
  StopDailyMetricsTimer();
}

void GoogleWebAccountAlignmentRecorder::OnPrimaryAccountChanged(
    const PrimaryAccountChangeEvent& event_details) {
  switch (event_details.GetEventTypeFor(ConsentLevel::kSignin)) {
    case PrimaryAccountChangeEvent::Type::kNone:
      return;
    case PrimaryAccountChangeEvent::Type::kSet:
      weak_ptr_factory_.InvalidateWeakPtrs();
      MaybeStartDailyMetricsTimer();
      return;
    case PrimaryAccountChangeEvent::Type::kCleared:
      StopDailyMetricsTimer();
      pref_service_->ClearPref(
          prefs::kGoogleWebAccountAlignmentLastRecordedTime);
      pref_service_->ClearPref(
          prefs::kGoogleWebUnparameterizedActiveDaysBitmask);
      pref_service_->ClearPref(prefs::kGoogleWebUnparameterizedLastActiveDay);
      return;
  }
}

void GoogleWebAccountAlignmentRecorder::OnRefreshTokensLoaded() {
  MaybeStartDailyMetricsTimer();
}

void GoogleWebAccountAlignmentRecorder::OnIdentityManagerShutdown(
    IdentityManager* identity_manager) {
  Shutdown();
}

void GoogleWebAccountAlignmentRecorder::MaybeStartDailyMetricsTimer() {
  if (daily_metrics_timer_ || !identity_manager_->AreRefreshTokensLoaded() ||
      !identity_manager_->HasPrimaryAccount(ConsentLevel::kSignin)) {
    return;
  }
  // On first run (no previous emission timestamp), seed the pref to now so the
  // first emission waits 24 hours instead of firing synchronously at profile
  // creation or sign-in before any tabs are visited.
  if (pref_service_->GetTime(prefs::kGoogleWebAccountAlignmentLastRecordedTime)
          .is_null()) {
    pref_service_->SetTime(prefs::kGoogleWebAccountAlignmentLastRecordedTime,
                           base::Time::Now());
  }
  daily_metrics_timer_ = std::make_unique<PersistentRepeatingTimer>(
      &pref_service_.get(), prefs::kGoogleWebAccountAlignmentLastRecordedTime,
      kDailyMetricsInterval,
      base::BindRepeating(&GoogleWebAccountAlignmentRecorder::EmitDailyMetrics,
                          base::Unretained(this)));
  daily_metrics_timer_->Start();
}

void GoogleWebAccountAlignmentRecorder::StopDailyMetricsTimer() {
  daily_metrics_timer_.reset();
  weak_ptr_factory_.InvalidateWeakPtrs();
}

int GoogleWebAccountAlignmentRecorder::GetActiveDaysLast28Days(
    const GaiaId& gaia_id,
    base::Time now) const {
  if (gaia_id.empty()) {
    return 0;
  }

  const std::optional<base::Time> last_active_day =
      signin_prefs_.GetGoogleWebLastActiveDay(gaia_id);
  if (!last_active_day.has_value()) {
    return 0;
  }

  const ActiveDayWindow window{
      .bitmask = static_cast<uint32_t>(
                     signin_prefs_.GetGoogleWebActiveDaysBitmask(gaia_id)) &
                 kMask28Days,
      .last_active_day = *last_active_day,
  };
  return CountActiveDaysInWindow(window, now);
}

int GoogleWebAccountAlignmentRecorder::
    GetUnparameterizedNonSearchActiveDaysLast28Days(base::Time now) const {
  const ActiveDayWindow window{
      .bitmask = static_cast<uint32_t>(pref_service_->GetInteger(
                     prefs::kGoogleWebUnparameterizedActiveDaysBitmask)) &
                 kMask28Days,
      .last_active_day =
          pref_service_->GetTime(prefs::kGoogleWebUnparameterizedLastActiveDay),
  };
  return CountActiveDaysInWindow(window, now);
}

void GoogleWebAccountAlignmentRecorder::RecordAccountActiveDay(
    const GaiaId& gaia_id,
    base::Time now) {
  const ActiveDayWindow current{
      .bitmask = static_cast<uint32_t>(
                     signin_prefs_.GetGoogleWebActiveDaysBitmask(gaia_id)) &
                 kMask28Days,
      .last_active_day =
          signin_prefs_.GetGoogleWebLastActiveDay(gaia_id).value_or(
              base::Time()),
  };

  std::optional<ActiveDayWindow> updated = AdvanceActiveDayWindow(current, now);
  if (!updated.has_value()) {
    return;
  }

  signin_prefs_.SetGoogleWebActiveDays(
      gaia_id, static_cast<int>(updated->bitmask), updated->last_active_day);
}

void GoogleWebAccountAlignmentRecorder::RecordUnparameterizedActiveDay(
    base::Time now) {
  const ActiveDayWindow current{
      .bitmask = static_cast<uint32_t>(pref_service_->GetInteger(
                     prefs::kGoogleWebUnparameterizedActiveDaysBitmask)) &
                 kMask28Days,
      .last_active_day =
          pref_service_->GetTime(prefs::kGoogleWebUnparameterizedLastActiveDay),
  };

  std::optional<ActiveDayWindow> updated = AdvanceActiveDayWindow(current, now);
  if (!updated.has_value()) {
    return;
  }

  pref_service_->SetInteger(prefs::kGoogleWebUnparameterizedActiveDaysBitmask,
                            static_cast<int>(updated->bitmask));
  pref_service_->SetTime(prefs::kGoogleWebUnparameterizedLastActiveDay,
                         updated->last_active_day);
}

GoogleWebAccountAlignmentRecorder::AlignmentSnapshot
GoogleWebAccountAlignmentRecorder::BuildAlignmentSnapshot(
    base::Time now,
    std::optional<GaiaId> cross_device_candidate) const {
  CHECK(identity_manager_->AreRefreshTokensLoaded());
  const CoreAccountInfo primary_account =
      identity_manager_->GetPrimaryAccountInfo(ConsentLevel::kSignin);
  const GaiaId& primary_gaia_id = primary_account.gaia;
  CHECK(!primary_gaia_id.empty());

  GaiaId cross_device_candidate_gaia_id;
  if (cross_device_candidate.has_value() && !cross_device_candidate->empty() &&
      *cross_device_candidate != primary_gaia_id) {
    cross_device_candidate_gaia_id = std::move(*cross_device_candidate);
  }

  AlignmentSnapshot snapshot;
  snapshot.primary_active_days = GetActiveDaysLast28Days(primary_gaia_id, now);
  if (!cross_device_candidate_gaia_id.empty()) {
    snapshot.cross_device_candidate_active_days =
        GetActiveDaysLast28Days(cross_device_candidate_gaia_id, now);
  }
  snapshot.unparameterized_non_search_active_days =
      GetUnparameterizedNonSearchActiveDaysLast28Days(now);

  // Scan refresh-token and cached valid signed-in cookie-jar accounts directly
  // instead of calling `signin::GetAllGaiaIdsForKeyedPreferences()`, which
  // `CHECK`s `AreAccountsFresh()` and would crash when startup daily emissions
  // run before the cookie jar refreshes.
  int max_other_active_days = 0;
  auto update_max_other = [&](const GaiaId& gaia_id) {
    if (gaia_id.empty() || gaia_id == primary_gaia_id ||
        gaia_id == cross_device_candidate_gaia_id) {
      return;
    }
    max_other_active_days =
        std::max(max_other_active_days, GetActiveDaysLast28Days(gaia_id, now));
  };
  for (const CoreAccountInfo& account :
       identity_manager_->GetAccountsWithRefreshTokens()) {
    update_max_other(account.gaia);
  }
  for (const gaia::ListedAccount& account :
       identity_manager_->GetCachedAccountsInCookieJar()
           .GetValidSignedInAccounts()) {
    update_max_other(account.gaia_id);
  }

  const int cross_device_candidate_days =
      snapshot.cross_device_candidate_active_days.value_or(0);
  const int max_active_days =
      std::max({snapshot.primary_active_days, cross_device_candidate_days,
                max_other_active_days});

  // Break ties deterministically in favor of Primary > CrossDeviceCandidate >
  // Other so ties default to Chrome's current primary account.
  // TODO(crbug.com/595878992): Consider distinguishing clear dominance (e.g.
  // 20 vs 0 active days) from close ties (e.g. 20 vs 19) if needed for
  // switching decisions.
  if (max_active_days == 0) {
    snapshot.most_active_account = GoogleWebMostActiveAccount::kNoUsage;
  } else if (snapshot.primary_active_days == max_active_days) {
    snapshot.most_active_account = GoogleWebMostActiveAccount::kPrimaryAccount;
  } else if (snapshot.cross_device_candidate_active_days.has_value() &&
             cross_device_candidate_days == max_active_days) {
    snapshot.most_active_account =
        GoogleWebMostActiveAccount::kCrossDeviceCandidate;
  } else {
    snapshot.most_active_account = GoogleWebMostActiveAccount::kOtherAccount;
  }

  return snapshot;
}

void GoogleWebAccountAlignmentRecorder::EmitDailyMetrics() {
  if (!identity_manager_->HasPrimaryAccount(ConsentLevel::kSignin)) {
    return;
  }

  auto do_emit = base::BindOnce(&GoogleWebAccountAlignmentRecorder::
                                    OnCrossDeviceCandidateReadyForEmission,
                                weak_ptr_factory_.GetWeakPtr());

  if (account_preview_data_service_) {
    // Wait for any in-flight `AccountPreviewDataService` batch refresh (such as
    // a cold-startup 24h periodic refresh that clears the stored cross-device
    // candidate pref while fetching) before recording daily histograms.
    account_preview_data_service_->GetBestCrossDeviceAccountWhenReady(
        std::move(do_emit), kCrossDeviceCandidateFetchTimeout);
    return;
  }

  // Post asynchronously to match `GetBestCrossDeviceAccountWhenReady()` and
  // avoid invoking `before_emit_callback_` synchronously during construction or
  // inside `PersistentRepeatingTimer::OnTimerFired()`.
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindOnce(std::move(do_emit), std::nullopt));
}

void GoogleWebAccountAlignmentRecorder::OnCrossDeviceCandidateReadyForEmission(
    std::optional<GaiaId> cross_device_candidate) {
  if (!identity_manager_->HasPrimaryAccount(ConsentLevel::kSignin)) {
    return;
  }

  if (before_emit_callback_) {
    before_emit_callback_.Run();
  }

  const AlignmentSnapshot snapshot = BuildAlignmentSnapshot(
      base::Time::Now(), std::move(cross_device_candidate));

  // LINT.IfChange(GoogleWebAccountAlignmentHistograms)
  profile_metrics_service_->UmaHistogramEnumeration(
      "Signin.GoogleWebAccountAlignment.MostActiveAccount.Last28Days",
      snapshot.most_active_account);
  profile_metrics_service_->UmaHistogramExactLinear(
      "Signin.GoogleWebAccountAlignment.ActiveDays.PrimaryAccount.Last28Days",
      snapshot.primary_active_days, kActiveDaysHistogramExclusiveMax);
  profile_metrics_service_->UmaHistogramExactLinear(
      "Signin.GoogleWebAccountAlignment.ActiveDays.UnparameterizedNonSearch."
      "Last28Days",
      snapshot.unparameterized_non_search_active_days,
      kActiveDaysHistogramExclusiveMax);

  if (snapshot.cross_device_candidate_active_days.has_value()) {
    profile_metrics_service_->UmaHistogramEnumeration(
        "Signin.GoogleWebAccountAlignment.MostActiveAccount."
        "WithCrossDeviceCandidate.Last28Days",
        snapshot.most_active_account);
    profile_metrics_service_->UmaHistogramExactLinear(
        "Signin.GoogleWebAccountAlignment.ActiveDays.PrimaryAccount."
        "WithCrossDeviceCandidate.Last28Days",
        snapshot.primary_active_days, kActiveDaysHistogramExclusiveMax);
    profile_metrics_service_->UmaHistogramExactLinear(
        "Signin.GoogleWebAccountAlignment.ActiveDays.CrossDeviceCandidate."
        "Last28Days",
        *snapshot.cross_device_candidate_active_days,
        kActiveDaysHistogramExclusiveMax);
    profile_metrics_service_->UmaHistogramExactLinear(
        "Signin.GoogleWebAccountAlignment.ActiveDays.UnparameterizedNonSearch."
        "WithCrossDeviceCandidate.Last28Days",
        snapshot.unparameterized_non_search_active_days,
        kActiveDaysHistogramExclusiveMax);
  }
  // LINT.ThenChange(//tools/metrics/histograms/metadata/signin/histograms.xml:GoogleWebAccountAlignmentHistograms)
}

}  // namespace signin
