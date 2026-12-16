// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "net/device_bound_sessions/session_binding_utils.h"

#include <algorithm>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "base/base64url.h"
#include "base/containers/fixed_flat_map.h"
#include "base/containers/fixed_flat_set.h"
#include "base/containers/map_util.h"
#include "base/containers/span.h"
#include "base/feature_list.h"
#include "base/json/json_writer.h"
#include "base/logging.h"
#include "base/notreached.h"
#include "base/strings/strcat.h"
#include "base/strings/string_view_util.h"
#include "base/time/time.h"
#include "base/types/expected_macros.h"
#include "base/types/optional_util.h"
#include "base/values.h"
#include "crypto/ecdsa_utils.h"
#include "crypto/keypair.h"
#include "crypto/sha2.h"
#include "crypto/sign.h"
#include "net/base/features.h"
#include "net/base/url_util.h"
#include "net/device_bound_sessions/jwk_utils.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace net::device_bound_sessions {

namespace {

// Maps every SignatureKind that has a JOSE "alg" value to that value. Sources:
// the IANA JSON Web Signature and Encryption Algorithms registry
// (https://www.iana.org/assignments/jose/jose.xhtml), RFC 9864 (Ed25519), and
// RFC 9964 (ML-DSA). The SHA-1 kinds are left out on purpose: ECDSA with SHA-1
// has no JOSE name, and "RS1" is prohibited.
constexpr auto kKindToJoseAlgorithm =
    base::MakeFixedFlatMap<crypto::sign::SignatureKind, std::string_view>({
        {crypto::sign::ECDSA_SHA256, "ES256"},
        {crypto::sign::ECDSA_SHA384, "ES384"},
        {crypto::sign::ECDSA_SHA512, "ES512"},
        {crypto::sign::RSA_PKCS1_SHA256, "RS256"},
        {crypto::sign::RSA_PKCS1_SHA384, "RS384"},
        {crypto::sign::RSA_PKCS1_SHA512, "RS512"},
        {crypto::sign::RSA_PSS_SHA256, "PS256"},
        {crypto::sign::RSA_PSS_SHA384, "PS384"},
        {crypto::sign::RSA_PSS_SHA512, "PS512"},
        {crypto::sign::ED25519, "Ed25519"},
        {crypto::sign::MLDSA_44, "ML-DSA-44"},
        {crypto::sign::MLDSA_65, "ML-DSA-65"},
        {crypto::sign::MLDSA_87, "ML-DSA-87"},
    });

std::string Base64UrlEncode(base::span<const uint8_t> data) {
  return base::Base64UrlEncode(data, base::Base64UrlEncodePolicy::OMIT_PADDING);
}

std::string Base64UrlEncode(std::string_view data) {
  return base::Base64UrlEncode(data, base::Base64UrlEncodePolicy::OMIT_PADDING);
}

std::optional<std::string> CombineHeaderAndPayload(
    const base::DictValue& header,
    const base::DictValue& payload) {
  std::optional<std::string> header_serialized = base::WriteJson(header);
  if (!header_serialized) {
    DVLOG(1) << "Unexpected JSONWriter error while serializing a registration "
                "token header";
    return std::nullopt;
  }

  std::optional<std::string> payload_serialized = base::WriteJsonWithOptions(
      payload, base::JSONWriter::OPTIONS_OMIT_DOUBLE_TYPE_PRESERVATION);
  if (!payload_serialized) {
    DVLOG(1) << "Unexpected JSONWriter error while serializing a registration "
                "token payload";
    return std::nullopt;
  }

  return base::StrCat({Base64UrlEncode(*header_serialized), ".",
                       Base64UrlEncode(*payload_serialized)});
}

// Helper function for the shared functionality of refresh and
// registration JWTs.
std::optional<std::string> CreateHeaderAndPayload(
    std::optional<std::string> challenge,
    crypto::sign::SignatureKind algorithm,
    const GURL& destination_url,
    std::optional<base::DictValue> jwk,
    const std::optional<std::string>& authorization) {
  ASSIGN_OR_RETURN(std::string_view alg, ToJoseAlgorithm(algorithm));
  auto header = base::DictValue().Set("alg", alg).Set("typ", "dbsc+jwt");
  if (jwk.has_value()) {
    header.Set("jwk", std::move(*jwk));
  }

  auto payload = base::DictValue();
  if (destination_url.is_valid() &&
      base::FeatureList::IsEnabled(
          features::kDeviceBoundSessionsIncludeAudienceClaim)) {
    payload.Set("aud", GetAudienceUrl(destination_url).spec());
  }
  if (challenge.has_value()) {
    payload.Set("jti", *challenge);
  }
  if (authorization.has_value()) {
    payload.Set("authorization", authorization.value());
  }

  return CombineHeaderAndPayload(header, payload);
}

// Formats a binding statement into a dictionary as defined in
// https://github.com/WICG/dbsc-sso#relying-partys-session-initialization.
base::DictValue CreateBindingStatement(
    const crypto::AttestationStatement& statement) {
  return base::DictValue()
      .Set("stmt", Base64UrlEncode(statement.statement))
      .Set("sig", Base64UrlEncode(statement.signature))
      .Set("sub_key", Base64UrlEncode(statement.subject_key));
}

// Returns the JWK for `spki`, or `std::nullopt` if `spki` is invalid or is
// not a key that `algorithm` signs with. This keeps the JWK in the header
// consistent with its `alg`.
std::optional<base::DictValue> CreateJwkForAlgorithm(
    crypto::sign::SignatureKind algorithm,
    base::span<const uint8_t> spki) {
  ASSIGN_OR_RETURN(crypto::keypair::PublicKey key,
                   crypto::keypair::PublicKey::FromSubjectPublicKeyInfo(spki));
  const bool key_matches_algorithm =
      (algorithm == crypto::sign::ECDSA_SHA256 && key.IsEcP256()) ||
      (algorithm == crypto::sign::ECDSA_SHA384 && key.IsEcP384()) ||
      (algorithm == crypto::sign::RSA_PKCS1_SHA256 && key.IsRsa());
  return key_matches_algorithm ? CreateJwk(key) : std::nullopt;
}

}  // namespace

