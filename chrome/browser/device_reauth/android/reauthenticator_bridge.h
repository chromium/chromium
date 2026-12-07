// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_DEVICE_REAUTH_ANDROID_REAUTHENTICATOR_BRIDGE_H_
#define CHROME_BROWSER_DEVICE_REAUTH_ANDROID_REAUTHENTICATOR_BRIDGE_H_

#include <jni.h>

#include <memory>

#include "base/android/scoped_java_ref.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/types/pass_key.h"
#include "components/device_reauth/device_authenticator.h"

class Profile;

// C++ counterpart of |ReauthenticatorBridge.java|. Used to mediate the
// biometric authentication requests.
class ReauthenticatorBridge {
 public:
  ReauthenticatorBridge(const base::android::JavaRef<jobject>& java_bridge,
                        const base::android::JavaRef<jobject>& activity,
                        Profile* profile,
                        int32_t requester);
  // Test-only constructor that injects a custom `DeviceAuthenticator`.
  ReauthenticatorBridge(
      base::PassKey<class ReauthenticatorBridgeTest>,
      std::unique_ptr<device_reauth::DeviceAuthenticator> authenticator);
  ~ReauthenticatorBridge();

  ReauthenticatorBridge(const ReauthenticatorBridge&) = delete;
  ReauthenticatorBridge& operator=(const ReauthenticatorBridge&) = delete;

  // Deprecated: Use `DeviceAuthAvailabilityChecker::GetBiometricAvailabilityStatus`
  // instead. This refactor is currently guarded by the killswitch
  // `password_manager::features::kDeviceReauthRefactor`.
  //
  // Called by Java to check biometric availability status.
  int32_t GetBiometricAvailabilityStatus(JNIEnv* env);

  // Called by Java to start authentication.
  void Reauthenticate(JNIEnv* env);

  // Called when reauthentication is completed.
  void OnReauthenticationCompleted(bool auth_succeeded);

 private:
  // The corresponding java object.
  base::android::ScopedJavaGlobalRef<jobject> java_bridge_;

  raw_ptr<Profile> profile_ = nullptr;

  // The authenticator used to trigger a biometric re-auth.
  std::unique_ptr<device_reauth::DeviceAuthenticator> authenticator_;

  base::WeakPtrFactory<ReauthenticatorBridge> weak_ptr_factory_{this};
};

#endif  // CHROME_BROWSER_DEVICE_REAUTH_ANDROID_REAUTHENTICATOR_BRIDGE_H_
