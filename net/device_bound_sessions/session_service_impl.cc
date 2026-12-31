// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "net/device_bound_sessions/session_service_impl.h"

#include <algorithm>
#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/barrier_callback.h"
#include "base/check.h"
#include "base/check_deref.h"
#include "base/containers/map_util.h"
#include "base/containers/span.h"
#include "base/containers/to_vector.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/memory/weak_ptr.h"
#include "base/metrics/histogram_functions.h"
#include "base/process/process.h"
#include "base/strings/strcat.h"
#include "base/task/sequenced_task_runner.h"
#include "base/time/time.h"
#include "base/types/expected.h"
#include "base/types/expected_macros.h"
#include "components/unexportable_keys/background_task_priority.h"
#include "components/unexportable_keys/features.h"
#include "components/unexportable_keys/service_error.h"
#include "components/unexportable_keys/unexportable_key_id.h"
#include "components/unexportable_keys/unexportable_key_service.h"
#include "crypto/sign.h"
#include "net/base/features.h"
#include "net/base/isolation_info.h"
#include "net/base/schemeful_site.h"
#include "net/cert/x509_certificate.h"
#include "net/cookies/cookie_partition_key_collection.h"
#include "net/cookies/cookie_store.h"
#include "net/device_bound_sessions/challenge_result.h"
#include "net/device_bound_sessions/dbsc_request.h"
#include "net/device_bound_sessions/deletion_reason.h"
#include "net/device_bound_sessions/generate_key_param.h"
#include "net/device_bound_sessions/jwk_utils.h"
#include "net/device_bound_sessions/refresh_result.h"
#include "net/device_bound_sessions/registration_fetcher.h"
#include "net/device_bound_sessions/registration_request_param.h"
#include "net/device_bound_sessions/registration_result.h"
#include "net/device_bound_sessions/session_binding_utils.h"
#include "net/device_bound_sessions/session_display.h"
#include "net/device_bound_sessions/session_error.h"
#include "net/device_bound_sessions/session_event.h"
#include "net/device_bound_sessions/session_key.h"
#include "net/device_bound_sessions/session_service.h"
#include "net/device_bound_sessions/session_store.h"
#include "net/device_bound_sessions/single_sign_on_key_manager.h"
#include "net/http/http_response_headers.h"
#include "net/ssl/ssl_cert_request_info.h"
#include "net/ssl/ssl_private_key.h"
#include "net/url_request/device_bound_session_mode.h"
#include "net/url_request/url_request.h"
#include "net/url_request/url_request_context.h"
#include "third_party/abseil-cpp/absl/container/flat_hash_set.h"
#include "third_party/abseil-cpp/absl/functional/overload.h"
#include "third_party/abseil-cpp/absl/strings/str_format.h"
#include "url/origin.h"

namespace net::device_bound_sessions {

namespace {

// Parameters for the signing quota. We currently allow 6 units in 9 minutes
// per site, where a unit is one hardware operation (see
// `GetSigningQuotaCost()`). Reasoning:
// 1. This allows sites to refresh on average every 5 minutes, accounting for
//    proactive refreshes 2 minutes before expiry, and with some error tolerance
//    (e.g. a failed refresh or user cookie clearing) and tolerance for new
//    registration signings.
// 2. It's 6:9 instead of 2:3 to allow small bursts of login activity + new
//    registrations.
// 3. The spec notes that user agents should include quotas on registration
//    attempts to prevent identity linking for federated sessions.
// An attested registration takes half the quota, which leaves little room:
// after one, refreshes every ~3 minutes leave about one unit of headroom, and
// two failed attested registrations block refreshes for every session on the
// site for up to 9 minutes. We accept this until
// `Net.DeviceBoundSessions.SigningQuotaUnitsNeeded.{Operation}` shows that
// legitimate sites hit the limit.
// If these values or `GetSigningQuotaCost()` change, rename
// `Net.DeviceBoundSessions.SigningQuotaUnitsNeeded.{Operation}`, since its
// buckets change meaning.
constexpr size_t kSigningQuota = 6;
constexpr base::TimeDelta kSigningQuotaInterval = base::Minutes(9);

constexpr size_t GetSigningQuotaCost(SigningQuotaOperation operation) {
  switch (operation) {
    case SigningQuotaOperation::kRegistration:
    case SigningQuotaOperation::kRefresh:
    case SigningQuotaOperation::kGenerateKey:
      return 1;
    case SigningQuotaOperation::kAttestedRegistration:
      // Inner JWT sign, AIK certification, and outer JWT sign.
      return 3;
  }
  NOTREACHED();
}

// The highest `GetSigningQuotaCost()` of any operation, which bounds
// `Net.DeviceBoundSessions.SigningQuotaUnitsNeeded.{Operation}`. Keep it in
// sync when costs change.
constexpr size_t kMaxSigningQuotaCost =
    GetSigningQuotaCost(SigningQuotaOperation::kAttestedRegistration);

// Returns whether `operation` fits in the signing quota when `units_in_use`
// units of it are already in use.
bool FitsInSigningQuota(size_t units_in_use, SigningQuotaOperation operation) {
  return units_in_use + GetSigningQuotaCost(operation) <= kSigningQuota;
}

constexpr base::TimeDelta kProactiveRefreshThreshold = base::Seconds(120);

// Returns the timestamp when the session will next reach the proactive refresh
// threshold (or `base::Time::Max()` for session cookies), or `std::nullopt` if
// the session already needs a refresh.
std::optional<base::Time> GetFutureRefreshTime(base::TimeDelta lifetime) {
  if (lifetime <= kProactiveRefreshThreshold) {
    return std::nullopt;
  }
  return lifetime.is_max()
             ? base::Time::Max()
             : base::Time::Now() + (lifetime - kProactiveRefreshThreshold);
}

// Computes when the session will next reach the proactive refresh threshold.
// Returns `base::Time::Max()` for missing or session cookies because their
// expiration cannot be proactively tracked.
base::Time ComputeEarliestNextRefreshTime(base::TimeDelta lifetime) {
  return lifetime.is_zero()
             ? base::Time::Max()
             : GetFutureRefreshTime(lifetime).value_or(base::Time::Now());
}

bool SessionMatchesFilter(
    const SchemefulSite& site,
    const Session& session,
    std::optional<base::Time> created_after_time,
    std::optional<base::Time> created_before_time,
    base::RepeatingCallback<bool(const url::Origin&, const net::SchemefulSite&)>
        origin_and_site_matcher) {
  if (created_before_time && *created_before_time < session.creation_date()) {
    return false;
  }

  if (created_after_time && *created_after_time > session.creation_date()) {
    return false;
  }

  if (!origin_and_site_matcher.is_null() &&
      !origin_and_site_matcher.Run(session.origin(), site)) {
    return false;
  }

  return true;
}

class DebugHeaderBuilder {
 public:
  void AddSkippedSession(SessionKey key, RefreshResult result) {
    std::string_view token;
    switch (result) {
      case RefreshResult::kRefreshed:
      // TODO(crbug.com/417401759): Add "transient_signing_error" as a supported
      // value for `Secure-Session-Skipped`.
      case RefreshResult::kTransientSigningError:
      case RefreshResult::kFatalError:
      case RefreshResult::kRefreshedAsWaiter:
      case RefreshResult::kInScopeRefreshNotYetNeeded:
      // Only reported to requests that have already been destroyed.
      case RefreshResult::kCanceled:
        return;
      case RefreshResult::kInitializedService:
        NOTREACHED();
      case RefreshResult::kUnreachable:
        token = "unreachable";
        break;
      case RefreshResult::kServerError:
        token = "server_error";
        break;
      case RefreshResult::kSigningQuotaExceeded:
        token = "quota_exceeded";
        break;
    }

    structured_headers::Parameters params = {
        {"session_identifier",
         structured_headers::Item(structured_headers::Item::string,
                                  key.id.value())}};
    skipped_sessions_.emplace_back(
        structured_headers::Item(structured_headers::Item::token, token),
        std::move(params));
  }

  std::optional<std::string> Build() {
    if (skipped_sessions_.empty()) {
      return std::nullopt;
    }

    return structured_headers::SerializeList(skipped_sessions_);
  }

 private:
  structured_headers::List skipped_sessions_;
};

bool IsProactiveRefreshCandidate(
    Session& existing_session,
    const Session& new_session,
    const CookieAndLineAccessResultList& maybe_stored_cookies) {
  // Get the shortest lifetime of a bound cookie set by the current
  // refresh request. This assumes:
  // 1. The current refresh sets all bound cookies
  // 2. The proactive refresh would have set the same lifetimes
  // These assumptions are good enough for histogram logging, but likely
  // not true for all sites.
  base::Time current_time = base::Time::Now();
  base::TimeDelta minimum_lifetime = base::TimeDelta::Max();
  for (const CookieCraving& cookie_craving : new_session.cookies()) {
    for (const CookieAndLineWithAccessResult& cookie_and_line :
         maybe_stored_cookies) {
      if (cookie_and_line.cookie.has_value() &&
          cookie_craving.IsSatisfiedBy(cookie_and_line.cookie.value())) {
        minimum_lifetime =
            std::min(minimum_lifetime,
                     cookie_and_line.cookie->ExpiryDate() - current_time);
      }
    }
  }

  base::UmaHistogramLongTimes100(
      "Net.DeviceBoundSessions.MinimumBoundCookieLifetime", minimum_lifetime);

  std::optional<base::Time> last_proactive_refresh_opportunity =
      existing_session.TakeLastProactiveRefreshOpportunity();

  if (!last_proactive_refresh_opportunity.has_value()) {
    return false;
  }

  return minimum_lifetime >= current_time - *last_proactive_refresh_opportunity;
}

void LogProactiveRefreshAttempt(
    SessionServiceImpl::ProactiveRefreshAttempt attempt) {
  base::UmaHistogramEnumeration(
      "Net.DeviceBoundSessions.ProactiveRefreshAttempt", attempt);
}

// Sets the attestation key (AIK) that the store restored for `session` on it
// and returns the AIK. Returns an error if `restored_aik` can't be used with
// `session`: the restore failed, or `session` neither waits for this key nor
// already holds it.
SessionErrorOr<unexportable_keys::UnexportableAttestationKeyId>
ApplyRestoredAttestationKey(
    Session& session,
    const unexportable_keys::ServiceErrorOr<
        unexportable_keys::UnexportableAttestationKeyId>& restored_aik) {
  const bool awaits_restore =
      session.maybe_unexportable_attestation_key_id() ==
      base::unexpected(unexportable_keys::ServiceError::kKeyNotReady);

  if (!restored_aik) {
    if (awaits_restore &&
        unexportable_keys::IsPersistentError(restored_aik.error())) {
      // Attestation is optional. If restoring the wrapped AIK fails for good,
      // clear it so later requests don't try to unwrap it again. The session
      // stays. The next refresh saves the session without the wrapped AIK, so
      // from then on the session has no AIK until the IdP registers it again.
      session.set_unexportable_attestation_key_id(std::nullopt);
    }
    return base::unexpected(SessionError::kFailedToUnwrapKey);
  }

  if (awaits_restore) {
    session.set_unexportable_attestation_key_id(*restored_aik);
    return *restored_aik;
  }

  // An overlapping restore of the same wrapped key already stored this key
  // ID. Any other state means the session was replaced or lost its AIK.
  const std::optional<unexportable_keys::UnexportableAttestationKeyId>
      session_aik = session.maybe_unexportable_attestation_key_id().value_or(
          std::nullopt);
  if (session_aik != *restored_aik) {
    // TODO(crbug.com/575710508): Report a replaced provider session with its
    // own error once key generation errors are reported.
    return base::unexpected(SessionError::kSigningKeyGenerationError);
  }
  return *restored_aik;
}

// Returns whether DBSC must ignore a request made with `isolation_info`.
// Sessions and their bound cookies are unpartitioned. A nonced `IsolationInfo`
// (e.g. credentialless iframes or fenced frames) can neither read unpartitioned
// cookies nor set them.
//
// TODO(crbug.com/353772143): Revisit when DBSC supports partitioned sessions.
bool ShouldIgnoreNoncedRequest(const IsolationInfo& isolation_info) {
  return isolation_info.nonce().has_value() &&
         base::FeatureList::IsEnabled(
             features::kDeviceBoundSessionsIgnoreNoncedRequests);
}

}  // namespace

SessionServiceImpl::SessionServiceImpl(
    unexportable_keys::UnexportableKeyService& key_service,
    const URLRequestContext* request_context,
    SessionStore* store,
    const std::vector<SchemefulSite>& restricted_sites,
    CookieAccessCallback has_cookie_access_cb,
    SelectClientCertificateHandler client_cert_handler)
    : pending_initialization_(!!store),
      key_service_(key_service),
      context_(request_context),
      session_store_(store),
      restricted_sites_(restricted_sites),
      client_cert_handler_(std::move(client_cert_handler)),
      sso_key_manager_(key_service, std::move(has_cookie_access_cb)) {
  ignore_signing_quota_ = !features::kDeviceBoundSessionsSigningQuota.Get();
  CHECK(context_);
  CHECK(client_cert_handler_);
}

SessionServiceImpl::~SessionServiceImpl() = default;

void SessionServiceImpl::SelectClientCertificate(
    const GURL& url,
    scoped_refptr<SSLCertRequestInfo> cert_info,
    SelectClientCertificateCallback callback) {
  client_cert_handler_.Run(url, std::move(cert_info), std::move(callback));
}

void SessionServiceImpl::PrewarmSessionsForUrl(const GURL& url,
                                               PrewarmCallback callback) {
  if (pending_initialization_) {
    queued_operations_.push_back(
        base::BindOnce(&SessionServiceImpl::PrewarmSessionsForUrl,
                       weak_factory_.GetWeakPtr(), url, std::move(callback)));
    return;
  }

  if (!url.is_valid() || !context_ || !context_->cookie_store()) {
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, base::BindOnce(std::move(callback), SessionPrewarmResult{}));
    return;
  }

