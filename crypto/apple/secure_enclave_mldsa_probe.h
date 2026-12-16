// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CRYPTO_APPLE_SECURE_ENCLAVE_MLDSA_PROBE_H_
#define CRYPTO_APPLE_SECURE_ENCLAVE_MLDSA_PROBE_H_

#include <vector>

#include "crypto/crypto_export.h"
#include "crypto/unexportable_key_metrics.h"

namespace crypto::apple {

// Probes ML-DSA-65 and ML-DSA-87 on the Secure Enclave, in that order: creates
// an ephemeral key, signs a 4-byte message with it and verifies the signature
// in-process. The keys are never persisted and the keychain is not touched.
// Every algorithm is probed, even if an earlier one failed.
//
// Returns no results when the Secure Enclave does not offer ML-DSA, i.e.
// before macOS 26 or on a Mac without a Secure Enclave. Blocks.
CRYPTO_EXPORT std::vector<internal::SecureEnclaveKeyAlgorithmResult>
ProbeSecureEnclaveMldsaKeysMac();

}  // namespace crypto::apple

#endif  // CRYPTO_APPLE_SECURE_ENCLAVE_MLDSA_PROBE_H_
