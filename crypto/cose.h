// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CRYPTO_COSE_H_
#define CRYPTO_COSE_H_

#include <vector>

#include "crypto/keypair.h"

namespace crypto {

// Convert a PublicKey in |key| to a COSE_Key structure, returning the
// serialized CBOR bytes. Supported key types: RSA, EC (P-256, P-384),
// Ed25519, and ML-DSA.
std::vector<uint8_t> PublicKeyToCoseKey(const keypair::PublicKey& key);

}  // namespace crypto

#endif  // CRYPTO_COSE_H_
