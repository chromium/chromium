// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/push_messaging/web_push_auth_key.h"

#include <stdint.h>

#include <array>
#include <optional>
#include <utility>
#include <vector>

#include "base/check.h"
#include "base/check_op.h"
#include "base/containers/extend.h"
#include "base/containers/span.h"
#include "base/feature_list.h"
#include "components/push_messaging/push_messaging_features.h"
#include "crypto/keypair.h"
#include "crypto/sign.h"

namespace push_messaging {

// static
WebPushAuthKey WebPushAuthKey::Generate() {
  CHECK(base::FeatureList::IsEnabled(features::kPushMessagingWebPushPQC));
  return WebPushAuthKey(crypto::keypair::PrivateKey::GenerateMldsa44());
}

// static
std::optional<WebPushAuthKey> WebPushAuthKey::FromSeed(
    base::span<const uint8_t> seed) {
  std::optional<base::span<const uint8_t, kSeedSize>> fixed_seed =
      seed.to_fixed_extent<kSeedSize>();
  if (!fixed_seed) {
    return std::nullopt;
  }
  return WebPushAuthKey(
      crypto::keypair::PrivateKey::FromMldsa44PrivateKey(*fixed_seed));
}

WebPushAuthKey::WebPushAuthKey(crypto::keypair::PrivateKey key)
    : key_(std::move(key)) {
  CHECK(key_.IsMldsa44());
}

WebPushAuthKey::WebPushAuthKey(WebPushAuthKey&&) noexcept = default;
WebPushAuthKey& WebPushAuthKey::operator=(WebPushAuthKey&&) noexcept = default;
WebPushAuthKey::~WebPushAuthKey() = default;

std::array<uint8_t, WebPushAuthKey::kSeedSize> WebPushAuthKey::ToSeed() const {
  return key_.ToMldsa44PrivateKey();
}

std::vector<uint8_t> WebPushAuthKey::GetRawPublicKey() const {
  std::vector<uint8_t> public_key = key_.ToMldsa44PublicKey();
  CHECK_EQ(public_key.size(), kPublicKeySize);
  return public_key;
}

std::optional<std::vector<uint8_t>> WebPushAuthKey::Sign(
    base::span<const uint8_t> serialized_auth_payload) const {
  if (serialized_auth_payload.empty() ||
      serialized_auth_payload.size() > kMaxAuthPayloadSize) {
    return std::nullopt;
  }
  // The signing prefix is this string and its terminating 0x00 byte. It must
  // match `SigningPrefix` in the Web Push subscription service.
  static constexpr char kSigningPrefix[] = "chrome-webpush-auth-v1";
  static_assert(sizeof(kSigningPrefix) == 23);

  const base::span<const uint8_t> prefix =
      base::byte_span_with_nul_from_cstring(kSigningPrefix);
  std::vector<uint8_t> signed_data;
  signed_data.reserve(prefix.size() + serialized_auth_payload.size());
  base::Extend(signed_data, prefix);
  base::Extend(signed_data, serialized_auth_payload);

  // `crypto::sign` uses pure ML-DSA-44 with an empty context.
  std::vector<uint8_t> signature =
      crypto::sign::Sign(crypto::sign::MLDSA_44, key_, signed_data);
  CHECK_EQ(signature.size(), kSignatureSize);
  return signature;
}

}  // namespace push_messaging