  SchemefulSite site(url);
  std::vector<SessionKey> matching_sessions;
  for (const auto& [session_key, session] : GetSessionsForSite(site)) {
    if (session->IncludesUrl(url)) {
      matching_sessions.push_back(session_key);
    }
  }

  if (matching_sessions.empty()) {
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, base::BindOnce(std::move(callback), SessionPrewarmResult{}));
    return;
  }

  context_->cookie_store()->GetCookieListWithOptionsAsync(
      url, CookieOptions::MakeAllInclusive(), CookiePartitionKeyCollection(),
      base::BindOnce(&SessionServiceImpl::OnGetCookiesForPrewarm,
                     weak_factory_.GetWeakPtr(), url,
                     std::move(matching_sessions), std::move(callback)));
}

void SessionServiceImpl::OnGetCookiesForPrewarm(
    const GURL& url,
    std::vector<SessionKey> matching_sessions,
    PrewarmCallback callback,
    const CookieAccessResultList& cookies,
    const CookieAccessResultList& excluded_cookies) {
  auto barrier = base::BarrierCallback<PrewarmResult>(
      matching_sessions.size(),
      base::BindOnce(&SessionServiceImpl::OnAllPrewarmSessionsDone,
                     weak_factory_.GetWeakPtr(), std::move(callback)));

  for (const SessionKey& session_key : matching_sessions) {
    Session* session = GetSession(session_key);
    if (!session) {
      barrier.Run({.result = RefreshResult::kFatalError});
      continue;
    }

    NotifySessionAccess(base::NullCallback(),
                        SessionAccess::AccessType::kUpdate, session_key,
                        *session);

    if (session->ShouldBackoff()) {
      barrier.Run({.result = RefreshResult::kUnreachable});
      continue;
    }

    if (std::optional<base::Time> refresh_time = GetFutureRefreshTime(
            session->MinimumBoundCookieLifetime(cookies))) {
      barrier.Run({.result = RefreshResult::kInScopeRefreshNotYetNeeded,
                   .earliest_next_refresh_time = *refresh_time});
      continue;
    }

    // Refresh needed (either missing cookie or expiring cookie below
    // threshold). If no refresh is in flight to join, don't start one when the
    // site has no quota left: `RegistrationFetcher` would refuse to sign it,
    // and the failed proactive refresh would block later proactive refreshes.
    // A refresh that could reuse a cached signed challenge is rare enough to
    // be refused conservatively here. This is best effort: nothing is
    // reserved, so the quota can still run out before the refresh signs.
    const bool refresh_in_flight = proactive_requests_.contains(session_key) ||
                                   deferred_requests_.contains(session_key);
    if (!refresh_in_flight &&
        !HasSigningQuota(session_key.site, SigningQuotaOperation::kRefresh)) {
      barrier.Run({.result = RefreshResult::kSigningQuotaExceeded});
      continue;
    }

    auto [it, inserted] = proactive_requests_.try_emplace(session_key);
    it->second.completion_callbacks.push_back(barrier);
    if (inserted && !deferred_requests_.contains(session_key)) {
      url::Origin origin = url::Origin::Create(url);
      StartSessionRefresh(
          session_key,
          {
              .trigger = RefreshTrigger::kProactive,
              .isolation_info =
                  net::IsolationInfo::CreateForInternalRequest(origin),
              .site_for_cookies = net::SiteForCookies::FromOrigin(origin),
              .initiator = origin,
              .priority =
                  unexportable_keys::BackgroundTaskPriority::kBestEffort,
          });
    }
  }
}

void SessionServiceImpl::CompleteProactiveRefresh(
    const SessionKey& session_key,
    RefreshResult result,
    std::vector<base::OnceCallback<void(PrewarmResult)>> callbacks) {
  if (callbacks.empty()) {
    return;
  }

  Session* session = GetSession(session_key);
  if (result == RefreshResult::kRefreshed && session &&
      context_->cookie_store()) {
    context_->cookie_store()->GetCookieListWithOptionsAsync(
        session->refresh_url(), CookieOptions::MakeAllInclusive(),
        CookiePartitionKeyCollection(),
        base::BindOnce(&SessionServiceImpl::OnGetCookiesAfterProactiveRefresh,
                       weak_factory_.GetWeakPtr(), session_key,
                       std::move(callbacks), result));
    return;
  }

  PrewarmResult prewarm_result{
      .result = (!session && result == RefreshResult::kRefreshed)
                    ? RefreshResult::kFatalError
                    : result};
  for (auto& callback : callbacks) {
    std::move(callback).Run(prewarm_result);
  }
}

void SessionServiceImpl::OnGetCookiesAfterProactiveRefresh(
    const SessionKey& session_key,
    std::vector<base::OnceCallback<void(PrewarmResult)>> callbacks,
    RefreshResult refresh_result,
    const CookieAccessResultList& cookies,
    const CookieAccessResultList& excluded_cookies) {
  Session* session = GetSession(session_key);
  PrewarmResult result =
      session
          ? PrewarmResult{.result = refresh_result,
                          .earliest_next_refresh_time =
                              ComputeEarliestNextRefreshTime(
                                  session->MinimumBoundCookieLifetime(cookies))}
          : PrewarmResult{.result = RefreshResult::kFatalError};

  for (auto& callback : callbacks) {
    std::move(callback).Run(result);
  }
}

void SessionServiceImpl::OnAllPrewarmSessionsDone(
    PrewarmCallback callback,
    std::vector<PrewarmResult> session_results) {
  SessionPrewarmResult final_result;
  final_result.results.reserve(session_results.size());
  for (const auto& sr : session_results) {
    final_result.results.push_back(sr.result);
    final_result.earliest_next_refresh_time = std::min(
        final_result.earliest_next_refresh_time, sr.earliest_next_refresh_time);
  }

  std::move(callback).Run(std::move(final_result));
}

void SessionServiceImpl::LoadSessionsAsync() {
  if (!session_store_) {
    return;
  }
  session_store_->LoadSessions(base::BindOnce(
      &SessionServiceImpl::OnLoadSessionsComplete, weak_factory_.GetWeakPtr()));
}

void SessionServiceImpl::RegisterBoundSession(
    OnAccessCallback on_access_callback,
    RegistrationFetcherParam fetcher_param,
    const IsolationInfo& isolation_info,
    const net::SiteForCookies& site_for_cookies,
    const NetLogWithSource& net_log,
    const std::optional<url::Origin>& original_request_initiator) {
  RegistrationParams registration_params{
      .access_callback = std::move(on_access_callback),
      .fetcher_param = std::move(fetcher_param),
      .isolation_info = isolation_info,
      .site_for_cookies = site_for_cookies,
      .net_log = net_log,
      .original_request_initiator = original_request_initiator,
  };

  const auto& provider_params =
      registration_params.fetcher_param.provider_params();

  if (!provider_params) {
    // We only register standalone sessions if `provider_params` is not set.
    // If it is set but the underlying flags are disabled (SSO or Federated),
    // the registration header will be ignored.
    RegisterStandaloneBoundSession(std::move(registration_params));
    return;
  }

  if (provider_params->provider_session_id) {
    if (!base::FeatureList::IsEnabled(
            features::kDeviceBoundSessionsFederatedRegistration)) {
      // Simply ignore headers with a `provider_session_id` if the flag
      // isn't enabled.
      return;
    }

    ProviderRegistrationParams federated_params = *provider_params;
    OnAccessCallback access_callback = registration_params.access_callback;
    auto callback = base::BindOnce(
        &SessionServiceImpl::RegisterFederatedBoundSession,
        weak_factory_.GetWeakPtr(), std::move(registration_params));
    GetFederatedProviderSessionIfValid(std::move(federated_params),
                                       std::move(access_callback),
                                       std::move(callback));
    return;
  }

  if (base::FeatureList::IsEnabled(
          features::kDeviceBoundSessionsForSingleSignOn)) {
    // Reserve the key, looked up by the RP's origin: the origin of the response
    // that carried Secure-Session-Registration, not the request initiator,
    // which is null for browser-initiated navigations and the IdP for form_post
    // (https://github.com/WICG/dbsc-sso#key-access-control-and-lifecycle).
    ASSIGN_OR_RETURN(
        unexportable_keys::UnexportableSigningKeyId pre_provisioned_key,
        sso_key_manager_.ReservePreProvisionedKey(
            provider_params->provider_key,
            registration_params.fetcher_param.referring_origin()),
        [&](SessionError::ErrorType error) {
          OnRegistrationComplete(
              registration_params.access_callback,
              registration_params.fetcher_param.registration_endpoint(),
              RegistrationType::kSingleSignOn,
              std::move(registration_params.timer_since_start),
              /*fetcher=*/nullptr, RegistrationResult(SessionError(error)));
        });

    RegisterSingleSignOnBoundSession(std::move(registration_params),
                                     std::move(pre_provisioned_key));
    return;
  }
}

void SessionServiceImpl::RegisterStandaloneBoundSession(
    RegistrationParams params) {
  // Copy the supported algos before moving `params`.
  std::vector<crypto::sign::SignatureKind> supported_algos =
      base::ToVector(params.fetcher_param.supported_algos());
  StartRegistration(
      std::move(params), RegistrationType::kStandalone,
      base::BindOnce(
          [](std::vector<crypto::sign::SignatureKind> algos,
             RegistrationFetcher* fetcher,
             RegistrationRequestParam request_params,
             RegistrationFetcher::RegistrationCompleteCallback callback) {
            fetcher->StartCreateTokenAndFetch(request_params, algos,
                                              std::move(callback));
          },
          std::move(supported_algos)));
}

