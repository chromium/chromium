// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "device/fido/cose_algorithm_inference.h"

#include <cstddef>
#include <cstdint>
#include <optional>

#include "base/containers/span.h"
#include "device/fido/public/fido_constants.h"
#include "third_party/boringssl/src/include/openssl/curve25519.h"
#include "third_party/boringssl/src/include/openssl/mldsa.h"

namespace device {

namespace {

// DER-encoded ECDSA signature bounds (SEQUENCE { r INTEGER, s INTEGER }).
// The upper bound is exact; the lower bound allows several leading zero bytes
// while keeping the curve ranges disjoint.
constexpr size_t kEs256MinSignatureBytes = 65;
constexpr size_t kEs256MaxSignatureBytes = 72;
constexpr size_t kEs384MinSignatureBytes = 96;
constexpr size_t kEs384MaxSignatureBytes = 104;
constexpr size_t kEs512MinSignatureBytes = 131;
constexpr size_t kEs512MaxSignatureBytes = 139;

// Raw RSA signature sizes corresponding to 2048-, 3072-, and 4096-bit moduli.
constexpr size_t kRsa2048SignatureBytes = 256;
constexpr size_t kRsa3072SignatureBytes = 384;
constexpr size_t kRsa4096SignatureBytes = 512;

}  // namespace

std::optional<CoseAlgorithmIdentifier> InferCoseAlgorithmFromSignature(
    base::span<const uint8_t> signature) {
  const size_t size = signature.size();

  if (size == ED25519_SIGNATURE_LEN) {
    return CoseAlgorithmIdentifier::kEdDSA;
  }
  if (size >= kEs256MinSignatureBytes && size <= kEs256MaxSignatureBytes) {
    return CoseAlgorithmIdentifier::kEs256;
  }
  if (size >= kEs384MinSignatureBytes && size <= kEs384MaxSignatureBytes) {
    return CoseAlgorithmIdentifier::kEs384;
  }
  if (size >= kEs512MinSignatureBytes && size <= kEs512MaxSignatureBytes) {
    return CoseAlgorithmIdentifier::kEs512;
  }
  if (size == kRsa2048SignatureBytes || size == kRsa3072SignatureBytes ||
      size == kRsa4096SignatureBytes) {
    return CoseAlgorithmIdentifier::kRs256;
  }
  if (size == MLDSA44_SIGNATURE_BYTES) {
    return CoseAlgorithmIdentifier::kMlDsa44;
  }
  if (size == MLDSA65_SIGNATURE_BYTES) {
    return CoseAlgorithmIdentifier::kMlDsa65;
  }
  if (size == MLDSA87_SIGNATURE_BYTES) {
    return CoseAlgorithmIdentifier::kMlDsa87;
  }

  return std::nullopt;
}

}  // namespace device
