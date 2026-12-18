// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/safety_hub/notification_wrapper_android.h"

#include "base/android/jni_string.h"
#include "third_party/jni_zero/jni_zero.h"

// Must come after headers that provide symbols used by @JniType.
#include "chrome/browser/safety_hub/android/jni_headers/UnsubscribedNotificationsNotificationManager_jni.h"

NotificationWrapperAndroid::~NotificationWrapperAndroid() = default;

void NotificationWrapperAndroid::DisplayNotification(
    int num_revoked_permissions,
    std::string& first_affected_domain,
    bool any_suspicious_revocations,
    bool any_disruptive_revocations) {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  Java_UnsubscribedNotificationsNotificationManager_displayNotification(
      env, num_revoked_permissions, first_affected_domain,
      any_suspicious_revocations, any_disruptive_revocations);
}

void NotificationWrapperAndroid::UpdateNotification(
    int num_revoked_permissions,
    std::string& first_affected_domain,
    bool any_suspicious_revocations,
    bool any_disruptive_revocations) {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  Java_UnsubscribedNotificationsNotificationManager_updateNotification(
      env, num_revoked_permissions, first_affected_domain,
      any_suspicious_revocations, any_disruptive_revocations);
}

DEFINE_JNI(UnsubscribedNotificationsNotificationManager)
