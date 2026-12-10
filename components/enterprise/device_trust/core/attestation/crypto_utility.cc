// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/enterprise/device_trust/core/attestation/crypto_utility.h"

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "base/containers/span.h"
#include "base/logging.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_view_util.h"
#include "crypto/encrypt.h"
#include "crypto/keypair.h"

namespace enterprise_connectors {

namespace CryptoUtility {

namespace {

constexpr std::array<uint8_t, 3> kWellKnownExponent = {0x01, 0x00, 0x01};

}  // namespace

std::optional<crypto::keypair::PublicKey> GetRSA(
    const std::string& public_key_modulus_hex) {
  std::vector<uint8_t> n_bytes;
  if (!base::HexStringToBytes(public_key_modulus_hex, &n_bytes)) {
    LOG(ERROR) << __func__ << ": Failed to decode modulus hex.";
    return std::nullopt;
  }
  auto key = crypto::keypair::PublicKey::FromRsaPublicKeyComponents(
      n_bytes, kWellKnownExponent);
  if (!key) {
    LOG(ERROR) << __func__ << ": Failed to import RSA public key.";
    return std::nullopt;
  }
  return key;
}

bool WrapKeyOAEP(base::span<const uint8_t> key,
                 const crypto::keypair::PublicKey& wrapping_key,
                 const std::string& wrapping_key_id,
                 EncryptedData* output) {
  if (!wrapping_key.IsRsa() ||
      key.size() > crypto::encrypt::GetMaxPlaintextSize(
                       crypto::encrypt::RSA_OAEP_SHA1, wrapping_key)) {
    LOG(ERROR) << "Invalid wrapping key or key too large for RSA-OAEP.";
    return false;
  }
  std::vector<uint8_t> encrypted_key = crypto::encrypt::Encrypt(
      crypto::encrypt::RSA_OAEP_SHA1, wrapping_key, key);
  output->set_wrapped_key(base::as_string_view(encrypted_key));
  output->set_wrapping_key_id(wrapping_key_id);
  return true;
}

}  // namespace CryptoUtility

}  // namespace enterprise_connectors