void SessionServiceImpl::RegisterSingleSignOnBoundSession(
    RegistrationParams params,
    unexportable_keys::UnexportableSigningKeyId pre_provisioned_key) {
  StartRegistration(
      std::move(params), RegistrationType::kSingleSignOn,
      base::BindOnce(
          [](base::WeakPtr<SessionServiceImpl> service,
             unexportable_keys::UnexportableSigningKeyId pre_provisioned_key,
             RegistrationFetcher* fetcher,
             RegistrationRequestParam request_params,
             RegistrationFetcher::RegistrationCompleteCallback callback) {
            fetcher->StartFetchWithExistingKey(
                request_params, pre_provisioned_key,
                base::BindOnce(&SessionServiceImpl::OnSingleSignOnFetchComplete,
                               std::move(service), pre_provisioned_key,
                               std::move(callback)));
          },
          weak_factory_.GetWeakPtr(), pre_provisioned_key));
}

void SessionServiceImpl::OnSingleSignOnFetchComplete(
    unexportable_keys::UnexportableSigningKeyId pre_provisioned_key,
    RegistrationFetcher::RegistrationCompleteCallback callback,
    RegistrationFetcher* fetcher,
    RegistrationResult registration_result) {
  const bool has_session = registration_result.Visit(absl::Overload(
      [&](const std::unique_ptr<Session>& session) {
        // The new session owns the key that is consumed below.
        CHECK(session->unexportable_key_id() == pre_provisioned_key);
        return true;
      },
      [](const auto&) { return false; }));
  if (!has_session) {
    sso_key_manager_.ReleasePreProvisionedKey(pre_provisioned_key);
  } else if (!sso_key_manager_.ConsumePreProvisionedKey(pre_provisioned_key)) {
    registration_result = RegistrationResult(SessionError(
        SessionError::kPreProvisionedKeyDeletedDuringRegistration));
  }
  std::move(callback).Run(fetcher, std::move(registration_result));
}

void SessionServiceImpl::RegisterFederatedBoundSession(
    RegistrationParams params,
    SessionErrorOr<Session*> federated_provider_session) {
  ASSIGN_OR_RETURN(
      Session * provider_session, std::move(federated_provider_session),
      [&](SessionError::ErrorType error) {
        OnRegistrationComplete(
            params.access_callback,
            params.fetcher_param.registration_endpoint(),
            RegistrationType::kFederated, std::move(params.timer_since_start),
            /*fetcher=*/nullptr, RegistrationResult(SessionError(error)));
      });

  CHECK(provider_session->unexportable_key_id().has_value());
  SessionKey provider_session_key{SchemefulSite(provider_session->origin()),
                                  provider_session->id()};
  NotifySessionAccess(params.access_callback,
                      SessionAccess::AccessType::kUpdate, provider_session_key,
                      *provider_session);

  CHECK(params.fetcher_param.provider_params().has_value());
  GURL provider_url = params.fetcher_param.provider_params()->provider_url;
  auto key_id = *provider_session->unexportable_key_id();
  StartRegistration(
      std::move(params), RegistrationType::kFederated,
      base::BindOnce(
          [](unexportable_keys::UnexportableSigningKeyId key_id,
             GURL provider_url, RegistrationFetcher* fetcher,
             RegistrationRequestParam request_params,
             RegistrationFetcher::RegistrationCompleteCallback callback) {
            fetcher->StartFetchWithFederatedKey(
                request_params, std::move(key_id), std::move(provider_url),
                std::move(callback));
          },
          std::move(key_id), std::move(provider_url)));
}

void SessionServiceImpl::StartRegistration(RegistrationParams params,
                                           RegistrationType registration_type,
                                           FetchStarter fetch_starter) {
  // While `features::kDeviceBoundSessionsIgnoreNoncedRequests` is enabled, a
  // nonced `isolation_info` cannot reach here because `HandleResponseHeaders()`
  // ignores nonced requests.
  CHECK(!ShouldIgnoreNoncedRequest(params.isolation_info));

  net::NetLogSource net_log_source_for_registration = net::NetLogSource(
      net::NetLogSourceType::URL_REQUEST, net::NetLog::Get()->NextID());
  params.net_log.AddEventReferencingSource(
      net::NetLogEventType::DBSC_REGISTRATION_REQUEST,
      net_log_source_for_registration);

  const GURL endpoint = params.fetcher_param.registration_endpoint();

  RegistrationRequestParam request_params =
      RegistrationRequestParam::CreateForRegistration(
          std::move(params.fetcher_param));

  std::unique_ptr<RegistrationFetcher> fetcher =
      RegistrationFetcher::CreateFetcher(
          request_params, *this, key_service_.get(), context_.get(),
          params.isolation_info, params.site_for_cookies,
          net_log_source_for_registration, params.original_request_initiator,
          unexportable_keys::BackgroundTaskPriority::kBestEffort);

  RegistrationFetcher* fetcher_raw = fetcher.get();
  registration_fetchers_.insert(std::move(fetcher));

  auto callback = base::BindOnce(
      &SessionServiceImpl::OnRegistrationComplete, weak_factory_.GetWeakPtr(),
      std::move(params.access_callback), endpoint, registration_type,
      std::move(params.timer_since_start));

  std::move(fetch_starter)
      .Run(fetcher_raw, std::move(request_params), std::move(callback));
}

void SessionServiceImpl::GetFederatedProviderSessionIfValid(
    ProviderRegistrationParams provider_params,
    OnAccessCallback on_access_callback,
    base::OnceCallback<void(SessionErrorOr<Session*>)> callback) {
  CHECK(provider_params.provider_session_id.has_value());
  const GURL& provider_url = provider_params.provider_url;
  // This is a federated session registration.
  if (!provider_url.is_valid() || url::Origin::Create(provider_url).opaque()) {
    std::move(callback).Run(
        base::unexpected(SessionError::kInvalidFederatedSessionUrl));
    return;
  }

  SessionKey provider_session_key{SchemefulSite(provider_url),
                                  *provider_params.provider_session_id};
  Session* provider_session = GetSession(provider_session_key);
  if (!provider_session) {
    std::move(callback).Run(base::unexpected(
        SessionError::kInvalidFederatedSessionProviderSessionMissing));
    return;
  }

  if (url::Origin::Create(provider_url) != provider_session->origin()) {
    std::move(callback).Run(base::unexpected(
        SessionError::kInvalidFederatedSessionWrongProviderOrigin));
    return;
  }

  if (!provider_session->unexportable_key_id().has_value()) {
    RestoreSessionKey(
        provider_session_key, on_access_callback,
        unexportable_keys::BackgroundTaskPriority::kUserVisible,
        base::BindOnce(&SessionServiceImpl::CheckFederatedProviderKey,
                       weak_factory_.GetWeakPtr(), provider_session_key,
                       std::move(provider_params.provider_key),
                       std::move(callback)));
    return;
  }

  CheckFederatedProviderKey(
      std::move(provider_session_key), std::move(provider_params.provider_key),
      std::move(callback), *provider_session->unexportable_key_id());
}

void SessionServiceImpl::CheckFederatedProviderKey(
    SessionKey provider_session_key,
    std::string provider_key_thumbprint,
    base::OnceCallback<void(SessionErrorOr<Session*>)> callback,
    std::optional<unexportable_keys::UnexportableSigningKeyId> provider_key) {
  if (!provider_key) {
    // Failed to restore provider key.
    std::move(callback).Run(base::unexpected(
        SessionError::kInvalidFederatedSessionProviderFailedToRestoreKey));
    return;
  }

  Session* provider_session = GetSession(provider_session_key);
  // `provider_session` must exist because this is either called synchronously
  // from `GetFederatedProviderSessionIfValid` (which checks it), or from
  // `OnSessionKeyRestored`, which only passes a key if the session still
  // exists (otherwise `provider_key` is `std::nullopt`, handled above).
  CHECK(provider_session);

  std::optional<std::string> thumbprint =
      GetJwkThumbprint(*key_service_, *provider_key);
  if (!thumbprint) {
    std::move(callback).Run(
        base::unexpected(SessionError::kInvalidFederatedKey));
    return;
  }

  if (*thumbprint != provider_key_thumbprint) {
    std::move(callback).Run(
        base::unexpected(SessionError::kFederatedKeyThumbprintMismatch));
    return;
  }

  std::move(callback).Run(provider_session);
}

void SessionServiceImpl::OnLoadSessionsComplete(
    SessionStore::SessionsMap sessions) {
  unpartitioned_sessions_.merge(sessions);
  pending_initialization_ = false;

  std::vector<base::OnceClosure> queued_operations =
      std::move(queued_operations_);
  for (base::OnceClosure& closure : queued_operations) {
    std::move(closure).Run();
  }

  base::UmaHistogramCounts1000(
      "Net.DeviceBoundSessions.RequestsDeferredForInitialization",
      requests_before_initialization_);
}

void SessionServiceImpl::OnRegistrationComplete(
    OnAccessCallback on_access_callback,
    GURL endpoint,
    RegistrationType registration_type,
    base::ElapsedTimer timer,
    RegistrationFetcher* fetcher,
    RegistrationResult registration_result) {
  // Measure the elapsed time as soon as the method is called.
  const base::TimeDelta duration = timer.Elapsed();
  if (IsSubdomainOf(endpoint.host(), "google.com")) {
    base::UmaHistogramBoolean(
        "Net.DeviceBoundSessions.GoogleRegistrationIsFromStandard", true);
  }
  SessionError::ErrorType result = OnRegistrationCompleteInternal(
      std::move(on_access_callback), fetcher, std::move(registration_result),
      SchemefulSite(endpoint));
  base::UmaHistogramEnumeration("Net.DeviceBoundSessions.RegistrationResult",
                                result);
  base::UmaHistogramEnumeration(
      absl::StrFormat("Net.DeviceBoundSessions.RegistrationResult.%v",
                      registration_type),
      result);

  std::string_view outcome =
      result == SessionError::kSuccess ? "Success" : "Failure";
  base::UmaHistogramMediumTimes("Net.DeviceBoundSessions.RegistrationDuration",
                                duration);
  base::UmaHistogramMediumTimes(
      absl::StrFormat("Net.DeviceBoundSessions.RegistrationDuration.%v.%s",
                      registration_type, outcome),
      duration);
}

std::ranges::subrange<SessionServiceImpl::SessionsMap::iterator>
SessionServiceImpl::GetSessionsForSite(const SchemefulSite& site) {
  const auto now = base::Time::Now();
  // Deleting a session can synchronously re-enter this class and modify
  // `unpartitioned_sessions_`, so expired sessions are extracted first and
  // deleted only after the iteration below is done.
  std::vector<SessionsMap::node_type> expired_sessions;
  // Session keys are sorted by site, then identifier. So the first
  // element not less than (`site`, "") is the first session for this
  // site.
  auto it =
      unpartitioned_sessions_.lower_bound(SessionKey{site, Session::Id("")});
  while (it != unpartitioned_sessions_.end() && it->first.site == site) {
    auto curit = it;
    ++it;

    if (now >= curit->second->expiry_date()) {
      expired_sessions.push_back(unpartitioned_sessions_.extract(curit));
    } else {
      curit->second->RecordAccess();
    }
  }

  if (expired_sessions.empty()) {
    return std::ranges::subrange<SessionsMap::iterator>(
        unpartitioned_sessions_.lower_bound(SessionKey{site, Session::Id("")}),
        it);
  }

  for (SessionsMap::node_type& node : expired_sessions) {
    // Since this deletion is not due to a request, we do not need to
    // provide a per-request callback here.
    DeleteSessionAndNotifyInternal(DeletionReason::kExpired, std::move(node),
                                   base::NullCallback());
  }

  // The map may have changed while deleting, so compute the range again.
  auto begin =
      unpartitioned_sessions_.lower_bound(SessionKey{site, Session::Id("")});
  auto end = begin;
  while (end != unpartitioned_sessions_.end() && end->first.site == site) {
    ++end;
  }
  return std::ranges::subrange<SessionsMap::iterator>(begin, end);
}

