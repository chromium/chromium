// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/safe_browsing/model/password_protection_java_script_feature.h"

#import <UIKit/UIKit.h>

#import <utility>

#import "base/check.h"
#import "base/functional/bind.h"
#import "base/ios/ios_util.h"
#import "base/no_destructor.h"
#import "base/strings/sys_string_conversions.h"
#import "base/strings/utf_string_conversion_utils.h"
#import "base/strings/utf_string_conversions.h"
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

// Truncates `text` to the last `kMaxClipboardSnapshotLength` UTF-16 code units
// and converts it to UTF-8.
std::string EncodeClipboardSnapshot(NSString* text) {
  if (text.length == 0) {
    return std::string();
  }
  if (text.length >
      PasswordProtectionJavaScriptFeature::kMaxClipboardSnapshotLength) {
    text = [text substringFromIndex:text.length -
                                    PasswordProtectionJavaScriptFeature::
                                        kMaxClipboardSnapshotLength];
  }
  // Convert via UTF-16 so orphaned surrogates from truncation are replaced with
  // U+FFFD instead of causing `SysNSStringToUTF8` to return an empty string.
  return base::UTF16ToUTF8(base::SysNSStringToUTF16(text));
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
    // Cancel pending shortcut detection so the paste is not reported twice;
    // otherwise, check rate limiting for standalone paste (context menu).
    if (!paste_key_timers_.erase(web_state) && IsPasteRateLimited(web_state)) {
      return;
    }
    observer->OnPaste(*text);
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

std::string PasswordProtectionJavaScriptFeature::SnapshotClipboardText() const {
  if (clipboard_reader_for_testing_) {
    std::optional<std::string> text = clipboard_reader_for_testing_.Run();
    return EncodeClipboardSnapshot(text ? base::SysUTF8ToNSString(*text) : nil);
  }
  UIPasteboard* const pasteboard = [UIPasteboard generalPasteboard];
  return [pasteboard hasStrings] ? EncodeClipboardSnapshot(pasteboard.string)
                                 : std::string();
}

void PasswordProtectionJavaScriptFeature::StartPasteKeyTimer(
    web::WebState* web_state) {
  // Snapshot immediately so the page cannot modify the clipboard before the
  // timer expires. Still start the timer when empty so a subsequent
  // `TextPasted` cancels it instead of being dropped by the paste rate limit.
  std::string clipboard_snapshot = SnapshotClipboardText();
  auto& timer = paste_key_timers_[web_state];
  if (!timer) {
    timer = std::make_unique<base::OneShotTimer>();
  }
  timer->Start(
      FROM_HERE, kPasteKeyTimerDuration,
      base::BindOnce(
          &PasswordProtectionJavaScriptFeature::OnPasteKeyTimerExpired,
          base::Unretained(this), web_state, std::move(clipboard_snapshot)));
}

void PasswordProtectionJavaScriptFeature::OnPasteKeyTimerExpired(
    web::WebState* web_state,
    std::string clipboard_snapshot) {
  paste_key_timers_.erase(web_state);
  if (clipboard_snapshot.empty()) {
    return;
  }
  auto observer_it = lookup_by_web_state_.find(web_state);
  if (observer_it != lookup_by_web_state_.end()) {
    // Fall back to the clipboard snapshot since no `TextPasted` event arrived.
    observer_it->second->OnPaste(std::move(clipboard_snapshot));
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

void PasswordProtectionJavaScriptFeature::SetClipboardReaderForTesting(
    ClipboardReader reader) {
  clipboard_reader_for_testing_ = std::move(reader);
}
