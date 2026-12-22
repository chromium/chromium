// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/feature_engagement/internal/android/tracker_impl_android.h"

#include <memory>
#include <optional>
#include <utility>

#include "base/android/callback_android.h"
#include "base/android/jni_string.h"
#include "base/command_line.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/memory/ptr_util.h"
#include "components/feature_engagement/public/feature_list.h"
#include "components/feature_engagement/public/tracker.h"
#include "third_party/jni_zero/jni_zero.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "components/feature_engagement/internal/jni_headers/TrackerImpl_jni.h"

namespace feature_engagement {

namespace {

const char kTrackerImplAndroidKey[] = "tracker_impl_android";

// Create mapping from feature name to base::Feature.
TrackerImplAndroid::FeatureMap CreateMapFromNameToFeature(
    FeatureVector features) {
  TrackerImplAndroid::FeatureMap feature_map;
  for (auto it = features.begin(); it != features.end(); ++it) {
    feature_map[(*it)->name] = *it;
  }
  return feature_map;
}

TrackerImplAndroid* FromTracker(Tracker* tracker) {
  TrackerImplAndroid* impl_android = static_cast<TrackerImplAndroid*>(
      tracker->GetUserData(kTrackerImplAndroidKey));
  if (!impl_android) {
    impl_android = new TrackerImplAndroid(tracker, GetAllFeatures());
    tracker->SetUserData(kTrackerImplAndroidKey,
                         base::WrapUnique(impl_android));
  }
  return impl_android;
}

}  // namespace

// static
TrackerImplAndroid* TrackerImplAndroid::FromJavaObject(
    JNIEnv* env,
    jni_zero::JavaRef<JTrackerImpl> jobj) {
  return reinterpret_cast<TrackerImplAndroid*>(jobj->getNativePtr(env));
}

// This function is declared in //components/feature_engagement/public/tracker.h
// and should be linked in to any binary using Tracker::GetJavaObject.
// static
jni_zero::ScopedJavaLocalRef<JTracker> Tracker::GetJavaObject(
    Tracker* feature_engagement) {
  // `TrackerImpl` implements `Tracker`, but JNI mirror types have a flat
  // hierarchy.
  return FromTracker(feature_engagement)->GetJavaObject().As<JTracker>();
}

TrackerImplAndroid::TrackerImplAndroid(Tracker* tracker, FeatureVector features)
    : features_(CreateMapFromNameToFeature(features)), tracker_(tracker) {
  JNIEnv* env = jni_zero::AttachCurrentThread();

  java_obj_.Reset(
      env, TrackerImplJni::create(env, reinterpret_cast<intptr_t>(this)));
}

TrackerImplAndroid::~TrackerImplAndroid() {
  java_obj_->clearNativePtr(jni_zero::AttachCurrentThread());
}

jni_zero::ScopedJavaLocalRef<JTrackerImpl> TrackerImplAndroid::GetJavaObject() {
  return jni_zero::ScopedJavaLocalRef<JTrackerImpl>(java_obj_);
}

void TrackerImplAndroid::NotifyEvent(JNIEnv* env,
                                     jni_zero::JavaRef<jstring> jevent) {
  std::string event = base::android::ConvertJavaStringToUTF8(env, jevent);
  tracker_->NotifyEvent(event);
}

bool TrackerImplAndroid::ShouldTriggerHelpUi(
    JNIEnv* env,
    jni_zero::JavaRef<jstring> jfeature) {
  std::string feature = base::android::ConvertJavaStringToUTF8(env, jfeature);
  DCHECK(features_.find(feature) != features_.end());

  return tracker_->ShouldTriggerHelpUI(*features_[feature]);
}

jni_zero::ScopedJavaLocalRef<JTriggerDetails>
TrackerImplAndroid::ShouldTriggerHelpUiWithSnooze(
    JNIEnv* env,
    jni_zero::JavaRef<jstring> jfeature) {
  std::string feature = base::android::ConvertJavaStringToUTF8(env, jfeature);
  DCHECK(features_.find(feature) != features_.end());

  Tracker::TriggerDetails triggerDetails =
      tracker_->ShouldTriggerHelpUIWithSnooze(*features_[feature]);
  return TrackerImplJni::createTriggerDetails(
      env, triggerDetails.ShouldShowIph(), triggerDetails.ShouldShowSnooze());
}

bool TrackerImplAndroid::WouldTriggerHelpUi(
    JNIEnv* env,
    jni_zero::JavaRef<jstring> jfeature) {
  std::string feature = base::android::ConvertJavaStringToUTF8(env, jfeature);
  DCHECK(features_.find(feature) != features_.end());

  return tracker_->WouldTriggerHelpUI(*features_[feature]);
}

bool TrackerImplAndroid::HasEverTriggered(JNIEnv* env,
                                          jni_zero::JavaRef<jstring> jfeature,
                                          const bool j_from_window) {
  std::string feature = base::android::ConvertJavaStringToUTF8(env, jfeature);
  DCHECK(features_.find(feature) != features_.end());

  return tracker_->HasEverTriggered(*features_[feature], j_from_window);
}

void TrackerImplAndroid::Dismissed(JNIEnv* env,
                                   jni_zero::JavaRef<jstring> jfeature) {
  std::string feature = base::android::ConvertJavaStringToUTF8(env, jfeature);
  DCHECK(features_.find(feature) != features_.end());

  tracker_->Dismissed(*features_[feature]);
}

void TrackerImplAndroid::DismissedWithSnooze(
    JNIEnv* env,
    jni_zero::JavaRef<jstring> jfeature,
    const int32_t snooze_action) {
  std::string feature = base::android::ConvertJavaStringToUTF8(env, jfeature);
  DCHECK(features_.find(feature) != features_.end());

  tracker_->DismissedWithSnooze(
      *features_[feature],
      std::make_optional(static_cast<Tracker::SnoozeAction>(snooze_action)));
}

jni_zero::ScopedJavaLocalRef<JTrackerImpl_DisplayLockHandleAndroid>
TrackerImplAndroid::AcquireDisplayLock(JNIEnv* env) {
  std::unique_ptr<DisplayLockHandle> lock_handle =
      tracker_->AcquireDisplayLock();
  if (!lock_handle) {
    return nullptr;
  }

  return TrackerImpl_DisplayLockHandleAndroidJni::create(
      env, jni_zero::MakeUnique(std::move(lock_handle)));
}

void TrackerImplAndroid::SetPriorityNotification(
    JNIEnv* env,
    jni_zero::JavaRef<jstring> jfeature) {
  std::string feature = base::android::ConvertJavaStringToUTF8(env, jfeature);
  DCHECK(features_.find(feature) != features_.end());

  return tracker_->SetPriorityNotification(*features_[feature]);
}

jni_zero::ScopedJavaLocalRef<jstring>
TrackerImplAndroid::GetPendingPriorityNotification(JNIEnv* env) {
  auto notification = tracker_->GetPendingPriorityNotification();
  std::string pending_notification_string =
      notification.value_or(std::string());
  return base::android::ConvertUTF8ToJavaString(env,
                                                pending_notification_string);
}

void TrackerImplAndroid::RegisterPriorityNotificationHandler(
    const std::string& feature,
    base::OnceClosure&& runnable) {
  DCHECK(features_.find(feature) != features_.end());

  return tracker_->RegisterPriorityNotificationHandler(*features_[feature],
                                                       std::move(runnable));
}

void TrackerImplAndroid::UnregisterPriorityNotificationHandler(
    JNIEnv* env,
    jni_zero::JavaRef<jstring> jfeature) {
  std::string feature = base::android::ConvertJavaStringToUTF8(env, jfeature);
  DCHECK(features_.find(feature) != features_.end());

  return tracker_->UnregisterPriorityNotificationHandler(*features_[feature]);
}

bool TrackerImplAndroid::IsInitialized() {
  return tracker_->IsInitialized();
}

void TrackerImplAndroid::AddOnInitializedCallback(
    base::OnceCallback<void(bool)> callback) {
  tracker_->AddOnInitializedCallback(std::move(callback));
}

}  // namespace feature_engagement

DEFINE_JNI(TrackerImpl)
