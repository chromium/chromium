// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/private_ai/crypto/secure_session_impl.h"

#include <stdint.h>

#include <array>
#include <optional>
#include <utility>

#include "base/check.h"
#include "base/containers/span.h"
#include "base/logging.h"
#include "components/private_ai/crypto/constants.h"
#include "components/private_ai/crypto/handshake_message.h"
#include "crypto/kex.h"
#include "crypto/keypair.h"

namespace private_ai {

SecureSessionImpl::SecureSessionImpl() = default;

SecureSessionImpl::~SecureSessionImpl() = default;

HandshakeMessage SecureSessionImpl::GetHandshakeMessage() {
  noise_.emplace();
  noise_->Init(Noise::HandshakeType::kNN);
  uint8_t prologue[1];
  prologue[0] = 0;
  noise_->MixHash(prologue);

  ephemeral_key_ = crypto::keypair::PrivateKey::GenerateEcP256();
  std::array<uint8_t, kP256X962Length> ephemeral_public_key;
  base::span(ephemeral_public_key)
      .copy_from(ephemeral_key_->ToUncompressedX962Point());
  noise_->MixHash(ephemeral_public_key);
  noise_->MixKey(ephemeral_public_key);

  std::vector<uint8_t> ciphertext_request = noise_->EncryptAndHash({});

  return HandshakeMessage(std::move(ephemeral_public_key),
                          std::move(ciphertext_request));
}

bool SecureSessionImpl::ProcessHandshakeResponse(
    const HandshakeMessage& response) {
  if (!noise_) {
    DLOG(ERROR) << "Handshake not initiated.";
    return false;
  }
  CHECK(ephemeral_key_.has_value());

  std::optional<crypto::keypair::PublicKey> peer_key =
      crypto::keypair::PublicKey::FromEcP256Point(
          response.ephemeral_public_key);
  if (!peer_key) {
    DLOG(ERROR) << "Peer's P-256 point not on curve.";
    return false;
  }

  std::array<uint8_t, 32> shared_key_ee;
  crypto::kex::EcdhP256(*peer_key, *ephemeral_key_, shared_key_ee);

  noise_->MixHash(response.ephemeral_public_key);
  noise_->MixKey(response.ephemeral_public_key);
  noise_->MixKey(shared_key_ee);

  auto plaintext = noise_->DecryptAndHash(response.ciphertext);
  if (!plaintext || !plaintext->empty()) {
    DLOG(ERROR) << "Invalid handshake message: " << plaintext.has_value();
    return false;
  }
  auto [write_key, read_key] = noise_->traffic_keys();
  crypter_ = std::make_unique<Crypter>(read_key, write_key);
  noise_.reset();
  ephemeral_key_.reset();

  return true;
}

std::optional<std::vector<uint8_t>> SecureSessionImpl::Encrypt(
    const std::vector<uint8_t>& input) {
  if (!crypter_) {
    DLOG(ERROR) << "Crypter not initialized. Handshake must be completed.";
    return std::nullopt;
  }

  auto output = crypter_->Encrypt(input);
  if (!output) {
    DLOG(ERROR) << "Encryption failed.";
    return std::nullopt;
  }

  return output;
}

std::optional<std::vector<uint8_t>> SecureSessionImpl::Decrypt(
    const std::vector<uint8_t>& input) {
  if (!crypter_) {
    DLOG(ERROR) << "Crypter not initialized. Handshake must be completed.";
    return std::nullopt;
  }
  return crypter_->Decrypt(input);
}

void SecureSessionImpl::set_crypter_for_testing(
    std::unique_ptr<Crypter> crypter) {
  crypter_ = std::move(crypter);
}

}  // namespace private_ai
