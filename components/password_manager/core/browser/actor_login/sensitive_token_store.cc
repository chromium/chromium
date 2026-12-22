// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/password_manager/core/browser/actor_login/sensitive_token_store.h"

#include <algorithm>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "base/notreached.h"
#include "base/sequence_checker.h"
#include "base/strings/strcat.h"
#include "base/unguessable_token.h"
#include "components/password_manager/core/browser/actor_login/actor_login_types.h"
#include "url/origin.h"

namespace actor_login {

SensitiveTokenStore::SensitiveTokenStore() = default;
SensitiveTokenStore::~SensitiveTokenStore() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
}

SensitiveTokenStore::CredentialToken SensitiveTokenStore::IssueCredentialTokens(
    const Credential& credential,
    bool should_store_permission) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  switch (credential.type) {
    case CredentialType::kFederated: {
      static constexpr std::string_view kFederatedTokenPrefix = "cred_fed_";
      return FederatedToken{
          .token =
              IssueToken(kFederatedTokenPrefix,
                         CredentialPayload{
                             .kind = CredentialPayload::Kind::kFederated,
                             .credential = credential,
                             .should_store_permission = should_store_permission,
                         },
                         credential.request_origin)};
    }
    case CredentialType::kPassword: {
      static constexpr std::string_view kUsernameTokenPrefix = "cred_usr_";
      static constexpr std::string_view kPasswordTokenPrefix = "cred_pwd_";
      PasswordTokens issued;
      if (!credential.username.empty()) {
        issued.username_token =
            IssueToken(kUsernameTokenPrefix,
                       CredentialPayload{
                           .kind = CredentialPayload::Kind::kUsername,
                           .credential = credential,
                           .should_store_permission = should_store_permission,
                       },
                       credential.request_origin);
      }
      issued.password_token =
          IssueToken(kPasswordTokenPrefix,
                     CredentialPayload{
                         .kind = CredentialPayload::Kind::kPassword,
                         .credential = credential,
                         .should_store_permission = should_store_permission,
                     },
                     credential.request_origin);
      return issued;
    }
  }
  NOTREACHED();
}

std::optional<SensitiveTokenStore::TokenData> SensitiveTokenStore::ResolveToken(
    const Token& token) const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  auto it =
      std::ranges::find(tokens_, token, &std::pair<Token, TokenData>::first);
  return it != tokens_.end() ? std::make_optional(it->second) : std::nullopt;
}

SensitiveTokenStore::Token SensitiveTokenStore::IssueToken(
    std::string_view token_prefix,
    Payload payload,
    url::Origin origin) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (tokens_.size() >= kMaxTokens) {
    tokens_.pop_front();
  }
  Token token(base::StrCat(
      {token_prefix, base::UnguessableToken::Create().ToString()}));
  tokens_.emplace_back(token, TokenData{.payload = std::move(payload),
                                        .origin = std::move(origin)});
  return token;
}

}  // namespace actor_login
