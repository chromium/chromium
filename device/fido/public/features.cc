// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "device/fido/public/features.h"

#include "base/feature_list.h"
#include "build/build_config.h"

namespace device {

// Flags defined in this file should have a comment above them that either
// marks them as permanent flags, or specifies what lifecycle stage they're at.
//
// Permanent flags are those that we'll keep around indefinitely because
// they're useful for testing, debugging, etc. These should be commented with
//    // Permanent flag
//
// Standard flags progress through a lifecycle and are eliminated at the end of
// it. The comments above them should be one of the following:
//    // Not yet enabled by default.
//    // Enabled in M123. Remove in or after M126.
//
// Every release or so we should cleanup and delete flags which have been
// default-enabled for long enough, based on the removal milestone in their
// comment.

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX) || \
    BUILDFLAG(IS_CHROMEOS)
// Not yet enabled by default.
BASE_FEATURE(kPasskeyUnlockErrorUi, base::FEATURE_DISABLED_BY_DEFAULT);

constexpr base::FeatureParam<PasskeyUnlockErrorUiExperimentArm>::Option
    kPasskeyUnlockErrorUiExperimentArms[] = {
        {PasskeyUnlockErrorUiExperimentArm::kUnlock,
         "text_with_unlock_wording"},
        {PasskeyUnlockErrorUiExperimentArm::kGet, "text_with_get_wording"},
        {PasskeyUnlockErrorUiExperimentArm::kVerify,
         "text_with_verify_wording"},
};
constexpr base::FeatureParam<PasskeyUnlockErrorUiExperimentArm>
    kPasskeyUnlockErrorUiExperimentArm{
        &kPasskeyUnlockErrorUi, "passkey_unlock_ui_experiment_arm",
        PasskeyUnlockErrorUiExperimentArm::kVerify,
        &kPasskeyUnlockErrorUiExperimentArms};

// Not yet enabled by default.
BASE_FEATURE(kPasskeyUnlockIdentityErrorUi, base::FEATURE_DISABLED_BY_DEFAULT);
#endif

#if BUILDFLAG(IS_MAC)
// Not yet enabled by default.
BASE_FEATURE(kPasskeyUnlockICloudRecovery, base::FEATURE_DISABLED_BY_DEFAULT);

// Enabled in M162. Holdback flag to measure macOS startup latency impact;
// remove after experiment completes.
BASE_FEATURE(kWebAuthnStaticICloudKeychainPrefDefault,
             base::FEATURE_ENABLED_BY_DEFAULT);
#endif  // BUILDFLAG(IS_MAC)

#if BUILDFLAG(IS_WIN)
// Permanent flag
BASE_FEATURE(kWebAuthUseNativeWinApi,
             "WebAuthenticationUseNativeWinApi",
             base::FEATURE_ENABLED_BY_DEFAULT);

// Enabled in M161. Remove in or after M164.
BASE_FEATURE(kWebAuthnWinApiCacheBindingFailures,
             base::FEATURE_ENABLED_BY_DEFAULT);
#endif  // BUILDFLAG(IS_WIN)

// This is used to enable an experiment to reject WebAuthn requests
// when actor mode is on.
BASE_FEATURE(kWebAuthnActorCheck, base::FEATURE_ENABLED_BY_DEFAULT);

// Enabled in M156. Remove in or after M159.
BASE_FEATURE(kWebAuthnICloudKeychainUseDeviceConfiguredForPasskeys,
             base::FEATURE_ENABLED_BY_DEFAULT);

// Development flag. Must not be enabled by default once
// kWebAuthnEnclaveAuthenticator is enabled.
BASE_FEATURE(kWebAuthnUseInsecureSoftwareUnexportableKeys,
             "WebAuthenticationUseInsecureSoftwareUnexportableKeys",
             base::FEATURE_DISABLED_BY_DEFAULT);

// Development flag. Must not be enabled by default.
BASE_FEATURE(kWebAuthnEnclaveAuthenticatorDelay,
             base::FEATURE_DISABLED_BY_DEFAULT);

// Enabled by default for the Origin Trial. Do not remove until the Origin Trial
// expires.
BASE_FEATURE(kWebAuthnAmbientSignin,
             "WebAuthenticationAmbientSignin",
             base::FEATURE_ENABLED_BY_DEFAULT);

// Experiment flag. Enabled by default in M159. Removed when no longer needed.
BASE_FEATURE(kWebAuthnAmbientChipOnlyTimeout, base::FEATURE_ENABLED_BY_DEFAULT);

// Deprecation flag. Disabled by default in M145. Remove in or after M148.
#if BUILDFLAG(IS_ANDROID)
BASE_FEATURE(kWebAuthnPublishPrelinkingInfo,
             "WebAuthenticationPublishPrelinkingInfo",
             base::FEATURE_DISABLED_BY_DEFAULT);
#endif  // BUILDFLAG(IS_ANDROID)

// Disabled by default.
BASE_FEATURE(kWebAuthnHelloSignal,
             "WebAuthenticationHelloSignal",
             base::FEATURE_DISABLED_BY_DEFAULT);

