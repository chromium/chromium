// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/password_manager/android/password_settings_updater_android_dispatcher_bridge_impl.h"

#include <optional>

#include "base/android/jni_string.h"
#include "chrome/browser/password_manager/android/password_settings_updater_android_dispatcher_bridge.h"
#include "chrome/browser/password_manager/android/password_settings_updater_android_receiver_bridge.h"
#include "components/password_manager/core/browser/password_manager_setting.h"
#include "third_party/jni_zero/default_conversions.h"
#include "third_party/jni_zero/jni_zero.h"

// Must come after headers that provide symbols used by @JniType.
#include "chrome/browser/password_manager/android/jni_headers/PasswordSettingsUpdaterDispatcherBridge_jni.h"

namespace password_manager {

// static
std::unique_ptr<PasswordSettingsUpdaterAndroidDispatcherBridge>
PasswordSettingsUpdaterAndroidDispatcherBridge::Create() {
  return std::make_unique<PasswordSettingsUpdaterAndroidDispatcherBridgeImpl>();
}

PasswordSettingsUpdaterAndroidDispatcherBridgeImpl::
    PasswordSettingsUpdaterAndroidDispatcherBridgeImpl() {
  DETACH_FROM_THREAD(thread_checker_);
}

PasswordSettingsUpdaterAndroidDispatcherBridgeImpl::
    ~PasswordSettingsUpdaterAndroidDispatcherBridgeImpl() {
  DCHECK_CALLED_ON_VALID_THREAD(thread_checker_);
}

void PasswordSettingsUpdaterAndroidDispatcherBridgeImpl::Init(
    jni_zero::ScopedJavaGlobalRef<JPasswordSettingsUpdaterReceiverBridge>
        receiver_bridge) {
  DCHECK_CALLED_ON_VALID_THREAD(thread_checker_);
  java_object_ = PasswordSettingsUpdaterDispatcherBridgeJni::create(
      jni_zero::AttachCurrentThread(), receiver_bridge);
}

void PasswordSettingsUpdaterAndroidDispatcherBridgeImpl::
    GetPasswordSettingValue(std::optional<SyncingAccount> account,
                            PasswordManagerSetting setting) {
  DCHECK_CALLED_ON_VALID_THREAD(thread_checker_);
  java_object_->getSettingValue(jni_zero::AttachCurrentThread(),
                                account ? account->value() : std::string(),
                                static_cast<int32_t>(setting));
}

void PasswordSettingsUpdaterAndroidDispatcherBridgeImpl::
    SetPasswordSettingValue(std::optional<SyncingAccount> account,
                            PasswordManagerSetting setting,
                            bool value) {
  DCHECK_CALLED_ON_VALID_THREAD(thread_checker_);
  java_object_->setSettingValue(jni_zero::AttachCurrentThread(),
                                account ? account->value() : std::string(),
                                static_cast<int32_t>(setting), value);
}

}  // namespace password_manager

DEFINE_JNI(PasswordSettingsUpdaterDispatcherBridge)
