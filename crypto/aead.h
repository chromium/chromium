// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CRYPTO_AEAD_H_
#define CRYPTO_AEAD_H_

#include <stddef.h>
#include <stdint.h>

#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "base/containers/span.h"
#include "crypto/crypto_export.h"
#include "third_party/boringssl/src/include/openssl/aead.h"

namespace crypto {

namespace aead {

enum Algorithm {
  AES_128_CTR_HMAC_SHA256,
  AES_128_GCM,
  AES_256_GCM,
  AES_256_GCM_SIV,
  CHACHA20_POLY1305
};

CRYPTO_EXPORT size_t KeySizeFor(Algorithm algorithm);
CRYPTO_EXPORT size_t NonceSizeFor(Algorithm algorithm);

// One-shot AEAD interfaces. These are a more convenient if you only need to do
// a single AEAD operation with a given key; if you want to do more than one,
// you should prefer the Aead class below, since it saves doing repeated setup
// work. Both functions CHECK that `key` and `nonce` have the exact sizes
// required by `algorithm` (see KeySizeFor() and NonceSizeFor()). Open()
// signals invalid ciphertext by returning std::nullopt.
CRYPTO_EXPORT std::vector<uint8_t> Seal(
    Algorithm algorithm,
    base::span<const uint8_t> key,
    base::span<const uint8_t> plaintext,
    base::span<const uint8_t> nonce,
    base::span<const uint8_t> associated_data);
CRYPTO_EXPORT std::optional<std::vector<uint8_t>> Open(
    Algorithm algorithm,
    base::span<const uint8_t> key,
    base::span<const uint8_t> ciphertext,
    base::span<const uint8_t> nonce,
    base::span<const uint8_t> associated_data);

}  // namespace aead

// This class caches the setup work of creating an AEAD context, so you can
// reuse that context between Seal() and Open() calls. It does *not* maintain
// any sort of internal counter or ensure that IVs are unique between calls;
// you are responsible for that.
//
// Note that there are two versions of most methods: an historical version
// based around |std::string_view| and a more modern version that takes
// |base::span|. Prefer the latter in new code.
class CRYPTO_EXPORT Aead {
 public:
  // These allow older client code that assumed the members of this enum were
  // part of this class to continue working as before.
  using AeadAlgorithm = aead::Algorithm;
  static constexpr auto AES_128_CTR_HMAC_SHA256 = aead::AES_128_CTR_HMAC_SHA256;
  static constexpr auto AES_256_GCM = aead::AES_256_GCM;
  static constexpr auto AES_256_GCM_SIV = aead::AES_256_GCM_SIV;
  static constexpr auto CHACHA20_POLY1305 = aead::CHACHA20_POLY1305;

  // Constructs an AEAD context for `algorithm` with `key`. CHECKs that `key`
  // has size KeySizeFor(algorithm).
  Aead(AeadAlgorithm algorithm, base::span<const uint8_t> key);

  Aead(const Aead&) = delete;
  Aead& operator=(const Aead&) = delete;
  ~Aead();

  // Encrypts `plaintext` with `nonce` and `additional_data`. CHECKs that
  // `nonce` has size NonceLength(). In the legacy string_view overload,
  // `ciphertext` must be non-null, is overwritten on success (returning true),
  // and is cleared on failure (returning false).
  std::vector<uint8_t> Seal(base::span<const uint8_t> plaintext,
                            base::span<const uint8_t> nonce,
                            base::span<const uint8_t> additional_data) const;
  bool Seal(std::string_view plaintext,
            std::string_view nonce,
            std::string_view additional_data,
            std::string* ciphertext) const;

  // Decrypts and authenticates `ciphertext` with `nonce` and
  // `additional_data`. CHECKs that `nonce` has size NonceLength(). Returns
  // std::nullopt / false if authentication fails. In the legacy string_view
  // overload, `plaintext` must be non-null, is overwritten on success, and is
  // cleared on failure.
  std::optional<std::vector<uint8_t>> Open(
      base::span<const uint8_t> ciphertext,
      base::span<const uint8_t> nonce,
      base::span<const uint8_t> additional_data) const;
  bool Open(std::string_view ciphertext,
            std::string_view nonce,
            std::string_view additional_data,
            std::string* plaintext) const;

  size_t KeyLength() const;

  size_t NonceLength() const;

 private:
  std::optional<size_t> Seal(base::span<const uint8_t> plaintext,
                             base::span<const uint8_t> nonce,
                             base::span<const uint8_t> additional_data,
                             base::span<uint8_t> out) const;

  std::optional<size_t> Open(base::span<const uint8_t> ciphertext,
                             base::span<const uint8_t> nonce,
                             base::span<const uint8_t> additional_data,
                             base::span<uint8_t> out) const;

  bssl::ScopedEVP_AEAD_CTX ctx_;

  // Retained until the key-size CHECK in the constructor becomes fatal in M164
  // so KeyLength() and NonceLength() remain safe on an uninitialized `ctx_`.
  // TODO(https://crbug.com/475891208): Remove this and the uninitialized `ctx_`
  // guards in aead.cc once M164 is reached.
  AeadAlgorithm algorithm_;
};

}  // namespace crypto

#endif  // CRYPTO_AEAD_H_