// Disabled by default.
BASE_FEATURE(kDigitalCredentialsHybridLinking,
             base::FEATURE_DISABLED_BY_DEFAULT);

// Disabled by default.
BASE_FEATURE(kWebAuthnEnclaveAttestation,
             "WebAuthenticationEnclaveAttestation",
             base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kWebAuthnCrossDeviceFallbackUrl,
             base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kWebAuthnRemoteClientDataJson, base::FEATURE_DISABLED_BY_DEFAULT);

// Enabled by default in M160. Remove in or after M163.
BASE_FEATURE(kWebAuthnHybridUseFrameNetworkContext,
             base::FEATURE_ENABLED_BY_DEFAULT);

// Kill switch, enabled by default in M160. Remove in or after M163.
BASE_FEATURE(kWebAuthnRemoteDesktopAllowedOriginsMachinePolicy,
             base::FEATURE_ENABLED_BY_DEFAULT);

#if BUILDFLAG(IS_WIN)
// Enabled by default in M147. Remove in or after M150.
BASE_FEATURE(kWebAuthnWinPrfOnCreate, base::FEATURE_ENABLED_BY_DEFAULT);
#endif  // BUILDFLAG(IS_WIN)

// Disabled by default.
COMPONENT_EXPORT(FIDO_PUBLIC)
BASE_FEATURE(kWebAuthnGpmPasskeyEmbeddedRecoveryUrl,
             base::FEATURE_DISABLED_BY_DEFAULT);

// Enabled by default in M152. Remove in or after M155.
COMPONENT_EXPORT(FIDO_PUBLIC)
BASE_FEATURE(kWebAuthnEnclaveUseAuthDataFromEnclave,
             base::FEATURE_ENABLED_BY_DEFAULT);

// Enabled by default in M157. Remove in or after M160.
COMPONENT_EXPORT(FIDO_PUBLIC)
BASE_FEATURE(kWebAuthnSoftwareKeysWhenTpmAbsent,
             base::FEATURE_ENABLED_BY_DEFAULT);

// Enabled by default in M157. Remove in or after M160.
COMPONENT_EXPORT(FIDO_PUBLIC)
BASE_FEATURE(kWebAuthnU2fFallbackRequiresPreferredEs256,
             base::FEATURE_ENABLED_BY_DEFAULT);

// Enabled by default in M157. Remove in or after M160.
COMPONENT_EXPORT(FIDO_PUBLIC)
BASE_FEATURE(kWebAuthnFilterAlgorithmsForAuthenticator,
             base::FEATURE_ENABLED_BY_DEFAULT);

// Not yet enabled by default.
COMPONENT_EXPORT(FIDO_PUBLIC)
BASE_FEATURE(kWebAuthnLocalGpmPasskeys, base::FEATURE_DISABLED_BY_DEFAULT);

constexpr base::FeatureParam<LocalGpmPasskeysMode>::Option
    kWebAuthnLocalGpmPasskeysModes[] = {
        {LocalGpmPasskeysMode::kNewUsersOnly, "new_users_only"},
        {LocalGpmPasskeysMode::kAllUsers, "all_users"},
};
constexpr base::FeatureParam<LocalGpmPasskeysMode>
    kWebAuthnLocalGpmPasskeysMode{&kWebAuthnLocalGpmPasskeys, "mode",
                                  LocalGpmPasskeysMode::kNewUsersOnly,
                                  &kWebAuthnLocalGpmPasskeysModes};

// Enabled by default in M160. Remove in or after M163.
BASE_FEATURE(kWebAuthnOmitExtensionsInSilentGetAssertion,
             base::FEATURE_ENABLED_BY_DEFAULT);

// Not yet enabled by default.
// When removing this flag, also clean up the temporary wrappers in
// `device/fido/large_blob_compression.{h,cc}` (and
// `DataDecoder::{Deflate,Inflate}` if no other callers remain); see
// `device/fido/large_blob_compression.h` for details.
BASE_FEATURE(kWebAuthnLargeBlobRustCompression,
             base::FEATURE_DISABLED_BY_DEFAULT);

// Not yet enabled by default.
COMPONENT_EXPORT(FIDO_PUBLIC)
BASE_FEATURE(kWebAuthnGpmPasskeysP384Create, base::FEATURE_DISABLED_BY_DEFAULT);

// Kill switch, enabled by default in M162. Remove in or after M165.
COMPONENT_EXPORT(FIDO_PUBLIC)
BASE_FEATURE(kWebAuthnGpmPasskeysP384Assert, base::FEATURE_ENABLED_BY_DEFAULT);

// Not yet enabled by default.
BASE_FEATURE(kWebAuthnCredentialCleanUpAllowed,
             base::FEATURE_DISABLED_BY_DEFAULT);

// Disabled by default in M162. Remove in or after M165. When removing this
// flag, also remove the `allow_skipping_pin_touch` parameters/fields from
// `AuthenticatorCommonImpl::Start{MakeCredential,GetAssertion}Request` and the
// request handlers.
BASE_FEATURE(kWebAuthnAllowSkippingPinTouch, base::FEATURE_DISABLED_BY_DEFAULT);
}  // namespace device