std::optional<SessionService::DeferralParams> SessionServiceImpl::ShouldDefer(
    DbscRequest& request,
    HttpRequestHeaders* extra_headers) {
  if (request.device_bound_session_mode() ==
          net::DeviceBoundSessionMode::kDisabled ||
      request.device_bound_session_mode() ==
          net::DeviceBoundSessionMode::kBypassDeferral ||
      ShouldIgnoreNoncedRequest(request.isolation_info())) {
    return std::nullopt;
  }

  if (pending_initialization_) {
    return DeferralParams();
  }

  SchemefulSite site(request.url());
  DebugHeaderBuilder debug_header_builder;
  const base::flat_map<SessionKey, RefreshResult>& previous_deferrals =
      request.device_bound_session_deferrals();
  // Iterate over a copy of the keys: starting a proactive refresh below can
  // complete synchronously and delete sessions.
  const std::vector<SessionKey> session_keys = base::ToVector(
      GetSessionsForSite(site), [](const auto& entry) { return entry.first; });
  for (const SessionKey& session_key : session_keys) {
    Session* session = GetSession(session_key);
    if (!session) {
      continue;
    }

    MaybeIncreaseSessionUsage(session_key, request,
                              SessionUsage::kNoSiteMatchNotInScope);

    if (!session->IsInScope(request)) {
      continue;
    }

    base::TimeDelta minimum_lifetime =
        session->MinimumBoundCookieLifetime(request, session_key);
    if (minimum_lifetime.is_zero()) {
      auto previous_deferrals_it = previous_deferrals.find(session_key);
      if (previous_deferrals_it != previous_deferrals.end() &&
          previous_deferrals_it->second != RefreshResult::kRefreshedAsWaiter) {
        debug_header_builder.AddSkippedSession(previous_deferrals_it->first,
                                               previous_deferrals_it->second);
        continue;
      }

      NotifySessionAccess(request.device_bound_session_access_callback(),
                          SessionAccess::AccessType::kUpdate, session_key,
                          *session);
      return DeferralParams(session->id());
    }

    MaybeStartProactiveRefresh(request.device_bound_session_access_callback(),
                               request, session_key, minimum_lifetime);
  }

  std::optional<std::string> debug_header = debug_header_builder.Build();
  if (debug_header.has_value()) {
    extra_headers->SetHeader("Secure-Session-Skipped", *debug_header);
  }

  return std::nullopt;
}

void SessionServiceImpl::DeferRequestForRefresh(
    DbscRequest& request,
    DeferralParams deferral,
    RefreshCompleteCallback callback) {
  CHECK(callback);

  if (deferral.is_pending_initialization) {
    CHECK(pending_initialization_);
    requests_before_initialization_++;
    // Due to the need to re-evaluate session state and cookies, we always
    // restart the request after initialization completes.
    queued_operations_.push_back(base::BindOnce(
        std::move(callback), RefreshResult::kInitializedService));
    return;
  }

  SessionKey session_key{SchemefulSite(request.url()), *deferral.session_id};
  // For the first deferring request, create a new vector and add the request.
  auto [it, inserted] = deferred_requests_.try_emplace(session_key);
  // Add the request callback to the deferred list.
  it->second.push_back(
      {.request = request.GetWeakPtr(), .callback = std::move(callback)});

  auto* session = GetSession(session_key);
  CHECK(session);
  // Notify the request that it has been deferred for refreshed cookies.
  NotifySessionAccess(request.device_bound_session_access_callback(),
                      SessionAccess::AccessType::kUpdate, session_key,
                      *session);
  bool deferred_request_refresh_in_progress = !inserted;
  base::UmaHistogramBoolean(
      "Net.DeviceBoundSessions."
      "DeferredRequestRefreshAlreadyInProgressOnDeferAttempt",
      deferred_request_refresh_in_progress);
  if (deferred_request_refresh_in_progress) {
    return;
  }
  auto proactive_it = proactive_requests_.find(session_key);
  bool proactive_refresh_in_progress =
      proactive_it != proactive_requests_.end();
  base::UmaHistogramBoolean(
      "Net.DeviceBoundSessions.ProactiveRefreshAlreadyInProgressOnDeferAttempt",
      proactive_refresh_in_progress);
  if (proactive_refresh_in_progress) {
    // Lets `UnblockWaitingRequests()` record how long requests wait on a
    // refresh that started in the background.
    proactive_it->second.joined_by_deferred_request = true;

    // This request joins the in-flight proactive refresh instead of starting a
    // new one, so that refresh now blocks a user request and needs
    // user-blocking priority and the interactive timeout:
    // - If its fetcher exists, raise the fetcher's priority now. This also
    //   shortens the timeout of its in-flight network request.
    // - Otherwise the refresh is still waiting for the session key to be
    //   restored. `OnSessionKeyRestoredForRefresh()` then starts the fetcher
    //   at user-blocking priority, because this request is in
    //   `deferred_requests_`.
    if (base::FeatureList::IsEnabled(
            features::kDeviceBoundSessionsProactiveRefreshImprovements) &&
        proactive_it->second.fetcher) {
      proactive_it->second.fetcher->MaybeRaisePriority(
          unexportable_keys::BackgroundTaskPriority::kUserBlocking);
    }
    return;
  }

  if (session->ShouldBackoff()) {
    UnblockWaitingRequests(session_key, RefreshResult::kUnreachable);
    return;
  }

  it->second.back().triggered_refresh = true;
  StartSessionRefresh(
      session_key,
      {
          .trigger = RefreshTrigger::kMissingCookie,
          .isolation_info = request.isolation_info(),
          .site_for_cookies = request.site_for_cookies(),
          .initiator = request.initiator(),
          .priority = unexportable_keys::BackgroundTaskPriority::kUserBlocking,
          .access_callback = request.device_bound_session_access_callback(),
          .net_log = request.net_log(),
      });
}

void SessionServiceImpl::OnRefreshRequestCompletion(
    RefreshTrigger trigger,
    OnAccessCallback on_access_callback,
    SessionKey session_key,
    base::ElapsedTimer timer,
    RegistrationFetcher* fetcher,
    RegistrationResult registration_result) {
  // Measure the elapsed time as soon as the method is called.
  const base::TimeDelta duration = timer.Elapsed();
  SessionError::ErrorType result = OnRefreshRequestCompletionInternal(
      std::move(on_access_callback), session_key, fetcher,
      std::move(registration_result));

  Session* session = GetSession(session_key);
  if (session) {
    session->InformOfRefreshResult(
        /*was_proactive=*/trigger != RefreshTrigger::kMissingCookie, result);
  }

  static constexpr std::string_view kResultHistogramBase =
      "Net.DeviceBoundSessions.RefreshResult";
  std::string_view suffix;
  switch (trigger) {
    case RefreshTrigger::kProactive:
      suffix = ".Proactive";
      break;
    case RefreshTrigger::kMissingCookie:
      suffix = ".MissingCookie";
      break;
  }
  base::UmaHistogramEnumeration(kResultHistogramBase, result);
  base::UmaHistogramEnumeration(base::StrCat({kResultHistogramBase, suffix}),
                                result);

  static constexpr std::string_view kDurationHistogramBase =
      "Net.DeviceBoundSessions.RefreshDuration";
  std::string_view outcome =
      result == SessionError::kSuccess ? ".Success" : ".Failure";
  base::UmaHistogramMediumTimes(kDurationHistogramBase, duration);
  base::UmaHistogramMediumTimes(
      base::StrCat({kDurationHistogramBase, suffix, outcome}), duration);
}

// Continue or restart all deferred requests and complete any proactive
// refresh requests waiting for the session, removing the session key from
// both maps.
void SessionServiceImpl::UnblockWaitingRequests(
    const SessionKey& session_key,
    RefreshResult result,
    std::optional<net::device_bound_sessions::SessionError> fetch_error,
    std::optional<SessionDisplay> new_session_display,
    std::optional<bool> is_proactive_refresh_candidate,
    std::optional<base::TimeDelta> minimum_proactive_refresh_threshold) {
  // Remove both entries before running any callbacks, since they can re-enter
  // this class. Requests deferred re-entrantly then wait for a new refresh
  // instead of completing with `result`.
  auto proactive_node = proactive_requests_.extract(session_key);
  auto deferred_node = deferred_requests_.extract(session_key);
  const bool has_proactive_request = !proactive_node.empty();
  const bool has_deferred_request = !deferred_node.empty();
  // Whether the deferred requests waited on a proactive or prewarm refresh
  // instead of one they triggered.
  const bool joined_proactive_refresh =
      has_proactive_request &&
      proactive_node.mapped().joined_by_deferred_request;

  if (has_proactive_request) {
    base::UmaHistogramTimes("Net.DeviceBoundSessions.ProactiveRefreshDuration",
                            proactive_node.mapped().timer.Elapsed());
    CompleteProactiveRefresh(
        session_key, result,
        std::move(proactive_node.mapped().completion_callbacks));
  }

  if (has_proactive_request || has_deferred_request) {
    NotifyIfEventCallbackListeners([&] {
      return SessionEvent::MakeRefreshEvent(
          session_key.site, session_key.id.value(),
          /*succeeded=*/result == RefreshResult::kRefreshed, result,
          std::move(fetch_error), std::move(new_session_display),
          /*was_fully_proactive_refresh=*/!has_deferred_request);
    });
  }

  if (!has_deferred_request) {
    return;
  }

  auto requests = std::move(deferred_node.mapped());

  base::UmaHistogramCounts100("Net.DeviceBoundSessions.RequestDeferredCount",
                              requests.size());

  if (is_proactive_refresh_candidate.has_value() &&
      minimum_proactive_refresh_threshold.has_value()) {
    base::UmaHistogramLongTimes100(
        "Net.DeviceBoundSessions.MinimumProactiveRefreshThreshold",
        *minimum_proactive_refresh_threshold);
    if (*is_proactive_refresh_candidate) {
      base::UmaHistogramLongTimes100(
          "Net.DeviceBoundSessions.MinimumProactiveRefreshThreshold.Success",
          *minimum_proactive_refresh_threshold);
    } else {
      base::UmaHistogramLongTimes100(
          "Net.DeviceBoundSessions.MinimumProactiveRefreshThreshold.Failure",
          *minimum_proactive_refresh_threshold);
    }

    if (*is_proactive_refresh_candidate) {
      if (*minimum_proactive_refresh_threshold <= base::Seconds(30)) {
        base::UmaHistogramCounts100(
            "Net.DeviceBoundSessions.ProactiveRefreshCandidateDeferredCount."
            "ThirtySeconds",
            requests.size());
        for (auto& request : requests) {
          base::UmaHistogramTimes(
              "Net.DeviceBoundSessions."
              "ProactiveRefreshCandidateRequestDeferredDuration.ThirtySeconds",
              request.timer.Elapsed());
        }
      }

      if (*minimum_proactive_refresh_threshold <= base::Minutes(1)) {
        base::UmaHistogramCounts100(
            "Net.DeviceBoundSessions.ProactiveRefreshCandidateDeferredCount."
            "OneMinute",
            requests.size());
        for (auto& request : requests) {
          base::UmaHistogramTimes(
              "Net.DeviceBoundSessions."
              "ProactiveRefreshCandidateRequestDeferredDuration.OneMinute",
              request.timer.Elapsed());
        }
      }

      if (*minimum_proactive_refresh_threshold <= base::Minutes(2)) {
        base::UmaHistogramCounts100(
            "Net.DeviceBoundSessions.ProactiveRefreshCandidateDeferredCount."
            "TwoMinutes",
            requests.size());
        for (auto& request : requests) {
          base::UmaHistogramTimes(
              "Net.DeviceBoundSessions."
              "ProactiveRefreshCandidateRequestDeferredDuration.TwoMinutes",
              request.timer.Elapsed());
        }
      }
    }
  }

  for (auto& request : requests) {
    base::UmaHistogramTimes("Net.DeviceBoundSessions.RequestDeferredDuration",
                            request.timer.Elapsed());
    if (joined_proactive_refresh) {
      // Medium times, so that waits ending at the 20s or 30s fetch timeout
      // land in their own buckets instead of the overflow bucket.
      base::UmaHistogramMediumTimes(
          "Net.DeviceBoundSessions.RequestDeferredDuration."
          "JoinedProactiveRefresh",
          request.timer.Elapsed());
    }
    base::UmaHistogramEnumeration("Net.DeviceBoundSessions.DeferralResult",
                                  result);
    if (request.timer.Elapsed() <= base::Milliseconds(1)) {
      base::UmaHistogramEnumeration(
          "Net.DeviceBoundSessions.DeferralResult.Instant", result);
    } else {
      base::UmaHistogramEnumeration(
          "Net.DeviceBoundSessions.DeferralResult.Slow", result);
    }
    RefreshResult final_result = result;
    if (result == RefreshResult::kRefreshed && !request.triggered_refresh) {
      final_result = RefreshResult::kRefreshedAsWaiter;
    }
    std::move(request.callback).Run(final_result);
  }
}

