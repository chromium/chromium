// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "net/device_bound_sessions/jwk_utils.h"

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "base/base64url.h"
#include "base/check_op.h"
#include "base/containers/span.h"
#include "base/json/json_writer.h"
#include "base/types/optional_util.h"
#include "base/values.h"
#include "components/unexportable_keys/unexportable_key_service.h"
#include "crypto/hash.h"
#include "crypto/keypair.h"

namespace net::device_bound_sessions {

namespace {
// The format of JSON Web Key (JWK) is specified in the section 4 of RFC 7517:
// https://www.ietf.org/rfc/rfc7517.html#section-4
//
// The parameters of a particular key type are specified by the JWA spec:
// https://www.ietf.org/rfc/rfc7518.html#section-6
constexpr char kKeyTypeParam[] = "kty";
constexpr char kEcKeyType[] = "EC";
constexpr char kEcCurve[] = "crv";
constexpr char kEcCoordinateX[] = "x";
constexpr char kEcCoordinateY[] = "y";
constexpr char kRsaKeyType[] = "RSA";
constexpr char kRsaModulus[] = "n";
constexpr char kRsaExponent[] = "e";

// An X9.62 uncompressed point is 0x04 || x || y, with both coordinates padded
// to the length of a field element of the curve.
constexpr uint8_t kX962UncompressedPrefix = 0x04;

// Returns the JWK "crv" value (RFC 7518, Section 6.2.1.1) for the curve of
// `key`, or `std::nullopt` if `key` is not an EC key on a supported curve.
// Supporting another curve only takes another line here.
std::optional<std::string_view> GetEcCurveName(
    const crypto::keypair::PublicKey& key) {
  if (key.IsEcP256()) {
    return "P-256";
  }
  if (key.IsEcP384()) {
    return "P-384";
  }
  return std::nullopt;
}

std::string Base64UrlEncode(base::span<const uint8_t> input) {
  return base::Base64UrlEncode(input,
                               base::Base64UrlEncodePolicy::OMIT_PADDING);
}

}  // namespace

std::optional<base::DictValue> CreateJwk(
    const crypto::keypair::PublicKey& key) {
  if (std::optional<std::string_view> curve = GetEcCurveName(key)) {
    const std::vector<uint8_t> point = key.ToUncompressedX962Point();
    CHECK_EQ(point.size() % 2, 1u);
    CHECK_EQ(point.front(), kX962UncompressedPrefix);
    auto [x, y] = base::span(point).subspan(1u).split_at(point.size() / 2);
    return base::DictValue()
        .Set(kKeyTypeParam, kEcKeyType)
        .Set(kEcCurve, *curve)
        .Set(kEcCoordinateX, Base64UrlEncode(x))
        .Set(kEcCoordinateY, Base64UrlEncode(y));
  }

  if (key.IsRsa()) {
    return base::DictValue()
        .Set(kKeyTypeParam, kRsaKeyType)
        .Set(kRsaModulus, Base64UrlEncode(key.GetRsaModulus()))
        .Set(kRsaExponent, Base64UrlEncode(key.GetRsaExponent()));
  }

  return std::nullopt;
}

std::optional<std::string> CreateJwkThumbprint(
    const crypto::keypair::PublicKey& key) {
  // `CreateJwk()` only supports EC P-256, EC P-384 and RSA keys, and
  // populates exclusively the required members from RFC 7638 Section 3.2.
  // `base::DictValue` stores keys in lexicographical order and
  // `base::WriteJson()` produces compact JSON with no whitespace, matching
  // the canonical representation required by RFC 7638 Section 3.1.
  return CreateJwk(key)
      .and_then([](const base::DictValue& jwk) { return base::WriteJson(jwk); })
      .transform([](std::string_view canonical_jwk) {
        return Base64UrlEncode(crypto::hash::Sha256(canonical_jwk));
      });
}

std::optional<std::string> GetJwkThumbprint(
    const unexportable_keys::UnexportableKeyService& key_service,
    unexportable_keys::UnexportableSigningKeyId key_id) {
  return base::OptionalFromExpected(key_service.GetSubjectPublicKeyInfo(key_id))
      .and_then([](base::span<const uint8_t> spki) {
        return crypto::keypair::PublicKey::FromSubjectPublicKeyInfo(spki);
      })
      .and_then(CreateJwkThumbprint);
}

}  // namespace net::device_bound_sessions
