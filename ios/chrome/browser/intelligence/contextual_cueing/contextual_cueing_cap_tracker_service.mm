// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/intelligence/contextual_cueing/contextual_cueing_cap_tracker_service.h"

#import <algorithm>
#import <cmath>
#import <string>
#import <string_view>
#import <utility>

#import "base/json/values_util.h"
#import "base/numerics/safe_conversions.h"
#import "base/strings/string_number_conversions.h"
#import "base/values.h"
#import "components/prefs/pref_service.h"
#import "components/prefs/scoped_user_pref_update.h"
#import "ios/chrome/browser/intelligence/contextual_cueing/features.h"
#import "ios/chrome/browser/shared/model/prefs/pref_names.h"

namespace contextual_cueing {

namespace {

// Maximum exponent cap for exponential backoff calculations to prevent
// floating-point overflow.
constexpr size_t kMaxBackoffExponent = 20;

// Tolerance for small backward wall-clock steps (e.g. routine NTP adjustments)
// so recently recorded global timestamps and capped backoff end times are not
// immediately dropped.
constexpr base::TimeDelta kClockSkewTolerance = base::Minutes(5);

// Keys used in the `prefs::kIOSContextualCueingVerticalUiState` dictionary.
constexpr char kSwitchedToOmniboxKey[] = "switched_to_omnibox";
constexpr char kConsecutiveMessageIgnoresKey[] = "consecutive_message_ignores";

// Keys used in the `prefs::kIOSContextualCueingCapState` dictionary.
constexpr char kGlobalShownTimestampsKey[] = "global_shown_timestamps";
constexpr char kShownBackoffEndTimeKey[] = "shown_backoff_end_time";
constexpr char kDismissBackoffEndTimeKey[] = "dismiss_backoff_end_time";
constexpr char kClickBackoffEndTimeKey[] = "click_backoff_end_time";
constexpr char kConsecutiveShownWithoutInteractionKey[] =
    "consecutive_shown_without_interaction";
constexpr char kConsecutiveDismissalsKey[] = "consecutive_dismissals";

std::string CategoryKey(page_content_annotations::CategoryType category) {
  return base::NumberToString(static_cast<int>(category));
}

// Returns whether `duration` is a finite, strictly positive backoff duration.
bool IsValidBackoffDuration(base::TimeDelta duration) {
  return duration.is_positive() && !duration.is_inf();
}

// Computes `base_backoff * multiplier_base ^ consecutive_count` with the
// exponent capped at `kMaxBackoffExponent`, clamped to `max_backoff`. Returns
// zero when `base_backoff` or `max_backoff` is non-positive (matching desktop)
// or infinite (to avoid permanent persisted lockouts), and treats negative or
// non-finite multipliers as 0.0.
base::TimeDelta ComputeExponentialBackoff(base::TimeDelta base_backoff,
                                          double multiplier_base,
                                          size_t consecutive_count,
                                          base::TimeDelta max_backoff) {
  if (!IsValidBackoffDuration(base_backoff) ||
      !IsValidBackoffDuration(max_backoff)) {
    return base::TimeDelta();
  }
  double clamped_base =
      std::isfinite(multiplier_base) ? std::max(0.0, multiplier_base) : 0.0;
  double multiplier =
      std::pow(clamped_base, std::min(consecutive_count, kMaxBackoffExponent));
  return std::min(base_backoff * multiplier, max_backoff);
}

// Returns `now + duration` when `duration` is valid and the resulting timestamp
// is finite, or `std::nullopt` otherwise.
std::optional<base::Time> ComputeBackoffEndTime(base::Time now,
                                                base::TimeDelta duration) {
  if (!IsValidBackoffDuration(duration)) {
    return std::nullopt;
  }
  base::Time end_time = now + duration;
  return end_time.is_inf() ? std::nullopt : std::optional<base::Time>(end_time);
}

// Returns whether `timestamp` is finite, non-null, and within `[now - duration,
// now + kClockSkewTolerance]` for a non-negative `duration`.
bool IsWithinWindow(base::Time timestamp,
                    base::Time now,
                    base::TimeDelta duration) {
  return !timestamp.is_null() && !timestamp.is_inf() &&
         !duration.is_negative() && timestamp <= now + kClockSkewTolerance &&
         now - timestamp <= duration;
}

// Returns whether `end_time` is finite, strictly after `now`, and within
// `max_duration + kClockSkewTolerance` of `now`, treating non-positive or
// infinite `max_duration` as disabled. Far-future deadlines from larger
// backward clock jumps are ignored.
bool IsBackoffActive(std::optional<base::Time> end_time,
                     base::Time now,
                     base::TimeDelta max_duration) {
  if (!IsValidBackoffDuration(max_duration) || !end_time ||
      end_time->is_inf() || now >= *end_time) {
    return false;
  }
  return *end_time - now <= max_duration + kClockSkewTolerance;
}

// Reads a persisted backoff end time from `dict`, returning `std::nullopt` if
// the backoff is disabled or the stored timestamp is missing, invalid,
// infinite, expired, or farther than `max_duration + kClockSkewTolerance` ahead
// of `now`.
std::optional<base::Time> LoadBackoffEndTime(const base::DictValue& dict,
                                             std::string_view key,
                                             base::Time now,
                                             base::TimeDelta base_duration,
                                             base::TimeDelta max_duration) {
  if (!IsValidBackoffDuration(base_duration)) {
    return std::nullopt;
  }
  std::optional<base::Time> end_time = base::ValueToTime(dict.Find(key));
  return IsBackoffActive(end_time, now, max_duration) ? end_time : std::nullopt;
}

// Reads a non-negative integer counter from `dict`, returning 0 when missing or
// negative.
size_t LoadNonNegativeCount(const base::DictValue& dict, std::string_view key) {
  return base::saturated_cast<size_t>(dict.FindInt(key).value_or(0));
}

// Resets `end_time` if it is no longer active relative to `now` and
// `max_duration`.
void ClearBackoffIfInactive(std::optional<base::Time>& end_time,
                            base::Time now,
                            base::TimeDelta max_duration) {
  if (!IsBackoffActive(end_time, now, max_duration)) {
    end_time.reset();
  }
}

// Stores `end_time` under `key` in `dict` when present.
void SetBackoffEndTimeIfPresent(base::DictValue& dict,
                                std::string_view key,
                                std::optional<base::Time> end_time) {
  if (end_time.has_value()) {
    dict.Set(key, base::TimeToValue(*end_time));
  }
}

}  // namespace

#pragma mark - Config

ContextualCueingCapTrackerService::Config::Config()
    : global_cap_count(kGlobalCapCount.Get()),
      global_duration(kGlobalCapDuration.Get()),
      origin_cap_count(kOriginCapCount.Get()),
      origin_duration(kOriginCapDuration.Get()),
      visited_origins_limit(kVisitedOriginsLimit.Get()),
      min_page_count_between_nudges(kMinPageCountBetweenNudges.Get()),
      min_time_between_nudges(kMinTimeBetweenNudges.Get()),
      ignore_backoff_multiplier_base(kIgnoreBackoffMultiplierBase.Get()),
      max_ignore_backoff_time(kMaxIgnoreBackoffTime.Get()),
      base_dismiss_backoff_time(kBaseDismissBackoffTime.Get()),
      dismiss_backoff_multiplier_base(kDismissBackoffMultiplierBase.Get()),
      max_dismiss_backoff_time(kMaxDismissBackoffTime.Get()),
      click_backoff_time(kClickBackoffTime.Get()),
      disable_frequency_capping_and_backoff(
          kDisableFrequencyCappingAndBackoff.Get() ||
          IsIgnoreContextualCueingThresholdsEnabled()),
      max_consecutive_message_ignores(kMaxConsecutiveMessageIgnores.Get()),
      force_message_ui_only(kForceMessageUiOnly.Get() ||
                            GetContextualCueUiMode() ==
                                ContextualCueUiMode::kInfobarOnly),
      force_omnibox_chip_ui_only(kForceOmniboxChipUiOnly.Get() ||
                                 GetContextualCueUiMode() ==
                                     ContextualCueUiMode::kOmniboxChipOnly) {}
ContextualCueingCapTrackerService::Config::~Config() = default;
ContextualCueingCapTrackerService::Config::Config(const Config&) = default;
ContextualCueingCapTrackerService::Config&
ContextualCueingCapTrackerService::Config::operator=(const Config&) = default;
ContextualCueingCapTrackerService::Config::Config(Config&&) = default;
ContextualCueingCapTrackerService::Config&
ContextualCueingCapTrackerService::Config::operator=(Config&&) = default;

#pragma mark - ContextualCueingCapTrackerService

ContextualCueingCapTrackerService::ContextualCueingCapTrackerService()
    : ContextualCueingCapTrackerService(/*pref_service=*/nullptr, Config()) {}

ContextualCueingCapTrackerService::ContextualCueingCapTrackerService(
    PrefService* pref_service)
    : ContextualCueingCapTrackerService(pref_service, Config()) {}

ContextualCueingCapTrackerService::ContextualCueingCapTrackerService(
    Config config)
    : ContextualCueingCapTrackerService(/*pref_service=*/nullptr,
                                        std::move(config)) {}

ContextualCueingCapTrackerService::ContextualCueingCapTrackerService(
    PrefService* pref_service,
    Config config)
    : pref_service_(pref_service),
      config_(std::move(config)),
      origin_trackers_(config_.visited_origins_limit) {
  LoadVerticalUiStatesFromPrefs();
  LoadCapStateFromPrefs();
}

ContextualCueingCapTrackerService::~ContextualCueingCapTrackerService() =
    default;

ContextualCueingDecision ContextualCueingCapTrackerService::CanShowNudge(
    const GURL& url) const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  // Bypasses all frequency capping and cooldown backoffs if explicitly disabled
  // in configuration.
  if (config_.disable_frequency_capping_and_backoff) {
    return ContextualCueingDecision::kSuccess;
  }