void SessionServiceImpl::SetChallengeForBoundSession(
    OnAccessCallback on_access_callback,
    DbscRequest& request,
    const SessionChallengeParam& param) {
  ChallengeResult result = SetChallengeForBoundSessionInternal(
      std::move(on_access_callback), request, param);
  NotifyIfEventCallbackListeners([&] {
    return SessionEvent::MakeChallengeEvent(
        SchemefulSite(request.url()), param.session_id(),
        result == ChallengeResult::kSuccess, result, param.challenge());
  });
}

ChallengeResult SessionServiceImpl::SetChallengeForBoundSessionInternal(
    OnAccessCallback on_access_callback,
    DbscRequest& request,
    const SessionChallengeParam& param) {
  if (!param.session_id()) {
    return ChallengeResult::kNoSessionId;
  }

  SessionKey session_key{SchemefulSite(request.url()),
                         Session::Id(*param.session_id())};
  Session* session = GetSession(session_key);
  if (!session) {
    return ChallengeResult::kNoSessionMatch;
  }

  if (!session->CanSetBoundCookie(request)) {
    return ChallengeResult::kCantSetBoundCookie;
  }

  NotifySessionAccess(on_access_callback, SessionAccess::AccessType::kUpdate,
                      session_key, *session);
  session->set_cached_challenge(param.challenge());
  return ChallengeResult::kSuccess;
}

void SessionServiceImpl::NotifyIfEventCallbackListeners(
    base::FunctionRef<SessionEvent()> event_creator) {
  if (!event_callbacks_.empty()) {
    event_callbacks_.Notify(event_creator());
  }
}

void SessionServiceImpl::GetAllSessionsAsync(
    base::OnceCallback<void(const std::vector<SessionKey>&)> callback) {
  if (pending_initialization_) {
    queued_operations_.push_back(base::BindOnce(
        &SessionServiceImpl::GetAllSessionsAsync,
        // `base::Unretained` is safe because the callback is stored in
        // `queued_operations_`, which is owned by `this`.
        base::Unretained(this), std::move(callback)));
  } else {
    std::vector<SessionKey> sessions = base::ToVector(
        unpartitioned_sessions_, [](const auto& pair) { return pair.first; });
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, base::BindOnce(std::move(callback), std::move(sessions)));
  }
}

void SessionServiceImpl::GetAllSessionDisplaysAsync(
    base::OnceCallback<void(const std::vector<SessionDisplay>&)> callback) {
  if (pending_initialization_) {
    queued_operations_.push_back(base::BindOnce(
        &SessionServiceImpl::GetAllSessionDisplaysAsync,
        // `base::Unretained` is safe because the callback is stored in
        // `queued_operations_`, which is owned by `this`.
        base::Unretained(this), std::move(callback)));
  } else {
    std::vector<SessionDisplay> session_displays = base::ToVector(
        unpartitioned_sessions_,
        [](const auto& pair) { return pair.second->ToDisplay(); });
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE,
        base::BindOnce(std::move(callback), std::move(session_displays)));
  }
}

void SessionServiceImpl::DeleteSessionAndNotify(
    DeletionReason reason,
    const SessionKey& session_key,
    SessionService::OnAccessCallback per_request_callback) {
  if (pending_initialization_) {
    queued_operations_.push_back(base::BindOnce(
        &SessionServiceImpl::DeleteSessionAndNotify,
        // `base::Unretained` is safe because the callback is stored in
        // `queued_operations_`, which is owned by `this`.
        base::Unretained(this), reason, session_key,
        std::move(per_request_callback)));
    return;
  }

  DeleteSessionAndNotifyInternal(reason, session_key, per_request_callback);
}

const Session* SessionServiceImpl::GetSession(
    const SessionKey& session_key) const {
  auto it = unpartitioned_sessions_.find(session_key);
  if (it != unpartitioned_sessions_.end()) {
    return it->second.get();
  }
  return nullptr;
}

Session* SessionServiceImpl::GetSession(const SessionKey& session_key) {
  return const_cast<Session*>(std::as_const(*this).GetSession(session_key));
}

void SessionServiceImpl::AddSession(
    const SchemefulSite& site,
    SessionParams params,
    base::span<const uint8_t> wrapped_key,
    base::OnceCallback<void(SessionError::ErrorType)> callback) {
  key_service_->FromWrappedSigningKeySlowlyAsync(
      wrapped_key, unexportable_keys::BackgroundTaskPriority::kBestEffort,
      base::BindOnce(&SessionServiceImpl::OnAddSessionKeyRestored,
                     weak_factory_.GetWeakPtr(), site, std::move(params),
                     std::move(callback)));
}

const SessionService::SignedRefreshChallenge*
SessionServiceImpl::GetLatestSignedRefreshChallenge(
    const SessionKey& session_key) {
  auto signed_challenge_it =
      latest_signed_refresh_challenges_.find(session_key);
  if (signed_challenge_it == latest_signed_refresh_challenges_.end()) {
    return nullptr;
  }
  return &signed_challenge_it->second;
}

void SessionServiceImpl::SetLatestSignedRefreshChallenge(
    SessionKey session_key,
    SessionService::SignedRefreshChallenge signed_refresh_challenge) {
  // While the challenge was being signed, the session may have been deleted
  // (for example by clearing site data) or replaced by one with another refresh
  // URL. Only store the entry if the session still has the audience URL that
  // the challenge was signed for.
  auto session_it = unpartitioned_sessions_.find(session_key);
  if (session_it == unpartitioned_sessions_.end() ||
      GetAudienceUrl(session_it->second->refresh_url()) !=
          signed_refresh_challenge.audience_url) {
    return;
  }
  latest_signed_refresh_challenges_[std::move(session_key)] =
      std::move(signed_refresh_challenge);
}

base::expected<std::unique_ptr<Session>, SessionError::ErrorType>
SessionServiceImpl::CreateSessionFromUnexportableKey(
    SessionParams params,
    unexportable_keys::ServiceErrorOr<
        unexportable_keys::UnexportableSigningKeyId> key_or_error) {
  if (!key_or_error.has_value()) {
    return base::unexpected(SessionError::kFailedToUnwrapKey);
  }
  params.key_id = *key_or_error;
  base::expected<std::unique_ptr<net::device_bound_sessions::Session>,
                 net::device_bound_sessions::SessionError>
      session_or_error =
          net::device_bound_sessions::Session::CreateIfValid(params);
  if (!session_or_error.has_value()) {
    return base::unexpected(session_or_error.error().type);
  }
  return std::move(session_or_error.value());
}

void SessionServiceImpl::OnAddSessionKeyRestored(
    const SchemefulSite& site,
    SessionParams params,
    base::OnceCallback<void(SessionError::ErrorType)> callback,
    unexportable_keys::ServiceErrorOr<
        unexportable_keys::UnexportableSigningKeyId> key_or_error) {
  base::expected<std::unique_ptr<Session>, SessionError::ErrorType>
      session_or_error = CreateSessionFromUnexportableKey(
          std::move(params), std::move(key_or_error));

  if (!session_or_error.has_value()) {
    NotifyIfEventCallbackListeners([&] {
      return SessionEvent::MakeCreationEvent(
          site, /*session_id=*/std::nullopt, /*succeeded=*/false,
          SessionError(session_or_error.error()),
          /*new_session_display=*/std::nullopt);
    });
    std::move(callback).Run(session_or_error.error());
    return;
  }

  AddSessionAndNotify(site, std::move(session_or_error.value()),
                      base::NullCallback());
  std::move(callback).Run(SessionError::kSuccess);
}

void SessionServiceImpl::AddSessionAndNotify(
    const SchemefulSite& site,
    std::unique_ptr<Session> session,
    SessionService::OnAccessCallback on_access_callback,
    SessionStore::SaveSessionMode mode) {
  SessionKey session_key{site, session->id()};
  if (mode != SessionStore::SaveSessionMode::kRefresh) {
    if (auto node = unpartitioned_sessions_.extract(session_key)) {
      LogSessionDeletionReason(DeletionReason::kReplaced);

      if (session_store_) {
        session_store_->DeleteSession(session_key);
      }

      // The replaced session's attestation key and cached signed refresh
      // challenge are gone with it, like in `DeleteSessionAndNotifyInternal()`.
      sso_key_manager_.StopGenerateKeyRequests(session_key);
      latest_signed_refresh_challenges_.erase(session_key);

      NotifySessionAccess(base::NullCallback(),
                          SessionAccess::AccessType::kTermination, session_key,
                          *node.mapped());
      NotifyIfEventCallbackListeners([&] {
        return SessionEvent::MakeTerminationEvent(
            session_key.site, session_key.id.value(),
            /*succeeded=*/true, DeletionReason::kReplaced);
      });
    }
  } else if (auto signed_challenge_it =
                 latest_signed_refresh_challenges_.find(session_key);
             signed_challenge_it != latest_signed_refresh_challenges_.end() &&
             signed_challenge_it->second.audience_url !=
                 GetAudienceUrl(session->refresh_url())) {
    // The fetcher only reuses a signed refresh challenge for the audience URL
    // it was signed for, so the refreshed session can't use this one.
    latest_signed_refresh_challenges_.erase(signed_challenge_it);
  }

  if (session_store_) {
    session_store_->SaveSession(site, *session, mode);
  }

  auto [it, _] =
      unpartitioned_sessions_.insert_or_assign(session_key, std::move(session));

  if (mode != SessionStore::SaveSessionMode::kRefresh) {
    Session* new_session = it->second.get();
    CHECK(new_session);
    NotifySessionAccess(on_access_callback,
                        SessionAccess::AccessType::kCreation, session_key,
                        *new_session);
    NotifyIfEventCallbackListeners([&] {
      return SessionEvent::MakeCreationEvent(
          site, session_key.id.value(), /*succeeded=*/true,
          SessionError(SessionError::kSuccess), new_session->ToDisplay());
    });
  }
}

void SessionServiceImpl::DeleteAllSessions(
    DeletionReason reason,
    std::optional<base::Time> created_after_time,
    std::optional<base::Time> created_before_time,
    OriginAndSiteMatcher origin_and_site_matcher,
    base::OnceClosure completion_callback) {
  // Delete potential zombie pre-provisioned keys. Zombie keys are signing
  // keys pre-provisioned for a certain relying party that were not consumed
  // during any device bound session registration.
  // Removing zombie keys regardless of time range is fine.
  sso_key_manager_.ClearPreProvisionedKeys(origin_and_site_matcher);

  if (pending_initialization_) {
    queued_operations_.push_back(base::BindOnce(
        &SessionServiceImpl::DeleteAllSessions,
        // `base::Unretained` is safe because the callback is stored in
        // `queued_operations_`, which is owned by `this`.
        base::Unretained(this), reason, created_after_time, created_before_time,
        std::move(origin_and_site_matcher), std::move(completion_callback)));
    return;
  }

  // Extract all matching sessions before deleting any of them. Deleting a
  // session can synchronously re-enter this class and modify
  // `unpartitioned_sessions_`, which would invalidate iterators held here.
  std::vector<SessionsMap::node_type> sessions_to_delete;
  for (auto it = unpartitioned_sessions_.begin();
       it != unpartitioned_sessions_.end();) {
    auto curit = it;
    ++it;

    if (SessionMatchesFilter(curit->first.site, *curit->second,
                             created_after_time, created_before_time,
                             origin_and_site_matcher)) {
      sessions_to_delete.push_back(unpartitioned_sessions_.extract(curit));
    }
  }

  for (SessionsMap::node_type& node : sessions_to_delete) {
    DeleteSessionAndNotifyInternal(reason, std::move(node),
                                   base::NullCallback());
  }

  std::move(completion_callback).Run();
}

