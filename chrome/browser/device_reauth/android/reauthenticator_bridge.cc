// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/device_reauth/android/reauthenticator_bridge.h"

#include <jni.h>

#include <memory>
#include <utility>

#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/types/pass_key.h"
#include "chrome/browser/device_reauth/chrome_device_authenticator_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "components/device_reauth/device_authenticator.h"
#include "components/password_manager/core/browser/password_manager_util.h"
#include "third_party/jni_zero/jni_zero.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "chrome/browser/device_reauth/android/jni_headers/ReauthenticatorBridge_jni.h"

static jni_zero::JniUniquePtr<ReauthenticatorBridge>
JNI_ReauthenticatorBridge_Create(JNIEnv* env,
                                 jni_zero::JavaRef<jobject> java_bridge,
                                 jni_zero::JavaRef<jobject> activity,
                                 Profile* profile,
                                 int32_t source) {
  return jni_zero::MakeUnique<ReauthenticatorBridge>(java_bridge, activity,
                                                     profile, source);
}

ReauthenticatorBridge::ReauthenticatorBridge(
    jni_zero::JavaRef<jobject> java_bridge,
    jni_zero::JavaRef<jobject> activity,
    Profile* profile,
    int32_t source)
    : java_bridge_(java_bridge), profile_(profile) {
  device_reauth::DeviceAuthParams params(
      base::Seconds(0), static_cast<device_reauth::DeviceAuthSource>(source));

  authenticator_ = ChromeDeviceAuthenticatorFactory::GetForProfile(
      profile, activity, params);
}

ReauthenticatorBridge::ReauthenticatorBridge(
    base::PassKey<class ReauthenticatorBridgeTest>,
    std::unique_ptr<device_reauth::DeviceAuthenticator> authenticator)
    : authenticator_(std::move(authenticator)) {}

ReauthenticatorBridge::~ReauthenticatorBridge() {
  // Invalidate weak pointers before canceling because `Cancel()` may
  // synchronously invoke the authentication callback.
  weak_ptr_factory_.InvalidateWeakPtrs();
  if (authenticator_) {
    authenticator_->Cancel();
  }
}

int32_t ReauthenticatorBridge::GetBiometricAvailabilityStatus(JNIEnv* env) {
  if (authenticator_ == nullptr) {
    return static_cast<int32_t>(device_reauth::BiometricStatus::kUnavailable);
  }
  return static_cast<int32_t>(authenticator_->GetBiometricAvailabilityStatus());
}

void ReauthenticatorBridge::Reauthenticate(JNIEnv* env) {
  if (!authenticator_) {
    return;
  }

  authenticator_->AuthenticateWithMessage(
      u"", base::BindOnce(&ReauthenticatorBridge::OnReauthenticationCompleted,
                          weak_ptr_factory_.GetWeakPtr()));
}

void ReauthenticatorBridge::OnReauthenticationCompleted(bool auth_succeeded) {
  Java_ReauthenticatorBridge_onReauthenticationCompleted(
      jni_zero::AttachCurrentThread(), java_bridge_, auth_succeeded);
}

DEFINE_JNI(ReauthenticatorBridge)
