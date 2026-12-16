// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "crypto/apple/secure_enclave_mldsa_probe.h"

#import <Foundation/Foundation.h>

#include <array>
#include <cstdint>
#include <optional>

#include "base/apple/foundation_util.h"
#include "base/containers/span.h"
#include "base/timer/elapsed_timer.h"
#include "crypto/keypair.h"
#include "crypto/secure_enclave_mldsa_swift.h"
#include "crypto/sign.h"

namespace crypto::apple {

namespace {

using internal::KeyAlgorithm;
using internal::SecureEnclaveKeyAlgorithmResult;

// Verifies `signature` over `message` with BoringSSL. `algorithm` must be
// ML-DSA-65 or ML-DSA-87 and `public_key` its raw FIPS 204 encoding.
bool VerifySignature(KeyAlgorithm algorithm,
                     NSData* public_key,
                     base::span<const uint8_t> message,
                     NSData* signature) {
  const bool is_mldsa65 = algorithm == KeyAlgorithm::kMldsa65;
  base::span<const uint8_t> public_key_bytes =
      base::apple::NSDataToSpan(public_key);
  std::optional<keypair::PublicKey> key =
      is_mldsa65 ? keypair::PublicKey::FromMldsa65PublicKey(public_key_bytes)
                 : keypair::PublicKey::FromMldsa87PublicKey(public_key_bytes);
  return key && sign::Verify(is_mldsa65 ? sign::MLDSA_65 : sign::MLDSA_87, *key,
                             message, base::apple::NSDataToSpan(signature));
}

API_AVAILABLE(macos(26.0))
SecureEnclaveKeyAlgorithmResult ProbeAlgorithm(KeyAlgorithm algorithm) {
  SecureEnclaveKeyAlgorithmResult result{.algorithm = algorithm};
  @autoreleasepool {
    base::ElapsedTimer new_key_timer;
    CRSecureEnclaveMLDSAKey* key =
        algorithm == KeyAlgorithm::kMldsa65
            ? [CRSecureEnclaveMLDSAKey generateMLDSA65AndReturnError:nil]
            : [CRSecureEnclaveMLDSAKey generateMLDSA87AndReturnError:nil];
    result.new_key_creation = {.success = key != nil,
                               .duration = new_key_timer.Elapsed()};
    if (!key) {
      return result;
    }

    static constexpr auto kMessage = std::to_array<uint8_t>({1, 2, 3, 4});
    NSData* message = [NSData dataWithBytes:kMessage.data()
                                     length:kMessage.size()];
    base::ElapsedTimer signing_timer;
    NSData* signature = [key signData:message error:nil];
    const base::TimeDelta signing_duration = signing_timer.Elapsed();
    result.message_signing = {
        .success = signature &&
                   VerifySignature(algorithm, key.publicKeyRawRepresentation,
                                   kMessage, signature),
        .duration = signing_duration,
    };
  }
  return result;
}

}  // namespace

std::vector<SecureEnclaveKeyAlgorithmResult> ProbeSecureEnclaveMldsaKeysMac() {
  if (@available(macOS 26.0, *)) {
    if (CRSecureEnclaveMLDSAKey.isSecureEnclaveAvailable) {
      return {ProbeAlgorithm(KeyAlgorithm::kMldsa65),
              ProbeAlgorithm(KeyAlgorithm::kMldsa87)};
    }
  }
  return {};
}

}  // namespace crypto::apple