base::ScopedClosureRunner SessionServiceImpl::AddObserver(
    const GURL& url,
    base::RepeatingCallback<void(const SessionAccess&)> callback) {
  auto observer = std::make_unique<Observer>(url, callback);
  base::ScopedClosureRunner subscription(base::BindOnce(
      &SessionServiceImpl::RemoveObserver, weak_factory_.GetWeakPtr(),
      net::SchemefulSite(url), observer.get()));
  observers_by_site_[net::SchemefulSite(url)].insert(std::move(observer));
  return subscription;
}

base::CallbackListSubscription SessionServiceImpl::AddEventObserver(
    OnEventCallback callback) {
  return event_callbacks_.Add(std::move(callback));
}

void SessionServiceImpl::DeleteSessionAndNotifyInternal(
    DeletionReason reason,
    SessionServiceImpl::SessionsMap::node_type node,
    SessionService::OnAccessCallback per_request_callback,
    std::optional<SessionError> fetch_error) {
  CHECK(!node.empty());
  LogSessionDeletionReason(reason);

  // `node` is owned here and is no longer in `unpartitioned_sessions_`, so
  // these references stay valid even if the calls below re-enter this class.
  const SessionKey& session_key = node.key();
  const Session& session = *node.mapped();

  latest_signed_refresh_challenges_.erase(session_key);

  // Delete the session from the store before unblocking the waiting requests,
  // to keep the store in sync with `unpartitioned_sessions_` if they re-enter
  // this class (e.g. to save a new session with the same key).
  if (session_store_) {
    session_store_->DeleteSession(session_key);
  }

  // A binding statement certified with the deleted session's attestation key
  // must not reach the IdP anymore.
  sso_key_manager_.StopGenerateKeyRequests(session_key);

  UnblockWaitingRequests(session_key, RefreshResult::kFatalError,
                         std::move(fetch_error));

  NotifySessionAccess(per_request_callback,
                      SessionAccess::AccessType::kTermination, session_key,
                      session);
  NotifyIfEventCallbackListeners([&] {
    return SessionEvent::MakeTerminationEvent(session_key.site,
                                              session_key.id.value(),
                                              /*succeeded=*/true, reason);
  });
}

void SessionServiceImpl::DeleteSessionAndNotifyInternal(
    DeletionReason reason,
    const SessionKey& session_key,
    SessionService::OnAccessCallback per_request_callback,
    std::optional<SessionError> fetch_error) {
  if (auto node = unpartitioned_sessions_.extract(session_key)) {
    DeleteSessionAndNotifyInternal(reason, std::move(node),
                                   std::move(per_request_callback),
                                   std::move(fetch_error));
  }
}

void SessionServiceImpl::NotifySessionAccess(
    SessionService::OnAccessCallback per_request_callback,
    SessionAccess::AccessType access_type,
    const SessionKey& session_key,
    const Session& session) {
  SessionAccess access{access_type, session_key};

  if (access_type == SessionAccess::AccessType::kTermination) {
    access.cookies.reserve(session.cookies().size());
    for (const CookieCraving& cookie : session.cookies()) {
      access.cookies.push_back(cookie.Name());
    }
  }

  // TODO(crbug.com/582810779): `per_request_callback` may delete `session`,
  // which the observer loop below and several callers still use afterwards.
  // Either make that safe or forbid changing sessions from access callbacks.
  if (per_request_callback) {
    per_request_callback.Run(access);
  }

  auto observers_it = observers_by_site_.find(session_key.site);
  if (observers_it == observers_by_site_.end()) {
    return;
  }

  for (const auto& observer : observers_it->second) {
    if (session.IncludesUrl(observer->url)) {
      observer->callback.Run(access);
    }
  }
}

void SessionServiceImpl::RemoveObserver(net::SchemefulSite site,
                                        Observer* observer) {
  auto observers_it = observers_by_site_.find(site);
  if (observers_it == observers_by_site_.end()) {
    return;
  }

  ObserverSet& observers = observers_it->second;

  auto it = observers.find(observer);
  if (it == observers.end()) {
    return;
  }

  observers.erase(it);

  if (observers.empty()) {
    observers_by_site_.erase(observers_it);
  }
}

SessionError::ErrorType SessionServiceImpl::OnRegistrationCompleteInternal(
    OnAccessCallback on_access_callback,
    RegistrationFetcher* fetcher,
    RegistrationResult registration_result,
    SchemefulSite session_site) {
  RemoveFetcher(fetcher);

  return std::move(registration_result)
      .Visit(absl::Overload(
          [&](std::unique_ptr<Session> session) {
            CHECK(session);
            const SchemefulSite site(session->origin());
            // `RegistrationFetcher` rejects registration configs served by a
            // site other than its endpoint's, and `Session::CreateIfValid()`
            // keeps the session on the site that served its config. So a
            // registration only creates sessions for the registering site.
            CHECK(site == session_site ||
                  !base::FeatureList::IsEnabled(
                      kDeviceBoundSessionsRequireSameSiteRegistration));
            AddSessionAndNotify(site, std::move(session), on_access_callback);
            return SessionError::kSuccess;
          },
          [](RegistrationResult::NoSessionConfigChange)
              -> SessionError::ErrorType {
            // This should not be returned for registrations.
            NOTREACHED();
          },
          [&](SessionError error) {
            // We failed to create a new session, so there's nothing to
            // clean up.
            SessionError::ErrorType error_type = error.type;
            NotifyIfEventCallbackListeners([&] {
              return SessionEvent::MakeCreationEvent(
                  session_site, /*session_id=*/std::nullopt,
                  /*succeeded=*/false, std::move(error),
                  /*new_session_display=*/std::nullopt);
            });
            return error_type;
          }));
}

SessionError::ErrorType SessionServiceImpl::OnRefreshRequestCompletionInternal(
    OnAccessCallback on_access_callback,
    const SessionKey& session_key,
    RegistrationFetcher* fetcher,
    RegistrationResult registration_result) {
  RemoveFetcher(fetcher);
  CookieAndLineAccessResultList stored_cookies =
      registration_result.TakeStoredCookies();

  SessionError::ErrorType result =
      std::move(registration_result)
          .Visit(absl::Overload(
              [&](std::unique_ptr<Session> new_session) {
                // If refresh succeeded:
                // 1. update the session by adding a new session, replacing the
                //    old one
                // 2. restart the deferred requests.
                CHECK(new_session);
                CHECK_EQ(new_session->id(), session_key.id);

                Session* existing_session = GetSession(session_key);
                if (!existing_session) {
                  return SessionError::kSessionDeletedDuringRefresh;
                }

                bool is_proactive_refresh_candidate =
                    IsProactiveRefreshCandidate(*existing_session, *new_session,
                                                stored_cookies);
                std::optional<base::TimeDelta> minimum_cookie_lifetime =
                    existing_session
                        ->TakeLastProactiveRefreshOpportunityMinimumCookieLifetime();
                // Preserve the original creation date across configuration
                // refreshes. This ensures that long-standing sessions are not
                // erroneously wiped out whenever a user clears their recent
                // browsing data.
                new_session->set_creation_date(
                    existing_session->creation_date());
                // The refresh fetcher does not receive the attestation key ID
                // since AIKs are not used to sign refresh challenges. As a
                // result, the refreshed `new_session` is created without one.
                // We copy it here from `existing_session` to preserve the key
                // capability (e.g. for future on-demand key certification
                // requests) without needing to reload it from the database.
                new_session->set_unexportable_attestation_key_id(
                    existing_session->maybe_unexportable_attestation_key_id());
                SchemefulSite new_site(new_session->origin());
                CHECK(new_site == session_key.site ||
                      !base::FeatureList::IsEnabled(
                          kDeviceBoundSessionsRequireSameSiteRefresh));
                // Don't bother creating the SessionDisplay if there are no
                // observers that want to know about it.
                std::optional<SessionDisplay> new_session_display =
                    event_callbacks_.empty() ? std::optional<SessionDisplay>()
                                             : new_session->ToDisplay();
                AddSessionAndNotify(new_site, std::move(new_session),
                                    base::NullCallback(),
                                    SessionStore::SaveSessionMode::kRefresh);
                // The session has been refreshed, restart the request.
                SessionError::ErrorType success_result = SessionError::kSuccess;
                UnblockWaitingRequests(session_key, RefreshResult::kRefreshed,
                                       SessionError(success_result),
                                       std::move(new_session_display),
                                       is_proactive_refresh_candidate,
                                       std::move(minimum_cookie_lifetime));
                return success_result;
              },
              [&](RegistrationResult::NoSessionConfigChange) {
                Session* existing_session = GetSession(session_key);
                if (!existing_session) {
                  return SessionError::kSessionDeletedDuringRefresh;
                }
                bool is_proactive_refresh_candidate =
                    IsProactiveRefreshCandidate(
                        *existing_session, *existing_session, stored_cookies);

                // Update the session expiry date and persist updated
                // timestamp to store.
                existing_session->RecordAccess();
                if (session_store_ &&
                    base::FeatureList::IsEnabled(
                        features::kDeviceBoundSessionsPersistExpiryOnRefresh)) {
                  session_store_->SaveSession(
                      session_key.site, *existing_session,
                      SessionStore::SaveSessionMode::kRefresh);
                }

                SessionError::ErrorType success_result = SessionError::kSuccess;
                UnblockWaitingRequests(
                    session_key, RefreshResult::kRefreshed,
                    SessionError(success_result),
                    /*new_session_display=*/std::nullopt,
                    is_proactive_refresh_candidate,
                    existing_session
                        ->TakeLastProactiveRefreshOpportunityMinimumCookieLifetime());
                return success_result;
              },
              [&](SessionError error) {
                const SessionError::ErrorType error_type = error.type;
                if (std::optional<DeletionReason> deletion_reason =
                        error.GetDeletionReason()) {
                  // Deleting the session also unblocks its waiting requests.
                  // If it was already deleted while the refresh was in
                  // flight, they were unblocked then.
                  DeleteSessionAndNotifyInternal(*deletion_reason, session_key,
                                                 on_access_callback,
                                                 std::move(error));
                } else {
                  const RefreshResult refresh_result =
                      error.GetRefreshResult().value_or(
                          RefreshResult::kUnreachable);
                  UnblockWaitingRequests(session_key, refresh_result,
                                         std::move(error));
                }
                return error_type;
              }));

  refresh_last_result_.insert_or_assign(session_key.site, SessionError(result));

  return result;
}

void SessionServiceImpl::RestoreSessionKey(
    const SessionKey& session_key,
    OnAccessCallback on_access_callback,
    unexportable_keys::BackgroundTaskPriority priority,
    base::OnceCallback<void(
        std::optional<unexportable_keys::UnexportableSigningKeyId>)> callback) {
  // Never unwrap below `kUserVisible`, even for best-effort refreshes (e.g.
  // prewarm). The key service coalesces concurrent unwraps of the same key at
  // the first caller's priority, and `DeferRequestForRefresh` joins an
  // in-flight proactive refresh, so a deferred request could otherwise end up
  // waiting on a best-effort unwrap.
  const unexportable_keys::BackgroundTaskPriority unwrap_priority = std::max(
      priority, unexportable_keys::BackgroundTaskPriority::kUserVisible);
  if (session_store_) {
    session_store_->RestoreSessionBindingKey(
        session_key, unwrap_priority,
        base::BindOnce(&SessionServiceImpl::OnSessionKeyRestored,
                       weak_factory_.GetWeakPtr(), session_key,
                       on_access_callback, std::move(callback)));
  } else {
    OnSessionKeyRestored(
        session_key, on_access_callback, std::move(callback),
        base::unexpected(unexportable_keys::ServiceError::kKeyNotReady));
  }
}

