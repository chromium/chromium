// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/webauthn/features.h"

#include "base/feature_list.h"
#include "base/metrics/field_trial_params.h"
#include "build/build_config.h"

namespace webauthn::features {

#if BUILDFLAG(IS_ANDROID)
BASE_FEATURE(kWebAuthnAndroidAllowNonEs256InFido2Api,
             base::FEATURE_ENABLED_BY_DEFAULT);

// Development flag. Not supposed to be enabled by default.
BASE_FEATURE(kWebAuthnAndroidCredManForDev, base::FEATURE_DISABLED_BY_DEFAULT);

// Parameter for `kWebAuthnAndroidCredManForDev` to specify the mode.
// Can be "full" or "parallel".
const base::FeatureParam<std::string> kWebAuthnAndroidCredManForDevMode{
    &kWebAuthnAndroidCredManForDev, "mode", ""};

BASE_FEATURE(kWebAuthnFilterSmartCardTransport,
             base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kWebAuthnAndroidDisallowIncognitoConditionalCreate,
             base::FEATURE_ENABLED_BY_DEFAULT);

// Disabled by default in M159. Remove in or after M165.
BASE_FEATURE(kWebAuthnRegisterForCloudMessages,
             base::FEATURE_DISABLED_BY_DEFAULT);

#endif  // BUILDFLAG(IS_ANDROID)

#if !BUILDFLAG(IS_ANDROID)

// Not yet enabled by default.
BASE_FEATURE(kDeleteOldHiddenPasskeys, base::FEATURE_DISABLED_BY_DEFAULT);

// Kill switch, enabled by default in M160. Remove in or after M163.
BASE_FEATURE(kWebAuthnDisableInControlledFrame,
             base::FEATURE_ENABLED_BY_DEFAULT);

#endif  // !BUILDFLAG(IS_ANDROID)

// Enabled by default in M152. Remove in or after M155.
BASE_FEATURE(kRejectRpIdsInsideCallersPublicSuffix,
             base::FEATURE_ENABLED_BY_DEFAULT);

// Not yet enabled by default.
BASE_FEATURE(kWebAuthnRejectNonCanonicalRpIds,
             base::FEATURE_DISABLED_BY_DEFAULT);

// Enabled by default in M157. Remove in or after M160.
BASE_FEATURE(kWebAuthnGpmPasskeyRecencyTolerance,
             base::FEATURE_ENABLED_BY_DEFAULT);

#if BUILDFLAG(IS_CHROMEOS)
// Kill switch, enabled by default in M160. Remove in or after M163.
BASE_FEATURE(kWebAuthnRemoteDesktopClientOverrideForKiosk,
             base::FEATURE_ENABLED_BY_DEFAULT);
#endif  // BUILDFLAG(IS_CHROMEOS)

}  // namespace webauthn::features
