// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/feature_engagement/public/android/wrapping_test_tracker.h"

#include <memory>
#include <optional>
#include <utility>

#include "base/android/jni_string.h"
#include "base/notimplemented.h"
#include "base/task/single_thread_task_runner.h"
// Must come after all headers that specialize FromJniType() / ToJniType().
#include "components/feature_engagement/public/jni_headers/CppWrappedTestTracker_jni.h"

namespace feature_engagement {

WrappingTestTracker::WrappingTestTracker(jni_zero::JavaRef<jobject> jtracker)
    : java_tracker_(jtracker) {}
WrappingTestTracker::~WrappingTestTracker() = default;

void WrappingTestTracker::NotifyEvent(const std::string& event) {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  jni_zero::ScopedJavaLocalRef<jstring> jevent(
      base::android::ConvertUTF8ToJavaString(env, event.c_str()));
  Java_CppWrappedTestTracker_notifyEvent(jni_zero::AttachCurrentThread(),
                                         java_tracker_, jevent);
}

bool WrappingTestTracker::ShouldTriggerHelpUI(const base::Feature& feature) {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  jni_zero::ScopedJavaLocalRef<jstring> jfeature(
      base::android::ConvertUTF8ToJavaString(env, feature.name));
  return Java_CppWrappedTestTracker_shouldTriggerHelpUi(
      jni_zero::AttachCurrentThread(), java_tracker_, jfeature);
}

Tracker::TriggerDetails WrappingTestTracker::ShouldTriggerHelpUIWithSnooze(
    const base::Feature& feature) {
  return Tracker::TriggerDetails(false, false);
}

bool WrappingTestTracker::WouldTriggerHelpUI(
    const base::Feature& feature) const {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  jni_zero::ScopedJavaLocalRef<jstring> jfeature(
      base::android::ConvertUTF8ToJavaString(env, feature.name));
  return Java_CppWrappedTestTracker_wouldTriggerHelpUi(
      jni_zero::AttachCurrentThread(), java_tracker_, jfeature);
}

bool WrappingTestTracker::HasEverTriggered(const base::Feature& feature,
                                           bool from_window) const {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  jni_zero::ScopedJavaLocalRef<jstring> jfeature(
      base::android::ConvertUTF8ToJavaString(env, feature.name));
  return Java_CppWrappedTestTracker_hasEverTriggered(
      jni_zero::AttachCurrentThread(), java_tracker_, jfeature, from_window);
}

void WrappingTestTracker::Dismissed(const base::Feature& feature) {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  jni_zero::ScopedJavaLocalRef<jstring> jfeature(
      base::android::ConvertUTF8ToJavaString(env, feature.name));
  Java_CppWrappedTestTracker_dismissed(jni_zero::AttachCurrentThread(),
                                       java_tracker_, jfeature);
}

void WrappingTestTracker::DismissedWithSnooze(
    const base::Feature& feature,
    std::optional<SnoozeAction> snooze_action) {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  jni_zero::ScopedJavaLocalRef<jstring> jfeature(
      base::android::ConvertUTF8ToJavaString(env, feature.name));
  Java_CppWrappedTestTracker_dismissedWithSnooze(
      jni_zero::AttachCurrentThread(), java_tracker_, jfeature,
      static_cast<int>(snooze_action.value()));
}

std::unique_ptr<DisplayLockHandle> WrappingTestTracker::AcquireDisplayLock() {
  return nullptr;
}

void WrappingTestTracker::SetPriorityNotification(
    const base::Feature& feature) {}

std::optional<std::string>
WrappingTestTracker::GetPendingPriorityNotification() {
  return std::nullopt;
}

void WrappingTestTracker::RegisterPriorityNotificationHandler(
    const base::Feature& feature,
    base::OnceClosure callback) {}

void WrappingTestTracker::UnregisterPriorityNotificationHandler(
    const base::Feature& feature) {}

bool WrappingTestTracker::IsInitialized() const {
  return Java_CppWrappedTestTracker_isInitialized(
      jni_zero::AttachCurrentThread(), java_tracker_);
}

void WrappingTestTracker::AddOnInitializedCallback(
    OnInitializedCallback callback) {
  base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindOnce(std::move(callback), IsInitialized()));
}

const Configuration* WrappingTestTracker::GetConfiguration() const {
  NOTIMPLEMENTED();
  return nullptr;
}

void WrappingTestTracker::SetClockForTesting(const base::Clock& clock,
                                             base::Time initial_time) {
  NOTIMPLEMENTED();
}

bool WrappingTestTracker::IsInFeatureTestMode() const {
  return false;
}

}  // namespace feature_engagement

DEFINE_JNI(CppWrappedTestTracker)