void SessionServiceImpl::OnSessionKeyRestored(
    const SessionKey& session_key,
    OnAccessCallback on_access_callback,
    base::OnceCallback<void(
        std::optional<unexportable_keys::UnexportableSigningKeyId>)> callback,
    Session::KeyIdOrError key_id_or_error) {
  // The session may have been deleted while its key was being restored, or
  // replaced by a new registration with the same session ID, possibly from
  // another origin on the same site. A new session has a key of its own and
  // must not get this one.
  Session* session = GetSession(session_key);
  const bool awaits_restore =
      session &&
      session->unexportable_key_id() ==
          base::unexpected(unexportable_keys::ServiceError::kKeyNotReady);
  if (!awaits_restore) {
    // Only pass the key on if an overlapping restore of the same wrapped key
    // already set it.
    const bool holds_key = session &&
                           session->unexportable_key_id() == key_id_or_error &&
                           key_id_or_error.has_value();
    std::move(callback).Run(holds_key ? std::optional(*key_id_or_error)
                                      : std::nullopt);
    return;
  }

  if (!key_id_or_error.has_value()) {
    if (unexportable_keys::IsPersistentError(key_id_or_error.error())) {
      // Deleting the session also unblocks its waiting requests.
      DeleteSessionAndNotify(DeletionReason::kFailedToUnwrapKey, session_key,
                             on_access_callback);
    }
    // This method doesn't call `UnblockWaitingRequests()` on a transient
    // error, because that's `callback`'s responsibility.
    std::move(callback).Run(std::nullopt);
    return;
  }

  session->set_unexportable_key_id(key_id_or_error);
  std::move(callback).Run(*key_id_or_error);
}

void SessionServiceImpl::StartSessionRefresh(const SessionKey& session_key,
                                             RefreshParams params) {
  const Session* session = GetSession(session_key);
  // `session` must exist because `StartSessionRefresh` is called synchronously
  // after verifying the session exists (in `OnGetCookiesForPrewarm` or
  // `DeferRequestForRefresh`).
  CHECK(session);

  const Session::KeyIdOrError& key_id = session->unexportable_key_id();
  if (!key_id.has_value()) {
    if (key_id.error() == unexportable_keys::ServiceError::kKeyNotReady) {
      SessionService::OnAccessCallback access_callback = params.access_callback;
      const unexportable_keys::BackgroundTaskPriority priority =
          params.priority;
      // Without a cached challenge, the first refresh request is unsigned and
      // doesn't need the key, so send it while the key is being restored.
      // This needs `kDeviceBoundSessionsRequireSameSiteRefresh`: a session
      // refreshed without its key gets the key by site and session ID, which
      // on another site is the key of an unrelated session.
      if (!session->cached_challenge() &&
          base::FeatureList::IsEnabled(
              features::kDeviceBoundSessionsConcurrentKeyRestore) &&
          base::FeatureList::IsEnabled(
              kDeviceBoundSessionsRequireSameSiteRefresh)) {
        // Start the fetcher first: if restoring the key fails synchronously,
        // it unblocks the deferred requests that the fetcher relies on.
        base::WeakPtr<RegistrationFetcher> fetcher = RefreshSessionInternal(
            std::move(params), session_key, /*key_id=*/std::nullopt);
        RestoreSessionKey(
            session_key, access_callback, priority,
            base::BindOnce(
                &SessionServiceImpl::OnSessionKeyRestoredForPendingRefresh,
                weak_factory_.GetWeakPtr(), session_key, std::move(fetcher)));
        return;
      }

      RestoreSessionKey(
          session_key, access_callback, priority,
          base::BindOnce(&SessionServiceImpl::OnSessionKeyRestoredForRefresh,
                         weak_factory_.GetWeakPtr(), std::move(params),
                         session_key));
      return;
    } else {
      DeleteSessionAndNotify(DeletionReason::kFailedToRestoreKey, session_key,
                             params.access_callback);
      return;
    }
  }

  RefreshSessionInternal(std::move(params), session_key, *key_id);
}

void SessionServiceImpl::OnSessionKeyRestoredForRefresh(
    RefreshParams params,
    const SessionKey& session_key,
    std::optional<unexportable_keys::UnexportableSigningKeyId> key_id) {
  if (!key_id) {
    // A session still exists if the restore failed with a transient error, or
    // if the session was replaced, neither of which unblocked the waiting
    // requests. If the session was deleted, that already unblocked them.
    if (GetSession(session_key)) {
      UnblockWaitingRequests(session_key,
                             RefreshResult::kTransientSigningError);
    }
    return;
  }

  // A deferred request may have joined this proactive or prewarm refresh while
  // the key was being restored, before there was a fetcher for
  // `DeferRequestForRefresh()` to raise. Start the fetcher at user-blocking
  // priority then. This is a no-op for a missing-cookie refresh, which already
  // has that priority.
  if (base::FeatureList::IsEnabled(
          features::kDeviceBoundSessionsProactiveRefreshImprovements) &&
      deferred_requests_.contains(session_key)) {
    params.priority = unexportable_keys::BackgroundTaskPriority::kUserBlocking;
  }
  RefreshSessionInternal(std::move(params), session_key, *key_id);
}

void SessionServiceImpl::OnSessionKeyRestoredForPendingRefresh(
    const SessionKey& session_key,
    base::WeakPtr<RegistrationFetcher> fetcher,
    std::optional<unexportable_keys::UnexportableSigningKeyId> key_id) {
  if (!fetcher) {
    // The refresh finished without needing the key.
    return;
  }

  if (!key_id) {
    // Drop the fetcher without letting it report a result.
    // TODO(crbug.com/562888709): After a transient failure, consider telling
    // the fetcher that the key is unavailable instead. The unsigned request
    // can still succeed if the server doesn't ask for a signature.
    RemoveFetcher(fetcher.get());
    // A session still exists if the restore failed with a transient error, or
    // if the session was replaced, neither of which unblocked the waiting
    // requests. If the session was deleted, that already unblocked them.
    if (GetSession(session_key)) {
      UnblockWaitingRequests(session_key,
                             RefreshResult::kTransientSigningError);
    }
    return;
  }

  fetcher->ProvideSessionKey(*key_id);
  // `fetcher` may be deleted.
}

base::WeakPtr<RegistrationFetcher> SessionServiceImpl::RefreshSessionInternal(
    RefreshParams params,
    const SessionKey& session_key,
    std::optional<unexportable_keys::UnexportableSigningKeyId> key_id) {
  Session* session = GetSession(session_key);
  // `session` must exist because this is either called synchronously from
  // `StartSessionRefresh` (which checks `session`), or from
  // `OnSessionKeyRestoredForRefresh` with a key, which `OnSessionKeyRestored`
  // only passes if `session` still exists.
  CHECK(session);

  if (params.trigger == RefreshTrigger::kMissingCookie) {
    auto* deferred_reqs = base::FindOrNull(deferred_requests_, session_key);
    // `deferred_reqs` must exist because `kMissingCookie` trigger implies
    // the refresh was initiated by `DeferRequestForRefresh`, which inserts
    // the session key into `deferred_requests_` before starting the refresh.
    CHECK(deferred_reqs);
    if (std::ranges::none_of(*deferred_reqs, [](const auto& req) {
          return req.triggered_refresh && !!req.request;
        })) {
      // If the original request that triggered key restoration was canceled or
      // destroyed (for example, during the asynchronous `RestoreSessionKey`
      // delay), select the next available valid request in the deferred queue
      // to act as the new triggering request for the DBSC refresh and use its
      // parameters. This prevents waiter requests from hanging indefinitely.
      auto req_it = std::ranges::find_if(
          *deferred_reqs, [](const auto& req) { return !!req.request; });
      if (req_it == deferred_reqs->end()) {
        // All deferred requests were destroyed (e.g. canceled) while the key
        // was being restored, so there is no request to refresh on behalf of.
        // The queue must still be drained: a stale `deferred_requests_` entry
        // looks like an in-flight refresh, so later deferred requests and
        // pre-warms would wait on it, and proactive refreshes would not start.
        // Note that this invalidates `deferred_reqs`.
        if (base::FeatureList::IsEnabled(
                features::kDeviceBoundSessionsDrainDeferredOnAllCanceled)) {
          UnblockWaitingRequests(session_key, RefreshResult::kCanceled);
        }
        return nullptr;
      }

      req_it->triggered_refresh = true;
      params.isolation_info = req_it->request->isolation_info();
      params.site_for_cookies = req_it->request->site_for_cookies();
      params.initiator = req_it->request->initiator();
      params.access_callback =
          req_it->request->device_bound_session_access_callback();
      params.net_log = req_it->request->net_log();
    }
  }

  // While `features::kDeviceBoundSessionsIgnoreNoncedRequests` is enabled, a
  // nonced `isolation_info` cannot reach here: `ShouldDefer()` neither defers
  // nor starts a proactive refresh for nonced requests.
  CHECK(!ShouldIgnoreNoncedRequest(params.isolation_info));

  net::NetLogSource net_log_source_for_refresh = net::NetLogSource(
      net::NetLogSourceType::URL_REQUEST, net::NetLog::Get()->NextID());
  params.net_log.AddEventReferencingSource(
      net::NetLogEventType::DBSC_REFRESH_REQUEST, net_log_source_for_refresh);

  auto registration_param =
      RegistrationRequestParam::CreateForRefresh(*session);

  auto callback =
      base::BindOnce(&SessionServiceImpl::OnRefreshRequestCompletion,
                     weak_factory_.GetWeakPtr(), params.trigger,
                     std::move(params.access_callback), session_key,
                     std::move(params.timer_since_start));

  std::unique_ptr<RegistrationFetcher> fetcher =
      RegistrationFetcher::CreateFetcher(
          registration_param, *this, key_service_.get(), context_.get(),
          params.isolation_info, params.site_for_cookies,
          net_log_source_for_refresh, params.initiator, params.priority);
  base::WeakPtr<RegistrationFetcher> weak_fetcher = fetcher->AsWeakPtr();
  registration_fetchers_.insert(std::move(fetcher));
  // Let `DeferRequestForRefresh()` raise this fetcher's priority if a deferred
  // request joins the proactive refresh while the fetch is in flight. Store the
  // fetcher before starting the fetch, which can complete synchronously (e.g.
  // when the signing quota is exceeded) and remove the `proactive_requests_`
  // entry.
  if (ProactiveRefresh* proactive_refresh =
          base::FindOrNull(proactive_requests_, session_key)) {
    proactive_refresh->fetcher = weak_fetcher;
  }
  if (key_id) {
    weak_fetcher->StartFetchWithExistingKey(registration_param, *key_id,
                                            std::move(callback));
  } else {
    weak_fetcher->StartFetchWithPendingKey(registration_param,
                                           std::move(callback));
  }
  // The fetcher may be deleted, in which case `weak_fetcher` is null.
  return weak_fetcher;
}

