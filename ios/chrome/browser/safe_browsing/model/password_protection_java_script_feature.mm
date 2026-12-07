// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/safe_browsing/model/password_protection_java_script_feature.h"

#import "base/check.h"
#import "base/ios/ios_util.h"
#import "base/no_destructor.h"
#import "base/strings/sys_string_conversions.h"
#import "base/strings/utf_string_conversion_utils.h"
#import "ios/chrome/browser/safe_browsing/model/input_event_observer.h"
#import "ios/chrome/browser/shared/public/features/features.h"
#import "ios/web/public/js_messaging/script_message.h"

namespace {
const char kScriptFilename[] = "password_protection";

const char kTextEnteredHandlerName[] = "PasswordProtectionTextEntered";

// Values for the "eventType" field in messages received by this feature's
// script message handler.
const char kKeyDownEventType[] = "KeyDown";
const char kPasteEventType[] = "TextPasted";
const char kPasteKeyDetectedEventType[] = "PasteKeyDetected";

// Key for the boolean field in "PasteKeyDetected" messages indicating whether
// the event target was an editable element.
const char kIsEditableKey[] = "isEditable";

constexpr base::TimeDelta kKeyDownRateLimit = base::Milliseconds(25);
constexpr base::TimeDelta kPasteRateLimit = base::Milliseconds(200);
inline constexpr base::TimeDelta kPasteKeyTimerDuration =
    base::Milliseconds(100);

// Process-wide aggregate budget, counted across all WebStates. Only one
// WebState receives keyboard or paste input at a time, so normal input
// does not exceed a single tab's budget (40 keydown/s, 5 paste/s); the caps
// below provide additional headroom for focus transitions, iPad multi-window
// environments, and burst typing while bounding aggregate event frequency.
constexpr base::TimeDelta kAggregateRateLimitInterval = base::Seconds(1);
constexpr int kMaxKeyDownEventsPerInterval = 80;
constexpr int kMaxPasteEventsPerInterval = 10;

// Returns true if an additional event should be dropped because the
// process-wide budget (`max_events_per_interval` per aggregate interval) is
// exhausted; otherwise consumes one slot and returns false.
bool IsAggregateRateLimited(base::TimeTicks now,
                            base::TimeTicks& interval_start,
                            int& events_in_interval,
                            int max_events_per_interval) {
  if (interval_start.is_null() || now < interval_start ||
      now - interval_start >= kAggregateRateLimitInterval) {
    interval_start = now;
    events_in_interval = 0;
  }
  if (events_in_interval >= max_events_per_interval) {
    return true;
  }
  ++events_in_interval;
  return false;
}

}  // namespace

PasswordProtectionJavaScriptFeature::PasswordProtectionJavaScriptFeature()
    : JavaScriptFeature(web::ContentWorld::kIsolatedWorld,
                        {FeatureScript::CreateWithFilename(
                            kScriptFilename,
                            FeatureScript::InjectionTime::kDocumentStart,
                            FeatureScript::TargetFrames::kAllFrames,
                            FeatureScript::ReinjectionBehavior::
                                kReinjectOnDocumentRecreation)},
                        {}) {}

PasswordProtectionJavaScriptFeature::~PasswordProtectionJavaScriptFeature() =
    default;

// static
PasswordProtectionJavaScriptFeature*
PasswordProtectionJavaScriptFeature::GetInstance() {
  static base::NoDestructor<PasswordProtectionJavaScriptFeature> feature;
  return feature.get();
}

std::optional<std::string>
PasswordProtectionJavaScriptFeature::GetScriptMessageHandlerName() const {
  return kTextEnteredHandlerName;
}

void PasswordProtectionJavaScriptFeature::ScriptMessageReceived(
    web::WebState* web_state,
    const web::ScriptMessage& message) {
  // Verify that the message is well-formed before using it.
  const web::ScriptMessageValue& body = message.body();
  if (body.type() != base::Value::Type::DICT) {
    return;
  }
  const web::ScriptMessageDictValue& dict = body.GetDict();

  std::optional<std::string> event_type = dict.FindString("eventType");
  if (!event_type || event_type->empty()) {
    return;
  }

  auto observer_it = lookup_by_web_state_.find(web_state);
  if (observer_it == lookup_by_web_state_.end()) {
    return;
  }
  InputEventObserver* observer = observer_it->second;

  if (*event_type == kPasteKeyDetectedEventType) {
    if (!IsIOSPhishGuardPasteShortcutDetectionEnabled()) {
      return;
    }
    std::optional<bool> is_editable = dict.FindBool(kIsEditableKey);
    if (!is_editable) {
      return;
    }
    // Check `isEditable` before querying the kill switch so the feature flag
    // is only evaluated for non-editable targets.
    if (!*is_editable && !IsIOSPhishGuardPasteShortcutAllTargetsEnabled()) {
      return;
    }
    if (IsPasteRateLimited(web_state)) {
      return;
    }
    StartPasteKeyTimer(web_state);
    return;
  }

  std::optional<std::string> text = dict.FindString("text");
  if (!text || text->empty()) {
    return;
  }
  if (*event_type == kKeyDownEventType) {
    // A key event should consist of a single character. A longer string
    // means the message is not well-formed.
    if (base::CountUnicodeCharacters(*text) != 1) {
      return;
    }

    if (IsKeyDownRateLimited(web_state)) {
      return;
    }

    observer->OnKeyPressed(*text);
  } else if (*event_type == kPasteEventType) {
    auto timer_it = paste_key_timers_.find(web_state);
    if (timer_it != paste_key_timers_.end()) {
      // We received the text pasted event very soon after the key detection.
      // Stop the timer to prevent duplicate native pasteboard reading.
      timer_it->second->Stop();
      paste_key_timers_.erase(timer_it);
      observer->OnPaste(*text);
    } else {
      // Standalone paste (context menu) - must check rate limiting.
      if (IsPasteRateLimited(web_state)) {
        return;
      }
      observer->OnPaste(*text);
    }
  }
}