std::optional<std::string_view> ToJoseAlgorithm(
    crypto::sign::SignatureKind algorithm) {
  return base::OptionalFromPtr(
      base::FindOrNull(kKindToJoseAlgorithm, algorithm));
}

std::optional<crypto::sign::SignatureKind> FromJoseAlgorithm(
    std::string_view algorithm) {
  // The inverse of `kKindToJoseAlgorithm`. Fails to compile if two kinds share
  // a JOSE name.
  static constexpr auto kJoseAlgorithmToKind =
      base::MakeFixedFlatMap<std::string_view, crypto::sign::SignatureKind>(
          kKindToJoseAlgorithm, {}, [](const auto& entry) {
            return std::pair(entry.second, entry.first);
          });
  return base::OptionalFromPtr(
      base::FindOrNull(kJoseAlgorithmToKind, algorithm));
}

std::vector<crypto::sign::SignatureKind> ParseSupportedAlgorithms(
    base::span<const structured_headers::ParameterizedItem> items) {
  // The algorithms DBSC accepts for session keys, see
  // https://w3c.github.io/webappsec-dbsc/#header-secure-session-registration.
  static constexpr auto kSupportedAlgorithms =
      base::MakeFixedFlatSet<crypto::sign::SignatureKind>({
          crypto::sign::ECDSA_SHA256,
          crypto::sign::ECDSA_SHA384,
          crypto::sign::RSA_PKCS1_SHA256,
      });

  std::vector<crypto::sign::SignatureKind> supported_algos;
  for (const structured_headers::ParameterizedItem& item : items) {
    const std::string* token = item.item.GetIfToken();
    if (!token) {
      continue;
    }
    const std::optional<crypto::sign::SignatureKind> algo =
        FromJoseAlgorithm(*token);
    // ES384 is gated behind `kDeviceBoundSessionsEs384` during rollout.
    if (!algo || !kSupportedAlgorithms.contains(*algo) ||
        (*algo == crypto::sign::ECDSA_SHA384 &&
         !base::FeatureList::IsEnabled(features::kDeviceBoundSessionsEs384))) {
      continue;
    }
    supported_algos.push_back(*algo);
  }
  return supported_algos;
}

base::DictValue CreateRegistrationStatement(
    const crypto::AttestationStatement& statement) {
  std::string_view format = [&] {
    switch (statement.format) {
      case crypto::AttestationStatement::kTpm:
        return "TPM";
      case crypto::AttestationStatement::kSecureEnclave:
        return "SECURE_ENCLAVE";
    }
    NOTREACHED();
  }();
  return CreateBindingStatement(statement).Set("fmt", format);
}

std::optional<std::string> SerializeBindingStatement(
    const crypto::AttestationStatement& statement) {
  return base::WriteJson(CreateBindingStatement(statement))
      .transform([](std::string_view json) { return Base64UrlEncode(json); });
}

std::optional<std::string> CreateOuterRegistrationHeaderAndPayload(
    std::string_view inner_jws,
    crypto::sign::SignatureKind aik_algorithm,
    base::span<const uint8_t> aik_pubkey_spki,
    const GURL& destination_url,
    const crypto::AttestationStatement& attestation_stmt) {
  ASSIGN_OR_RETURN(std::string_view alg, ToJoseAlgorithm(aik_algorithm));
  ASSIGN_OR_RETURN(base::DictValue jwk,
                   CreateJwkForAlgorithm(aik_algorithm, aik_pubkey_spki));

  auto header = base::DictValue()
                    .Set("alg", alg)
                    .Set("typ", "dbsc+aik")
                    .Set("cty", "jwt")
                    .Set("jwk", std::move(jwk));

  auto payload = base::DictValue()
                     .Set("aud", GetAudienceUrl(destination_url).spec())
                     .Set("jti", inner_jws)
                     .Set("att", CreateRegistrationStatement(attestation_stmt));

  return CombineHeaderAndPayload(header, payload);
}

