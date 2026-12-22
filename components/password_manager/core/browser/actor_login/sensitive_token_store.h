// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_PASSWORD_MANAGER_CORE_BROWSER_ACTOR_LOGIN_SENSITIVE_TOKEN_STORE_H_
#define COMPONENTS_PASSWORD_MANAGER_CORE_BROWSER_ACTOR_LOGIN_SENSITIVE_TOKEN_STORE_H_

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>

#include "base/containers/circular_deque.h"
#include "base/sequence_checker.h"
#include "base/types/strong_alias.h"
#include "components/password_manager/core/browser/actor_login/actor_login_types.h"
#include "url/origin.h"

namespace actor_login {

// Metadata stored alongside an opaque credential token in
// `SensitiveTokenStore`. `kind` identifies which part of the credential the
// token represents (username, password, or federated sign-in), and
// `should_store_permission` indicates whether persistent login permission
// should be saved when the credential is used.
struct CredentialPayload {
  enum class Kind {
    kUsername,
    kPassword,
    kFederated,
  };

  Kind kind;
  Credential credential;
  bool should_store_permission;
};

// In-memory store mapping opaque 128-bit random tokens to sensitive metadata
// payloads and the `url::Origin` they were issued for.
//
// Plaintext password secrets are never stored here; they are retrieved on
// demand when a `CredentialPayload::Kind::kPassword` token is used. Origin,
// affiliation, and frame eligibility checks are enforced by callers according
// to each payload type.
//
// This class is sequence-affine (not thread-safe) and must be used and
// destroyed on the sequence on which it was created.
class SensitiveTokenStore {
 public:
  // Identifies an entry in the store. This is a `StrongAlias` rather than a
  // plain `std::string` so that other strings (e.g. a username) can't be passed
  // as a token by mistake. Callers can rely on it being a string, e.g. to send
  // it to an agent and convert it back.
  using Token = base::StrongAlias<class TokenTag, std::string>;

  // Extensible to future payload types (e.g., addresses, payment cards).
  using Payload = std::variant<CredentialPayload>;

  struct TokenData {
    Payload payload;
    // The origin for which the token was issued (matches
    // `credential.request_origin` for `CredentialPayload`).
    url::Origin origin;
  };

  struct PasswordTokens {
    // Empty if the credential has no username.
    Token username_token;
    Token password_token;
  };

  struct FederatedToken {
    Token token;
  };

  // Result of `IssueCredentialTokens`: holds either password/username tokens
  // (`PasswordTokens`) or a federated sign-in token (`FederatedToken`),
  // matching the issued `Credential::type`.
  using CredentialToken = std::variant<PasswordTokens, FederatedToken>;

  SensitiveTokenStore();
  ~SensitiveTokenStore();

  SensitiveTokenStore(const SensitiveTokenStore&) = delete;
  SensitiveTokenStore& operator=(const SensitiveTokenStore&) = delete;

  static constexpr size_t kMaxTokens = 256;

  // Mints opaque tokens for `credential` bound to `credential.request_origin`,
  // storing each token as its own entry in the store:
  // - For `CredentialType::kPassword`: mints `PasswordTokens` with a
  //   `cred_usr_` username token (empty if username is empty) and a `cred_pwd_`
  //   password token.
  // - For `CredentialType::kFederated`: mints a `FederatedToken` with a
  //   `cred_fed_` token.
  // If the store is at `kMaxTokens`, the oldest entry is evicted (FIFO).
  CredentialToken IssueCredentialTokens(const Credential& credential,
                                        bool should_store_permission);

  // Returns a copy of the data for `token` without removing it (allowing
  // multi-step flows and retries), or `std::nullopt` if not found.
  std::optional<TokenData> ResolveToken(const Token& token) const;

 private:
  Token IssueToken(std::string_view token_prefix,
                   Payload payload,
                   url::Origin origin);

  SEQUENCE_CHECKER(sequence_checker_);
  base::circular_deque<std::pair<Token, TokenData>> tokens_
      GUARDED_BY_CONTEXT(sequence_checker_);
};

}  // namespace actor_login

#endif  // COMPONENTS_PASSWORD_MANAGER_CORE_BROWSER_ACTOR_LOGIN_SENSITIVE_TOKEN_STORE_H_
