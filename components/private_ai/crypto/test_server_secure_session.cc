// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/private_ai/crypto/test_server_secure_session.h"

#include <array>
#include <memory>
#include <optional>
#include <vector>

#include "base/containers/span.h"
#include "components/private_ai/crypto/constants.h"
#include "components/private_ai/crypto/crypter.h"
#include "components/private_ai/crypto/noise.h"
#include "components/private_ai/crypto/secure_session_impl.h"
#include "crypto/kex.h"
#include "crypto/keypair.h"

namespace private_ai {

TestServerSecureSession::TestServerSecureSession() {
  // Initialize server Noise state for NN handshake.
  noise_.Init(Noise::HandshakeType::kNN);
  uint8_t prologue[1] = {0};
  noise_.MixHash(prologue);
}

TestServerSecureSession::~TestServerSecureSession() = default;

std::optional<HandshakeMessage> TestServerSecureSession::ProcessHandshake(
    const HandshakeMessage& client_handshake_request,
    const std::vector<uint8_t>& payload) {
  std::optional<crypto::keypair::PublicKey> client_e_key =
      ProcessClientRequest(client_handshake_request);
  if (!client_e_key) {
    return std::nullopt;
  }

  const auto server_e_key = crypto::keypair::PrivateKey::GenerateEcP256();
  return GenerateHandshakeResponse(server_e_key, *client_e_key, payload);
}

std::optional<std::vector<uint8_t>> TestServerSecureSession::Decrypt(
    const std::vector<uint8_t>& input) {
  if (!crypter_) {
    return std::nullopt;
  }
  return crypter_->Decrypt(input);
}

std::optional<std::vector<uint8_t>> TestServerSecureSession::Encrypt(
    const std::vector<uint8_t>& input) {
  if (!crypter_) {
    return std::nullopt;
  }
  return crypter_->Encrypt(input);
}

std::optional<crypto::keypair::PublicKey>
TestServerSecureSession::ProcessClientRequest(const HandshakeMessage& request) {
  noise_.MixHash(request.ephemeral_public_key);
  noise_.MixKey(request.ephemeral_public_key);

  auto decoded_msg = noise_.DecryptAndHash(request.ciphertext);
  if (!decoded_msg.has_value() || !decoded_msg->empty()) {
    return std::nullopt;
  }

  return crypto::keypair::PublicKey::FromEcP256Point(
      request.ephemeral_public_key);
}

HandshakeMessage TestServerSecureSession::GenerateHandshakeResponse(
    const crypto::keypair::PrivateKey& server_e_key,
    const crypto::keypair::PublicKey& client_e_key,
    const std::vector<uint8_t>& payload) {
  std::array<uint8_t, kP256X962Length> server_ephemeral_public_key;
  base::span(server_ephemeral_public_key)
      .copy_from(server_e_key.ToUncompressedX962Point());

  noise_.MixHash(server_ephemeral_public_key);
  noise_.MixKey(server_ephemeral_public_key);

  std::array<uint8_t, 32> shared_key_ee;
  crypto::kex::EcdhP256(client_e_key, server_e_key, shared_key_ee);
  noise_.MixKey(shared_key_ee);

  std::vector<uint8_t> server_ciphertext = noise_.EncryptAndHash(payload);

  auto [server_read_key, server_write_key] = noise_.traffic_keys();
  crypter_ = std::make_unique<Crypter>(server_read_key, server_write_key);

  return HandshakeMessage(std::move(server_ephemeral_public_key),
                          std::move(server_ciphertext));
}

}  // namespace private_ai
