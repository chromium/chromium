// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/password_manager/core/browser/actor_login/sensitive_token_store.h"

#include <cstddef>
#include <optional>
#include <string>
#include <variant>
#include <vector>

#include "components/password_manager/core/browser/actor_login/actor_login_types.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace actor_login {
namespace {

Credential MakeCredential(CredentialType type = CredentialType::kPassword,
                          const std::u16string& username = u"alice") {
  Credential cred;
  cred.type = type;
  cred.username = username;
  cred.request_origin = url::Origin::Create(GURL("https://example.com"));
  return cred;
}

TEST(SensitiveTokenStoreTest, IssueAndResolvePasswordTokens) {
  SensitiveTokenStore store;
  const url::Origin origin = url::Origin::Create(GURL("https://example.com"));

  SensitiveTokenStore::CredentialToken issued = store.IssueCredentialTokens(
      MakeCredential(), /*should_store_permission=*/true);

  const auto* password_tokens =
      std::get_if<SensitiveTokenStore::PasswordTokens>(&issued);
  ASSERT_NE(password_tokens, nullptr);
  EXPECT_TRUE(password_tokens->username_token->starts_with("cred_usr_"));
  EXPECT_TRUE(password_tokens->password_token->starts_with("cred_pwd_"));

  std::optional<SensitiveTokenStore::TokenData> username_data =
      store.ResolveToken(password_tokens->username_token);
  ASSERT_TRUE(username_data.has_value());
  EXPECT_EQ(username_data->origin, origin);
  const auto* username_payload =
      std::get_if<CredentialPayload>(&username_data->payload);
  ASSERT_NE(username_payload, nullptr);
  EXPECT_EQ(username_payload->kind, CredentialPayload::Kind::kUsername);
  EXPECT_EQ(username_payload->credential.username, u"alice");
  EXPECT_TRUE(username_payload->should_store_permission);

  std::optional<SensitiveTokenStore::TokenData> password_data =
      store.ResolveToken(password_tokens->password_token);
  ASSERT_TRUE(password_data.has_value());
  EXPECT_EQ(password_data->origin, origin);
  const auto* password_payload =
      std::get_if<CredentialPayload>(&password_data->payload);
  ASSERT_NE(password_payload, nullptr);
  EXPECT_EQ(password_payload->kind, CredentialPayload::Kind::kPassword);
  EXPECT_EQ(password_payload->credential.username, u"alice");
  EXPECT_TRUE(password_payload->should_store_permission);

  // ResolveToken does not consume the token, allowing retries.
  EXPECT_TRUE(store.ResolveToken(password_tokens->password_token).has_value());
}

TEST(SensitiveTokenStoreTest, IssuePasswordTokensEmptyUsername) {
  SensitiveTokenStore store;

  SensitiveTokenStore::CredentialToken issued = store.IssueCredentialTokens(
      MakeCredential(CredentialType::kPassword, u""),
      /*should_store_permission=*/false);

  const auto* password_tokens =
      std::get_if<SensitiveTokenStore::PasswordTokens>(&issued);
  ASSERT_NE(password_tokens, nullptr);
  EXPECT_TRUE(password_tokens->username_token->empty());
  EXPECT_TRUE(password_tokens->password_token->starts_with("cred_pwd_"));
}

TEST(SensitiveTokenStoreTest, IssueAndResolveFederatedToken) {
  SensitiveTokenStore store;
  const url::Origin origin = url::Origin::Create(GURL("https://example.com"));

  SensitiveTokenStore::CredentialToken issued = store.IssueCredentialTokens(
      MakeCredential(CredentialType::kFederated, u"alice@gmail.com"),
      /*should_store_permission=*/false);

  const auto* federated_token =
      std::get_if<SensitiveTokenStore::FederatedToken>(&issued);
  ASSERT_NE(federated_token, nullptr);
  EXPECT_TRUE(federated_token->token->starts_with("cred_fed_"));

  std::optional<SensitiveTokenStore::TokenData> data =
      store.ResolveToken(federated_token->token);
  ASSERT_TRUE(data.has_value());
  EXPECT_EQ(data->origin, origin);
  const auto* federated_payload =
      std::get_if<CredentialPayload>(&data->payload);
  ASSERT_NE(federated_payload, nullptr);
  EXPECT_EQ(federated_payload->kind, CredentialPayload::Kind::kFederated);
  EXPECT_EQ(federated_payload->credential.username, u"alice@gmail.com");
}

TEST(SensitiveTokenStoreTest, RejectsEmptyAndUnknownTokens) {
  SensitiveTokenStore store;
  EXPECT_FALSE(store.ResolveToken(SensitiveTokenStore::Token("")).has_value());
  EXPECT_FALSE(
      store.ResolveToken(SensitiveTokenStore::Token("unknown")).has_value());
}

TEST(SensitiveTokenStoreTest, EvictsOldestTokenAtMaxTokens) {
  SensitiveTokenStore store;

  std::vector<SensitiveTokenStore::Token> tokens;
  for (size_t i = 0; i < SensitiveTokenStore::kMaxTokens; ++i) {
    SensitiveTokenStore::CredentialToken issued = store.IssueCredentialTokens(
        MakeCredential(CredentialType::kPassword, u""),
        /*should_store_permission=*/false);
    tokens.push_back(
        std::get<SensitiveTokenStore::PasswordTokens>(issued).password_token);
  }

  // Resolving the oldest token before overflow must not prevent FIFO eviction.
  ASSERT_TRUE(store.ResolveToken(tokens.front()).has_value());

  SensitiveTokenStore::CredentialToken overflow_issued =
      store.IssueCredentialTokens(
          MakeCredential(CredentialType::kPassword, u""),
          /*should_store_permission=*/false);
  tokens.push_back(
      std::get<SensitiveTokenStore::PasswordTokens>(overflow_issued)
          .password_token);

  EXPECT_FALSE(store.ResolveToken(tokens.front()).has_value());
  EXPECT_TRUE(store.ResolveToken(tokens.back()).has_value());

  size_t remaining = 0;
  for (const SensitiveTokenStore::Token& token : tokens) {
    if (store.ResolveToken(token).has_value()) {
      ++remaining;
    }
  }
  EXPECT_EQ(remaining, SensitiveTokenStore::kMaxTokens);
}

}  // namespace
}  // namespace actor_login