bool SessionServiceImpl::TryConsumeSigningQuota(
    const SchemefulSite& site,
    SigningQuotaOperation operation) {
  if (ignore_signing_quota_) {
    return true;
  }

  const size_t units_in_use = PruneAndGetSigningCount(site);
  const bool fits = FitsInSigningQuota(units_in_use, operation);
  SiteSigningQuota& quota = signing_quota_[site];
  // Record every allowed operation, but only the first refusal until one of
  // the site's signings ages out, so refusals don't scale with the site's
  // traffic.
  const bool first_refusal =
      !fits && !std::exchange(quota.refusal_recorded, true);
  if (fits || first_refusal) {
    base::UmaHistogramExactLinear(
        absl::StrFormat("Net.DeviceBoundSessions.SigningQuotaUnitsNeeded.%v",
                        operation),
        units_in_use + GetSigningQuotaCost(operation),
        kSigningQuota + kMaxSigningQuotaCost + 1);
  }
  if (first_refusal) {
    if (const SessionError* last_result =
            base::FindOrNull(refresh_last_result_, site)) {
      base::UmaHistogramEnumeration(
          "Net.DeviceBoundSessions.SigningQuotaExceededLastResult2",
          last_result->type);
    }
  }
  if (!fits) {
    return false;
  }

  // Add one timestamp per unit, e.g. 3 for an attested registration.
  quota.signing_times.append_range(
      std::vector(GetSigningQuotaCost(operation), base::Time::Now()));
  return true;
}

bool SessionServiceImpl::HasSigningQuota(const SchemefulSite& site,
                                         SigningQuotaOperation operation) {
  return ignore_signing_quota_ ||
         FitsInSigningQuota(PruneAndGetSigningCount(site), operation);
}

size_t SessionServiceImpl::PruneAndGetSigningCount(const SchemefulSite& site) {
  auto it = signing_quota_.find(site);
  if (it == signing_quota_.end()) {
    return 0;
  }
  SiteSigningQuota& quota = it->second;

  // This also discards "future" signings since `base::Time` can decrease.
  const base::Time now = base::Time::Now();
  if (std::erase_if(quota.signing_times, [now](base::Time time) {
        return time > now || now - time >= kSigningQuotaInterval;
      }) > 0) {
    quota.refusal_recorded = false;
  }

  size_t sign_count = quota.signing_times.size();
  if (sign_count == 0) {
    signing_quota_.erase(it);
  }
  return sign_count;
}

void SessionServiceImpl::RemoveFetcher(RegistrationFetcher* fetcher) {
  if (!fetcher) {
    return;
  }
  auto it = registration_fetchers_.find(fetcher);
  if (it == registration_fetchers_.end()) {
    return;
  }
  registration_fetchers_.erase(it);
}

void SessionServiceImpl::MaybeStartProactiveRefresh(
    SessionService::OnAccessCallback per_request_callback,
    DbscRequest& request,
    const SessionKey& session_key,
    base::TimeDelta minimum_cookie_lifetime) {
  if (minimum_cookie_lifetime > kProactiveRefreshThreshold) {
    return;
  }

  MaybeIncreaseSessionUsage(session_key, request,
                            SessionUsage::kInScopeProactiveRefreshNotPossible);

  if (deferred_requests_.find(session_key) != deferred_requests_.end()) {
    // It's not a proactive refresh if we're in the middle of a regular refresh.
    LogProactiveRefreshAttempt(
        ProactiveRefreshAttempt::kExistingDeferringRefresh);
    return;
  }

  auto* session = GetSession(session_key);
  CHECK(session);

  if (session->ShouldBackoff()) {
    LogProactiveRefreshAttempt(ProactiveRefreshAttempt::kBackoff);
    return;
  }

  if (session->attempted_proactive_refresh_since_last_success()) {
    // We only do one proactive refresh attempt before a deferral. If we
    // did not do this, every refresh due to missing cookies would be
    // skipped due to the refresh quota. Instead, we allow the refresh
    // due to missing cookies, which will communicate its reason for
    // failure in the Secure-Session-Skipped header.
    LogProactiveRefreshAttempt(
        ProactiveRefreshAttempt::kPreviousFailedProactiveRefresh);
    return;
  }

  // The key may not have been restored from the store yet, e.g. after a
  // browser restart. If so, `StartSessionRefresh()` restores it first.
  //
  // Requests that are deferred while the restore is in flight join this
  // proactive refresh, so they wait on an unwrap at `kUserVisible` priority
  // (see `RestoreSessionKey()`) rather than starting their own at
  // `kUserBlocking`. Joining doesn't raise the unwrap's priority
  // (crbug.com/591070725), but it does raise the refresh's (see
  // `DeferRequestForRefresh()`).
  const bool needs_key_restore = !session->unexportable_key_id().has_value();
  if (needs_key_restore) {
    // TODO(crbug.com/591070118): Clean up once
    // kDeviceBoundSessionsProactiveRefreshImprovements is enabled by default.
    if (!base::FeatureList::IsEnabled(
            features::kDeviceBoundSessionsProactiveRefreshImprovements)) {
      LogProactiveRefreshAttempt(ProactiveRefreshAttempt::kMissingKey);
      return;
    }
    // A persistent restore failure deletes the session, so the key can only be
    // waiting to be restored.
    CHECK_EQ(session->unexportable_key_id().error(),
             unexportable_keys::ServiceError::kKeyNotReady);
  }

  auto [_, inserted] = proactive_requests_.try_emplace(session_key);
  if (!inserted) {
    // Do not proactively refresh if we've already started one proactive
    // refresh.
    LogProactiveRefreshAttempt(
        ProactiveRefreshAttempt::kExistingProactiveRefresh);
    return;
  }

  MaybeIncreaseSessionUsage(session_key, request,
                            SessionUsage::kInScopeProactiveRefreshAttempted);
  NotifySessionAccess(per_request_callback, SessionAccess::AccessType::kUpdate,
                      session_key, *session);
  LogProactiveRefreshAttempt(
      needs_key_restore ? ProactiveRefreshAttempt::kAttemptedWithKeyRestore
                        : ProactiveRefreshAttempt::kAttempted);
  StartSessionRefresh(
      session_key,
      {
          .trigger = RefreshTrigger::kProactive,
          .isolation_info = request.isolation_info(),
          .site_for_cookies = request.site_for_cookies(),
          .initiator = request.initiator(),
          .priority = unexportable_keys::BackgroundTaskPriority::kBestEffort,
          .access_callback = per_request_callback,
          .net_log = request.net_log(),
      });
}

void SessionServiceImpl::HandleResponseHeaders(DbscRequest& request,
                                               HttpResponseHeaders* headers) {
  if (request.device_bound_session_mode() ==
          net::DeviceBoundSessionMode::kDisabled ||
      ShouldIgnoreNoncedRequest(request.isolation_info())) {
    return;
  }

  const auto& request_url = request.url();

  // If response header Sec-Session-Registration is present, trigger a
  // registration request per header value to attempt to create a new session.
  std::vector<device_bound_sessions::RegistrationFetcherParam> params =
      device_bound_sessions::RegistrationFetcherParam::CreateIfValid(
          request_url, headers, restricted_sites_);
  for (auto& param : params) {
    RegisterBoundSession(request.device_bound_session_access_callback(),
                         std::move(param), request.isolation_info(),
                         request.site_for_cookies(), request.net_log(),
                         request.initiator());
  }

  // If response header Sec-Session-Challenge is present, for each header
  // value, store the challenge in advance for the next relevant refresh
  // request that gets triggered. This is to help avoid a round-trip for when
  // the next refresh request is required.
  std::vector<device_bound_sessions::SessionChallengeParam> challenge_params =
      device_bound_sessions::SessionChallengeParam::CreateIfValid(request_url,
                                                                  headers);
  for (auto& param : challenge_params) {
    SetChallengeForBoundSession(request.device_bound_session_access_callback(),
                                request, std::move(param));
  }
}

bool SessionServiceImpl::HandleGenerateKeyHeader(
    DbscRequest& request,
    const HttpResponseHeaders& headers,
    KeyBindingCallback callback) {
  // Like `ShouldDefer()`, this also skips requests that bypass deferral
  // (internal refresh requests), so they aren't held for key generation.
  if (request.device_bound_session_mode() != DeviceBoundSessionMode::kAllowed ||
      ShouldIgnoreNoncedRequest(request.isolation_info())) {
    return false;
  }

  if (!base::FeatureList::IsEnabled(
          features::kDeviceBoundSessionsForSingleSignOn)) {
    return false;
  }

  ASSIGN_OR_RETURN(GenerateKeyParam param,
                   headers.GetNormalizedHeader("Secure-Session-GenerateKey")
                       .and_then(&GenerateKeyParam::Parse),
                   false);

  url::Origin provider_origin = url::Origin::Create(request.url());
  if (!sso_key_manager_.CanGenerateKey(provider_origin, param.target_origin)) {
    return false;
  }

  SessionKey idp_session_key(SchemefulSite(request.url()),
                             param.provider_session_id);
  Session* idp_session = GetSession(idp_session_key);
  // Like for Secure-Session-Challenge, also require that the request can set
  // one of the session's bound cookies, which `CanGenerateKey()` doesn't check.
  // https://github.com/WICG/dbsc-sso/pull/31 proposes this for the explainer.
  // TODO(crbug.com/481629977): Drop the reference once that PR is merged.
  if (!idp_session || !idp_session->IncludesUrl(request.url()) ||
      !idp_session->CanSetBoundCookie(request)) {
    return false;
  }

  // The new key is certified with the session's attestation key (AIK), which
  // is either loaded or, for sessions loaded from disk, still wrapped in the
  // store (`kKeyNotReady`) until something needs it. A wrapped AIK is restored
  // in parallel with RP key generation. Sessions without an AIK can't certify
  // the key.
  const Session::MaybeAttestationKeyIdOrError& aik_or_error =
      idp_session->maybe_unexportable_attestation_key_id();
  const std::optional<unexportable_keys::UnexportableAttestationKeyId>
      loaded_aik = aik_or_error.value_or(std::nullopt);
  const bool needs_restore =
      session_store_ &&
      aik_or_error ==
          base::unexpected(unexportable_keys::ServiceError::kKeyNotReady);
  if (!loaded_aik && !needs_restore) {
    return false;
  }

  // Ignore the header silently when the IdP site is out of quota. The unit is
  // deliberately not refunded when `callback` is cancelled and certification
  // is skipped. The page controls cancellation, so a refund would let it
  // trigger TPM key generation for free in a loop.
  if (!TryConsumeSigningQuota(idp_session_key.site,
                              SigningQuotaOperation::kGenerateKey)) {
    return false;
  }

  SingleSignOnKeyManager::AttestationKeyCallback deliver_aik =
      sso_key_manager_.GenerateKey(std::move(param), std::move(provider_origin),
                                   std::move(callback));
  if (needs_restore) {
    // The store may reply synchronously. `callback` still doesn't run before
    // this method returns, because `sso_key_manager_` posts the result.
    session_store_->RestoreSessionAttestationKey(
        idp_session_key,
        unexportable_keys::BackgroundTaskPriority::kUserBlocking,
        base::BindOnce(
            &SessionServiceImpl::OnAttestationKeyRestoredForGenerateKey,
            weak_factory_.GetWeakPtr(), idp_session_key,
            std::move(deliver_aik)));
  } else {
    std::move(deliver_aik).Run(*loaded_aik);
  }

  // Notify last: the access callback may delete the session. Deleting it
  // stops the request started above, and a pending restore fails when it
  // doesn't find the session.
  NotifySessionAccess(request.device_bound_session_access_callback(),
                      SessionAccess::AccessType::kUpdate, idp_session_key,
                      *idp_session);
  return true;
}

void SessionServiceImpl::OnAttestationKeyRestoredForGenerateKey(
    const SessionKey& idp_session_key,
    SingleSignOnKeyManager::AttestationKeyCallback deliver_aik,
    unexportable_keys::ServiceErrorOr<
        unexportable_keys::UnexportableAttestationKeyId> restored_aik) {
  // The session may have been deleted or replaced while the store restored
  // the key.
  Session* idp_session = GetSession(idp_session_key);
  if (!idp_session) {
    // TODO(crbug.com/575710508): Report a deleted provider session with its
    // own error once key generation errors are reported.
    std::move(deliver_aik)
        .Run(base::unexpected(SessionError::kSigningKeyGenerationError));
    return;
  }

  std::move(deliver_aik)
      .Run(ApplyRestoredAttestationKey(*idp_session, restored_aik));
}
}  // namespace net::device_bound_sessions
