// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_PUSH_MESSAGING_WEB_PUSH_AUTH_KEY_H_
#define COMPONENTS_PUSH_MESSAGING_WEB_PUSH_AUTH_KEY_H_

#include <stddef.h>
#include <stdint.h>

#include <array>
#include <optional>
#include <vector>

#include "base/containers/span.h"
#include "crypto/keypair.h"

namespace push_messaging {

// An ML-DSA-44 (FIPS 204) key that authenticates requests to the Web Push
// subscription service (go/wps-auth). The service stores the raw public key
// with the subscription. Later requests for that subscription, such as delete
// and key rotation, carry a serialized `AuthPayload` and its signature.
//
// The signed bytes are "chrome-webpush-auth-v1", one 0x00 byte, and then the
// serialized `AuthPayload`. The prefix is not sent. The signature uses pure
// ML-DSA-44 with an empty context.
class WebPushAuthKey {
 public:
  // The size of the ML-DSA-44 private key seed.
  static constexpr size_t kSeedSize = 32;

  // The size of a raw ML-DSA-44 public key.
  static constexpr size_t kPublicKeySize = 1312;

  // The size of an ML-DSA-44 signature.
  static constexpr size_t kSignatureSize = 2420;

  // The maximum size of a serialized `AuthPayload` that the service accepts.
  // The signing prefix is not included.
  static constexpr size_t kMaxAuthPayloadSize = 4096;

  // Returns a new random key. `features::kPushMessagingWebPushPQC` must be
  // enabled.
  static WebPushAuthKey Generate();

  // Returns the key for `seed`, or `std::nullopt` if `seed` does not have
  // `kSeedSize` bytes.
  static std::optional<WebPushAuthKey> FromSeed(base::span<const uint8_t> seed);

  WebPushAuthKey(const WebPushAuthKey&) = delete;
  WebPushAuthKey& operator=(const WebPushAuthKey&) = delete;
  WebPushAuthKey(WebPushAuthKey&&) noexcept;
  WebPushAuthKey& operator=(WebPushAuthKey&&) noexcept;
  ~WebPushAuthKey();

  // Returns the seed to store. `FromSeed()` creates the same key from it. The
  // seed is the private key. Do not log it or send it.
  std::array<uint8_t, kSeedSize> ToSeed() const;

  // Returns the raw public key (`kPublicKeySize` bytes, not SPKI).
  std::vector<uint8_t> GetRawPublicKey() const;

  // Returns the signature of `serialized_auth_payload` with the signing prefix.
  // Returns `std::nullopt` if `serialized_auth_payload` is empty or larger than
  // `kMaxAuthPayloadSize`.
  std::optional<std::vector<uint8_t>> Sign(
      base::span<const uint8_t> serialized_auth_payload) const;

 private:
  explicit WebPushAuthKey(crypto::keypair::PrivateKey key);

  crypto::keypair::PrivateKey key_;
};

}  // namespace push_messaging

#endif  // COMPONENTS_PUSH_MESSAGING_WEB_PUSH_AUTH_KEY_H_