  if (!url.is_valid() || !url.SchemeIsHTTPOrHTTPS()) {
    return ContextualCueingDecision::kUrlNotEligible;
  }

  if (remaining_quiet_loads_ > 0) {
    return ContextualCueingDecision::kNotEnoughPageLoadsSinceLastCue;
  }

  const base::Time now = base::Time::Now();

  if (IsBackoffActive(shown_backoff_end_time_, now,
                      config_.max_ignore_backoff_time)) {
    return ContextualCueingDecision::kNotEnoughTimeSinceLastCue;
  }

  if (IsBackoffActive(dismiss_backoff_end_time_, now,
                      config_.max_dismiss_backoff_time)) {
    return ContextualCueingDecision::kNotEnoughTimeSinceLastDismissal;
  }

  if (IsBackoffActive(click_backoff_end_time_, now,
                      config_.click_backoff_time)) {
    return ContextualCueingDecision::kNotEnoughTimeSinceLastClick;
  }

  if (!CanShowGlobalNudge(now)) {
    return ContextualCueingDecision::kTooManyCuesShownToTheUser;
  }

  if (config_.visited_origins_limit > 0) {
    url::Origin origin = url::Origin::Create(url);
    auto it = origin_trackers_.Peek(origin);
    if (it != origin_trackers_.end() && !it->second.CanShowNudge()) {
      return ContextualCueingDecision::kTooManyCuesShownToTheUserForOrigin;
    }
  }

