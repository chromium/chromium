// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_PASSWORD_MANAGER_ANDROID_PASSWORD_STORE_ANDROID_BACKEND_RECEIVER_BRIDGE_IMPL_H_
#define CHROME_BROWSER_PASSWORD_MANAGER_ANDROID_PASSWORD_STORE_ANDROID_BACKEND_RECEIVER_BRIDGE_IMPL_H_

#include <stdint.h>

#include "base/sequence_checker.h"
#include "chrome/browser/password_manager/android/jni_headers/PasswordStoreAndroidBackendReceiverBridgeImpl_shared_jni.h"
#include "chrome/browser/password_manager/android/password_store_android_backend_receiver_bridge.h"
#include "third_party/jni_zero/jni_zero.h"

namespace password_manager {

// Native side of the JNI bridge to handle password store callbacks from Java.
// JNI code is expensive to test. Therefore, any logic beyond data conversion
// should either live in `PasswordStoreAndroidBackend` or a component that is
// used by the java-side of this bridge.
class PasswordStoreAndroidBackendReceiverBridgeImpl
    : public password_manager::PasswordStoreAndroidBackendReceiverBridge {
 public:
  PasswordStoreAndroidBackendReceiverBridgeImpl(
      password_manager::IsAccountStore is_account_store);
  PasswordStoreAndroidBackendReceiverBridgeImpl(
      PasswordStoreAndroidBackendReceiverBridgeImpl&&) = delete;
  PasswordStoreAndroidBackendReceiverBridgeImpl(
      const PasswordStoreAndroidBackendReceiverBridgeImpl&) = delete;
  PasswordStoreAndroidBackendReceiverBridgeImpl& operator=(
      PasswordStoreAndroidBackendReceiverBridgeImpl&&) = delete;
  PasswordStoreAndroidBackendReceiverBridgeImpl& operator=(
      const PasswordStoreAndroidBackendReceiverBridgeImpl&) = delete;
  ~PasswordStoreAndroidBackendReceiverBridgeImpl() override;

  jni_zero::ScopedJavaGlobalRef<JPasswordStoreAndroidBackendReceiverBridgeImpl>
  GetJavaBridge() const override;

  // Implements consumer interface
  // Called via JNI. Called when the api call with `job_id` finished and
  // provides the resulting `passwords`.
  void OnCompleteWithLogins(int32_t job_id,
                            jni_zero::JavaRef<JArray<int8_t>> passwords);

  // Implements consumer interface
  // Called via JNI. Called when the api call with `job_id` finished and
  // provides the resulting affiliated `passwords`.
  virtual void OnCompleteWithBrandedLogins(
      int32_t job_id,
      jni_zero::JavaRef<JArray<int8_t>> passwords);

  // Implements consumer interface
  // Called via JNI. Called when the api call with `job_id` finished and
  // provides the resulting affiliated `passwords`.
  void OnCompleteWithAffiliatedLogins(
      int32_t job_id,
      jni_zero::JavaRef<JArray<int8_t>> passwords);

  // Called via JNI. Called when the api call with `job_id` finished that could
  // have added, modified or deleted a login.
  void OnLoginChanged(int32_t job_id);

  // Called via JNI. Called when the api call with `job_id` finished with
  // an exception.
  void OnError(int32_t job_id,
               int32_t error_type,
               int32_t api_error_code,
               bool has_connection_result,
               int32_t connection_result_code);

 private:
  // Implements PasswordStoreAndroidBackendReceiverBridge interface.
  void SetConsumer(base::WeakPtr<Consumer> consumer) override;

  // Weak reference to the `Consumer` that is notified when a job completes. It
  // outlives this bridge but tasks may be posted to it.
  base::WeakPtr<Consumer> consumer_ = nullptr;

  // This object is an instance of
  // `PasswordStoreAndroidBackendReceiverBridgeImpl`, i.e. the Java counterpart
  // to this class.
  jni_zero::ScopedJavaGlobalRef<JPasswordStoreAndroidBackendReceiverBridgeImpl>
      java_object_;

  // Differentiates between a receiver bridge backing an AccountStore vs a
  // ProfileStore. Use to mark the received passwords as Profile or Account
  // passwords.
  password_manager::IsAccountStore is_account_store_;

  // All callbacks should be called on the same background thread.
  SEQUENCE_CHECKER(main_sequence_checker_);
};

}  // namespace password_manager

#endif  // CHROME_BROWSER_PASSWORD_MANAGER_ANDROID_PASSWORD_STORE_ANDROID_BACKEND_RECEIVER_BRIDGE_IMPL_H_