bool PasswordProtectionJavaScriptFeature::IsPasteRateLimited(
    web::WebState* web_state) {
  const base::TimeTicks now = base::TimeTicks::Now();
  auto it = last_paste_timestamps_.find(web_state);
  if (it != last_paste_timestamps_.end()) {
    const base::TimeDelta elapsed = now - it->second;
    if (elapsed < kPasteRateLimit) {
      return true;
    }
  }

  // Enforce the process-wide aggregate budget across all WebStates.
  if (IsAggregateRateLimited(now, paste_interval_start_,
                             paste_events_in_interval_,
                             kMaxPasteEventsPerInterval)) {
    return true;
  }

  last_paste_timestamps_[web_state] = now;
  return false;
}

bool PasswordProtectionJavaScriptFeature::IsKeyDownRateLimited(
    web::WebState* web_state) {
  const base::TimeTicks now = base::TimeTicks::Now();
  auto it = last_keydown_timestamps_.find(web_state);
  if (it != last_keydown_timestamps_.end()) {
    const base::TimeDelta elapsed = now - it->second;
    if (elapsed < kKeyDownRateLimit) {
      return true;
    }
  }

  // Enforce the process-wide aggregate budget across all WebStates.
  if (IsAggregateRateLimited(now, keydown_interval_start_,
                             keydown_events_in_interval_,
                             kMaxKeyDownEventsPerInterval)) {
    return true;
  }

  last_keydown_timestamps_[web_state] = now;
  return false;
}

void PasswordProtectionJavaScriptFeature::StartPasteKeyTimer(
    web::WebState* web_state) {
  auto& timer = paste_key_timers_[web_state];
  if (!timer) {
    timer = std::make_unique<base::OneShotTimer>();
  }
  timer->Start(FROM_HERE, kPasteKeyTimerDuration,
               base::BindOnce(
                   &PasswordProtectionJavaScriptFeature::OnPasteKeyTimerExpired,
                   base::Unretained(this), web_state));
}

void PasswordProtectionJavaScriptFeature::OnPasteKeyTimerExpired(
    web::WebState* web_state) {
  paste_key_timers_.erase(web_state);
  auto observer_it = lookup_by_web_state_.find(web_state);
  if (observer_it != lookup_by_web_state_.end()) {
    observer_it->second->OnPasteKeyDetected();
  }
}

void PasswordProtectionJavaScriptFeature::AddObserver(
    InputEventObserver* observer) {
  DCHECK(!lookup_by_observer_[observer]);
  web::WebState* web_state = observer->web_state();
  DCHECK(web_state);
  // A web state can only have one observer.
  DCHECK(!lookup_by_web_state_[web_state]);
  lookup_by_web_state_[web_state] = observer;
  lookup_by_observer_[observer] = web_state;
}

void PasswordProtectionJavaScriptFeature::RemoveObserver(
    InputEventObserver* observer) {
  // Note: observer->web_state() can already be null if the WebState has been
  // destroyed.
  web::WebState* web_state = lookup_by_observer_[observer];
  DCHECK(web_state);
  DCHECK_EQ(observer, lookup_by_web_state_[web_state]);
  lookup_by_web_state_.erase(web_state);
  lookup_by_observer_.erase(observer);
  last_paste_timestamps_.erase(web_state);
  paste_key_timers_.erase(web_state);
  last_keydown_timestamps_.erase(web_state);
  if (lookup_by_web_state_.empty()) {
    keydown_interval_start_ = base::TimeTicks();
    keydown_events_in_interval_ = 0;
    paste_interval_start_ = base::TimeTicks();
    paste_events_in_interval_ = 0;
  }
}
