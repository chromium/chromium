// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/webid/delegation/jwt_signer.h"

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/base64url.h"
#include "base/check_op.h"
#include "base/containers/span.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "content/browser/webid/delegation/sd_jwt.h"
#include "crypto/ecdsa_utils.h"
#include "crypto/keypair.h"
#include "crypto/sign.h"

namespace content::sdjwt {

namespace {

constexpr size_t kP256CoordSize = 32;
constexpr size_t kEd25519KeySize = 32;

std::optional<std::vector<uint8_t>> SignJwtEs256(
    crypto::keypair::PrivateKey private_key,
    const std::string_view& message) {
  // The signature unpacking step won't work if the key uses a curve other than
  // P-256.
  if (!private_key.IsEcP256()) {
    return std::nullopt;
  }

  const auto sig = crypto::sign::Sign(crypto::sign::SignatureKind::ECDSA_SHA256,
                                      private_key, base::as_byte_span(message));

  // TODO(crbug.com/380367784): should we move this call into the caller so that
  // we can generalize signing between ES256, RS256 and ED?
  return crypto::ConvertEcdsaDerSignatureToRaw(
      crypto::keypair::PublicKey::FromPrivateKey(private_key), sig);
}

std::optional<std::vector<uint8_t>> SignJwtRs256(
    crypto::keypair::PrivateKey private_key,
    const std::string_view& message) {
  if (!private_key.IsRsa()) {
    return std::nullopt;
  }

  return crypto::sign::Sign(crypto::sign::SignatureKind::RSA_PKCS1_SHA256,
                            private_key, base::as_byte_span(message));
}

std::optional<std::vector<uint8_t>> SignJwtEdDsa(
    crypto::keypair::PrivateKey private_key,
    const std::string_view& message) {
  if (!private_key.IsEd25519()) {
    return std::nullopt;
  }
  std::vector<uint8_t> sig =
      crypto::sign::Sign(crypto::sign::SignatureKind::ED25519, private_key,
                         base::as_byte_span(message));
  return sig;
}

std::optional<std::vector<uint8_t>> SignJwtMldsa(
    crypto::sign::SignatureKind kind,
    crypto::keypair::PrivateKey private_key,
    const std::string_view& message) {
  const bool key_matches = (kind == crypto::sign::SignatureKind::MLDSA_44 &&
                            private_key.IsMldsa44()) ||
                           (kind == crypto::sign::SignatureKind::MLDSA_65 &&
                            private_key.IsMldsa65()) ||
                           (kind == crypto::sign::SignatureKind::MLDSA_87 &&
                            private_key.IsMldsa87());
  if (!key_matches) {
    return std::nullopt;
  }
  return crypto::sign::Sign(kind, private_key, base::as_byte_span(message));
}

std::optional<Jwk> ExportPublicKeyEs256(
    const crypto::keypair::PrivateKey& private_key) {
  // Uncompressed X9.62 P-256 point format is 0x04 || x (32B) || y (32B), where
  // x and y are fixed-width big-endian coordinates as required by RFC 7518
  // Section 6.2.1.
  std::vector<uint8_t> uncompressed = private_key.ToUncompressedX962Point();
  CHECK_EQ(uncompressed.size(), 1 + 2 * kP256CoordSize);
  CHECK_EQ(uncompressed[0], 0x04u);
  auto [x, y] = base::span(uncompressed)
                    .subspan<1, 2 * kP256CoordSize>()
                    .split_at<kP256CoordSize>();

  Jwk jwk;
  jwk.kty = "EC";
  jwk.crv = "P-256";
  jwk.alg = "ES256";
  jwk.x = base::Base64UrlEncode(x, base::Base64UrlEncodePolicy::OMIT_PADDING);
  jwk.y = base::Base64UrlEncode(y, base::Base64UrlEncodePolicy::OMIT_PADDING);
  return jwk;
}

std::optional<Jwk> ExportPublicKeyRsa256(
    const crypto::keypair::PrivateKey& private_key) {
  crypto::keypair::PublicKey public_key =
      crypto::keypair::PublicKey::FromPrivateKey(private_key);

  Jwk jwk;
  jwk.kty = "RSA";
  jwk.alg = "RS256";
  jwk.n = base::Base64UrlEncode(public_key.GetRsaModulus(),
                                base::Base64UrlEncodePolicy::OMIT_PADDING);
  jwk.e = base::Base64UrlEncode(public_key.GetRsaExponent(),
                                base::Base64UrlEncodePolicy::OMIT_PADDING);
  return jwk;
}

std::optional<Jwk> ExportPublicKeyEdDsa(
    const crypto::keypair::PrivateKey& private_key) {
  Jwk jwk;

  jwk.kty = "OKP";
  jwk.crv = "Ed25519";
  // RFC 9864 deprecated the polymorphic "EdDSA" in favour of naming the curve.
  jwk.alg = "Ed25519";

  std::array<uint8_t, kEd25519KeySize> public_key_raw =
      private_key.ToEd25519PublicKey();

  jwk.x = base::Base64UrlEncode(public_key_raw,
                                base::Base64UrlEncodePolicy::OMIT_PADDING);

  return jwk;
}

std::optional<Jwk> ExportPublicKeyMldsa(
    std::string_view alg,
    base::span<const uint8_t> public_key_raw) {
  Jwk jwk;
  jwk.kty = "AKP";
  jwk.alg = std::string(alg);
  jwk.pub = base::Base64UrlEncode(public_key_raw,
                                  base::Base64UrlEncodePolicy::OMIT_PADDING);
  return jwk;
}

}  // namespace

std::optional<Jwk> ExportPublicKey(
    const crypto::keypair::PrivateKey& private_key) {
  if (private_key.IsEcP256()) {
    return ExportPublicKeyEs256(private_key);
  } else if (private_key.IsRsa()) {
    return ExportPublicKeyRsa256(private_key);
  } else if (private_key.IsEd25519()) {
    return ExportPublicKeyEdDsa(private_key);
  } else if (private_key.IsMldsa44()) {
    return ExportPublicKeyMldsa("ML-DSA-44", private_key.ToMldsa44PublicKey());
  } else if (private_key.IsMldsa65()) {
    return ExportPublicKeyMldsa("ML-DSA-65", private_key.ToMldsa65PublicKey());
  } else if (private_key.IsMldsa87()) {
    return ExportPublicKeyMldsa("ML-DSA-87", private_key.ToMldsa87PublicKey());
  }
  return std::nullopt;
}

Signer CreateJwtSigner(crypto::keypair::PrivateKey private_key) {
  if (private_key.IsEcP256()) {
    return base::BindOnce(&SignJwtEs256, std::move(private_key));
  } else if (private_key.IsRsa()) {
    return base::BindOnce(&SignJwtRs256, std::move(private_key));
  } else if (private_key.IsEd25519()) {
    return base::BindOnce(&SignJwtEdDsa, std::move(private_key));
  } else if (private_key.IsMldsa44()) {
    return base::BindOnce(&SignJwtMldsa, crypto::sign::SignatureKind::MLDSA_44,
                          std::move(private_key));
  } else if (private_key.IsMldsa65()) {
    return base::BindOnce(&SignJwtMldsa, crypto::sign::SignatureKind::MLDSA_65,
                          std::move(private_key));
  } else if (private_key.IsMldsa87()) {
    return base::BindOnce(&SignJwtMldsa, crypto::sign::SignatureKind::MLDSA_87,
                          std::move(private_key));
  }
  return base::BindOnce(
      [](const std::string_view&) -> std::optional<std::vector<uint8_t>> {
        return std::nullopt;
      });
}

std::optional<crypto::keypair::PublicKey> ImportPublicKey(const Jwk& jwk) {
  if (jwk.kty == "OKP" && jwk.crv == "Ed25519") {
    std::optional<std::vector<uint8_t>> x_bytes = base::Base64UrlDecode(
        jwk.x, base::Base64UrlDecodePolicy::IGNORE_PADDING);
    if (!x_bytes || x_bytes->size() != kEd25519KeySize) {
      return std::nullopt;
    }
    return crypto::keypair::PublicKey::FromEd25519PublicKey(
        base::span(*x_bytes).first<kEd25519KeySize>());
  } else if (jwk.kty == "EC" && jwk.crv == "P-256") {
    std::optional<std::vector<uint8_t>> x_bytes = base::Base64UrlDecode(
        jwk.x, base::Base64UrlDecodePolicy::IGNORE_PADDING);
    std::optional<std::vector<uint8_t>> y_bytes = base::Base64UrlDecode(
        jwk.y, base::Base64UrlDecodePolicy::IGNORE_PADDING);
    if (!x_bytes || !y_bytes || x_bytes->size() != kP256CoordSize ||
        y_bytes->size() != kP256CoordSize) {
      return std::nullopt;
    }
    std::array<uint8_t, 1 + 2 * kP256CoordSize> point;
    point[0] = 0x04;
    auto [x_dest, y_dest] = base::span(point)
                                .subspan<1, 2 * kP256CoordSize>()
                                .split_at<kP256CoordSize>();
    x_dest.copy_from(*x_bytes);
    y_dest.copy_from(*y_bytes);

    return crypto::keypair::PublicKey::FromEcP256Point(point);
  } else if (jwk.kty == "RSA") {
    std::optional<std::vector<uint8_t>> n_bytes = base::Base64UrlDecode(
        jwk.n, base::Base64UrlDecodePolicy::IGNORE_PADDING);
    std::optional<std::vector<uint8_t>> e_bytes = base::Base64UrlDecode(
        jwk.e, base::Base64UrlDecodePolicy::IGNORE_PADDING);
    if (!n_bytes || !e_bytes) {
      return std::nullopt;
    }
    return crypto::keypair::PublicKey::FromRsaPublicKeyComponents(*n_bytes,
                                                                  *e_bytes);
  } else if (jwk.kty == "AKP") {
    std::optional<std::vector<uint8_t>> pub_bytes = base::Base64UrlDecode(
        jwk.pub, base::Base64UrlDecodePolicy::IGNORE_PADDING);
    if (!pub_bytes) {
      return std::nullopt;
    }
    if (jwk.alg == "ML-DSA-44") {
      return crypto::keypair::PublicKey::FromMldsa44PublicKey(*pub_bytes);
    } else if (jwk.alg == "ML-DSA-65") {
      return crypto::keypair::PublicKey::FromMldsa65PublicKey(*pub_bytes);
    } else if (jwk.alg == "ML-DSA-87") {
      return crypto::keypair::PublicKey::FromMldsa87PublicKey(*pub_bytes);
    }
  }

  return std::nullopt;
}

bool VerifyJwt(const Jwk& jwk,
               const Header& header,
               const std::string_view& data,
               base::span<const uint8_t> signature) {
  auto public_key = ImportPublicKey(jwk);
  if (!public_key) {
    return false;
  }

  // `header.alg` has to name the algorithm implied by the key's `kty`/`crv`,
  // and is checked here rather than taken from `Jwk::alg`, which a key parsed
  // off the network may omit or disagree with.
  //
  // TODO(crbug.com/561405995): drop "EdDSA" once no deployed issuer sends it.
  // RFC 9864 deprecated it in favour of the fully-specified "Ed25519"; it is
  // accepted here only so the browser keeps working with issuers that have not
  // migrated yet. Nothing emits it.
  crypto::sign::SignatureKind kind;
  if (jwk.kty == "OKP" && jwk.crv == "Ed25519" &&
      (header.alg == "Ed25519" || header.alg == "EdDSA")) {
    kind = crypto::sign::SignatureKind::ED25519;
  } else if (jwk.kty == "EC" && jwk.crv == "P-256" && header.alg == "ES256") {
    kind = crypto::sign::SignatureKind::ECDSA_SHA256;
  } else if (jwk.kty == "RSA" && header.alg == "RS256") {
    kind = crypto::sign::SignatureKind::RSA_PKCS1_SHA256;
  } else if (jwk.kty == "AKP" && jwk.alg == "ML-DSA-44" &&
             header.alg == "ML-DSA-44") {
    kind = crypto::sign::SignatureKind::MLDSA_44;
  } else if (jwk.kty == "AKP" && jwk.alg == "ML-DSA-65" &&
             header.alg == "ML-DSA-65") {
    kind = crypto::sign::SignatureKind::MLDSA_65;
  } else if (jwk.kty == "AKP" && jwk.alg == "ML-DSA-87" &&
             header.alg == "ML-DSA-87") {
    kind = crypto::sign::SignatureKind::MLDSA_87;
  } else {
    return false;
  }

  if (kind != crypto::sign::SignatureKind::ECDSA_SHA256) {
    return crypto::sign::Verify(kind, *public_key, base::as_byte_span(data),
                                signature);
  }

  // ES256 JWS signatures use the raw IEEE P1363 format (concatenated r || s),
  // whereas crypto::sign::Verify expects a DER-encoded ECDSA-Sig-Value.
  std::optional<std::vector<uint8_t>> der_signature =
      crypto::ConvertEcdsaRawSignatureToDer(*public_key, signature);
  if (!der_signature) {
    return false;
  }
  return crypto::sign::Verify(kind, *public_key, base::as_byte_span(data),
                              *der_signature);
}

Verifier CreateJwtVerifier(const Jwk& jwk, const Header& header) {
  return base::BindOnce(&VerifyJwt, jwk, header);
}

}  // namespace content::sdjwt
