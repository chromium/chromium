// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_FCM_FCM_DRIVER_ANDROID_H_
#define COMPONENTS_FCM_FCM_DRIVER_ANDROID_H_

#include <jni.h>

#include <map>
#include <string>
#include <vector>

#include "base/sequence_checker.h"
#include "components/fcm/fcm_driver.h"
#include "third_party/jni_zero/jni_zero.h"

namespace fcm {

// FCM driver implementation for Android, connecting to FcmBridge via JNI.
class FcmDriverAndroid : public FcmDriver {
 public:
  FcmDriverAndroid();
  ~FcmDriverAndroid() override;

  FcmDriverAndroid(const FcmDriverAndroid&) = delete;
  FcmDriverAndroid& operator=(const FcmDriverAndroid&) = delete;

  // Methods called from Java via JNI:
  void OnInstallationIdRefreshed(JNIEnv* env,
                                 const std::string& installation_id);
  void OnMessageReceived(JNIEnv* env,
                         const std::string& message_id,
                         const std::map<std::string, std::string>& data,
                         const std::vector<uint8_t>& raw_data);
  void OnMessagesDeleted(JNIEnv* env);

 private:
  SEQUENCE_CHECKER(sequence_checker_);
  jni_zero::ScopedJavaGlobalRef<jobject> java_ref_;
};

}  // namespace fcm

#endif  // COMPONENTS_FCM_FCM_DRIVER_ANDROID_H_
