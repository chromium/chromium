// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/accessibility/android/accessibility_state.h"

#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/android/jni_string.h"
#include "base/no_destructor.h"
#include "base/observer_list.h"
#include "third_party/jni_zero/default_conversions.h"
#include "third_party/jni_zero/jni_zero.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "ui/accessibility/ax_jni_headers/AccessibilityAutofillHelper_jni.h"
#include "ui/accessibility/ax_jni_headers/AccessibilityState_jni.h"

namespace ui {

namespace {

// Test override for whether Samsung TalkBack is enabled. Set via
// `ScopedSamsungTalkBackForTesting`.
std::optional<bool> g_is_samsung_talkback_enabled_for_testing;

}  // namespace

static void JNI_AccessibilityState_OnAnimatorDurationScaleChanged() {
  AccessibilityState::Get()->NotifyAnimatorDurationScaleObservers();
}

static void JNI_AccessibilityState_OnDisplayInversionEnabledChanged(
    bool enabled) {
  AccessibilityState::Get()->NotifyDisplayInversionEnabledObservers(enabled);
}

static void JNI_AccessibilityState_OnContrastLevelChanged(
    bool highContrastEnabled) {
  AccessibilityState::Get()->NotifyContrastLevelObservers(highContrastEnabled);
}

static void JNI_AccessibilityState_OnTextCursorBlinkIntervalChanged(
    int32_t newIntervalMs) {
  AccessibilityState::Get()->NotifyTextCursorBlinkIntervalObservers(
      base::Milliseconds(newIntervalMs));
}

static void JNI_AccessibilityState_RecordAccessibilityServiceInfoHistograms() {
  AccessibilityState::Get()->NotifyRecordAccessibilityServiceInfoHistogram();
}

// static
AccessibilityState* AccessibilityState::Get() {
  static base::NoDestructor<AccessibilityState> s_accessibility_state;
  return s_accessibility_state.get();
}

void AccessibilityState::AddObserver(AccessibilityStateObserver* observer) {
  observers_.AddObserver(observer);
}

void AccessibilityState::RemoveObserver(AccessibilityStateObserver* observer) {
  observers_.RemoveObserver(observer);
}

void AccessibilityState::NotifyAnimatorDurationScaleObservers() {
  observers_.Notify(
      &AccessibilityStateObserver::OnAnimatorDurationScaleChanged);
}

void AccessibilityState::NotifyDisplayInversionEnabledObservers(bool enabled) {
  observers_.Notify(
      &AccessibilityStateObserver::OnDisplayInversionEnabledChanged, enabled);
}

void AccessibilityState::NotifyContrastLevelObservers(
    bool high_contrast_enabled) {
  observers_.Notify(&AccessibilityStateObserver::OnContrastLevelChanged,
                    high_contrast_enabled);
}

void AccessibilityState::NotifyTextCursorBlinkIntervalObservers(
    base::TimeDelta new_interval_ms) {
  observers_.Notify(
      &AccessibilityStateObserver::OnTextCursorBlinkIntervalChanged,
      new_interval_ms);
}

void AccessibilityState::NotifyRecordAccessibilityServiceInfoHistogram() {
  observers_.Notify(
      &AccessibilityStateObserver::RecordAccessibilityServiceInfoHistograms);
}

// static
int AccessibilityState::GetAccessibilityServiceEventTypeMask() {
  return AccessibilityStateJni::getAccessibilityServiceEventTypeMask(
      jni_zero::AttachCurrentThread());
}

// static
int AccessibilityState::GetAccessibilityServiceFeedbackTypeMask() {
  return AccessibilityStateJni::getAccessibilityServiceFeedbackTypeMask(
      jni_zero::AttachCurrentThread());
}

// static
int AccessibilityState::GetAccessibilityServiceFlagsMask() {
  return AccessibilityStateJni::getAccessibilityServiceFlagsMask(
      jni_zero::AttachCurrentThread());
}

// static
int AccessibilityState::GetAccessibilityServiceCapabilitiesMask() {
  return AccessibilityStateJni::getAccessibilityServiceCapabilitiesMask(
      jni_zero::AttachCurrentThread());
}

// static
std::vector<std::string> AccessibilityState::GetAccessibilityServiceIds() {
  return AccessibilityStateJni::getAccessibilityServiceIds(
      jni_zero::AttachCurrentThread());
}

// static
std::vector<bool> AccessibilityState::GetAccessibilityToolFlags() {
  return AccessibilityStateJni::getAccessibilityToolFlags(
      jni_zero::AttachCurrentThread());
}

// static
base::TimeDelta AccessibilityState::GetTextCursorBlinkInterval() {
  return base::Milliseconds(AccessibilityStateJni::getTextCursorBlinkInterval(
      jni_zero::AttachCurrentThread()));
}

// static
bool AccessibilityState::PrefersReducedMotion() {
  return AccessibilityStateJni::prefersReducedMotion(
      jni_zero::AttachCurrentThread());
}

// static
bool AccessibilityState::PrefersBoldText() {
  return AccessibilityStateJni::prefersBoldText(
      jni_zero::AttachCurrentThread());
}

// static
bool AccessibilityState::IsSamsungTalkBackEnabled() {
  if (g_is_samsung_talkback_enabled_for_testing.has_value()) {
    return *g_is_samsung_talkback_enabled_for_testing;
  }
  // Pull the state from Java instead of Java pushing the state to C++ because
  // there is a bug where AccessibilityStateDelegate#initializeOnStartup() is
  // never called. See https://crbug.com/575695837
  return AccessibilityStateJni::isSamsungTalkBackEnabled(
      jni_zero::AttachCurrentThread());
}

ScopedSamsungTalkBackForTesting::ScopedSamsungTalkBackForTesting(bool enabled)
    : previous_value_(
          std::exchange(g_is_samsung_talkback_enabled_for_testing, enabled)) {}

ScopedSamsungTalkBackForTesting::~ScopedSamsungTalkBackForTesting() {
  g_is_samsung_talkback_enabled_for_testing = previous_value_;
}

// static
bool AccessibilityState::ShouldRespectDisplayedPasswordText() {
  return AccessibilityAutofillHelperJni::shouldRespectDisplayedPasswordText(
      jni_zero::AttachCurrentThread());
}

// static
void AccessibilityState::ForceRespectDisplayedPasswordTextForTesting() {
  AccessibilityAutofillHelperJni::
      forceRespectDisplayedPasswordTextForTesting(  // IN-TEST
          jni_zero::AttachCurrentThread());
}

// static
bool AccessibilityState::ShouldExposePasswordText() {
  return AccessibilityAutofillHelperJni::shouldExposePasswordText(
      jni_zero::AttachCurrentThread());
}

AccessibilityState::AccessibilityState() = default;

AccessibilityState::~AccessibilityState() = default;

}  // namespace ui

DEFINE_JNI(AccessibilityAutofillHelper)
DEFINE_JNI(AccessibilityState)