  return ContextualCueingDecision::kSuccess;
}

ContextualCueUiType ContextualCueingCapTrackerService::GetCueUiTypeForCategory(
    page_content_annotations::CategoryType category) const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  if (config_.force_message_ui_only) {
    return ContextualCueUiType::kMessage;
  }
  if (config_.force_omnibox_chip_ui_only) {
    return ContextualCueUiType::kOmniboxChip;
  }

  auto it = vertical_ui_states_.find(category);
  if (it == vertical_ui_states_.end()) {
    return ContextualCueUiType::kMessage;
  }

  const VerticalUiState& state = it->second;
  if (state.switched_to_omnibox) {
    return ContextualCueUiType::kOmniboxChip;
  }
  return ContextualCueUiType::kMessage;
}

void ContextualCueingCapTrackerService::RecordCueShown(
    const GURL& url,
    std::optional<page_content_annotations::CategoryType> category) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!url.is_valid() || !url.SchemeIsHTTPOrHTTPS()) {
    return;
  }

  // An extra count (+ 1) is needed because each navigation (including the one
  // navigating to the next eligible page where a cue could be shown) decrements
  // `remaining_quiet_loads_`. Setting this to `N + 1` ensures exactly `N` quiet
  // page navigations occur before the (N + 1)-th page is permitted to show a
  // cue.
  remaining_quiet_loads_ = config_.min_page_count_between_nudges > 0
                               ? config_.min_page_count_between_nudges + 1
                               : 0;

  const base::Time now = base::Time::Now();

  // Calculates exponential backoff for shown / ignored cues without
  // interaction.
  base::TimeDelta backoff = ComputeExponentialBackoff(
      config_.min_time_between_nudges, config_.ignore_backoff_multiplier_base,
      consecutive_shown_without_interaction_, config_.max_ignore_backoff_time);
  shown_backoff_end_time_ = ComputeBackoffEndTime(now, backoff);

  consecutive_shown_without_interaction_++;

  // Records global timestamp while preserving ascending order across small
  // backward clock steps within `kClockSkewTolerance`.
  PruneGlobalShownTimestamps(now);
  auto insert_pos = std::upper_bound(global_shown_timestamps_.begin(),
                                     global_shown_timestamps_.end(), now);
  global_shown_timestamps_.insert(insert_pos, now);
  TrimGlobalShownTimestamps();

  // Records per-origin timestamp.
  if (config_.visited_origins_limit > 0) {
    url::Origin origin = url::Origin::Create(url);
    auto it = origin_trackers_.Get(origin);
    if (it == origin_trackers_.end()) {
      it = origin_trackers_.Put(
          origin,
          NudgeCapTracker(config_.origin_cap_count, config_.origin_duration));
    }
    it->second.CueingNudgeShown();
  }

  // Updates per-vertical Message-to-Omnibox UI transition state.
  if (category.has_value()) {
    ContextualCueUiType shown_ui_type = GetCueUiTypeForCategory(*category);
    VerticalUiState& state = vertical_ui_states_[*category];
    state.last_shown_ui_type = shown_ui_type;

    if (shown_ui_type == ContextualCueUiType::kMessage &&
        !config_.force_message_ui_only) {
      state.consecutive_message_ignores++;
      if (state.consecutive_message_ignores >=
          config_.max_consecutive_message_ignores) {
        state.switched_to_omnibox = true;
      }
      SaveVerticalUiState(*category);
    } else if (shown_ui_type == ContextualCueUiType::kOmniboxChip &&
               state.consecutive_message_ignores > 0) {
      // An Omnibox Chip is now being shown; clear any prior unclicked Message
      // ignore count so clicking this Omnibox Chip does not revert the
      // transition.
      state.consecutive_message_ignores = 0;
      SaveVerticalUiState(*category);
    }
  }

  SaveCapStateToPrefs(now);
}