std::optional<std::string> CreateKeyRegistrationHeaderAndPayload(
    std::optional<std::string> challenge,
    crypto::sign::SignatureKind algorithm,
    base::span<const uint8_t> pubkey_spki,
    const GURL& destination_url,
    std::optional<std::string> authorization) {
  return CreateJwkForAlgorithm(algorithm, pubkey_spki)
      .and_then([&](base::DictValue jwk) {
        return CreateHeaderAndPayload(std::move(challenge), algorithm,
                                      destination_url, std::move(jwk),
                                      std::move(authorization));
      });
}

std::optional<std::string> CreateKeyRefreshHeaderAndPayload(
    std::optional<std::string> challenge,
    crypto::sign::SignatureKind algorithm,
    const GURL& destination_url) {
  return CreateHeaderAndPayload(challenge, algorithm, destination_url,
                                /*jwk=*/std::nullopt,
                                /*authorization=*/std::nullopt);
}

std::optional<std::string> AppendSignatureToHeaderAndPayload(
    std::string_view header_and_payload,
    crypto::sign::SignatureKind algorithm,
    base::span<const uint8_t> pubkey_spki,
    base::span<const uint8_t> signature) {
  switch (algorithm) {
    case crypto::sign::ECDSA_SHA256:
    case crypto::sign::ECDSA_SHA384:
    case crypto::sign::ECDSA_SHA512: {
      // JWS carries ECDSA signatures as `r || s` rather than DER, see
      // https://www.rfc-editor.org/rfc/rfc7518#section-3.4.
      ASSIGN_OR_RETURN(
          crypto::keypair::PublicKey public_key,
          crypto::keypair::PublicKey::FromSubjectPublicKeyInfo(pubkey_spki));
      ASSIGN_OR_RETURN(
          std::vector<uint8_t> raw_signature,
          crypto::ConvertEcdsaDerSignatureToRaw(public_key, signature));
      return base::StrCat(
          {header_and_payload, ".", Base64UrlEncode(raw_signature)});
    }
    case crypto::sign::RSA_PKCS1_SHA256:
    case crypto::sign::RSA_PKCS1_SHA384:
    case crypto::sign::RSA_PKCS1_SHA512:
    case crypto::sign::RSA_PSS_SHA256:
    case crypto::sign::RSA_PSS_SHA384:
    case crypto::sign::RSA_PSS_SHA512:
    case crypto::sign::ED25519:
    case crypto::sign::MLDSA_44:
    case crypto::sign::MLDSA_65:
    case crypto::sign::MLDSA_87:
      return base::StrCat(
          {header_and_payload, ".", Base64UrlEncode(signature)});
    // These have no usable JOSE name, see `kKindToJoseAlgorithm`.
    case crypto::sign::RSA_PKCS1_SHA1:
    case crypto::sign::ECDSA_SHA1:
      return std::nullopt;
  }
  NOTREACHED();
}

GURL GetAudienceUrl(const GURL& destination_url) {
  GURL::Replacements replacements;
  replacements.ClearRef();
  replacements.ClearQuery();
  return destination_url.ReplaceComponents(replacements);
}

const char kSecFetchSiteHeaderName[] = "Sec-Fetch-Site";
const char kSecFetchModeHeaderName[] = "Sec-Fetch-Mode";
const char kSecFetchDestHeaderName[] = "Sec-Fetch-Dest";

bool IsSecure(const GURL& url) {
  return url.SchemeIsCryptographic() || IsLocalhost(url);
}

std::string_view SecFetchSiteForReferringOrigin(
    const url::Origin& referring_origin,
    const GURL& target_url,
    base::span<const GURL> url_chain) {
  OriginRelation relation = GetOriginRelation(target_url, referring_origin);
  for (const GURL& url : url_chain) {
    relation = std::max(relation, GetOriginRelation(url, referring_origin));
  }
  switch (relation) {
    case OriginRelation::kSameOrigin:
      return "same-origin";
    case OriginRelation::kSameSite:
      return "same-site";
    case OriginRelation::kCrossSite:
      return "cross-site";
  }
  NOTREACHED();
}

constexpr char kWellKnownPath[] = "/.well-known/device-bound-sessions";

GURL CreateWellKnownUrl(const url::Origin& origin) {
  if (origin.opaque()) {
    return GURL();
  }
  return origin.GetURL().Resolve(kWellKnownPath);
}

}  // namespace net::device_bound_sessions
