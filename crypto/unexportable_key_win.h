// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CRYPTO_UNEXPORTABLE_KEY_WIN_H_
#define CRYPTO_UNEXPORTABLE_KEY_WIN_H_

#include <memory>

#include "base/feature_list.h"
#include "crypto/crypto_export.h"
#include "crypto/scoped_cng_types.h"
#include "crypto/unexportable_key.h"

namespace crypto::internal {
enum class SoftwareKeyKind;
struct SoftwareKeyProbeResult;
enum class WinKeyHardwareSupport;
enum class WinMldsaSupport;
}  // namespace crypto::internal

namespace crypto {

// Attempts to reload a CNG key's handle from the given `key`. Returns the key
// on success or an invalid handle on error.
CRYPTO_EXPORT ScopedNCryptKey
DuplicatePlatformKeyHandle(const UnexportableSigningKey& key);

// Kill switch for returning no TPM provider on machines where TBS reports no
// TPM. When disabled, `GetUnexportableKeyProviderWin()` always returns a
// provider and doesn't load tbs.dll.
CRYPTO_EXPORT BASE_DECLARE_FEATURE(kUnexportableKeyProviderWinRequiresTpm);

// Returns an `UnexportableKeyProvider` that is backed by the Windows TPM, or
// nullptr if the machine has no TPM. The first call loads tbs.dll to ask TBS
// for the TPM, and the result is cached for the lifetime of the process.
std::unique_ptr<UnexportableKeyProvider> GetUnexportableKeyProviderWin();

// Returns the TPM version that TBS reports, or why it reports none. Unlike
// `GetUnexportableKeyProviderWin()`, asks TBS again on every call, so it may
// block.
internal::WinKeyHardwareSupport GetKeyHardwareSupportWin();

// Returns an `UnexportableKeyProvider` that is backed by the Microsoft Software
// Key Storage Provider.
std::unique_ptr<UnexportableKeyProvider>
GetMicrosoftSoftwareUnexportableKeyProviderWin();

// Returns whether the TPM-backed Platform Crypto Provider can create an
// ML-DSA-65 key and sign with it, or the first step that failed. The key is
// ephemeral. Blocks.
internal::WinMldsaSupport GetTpmMldsaSupportWin();

// Same as `GetTpmMldsaSupportWin()`, but for the Microsoft Software Key
// Storage Provider.
internal::WinMldsaSupport GetMicrosoftSoftwareMldsaSupportWin();

// Same as `GetMicrosoftSoftwareMldsaSupportWin()`, but the key is isolated
// with virtualization-based security (VBS). If the provider supports ML-DSA,
// key creation still fails on machines without VBS.
internal::WinMldsaSupport GetMicrosoftSoftwareVbsMldsaSupportWin();

// Probes ephemeral keys of `kind` in the Microsoft Software Key Storage
// Provider for a fixed list of ECDSA, RSA and ML-DSA algorithms. Measures
// signing key creation (including public key export and parsing) and message
// signing for both kinds, and additionally attestation key creation and VBS
// identity claim certification for `SoftwareKeyKind::kVbs`. Every
// algorithm is probed on its own: if VBS is turned off or the Windows version
// does not support VBS-isolated keys, creating the signing key fails for each
// of them. Blocks.
CRYPTO_EXPORT internal::SoftwareKeyProbeResult ProbeSoftwareKeysWin(
    internal::SoftwareKeyKind kind);

}  // namespace crypto

#endif  // CRYPTO_UNEXPORTABLE_KEY_WIN_H_