void ContextualCueingCapTrackerService::RecordCueDismissed(
    const GURL& url,
    std::optional<page_content_annotations::CategoryType> category) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  // Only Message UI supports explicit user dismissal. If the cue for `category`
  // was an Omnibox Chip, do not apply the 24-hour dismissal backoff.
  if (category.has_value()) {
    if (config_.force_omnibox_chip_ui_only) {
      return;
    }
    auto it = vertical_ui_states_.find(*category);
    if (it != vertical_ui_states_.end() &&
        it->second.last_shown_ui_type != ContextualCueUiType::kMessage) {
      return;
    }
  }

  // Dismissing a cue means the cue was not ignored; reset ignore backoff.
  shown_backoff_end_time_ = std::nullopt;
  consecutive_shown_without_interaction_ = 0;

  // Calculates exponential backoff for explicit dismissals.
  const base::Time now = base::Time::Now();
  base::TimeDelta backoff = ComputeExponentialBackoff(
      config_.base_dismiss_backoff_time,
      config_.dismiss_backoff_multiplier_base, consecutive_dismissals_,
      config_.max_dismiss_backoff_time);
  dismiss_backoff_end_time_ = ComputeBackoffEndTime(now, backoff);

  consecutive_dismissals_++;

  // Dismissing a Message once permanently switches that vertical to Omnibox
  // Chip UI.
  if (category.has_value() && !config_.force_message_ui_only) {
    VerticalUiState& state = vertical_ui_states_[*category];
    state.switched_to_omnibox = true;
    state.consecutive_message_ignores = 0;
    SaveVerticalUiState(*category);
  }

  SaveCapStateToPrefs(now);
}

