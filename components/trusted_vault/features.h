// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_TRUSTED_VAULT_FEATURES_H_
#define COMPONENTS_TRUSTED_VAULT_FEATURES_H_

#include "base/feature_list.h"
#include "base/time/time.h"
#include "build/build_config.h"

namespace trusted_vault {

BASE_DECLARE_FEATURE(kTrustedVaultSharedRecoveryFactorsAndEncryption);
BASE_DECLARE_FEATURE(kTrustedVaultClearLocalStateOnReset);

#if BUILDFLAG(IS_ANDROID)
BASE_DECLARE_FEATURE(kTrustedVaultRefreshStalePreEnrollmentKey);
#endif

#if !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_IOS)
BASE_DECLARE_FEATURE(kTrustedVaultValidateDownloadedKeyChain);
#endif

}  // namespace trusted_vault

#endif  // COMPONENTS_TRUSTED_VAULT_FEATURES_H_
