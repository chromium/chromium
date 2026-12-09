// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef DEVICE_FIDO_PUBLIC_FEATURES_H_
#define DEVICE_FIDO_PUBLIC_FEATURES_H_

#include "base/component_export.h"
#include "base/feature.h"
#include "base/feature_list.h"
#include "base/metrics/field_trial_params.h"
#include "build/build_config.h"

namespace device {

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX) || \
    BUILDFLAG(IS_CHROMEOS)
// Allows the passkey unlock error UI to be shown.
COMPONENT_EXPORT(FIDO_PUBLIC)
BASE_DECLARE_FEATURE(kPasskeyUnlockErrorUi);

enum class PasskeyUnlockErrorUiExperimentArm {
  kUnlock,
  kGet,
  kVerify,
};
COMPONENT_EXPORT(FIDO_PUBLIC)
extern const base::FeatureParam<PasskeyUnlockErrorUiExperimentArm>
    kPasskeyUnlockErrorUiExperimentArm;

// Enables reporting locked passkeys as a Sync user actionable error.
COMPONENT_EXPORT(FIDO_PUBLIC)
BASE_DECLARE_FEATURE(kPasskeyUnlockIdentityErrorUi);
#endif

#if BUILDFLAG(IS_MAC)
// Enables unlocking passkeys using iCloud Keychain upon PasskeyUnlockManager
// startup.
COMPONENT_EXPORT(FIDO_PUBLIC)
BASE_DECLARE_FEATURE(kPasskeyUnlockICloudRecovery);
#endif  // BUILDFLAG(IS_MAC)

#if BUILDFLAG(IS_WIN)
// Controls whether on Windows, U2F/CTAP2 requests are forwarded to the
// native WebAuthentication API, where available.
COMPONENT_EXPORT(FIDO_PUBLIC) BASE_DECLARE_FEATURE(kWebAuthUseNativeWinApi);

// Cache failures to load or bind the Windows WebAuthn API instead of retrying.
COMPONENT_EXPORT(FIDO_PUBLIC)
BASE_DECLARE_FEATURE(kWebAuthnWinApiCacheBindingFailures);
#endif  // BUILDFLAG(IS_WIN)

COMPONENT_EXPORT(FIDO_PUBLIC)
BASE_DECLARE_FEATURE(kWebAuthnActorCheck);

// These five feature flags control whether iCloud Keychain is the default
// mechanism for platform credential creation in different situations.
// "Active" means that the user is an active user of the profile authenticator,
// defined by having used it in the past 31 days. "Drive" means that the user
// is currently signed into iCloud Drive, which isn't iCloud Keychain
// (what's needed), but the closest approximation that we can detect.

COMPONENT_EXPORT(FIDO_PUBLIC)
BASE_DECLARE_FEATURE(kWebAuthnICloudKeychainForActiveWithoutDrive);
COMPONENT_EXPORT(FIDO_PUBLIC)
BASE_DECLARE_FEATURE(kWebAuthnICloudKeychainForInactiveWithoutDrive);

// Controls whether Chrome on macOS checks if iCloud Keychain is configured for
// passkeys via ASAuthorizationWebBrowserPublicKeyCredentialManager instead of
// using iCloud Drive as a proxy.
COMPONENT_EXPORT(FIDO_PUBLIC)
BASE_DECLARE_FEATURE(kWebAuthnICloudKeychainUseDeviceConfiguredForPasskeys);

// Use insecure software unexportable keys to authenticate to the enclave.
// For development purposes only.
COMPONENT_EXPORT(FIDO_PUBLIC)
BASE_DECLARE_FEATURE(kWebAuthnUseInsecureSoftwareUnexportableKeys);

// Send enclave requests with 5 seconds delay. For development purposes only.
COMPONENT_EXPORT(FIDO_PUBLIC)
BASE_DECLARE_FEATURE(kWebAuthnEnclaveAuthenticatorDelay);

// Enable non-autofill sign-in UI for conditional mediation.
COMPONENT_EXPORT(FIDO_PUBLIC)
BASE_DECLARE_FEATURE(kWebAuthnAmbientSignin);

// Enables a magic timeout value (31415 ms) for Ambient sign-in requests that
// launches the UI in chip-only mode for experimentation.
// TODO(https://crbug.com/583727696): Must be disabled and removed after the
// Origin Trial, before `WebAuthenticationAmbient` is enabled by default in
// Blink.
COMPONENT_EXPORT(FIDO_PUBLIC)
BASE_DECLARE_FEATURE(kWebAuthnAmbientChipOnlyTimeout);

// Enables publishing prelinking information on Android.
#if BUILDFLAG(IS_ANDROID)
COMPONENT_EXPORT(FIDO_PUBLIC)
BASE_DECLARE_FEATURE(kWebAuthnPublishPrelinkingInfo);
#endif  // BUILDFLAG(IS_ANDROID)

// Enables the WebAuthn Signal API for Windows Hello.
COMPONENT_EXPORT(FIDO_PUBLIC)
BASE_DECLARE_FEATURE(kWebAuthnHelloSignal);

// When enabled, skips configuring hybrid when Windows can do hybrid. Hybrid may
// still be delegated to Windows regardless of this flag.
COMPONENT_EXPORT(FIDO_PUBLIC)
BASE_DECLARE_FEATURE(kWebAuthnSkipHybridConfigIfSystemSupported);

// Enables linking of hybrid devices to Chrome, both pre-linking (i.e. through
// Sync) and through hybrid for digital credentials requests.
COMPONENT_EXPORT(FIDO_PUBLIC)
BASE_DECLARE_FEATURE(kDigitalCredentialsHybridLinking);

