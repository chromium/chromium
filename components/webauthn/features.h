// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_WEBAUTHN_FEATURES_H_
#define COMPONENTS_WEBAUTHN_FEATURES_H_

#include "base/component_export.h"
#include "base/feature_list.h"
#include "base/metrics/field_trial_params.h"
#include "build/build_config.h"

namespace webauthn::features {

#if BUILDFLAG(IS_ANDROID)
// Forward WebAuthn makeCredential requests that omit ES256 to Play Services
// over Fido2Api instead of rejecting them locally.
// Enabled by default in M162. When removing in or after M165, also drop the
// NoSuchAlgorithmException throws/catch plumbing and
// AuthenticatorStatus.ALGORITHM_UNSUPPORTED (keep
// MakeCredentialOutcome::kAlgorithmNotSupported, which desktop still uses).
COMPONENT_EXPORT(WEBAUTHN)
BASE_DECLARE_FEATURE(kWebAuthnAndroidAllowNonEs256InFido2Api);

// A development feature flag to control the CredMan mode.
COMPONENT_EXPORT(WEBAUTHN)
BASE_DECLARE_FEATURE(kWebAuthnAndroidCredManForDev);
// Parameter for `kWebAuthnAndroidCredManForDev` to specify the mode.
// Can be "disabled", "full" or "parallel".
COMPONENT_EXPORT(WEBAUTHN)
extern const base::FeatureParam<std::string> kWebAuthnAndroidCredManForDevMode;

// Disables sending the smart-card transport in FIDO2 API calls. This is a
// temporary workaround for crbug.com/555599813.
COMPONENT_EXPORT(WEBAUTHN)
BASE_DECLARE_FEATURE(kWebAuthnFilterSmartCardTransport);

// Controls whether conditional create (automatic passkey upgrades) is
// disallowed in Incognito mode on Android.
// Enabled by default in M156. Can be cleaned up in or after M159.
COMPONENT_EXPORT(WEBAUTHN)
BASE_DECLARE_FEATURE(kWebAuthnAndroidDisallowIncognitoConditionalCreate);

// Deprecation killswitch for legacy caBLEv2 FCM registration and hardware
// checks.
COMPONENT_EXPORT(WEBAUTHN)
BASE_DECLARE_FEATURE(kWebAuthnRegisterForCloudMessages);

#endif  // BUILDFLAG(IS_ANDROID)

#if !BUILDFLAG(IS_ANDROID)

// Controls deletion of passkeys that have been hidden for a while.
BASE_DECLARE_FEATURE(kDeleteOldHiddenPasskeys);

// Disable WebAuthn requests and capability queries inside Controlled Frame
// guests.
BASE_DECLARE_FEATURE(kWebAuthnDisableInControlledFrame);

#endif  // !BUILDFLAG(IS_ANDROID)

// Reject RP IDs inside the caller's public suffix.
BASE_DECLARE_FEATURE(kRejectRpIdsInsideCallersPublicSuffix);

// Rejects WebAuthn requests whose RP ID is not already in canonical host form
// (e.g. Unicode or uppercase RP IDs).
BASE_DECLARE_FEATURE(kWebAuthnRejectNonCanonicalRpIds);

// Gives GPM passkeys a 5-minute recency tolerance when deduplicating against
// passwords for the same account.
BASE_DECLARE_FEATURE(kWebAuthnGpmPasskeyRecencyTolerance);

#if BUILDFLAG(IS_CHROMEOS)
// Kill switch: allows the WebAuthenticationRemoteDesktopAllowedOrigins policy
// to apply in ChromeOS kiosk sessions, which are device-local accounts without
// user affiliation IDs.
BASE_DECLARE_FEATURE(kWebAuthnRemoteDesktopClientOverrideForKiosk);
#endif  // BUILDFLAG(IS_CHROMEOS)

}  // namespace webauthn::features

#endif  // COMPONENTS_WEBAUTHN_FEATURES_H_
