// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_DEVICE_REAUTH_ANDROID_REAUTHENTICATOR_BRIDGE_H_
#define CHROME_BROWSER_DEVICE_REAUTH_ANDROID_REAUTHENTICATOR_BRIDGE_H_

#include <stdint.h>

#include <memory>

#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/types/pass_key.h"
#include "chrome/browser/device_reauth/android/jni_headers/ReauthenticatorBridge_shared_jni.h"
#include "components/device_reauth/device_authenticator.h"
#include "third_party/jni_zero/jni_zero.h"

class Profile;

// C++ counterpart of |ReauthenticatorBridge.java|. Used to mediate the
// biometric authentication requests.
class ReauthenticatorBridge {
 public:
  ReauthenticatorBridge(jni_zero::JavaRef<JReauthenticatorBridge> java_bridge,
                        jni_zero::JavaRef<JFragmentActivity> activity,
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
  int32_t GetBiometricAvailabilityStatus();

  // Called by Java to start authentication.
  void Reauthenticate();

  // Called when reauthentication is completed.
  void OnReauthenticationCompleted(bool auth_succeeded);

 private:
  // The corresponding java object.
  jni_zero::ScopedJavaGlobalRef<JReauthenticatorBridge> java_bridge_;

  raw_ptr<Profile> profile_ = nullptr;

  // The authenticator used to trigger a biometric re-auth.
  std::unique_ptr<device_reauth::DeviceAuthenticator> authenticator_;

  base::WeakPtrFactory<ReauthenticatorBridge> weak_ptr_factory_{this};
};

#endif  // CHROME_BROWSER_DEVICE_REAUTH_ANDROID_REAUTHENTICATOR_BRIDGE_H_
