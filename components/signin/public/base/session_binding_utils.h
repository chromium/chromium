// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_SIGNIN_PUBLIC_BASE_SESSION_BINDING_UTILS_H_
#define COMPONENTS_SIGNIN_PUBLIC_BASE_SESSION_BINDING_UTILS_H_

#include <optional>
#include <string>
#include <string_view>
#include <variant>

#include "base/containers/span.h"
#include "base/types/strong_alias.h"
#include "crypto/sign.h"

class GURL;
class HybridEncryptionKey;

namespace base {
class Time;
}

namespace signin {

using TokenBindingAuthCode =
    base::StrongAlias<class TokenBindingAuthCodeTag, std::string>;
using TokenBindingChallenge =
    base::StrongAlias<class TokenBindingChallengeTag, std::string>;

// Parses a JOSE algorithm string supported by signin's token and session
// binding ("ES256", "RS256", and "ES384" when
// `switches::kEnableChromeRefreshTokenBindingEs384` is enabled). Returns
// `std::nullopt` for unrecognized or unsupported algorithms.
std::optional<crypto::sign::SignatureKind> ParseSignatureAlgorithm(
    std::string_view algorithm);

// Parses the space-separated list of algorithms into a vector of
// `crypto::sign::SignatureKind` using `ParseSignatureAlgorithm()`. Unrecognized
// or unsupported algorithms aren't included in the result.
std::vector<crypto::sign::SignatureKind> ParseSignatureAlgorithmList(
    std::string_view algorithm_list);

// Creates header and payload parts of a registration JWT.
std::optional<std::string> CreateKeyRegistrationHeaderAndPayloadForTokenBinding(
    std::string_view client_id,
    const std::variant<TokenBindingAuthCode, TokenBindingChallenge>&
        auth_code_or_challenge,
    const GURL& registration_url,
    crypto::sign::SignatureKind algorithm,
    base::span<const uint8_t> pubkey,
    base::Time timestamp);
std::optional<std::string>
CreateKeyRegistrationHeaderAndPayloadForSessionBinding(
    std::string_view challenge,
    const GURL& registration_url,
    crypto::sign::SignatureKind algorithm,
    base::span<const uint8_t> pubkey,
    base::Time timestamp);

// Creates header and payload parts of an assertion JWT.
// `ephemeral_public_key` can be empty.
std::optional<std::string> CreateKeyAssertionHeaderAndPayload(
    crypto::sign::SignatureKind algorithm,
    base::span<const uint8_t> pubkey,
    std::string_view client_id,
    std::string_view challenge,
    const GURL& destination_url,
    std::string_view name_space,
    std::string_view ephemeral_public_key);

// Decrypts `base64_encrypted_value` with `ephemeral_key`.
// Returns an empty string if `base64_encrypted_value` is not base64url encoded
// or if the decryption failed.
std::string DecryptValueWithEphemeralKey(
    const HybridEncryptionKey& ephemeral_key,
    std::string_view base64_encrypted_value);

}  // namespace signin

#endif  // COMPONENTS_SIGNIN_PUBLIC_BASE_SESSION_BINDING_UTILS_H_