void ContextualCueingCapTrackerService::RecordCueClicked(
    const GURL& url,
    std::optional<page_content_annotations::CategoryType> category) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  // Resets exponential backoff counters and any active shown/dismiss cooldowns
  // upon positive user engagement.
  shown_backoff_end_time_ = std::nullopt;
  dismiss_backoff_end_time_ = std::nullopt;
  consecutive_dismissals_ = 0;
  consecutive_shown_without_interaction_ = 0;

  const base::Time now = base::Time::Now();
  click_backoff_end_time_ =
      ComputeBackoffEndTime(now, config_.click_backoff_time);

  // Accepting a Message UI cue allows showing Message UI again next time for
  // that vertical and resets consecutive ignore count. Once switched to
  // Omnibox Chip UI, clicks on the Omnibox Chip never switch back to Message.
  if (category.has_value() && !config_.force_message_ui_only &&
      !config_.force_omnibox_chip_ui_only) {
    VerticalUiState& state = vertical_ui_states_[*category];
    if (state.last_shown_ui_type == ContextualCueUiType::kMessage) {
      state.switched_to_omnibox = false;
      state.consecutive_message_ignores = 0;
      SaveVerticalUiState(*category);
    }
  }

  SaveCapStateToPrefs(now);
}

void ContextualCueingCapTrackerService::RecordPageNavigation() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (remaining_quiet_loads_ > 0) {
    remaining_quiet_loads_--;
  }
}

std::optional<base::Time>
ContextualCueingCapTrackerService::GetMostRecentNudgeTime() const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (global_shown_timestamps_.empty()) {
    return std::nullopt;
  }
  return global_shown_timestamps_.back();
}

bool ContextualCueingCapTrackerService::CanShowGlobalNudge(
    base::Time now) const {
  if (config_.global_cap_count == 0) {
    return true;
  }
  size_t recent_count = 0;
  for (base::Time timestamp : global_shown_timestamps_) {
    if (IsWithinWindow(timestamp, now, config_.global_duration) &&
        ++recent_count >= config_.global_cap_count) {
      return false;
    }
  }
  return true;
}

void ContextualCueingCapTrackerService::PruneGlobalShownTimestamps(
    base::Time now) {
  std::erase_if(global_shown_timestamps_, [this, now](base::Time timestamp) {
    return !IsWithinWindow(timestamp, now, config_.global_duration);
  });
}

void ContextualCueingCapTrackerService::TrimGlobalShownTimestamps() {
  const size_t max_entries = std::max<size_t>(config_.global_cap_count, 1);
  if (global_shown_timestamps_.size() > max_entries) {
    global_shown_timestamps_.erase(
        global_shown_timestamps_.begin(),
        global_shown_timestamps_.end() -
            base::checked_cast<std::ptrdiff_t>(max_entries));
  }
}

void ContextualCueingCapTrackerService::LoadCapStateFromPrefs() {
  // `pref_service_` may be null in tests using the `Config`-only constructors.
  if (!pref_service_ ||
      !pref_service_->FindPreference(prefs::kIOSContextualCueingCapState)) {
    return;
  }

  const base::Time now = base::Time::Now();
  const base::DictValue& dict =
      pref_service_->GetDict(prefs::kIOSContextualCueingCapState);

  if (const base::ListValue* timestamps =
          dict.FindList(kGlobalShownTimestampsKey)) {
    for (const base::Value& entry : *timestamps) {
      std::optional<base::Time> timestamp = base::ValueToTime(entry);
      if (!timestamp ||
          !IsWithinWindow(*timestamp, now, config_.global_duration)) {
        continue;
      }
      global_shown_timestamps_.push_back(*timestamp);
    }
    std::sort(global_shown_timestamps_.begin(), global_shown_timestamps_.end());
    TrimGlobalShownTimestamps();
  }

  shown_backoff_end_time_ = LoadBackoffEndTime(
      dict, kShownBackoffEndTimeKey, now, config_.min_time_between_nudges,
      config_.max_ignore_backoff_time);
  dismiss_backoff_end_time_ = LoadBackoffEndTime(
      dict, kDismissBackoffEndTimeKey, now, config_.base_dismiss_backoff_time,
      config_.max_dismiss_backoff_time);
  click_backoff_end_time_ = LoadBackoffEndTime(dict, kClickBackoffEndTimeKey,
                                               now, config_.click_backoff_time,
                                               config_.click_backoff_time);

  consecutive_shown_without_interaction_ =
      LoadNonNegativeCount(dict, kConsecutiveShownWithoutInteractionKey);
  consecutive_dismissals_ =
      LoadNonNegativeCount(dict, kConsecutiveDismissalsKey);
}