// Checks attestation from the enclave service.
COMPONENT_EXPORT(FIDO_PUBLIC)
BASE_DECLARE_FEATURE(kWebAuthnEnclaveAttestation);

// Support the WebAuthn Cross-device ("hybrid") fallback URL extension.
COMPONENT_EXPORT(FIDO_PUBLIC)
BASE_DECLARE_FEATURE(kWebAuthnCrossDeviceFallbackUrl);

// Support the WebAuthn remoteClientDataJSON extension, which lets an authorized
// remote desktop client supply the clientDataJSON for a request.
COMPONENT_EXPORT(FIDO_PUBLIC)
BASE_DECLARE_FEATURE(kWebAuthnRemoteClientDataJson);

// Opens hybrid (caBLE) tunnels on the requesting frame's network context, with
// a transient IsolationInfo, rather than on the system network context.
COMPONENT_EXPORT(FIDO_PUBLIC)
BASE_DECLARE_FEATURE(kWebAuthnHybridUseFrameNetworkContext);

// Outside ChromeOS, lets the `WebAuthenticationRemoteDesktopAllowedOrigins`
// policy apply without user affiliation unless it is set by cloud user policy.
// Disabling this only restores the affiliation check that
// ChromeWebAuthenticationDelegateBase does when the pref is read:
// policy::CloudUserRequiresAffiliationPolicyChecker still runs when the policy
// is loaded, so chrome://policy and the pref are unchanged.
COMPONENT_EXPORT(FIDO_PUBLIC)
BASE_DECLARE_FEATURE(kWebAuthnRemoteDesktopAllowedOriginsMachinePolicy);

// Enables the fix of the logic for handling identity change (the new logic
// might decide to not terminate the running state machine in some cases,
// whereas the previous logic was always terminating the state machine).
COMPONENT_EXPORT(FIDO_PUBLIC)
BASE_DECLARE_FEATURE(
    kWebAuthnDoNotAlwaysTerminateStateMachineDuringIdentityChange);

// Prompt the user to set a new PIN when user verification is required to
// fulfill a GPM passkey operation but no system UV or GPM PIN is available.
COMPONENT_EXPORT(FIDO_PUBLIC)
BASE_DECLARE_FEATURE(kWebAuthnCreatePinWhenSystemUvDisabled);

#if BUILDFLAG(IS_WIN)
// Enables support for PRF on create on Windows.
COMPONENT_EXPORT(FIDO_PUBLIC)
BASE_DECLARE_FEATURE(kWebAuthnWinPrfOnCreate);
#endif  // BUILDFLAG(IS_WIN)

// Enables appending Google account session index (authuser=[index]) to the
// GPM PIN reset URL.
COMPONENT_EXPORT(FIDO_PUBLIC)
BASE_DECLARE_FEATURE(kWebAuthnGpmPinResetUsesAccountIndex);

// Enables the new embedded recovery URL for GPM keychain recovery.
COMPONENT_EXPORT(FIDO_PUBLIC)
BASE_DECLARE_FEATURE(kWebAuthnGpmPasskeyEmbeddedRecoveryUrl);

// Use the authenticator data generated by the cloud enclave authenticator
// during MakeCredential.
COMPONENT_EXPORT(FIDO_PUBLIC)
BASE_DECLARE_FEATURE(kWebAuthnEnclaveUseAuthDataFromEnclave);

// Displays provider-specific vector icons (Google Password Manager,
// Apple Passwords, Windows Hello, etc.) for passkey credentials in modal
// requests.
COMPONENT_EXPORT(FIDO_PUBLIC)
BASE_DECLARE_FEATURE(kWebAuthnModalProviderIcons);

// Fall back to software keys when hardware unexportable keys (TPM / Secure
// Enclave) are absent or do not support the required signing algorithm.
COMPONENT_EXPORT(FIDO_PUBLIC)
BASE_DECLARE_FEATURE(kWebAuthnSoftwareKeysWhenTpmAbsent);

// Only fall back to U2F registration on CTAP2 security keys when ES256 is the
// first algorithm in pubKeyCredParams that the key supports.
COMPONENT_EXPORT(FIDO_PUBLIC)
BASE_DECLARE_FEATURE(kWebAuthnU2fFallbackRequiresPreferredEs256);

// Filters the list of public key algorithms sent in makeCredential requests to
// those advertised by the authenticator in its getInfo response.
COMPONENT_EXPORT(FIDO_PUBLIC)
BASE_DECLARE_FEATURE(kWebAuthnFilterAlgorithmsForAuthenticator);

// Enables the local browser-based Google Password Manager passkey authenticator
// on desktop, replacing the cloud enclave authenticator.
COMPONENT_EXPORT(FIDO_PUBLIC)
BASE_DECLARE_FEATURE(kWebAuthnLocalGpmPasskeys);

enum class LocalGpmPasskeysMode {
  // Only accounts that are not already registered with the enclave use the
  // local authenticator.
  kNewUsersOnly,
  // All accounts use the local authenticator, regardless of enclave
  // registration state.
  kAllUsers,
};
COMPONENT_EXPORT(FIDO_PUBLIC)
extern const base::FeatureParam<LocalGpmPasskeysMode>
    kWebAuthnLocalGpmPasskeysMode;

// Omit extensions when sending silent GetAssertion requests to probe allow
// lists.
COMPONENT_EXPORT(FIDO_PUBLIC)
BASE_DECLARE_FEATURE(kWebAuthnOmitExtensionsInSilentGetAssertion);
}  // namespace device

#endif  // DEVICE_FIDO_PUBLIC_FEATURES_H_
