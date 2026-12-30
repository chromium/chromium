// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_FEATURE_ENGAGEMENT_INTERNAL_ANDROID_TRACKER_IMPL_ANDROID_H_
#define COMPONENTS_FEATURE_ENGAGEMENT_INTERNAL_ANDROID_TRACKER_IMPL_ANDROID_H_

#include <memory>
#include <string>
#include <unordered_map>

#include "base/android/callback_android.h"
#include "base/feature_list.h"
#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/supports_user_data.h"
#include "components/feature_engagement/internal/jni_headers/TrackerImpl_shared_jni.h"
#include "components/feature_engagement/internal/tracker_impl.h"
#include "components/feature_engagement/public/feature_list.h"
#include "components/feature_engagement/public/tracker.h"
#include "third_party/jni_zero/jni_zero.h"

namespace feature_engagement {

// JNI bridge between TrackerImpl in Java and C++. See the
// public API of Tracker for documentation for all methods.
class TrackerImplAndroid : public base::SupportsUserData::Data {
 public:
  using FeatureMap = std::unordered_map<std::string, const base::Feature*>;

  TrackerImplAndroid(Tracker* tracker, FeatureVector features);

  TrackerImplAndroid(const TrackerImplAndroid&) = delete;
  TrackerImplAndroid& operator=(const TrackerImplAndroid&) = delete;

  ~TrackerImplAndroid() override;

  jni_zero::ScopedJavaLocalRef<JTrackerImpl> GetJavaObject();

  Tracker* tracker() { return tracker_; }

  // Tracker JNI bridge implementation.
  virtual void NotifyEvent(const std::string& event);
  virtual bool ShouldTriggerHelpUi(const std::string& feature);
  virtual jni_zero::ScopedJavaLocalRef<JTriggerDetails>
  ShouldTriggerHelpUiWithSnooze(JNIEnv* env, const std::string& feature);
  virtual bool WouldTriggerHelpUi(const std::string& feature);
  virtual bool HasEverTriggered(const std::string& feature,
                                const bool j_from_window);
  virtual void Dismissed(const std::string& feature);
  virtual void DismissedWithSnooze(const std::string& feature,
                                   const int32_t snooze_action);
  virtual jni_zero::ScopedJavaLocalRef<JTrackerImpl_DisplayLockHandleAndroid>
  AcquireDisplayLock(JNIEnv* env);
  virtual void SetPriorityNotification(const std::string& feature);
  virtual std::string GetPendingPriorityNotification();
  virtual void RegisterPriorityNotificationHandler(
      const std::string& feature,
      base::OnceClosure&& callback);
  virtual void UnregisterPriorityNotificationHandler(
      const std::string& feature);
  virtual bool IsInitialized();
  virtual void AddOnInitializedCallback(
      base::OnceCallback<void(bool)> callback);

 private:
  // A map from the feature name to the base::Feature, to ensure that the Java
  // version of the API can use the string name. If base::Feature becomes a Java
  // class as well, we should remove this mapping.
  FeatureMap features_;

  // The Tracker this is a JNI bridge for.
  raw_ptr<Tracker> tracker_;

  // The Java-side of this JNI bridge.
  jni_zero::ScopedJavaGlobalRef<JTrackerImpl> java_obj_;
};

}  // namespace feature_engagement

#endif  // COMPONENTS_FEATURE_ENGAGEMENT_INTERNAL_ANDROID_TRACKER_IMPL_ANDROID_H_