void ContextualCueingCapTrackerService::SaveCapStateToPrefs(base::Time now) {
  PruneGlobalShownTimestamps(now);
  ClearBackoffIfInactive(shown_backoff_end_time_, now,
                         config_.max_ignore_backoff_time);
  ClearBackoffIfInactive(dismiss_backoff_end_time_, now,
                         config_.max_dismiss_backoff_time);
  ClearBackoffIfInactive(click_backoff_end_time_, now,
                         config_.click_backoff_time);
  if (config_.disable_frequency_capping_and_backoff || !pref_service_ ||
      !pref_service_->FindPreference(prefs::kIOSContextualCueingCapState)) {
    return;
  }

  base::ListValue timestamps;
  timestamps.reserve(global_shown_timestamps_.size());
  for (base::Time timestamp : global_shown_timestamps_) {
    timestamps.Append(base::TimeToValue(timestamp));
  }

  base::DictValue dict;
  dict.Set(kGlobalShownTimestampsKey, std::move(timestamps));
  SetBackoffEndTimeIfPresent(dict, kShownBackoffEndTimeKey,
                             shown_backoff_end_time_);
  SetBackoffEndTimeIfPresent(dict, kDismissBackoffEndTimeKey,
                             dismiss_backoff_end_time_);
  SetBackoffEndTimeIfPresent(dict, kClickBackoffEndTimeKey,
                             click_backoff_end_time_);
  dict.Set(kConsecutiveShownWithoutInteractionKey,
           base::saturated_cast<int>(consecutive_shown_without_interaction_));
  dict.Set(kConsecutiveDismissalsKey,
           base::saturated_cast<int>(consecutive_dismissals_));
  pref_service_->SetDict(prefs::kIOSContextualCueingCapState, std::move(dict));
}

void ContextualCueingCapTrackerService::LoadVerticalUiStatesFromPrefs() {
  if (!pref_service_ || !pref_service_->FindPreference(
                            prefs::kIOSContextualCueingVerticalUiState)) {
    return;
  }

  const base::DictValue& dict =
      pref_service_->GetDict(prefs::kIOSContextualCueingVerticalUiState);
  for (const auto [key, value] : dict) {
    int category_int = 0;
    if (!base::StringToInt(key, &category_int) || !value.is_dict()) {
      continue;
    }
    if (category_int < 0 ||
        category_int > static_cast<int>(
                           page_content_annotations::CategoryType::kMaxValue)) {
      continue;
    }
    const base::DictValue& state_dict = value.GetDict();
    VerticalUiState state;
    state.switched_to_omnibox =
        state_dict.FindBool(kSwitchedToOmniboxKey).value_or(false);
    int ignores = state_dict.FindInt(kConsecutiveMessageIgnoresKey).value_or(0);
    state.consecutive_message_ignores =
        ignores > 0 ? static_cast<size_t>(ignores) : 0;
    state.last_shown_ui_type = state.switched_to_omnibox
                                   ? ContextualCueUiType::kOmniboxChip
                                   : ContextualCueUiType::kMessage;

    vertical_ui_states_[static_cast<page_content_annotations::CategoryType>(
        category_int)] = state;
  }
}

void ContextualCueingCapTrackerService::SaveVerticalUiState(
    page_content_annotations::CategoryType category) {
  if (!pref_service_ || !pref_service_->FindPreference(
                            prefs::kIOSContextualCueingVerticalUiState)) {
    return;
  }

  auto it = vertical_ui_states_.find(category);
  if (it == vertical_ui_states_.end()) {
    return;
  }

  const VerticalUiState& state = it->second;
  ScopedDictPrefUpdate update(pref_service_,
                              prefs::kIOSContextualCueingVerticalUiState);
  base::DictValue state_dict;
  state_dict.Set(kSwitchedToOmniboxKey, state.switched_to_omnibox);
  state_dict.Set(kConsecutiveMessageIgnoresKey,
                 static_cast<int>(state.consecutive_message_ignores));
  update->Set(CategoryKey(category), std::move(state_dict));
}

}  // namespace contextual_cueing
