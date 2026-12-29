// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/device_reauth/android/device_authenticator_bridge_impl.h"

#include "base/functional/callback.h"
#include "chrome/browser/device_reauth/android/device_authenticator_android.h"
#include "components/device_reauth/device_authenticator.h"
#include "third_party/jni_zero/jni_zero.h"
#include "ui/android/window_android.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "chrome/browser/device_reauth/android/jni_headers/DeviceAuthenticatorBridge_jni.h"

using device_reauth::BiometricsAvailability;
using device_reauth::DeviceAuthUIResult;
using jni_zero::AttachCurrentThread;

DeviceAuthenticatorBridgeImpl::DeviceAuthenticatorBridgeImpl(
    const gfx::NativeWindow window) {
  java_object_ = DeviceAuthenticatorBridgeJni::createForWindow(
      AttachCurrentThread(), jni_zero::MakeRaw(this),
      window != nullptr ? window->GetJavaObject() : nullptr);
}

DeviceAuthenticatorBridgeImpl::DeviceAuthenticatorBridgeImpl(
    jni_zero::JavaRef<JFragmentActivity> activity) {
  java_object_ = DeviceAuthenticatorBridgeJni::createForActivity(
      AttachCurrentThread(), jni_zero::MakeRaw(this), activity);
}

DeviceAuthenticatorBridgeImpl::~DeviceAuthenticatorBridgeImpl() {
  java_object_->destroy(AttachCurrentThread());
}

BiometricsAvailability
DeviceAuthenticatorBridgeImpl::CanAuthenticateWithBiometric() {
  return static_cast<BiometricsAvailability>(
      java_object_->canAuthenticateWithBiometric(AttachCurrentThread()));
}

bool DeviceAuthenticatorBridgeImpl::CanAuthenticateWithBiometricOrScreenLock() {
  return java_object_->canAuthenticateWithBiometricOrScreenLock(
      AttachCurrentThread());
}

void DeviceAuthenticatorBridgeImpl::Authenticate(
    base::OnceCallback<void(device_reauth::DeviceAuthUIResult)>
        response_callback) {
  response_callback_ = std::move(response_callback);
  java_object_->authenticate(AttachCurrentThread());
}

void DeviceAuthenticatorBridgeImpl::Cancel() {
  java_object_->cancel(AttachCurrentThread());
}

void DeviceAuthenticatorBridgeImpl::OnAuthenticationCompleted(int32_t result) {
  if (!response_callback_) {
    return;
  }
  std::move(response_callback_).Run(static_cast<DeviceAuthUIResult>(result));
}

DEFINE_JNI(DeviceAuthenticatorBridge)
