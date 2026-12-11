// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/trusted_vault/features.h"

#include "base/feature_list.h"
#include "build/build_config.h"

namespace trusted_vault {

BASE_FEATURE(kTrustedVaultSharedRecoveryFactorsAndEncryption,
             base::FEATURE_DISABLED_BY_DEFAULT);

// When enabled, clears stale local per-domain trusted vault state on security
// domain resets (confirmed during key recovery or inferred from disjoint
// external `StoreKeys()` calls) instead of relying on callers to clear local
// data up front.
BASE_FEATURE(kTrustedVaultClearLocalStateOnReset,
             base::FEATURE_DISABLED_BY_DEFAULT);

#if BUILDFLAG(IS_ANDROID)
// Marks cached constant pre-enrollment keys as stale and retries
// `getKeyMaterial()` once in `GmsTrustedVaultClientBackend`.
BASE_FEATURE(kTrustedVaultRefreshStalePreEnrollmentKey,
             base::FEATURE_ENABLED_BY_DEFAULT);
#endif

#if !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_IOS)
// Validates downloaded keys against all locally known keys and rejects
// non-contiguous or older-than-known keys in `DownloadKeysResponseHandler`.
BASE_FEATURE(kTrustedVaultValidateDownloadedKeyChain,
             base::FEATURE_ENABLED_BY_DEFAULT);
#endif

}  // namespace trusted_vault
