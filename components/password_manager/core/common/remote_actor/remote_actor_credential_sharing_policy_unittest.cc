// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/password_manager/core/common/remote_actor/remote_actor_credential_sharing_policy.h"

#include <optional>
#include <string>

#include "base/test/scoped_feature_list.h"
#include "build/build_config.h"
#include "components/password_manager/core/common/remote_actor/remote_actor_features.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace password_manager {
namespace {

class RemoteActorCredentialSharingPolicyTest : public testing::Test {
 public:
  RemoteActorCredentialSharingPolicyTest() {
    feature_list_.InitWithFeatures(
        {features::kRemoteActorCredentialSharing,
         features::kRemoteActorCredentialSharingSearch},
        {});
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

TEST_F(RemoteActorCredentialSharingPolicyTest,
       ReturnsNulloptWhenFeatureDisabled) {
  base::test::ScopedFeatureList disabled_feature_list;
  disabled_feature_list.InitWithFeatures(
      /*enabled_features=*/{},
      /*disabled_features=*/{features::kRemoteActorCredentialSharing,
                             features::kRemoteActorCredentialSharingSearch});
  EXPECT_FALSE(features::RemoteActorCredentialSharingEnabled());
  EXPECT_FALSE(features::RemoteActorCredentialSharingGeminiEnabled());
  EXPECT_FALSE(features::RemoteActorCredentialSharingSearchEnabled());

  for (const char* url :
       {"https://gemini.google.com", "https://search.google.com"}) {
    const url::Origin origin = url::Origin::Create(GURL(url));
    SCOPED_TRACE(origin);
    EXPECT_EQ(GetRemoteActorTypeForOrigin(origin), std::nullopt);
    EXPECT_FALSE(IsRemoteActorCredentialSharingAllowedForOrigin(origin));
  }
}

TEST_F(RemoteActorCredentialSharingPolicyTest,
       GeminiOnlyDisablesSearchOrigins) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeaturesAndParameters(
      {{features::kRemoteActorCredentialSharing,
        {{"gemini_config_json", R"({
            "allowed_hosts": ["https://gemini-canary.corp.google.com"]
          })"}}}},
      /*disabled_features=*/{features::kRemoteActorCredentialSharingSearch});
  EXPECT_TRUE(features::RemoteActorCredentialSharingEnabled());
  EXPECT_TRUE(features::RemoteActorCredentialSharingGeminiEnabled());
  EXPECT_FALSE(features::RemoteActorCredentialSharingSearchEnabled());

  for (const char* url : {"https://gemini.google.com",
                          "https://gemini-canary.corp.google.com"}) {
    const url::Origin origin = url::Origin::Create(GURL(url));
    SCOPED_TRACE(origin);
    EXPECT_EQ(GetRemoteActorTypeForOrigin(origin), RemoteActorType::kGemini);
    EXPECT_TRUE(IsRemoteActorCredentialSharingAllowedForOrigin(origin));
  }

  for (const char* url :
       {"https://search.google.com", "https://www.google.com"}) {
    const url::Origin origin = url::Origin::Create(GURL(url));
    SCOPED_TRACE(origin);
    EXPECT_EQ(GetRemoteActorTypeForOrigin(origin), std::nullopt);
    EXPECT_FALSE(IsRemoteActorCredentialSharingAllowedForOrigin(origin));
  }
}

TEST_F(RemoteActorCredentialSharingPolicyTest,
       SearchOnlyDisablesGeminiOrigins) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeaturesAndParameters(
      {{features::kRemoteActorCredentialSharingSearch,
        {{"search_config_json", R"({
            "allowed_hosts": ["https://www.google.com"]
          })"}}}},
      /*disabled_features=*/{features::kRemoteActorCredentialSharing});
  EXPECT_TRUE(features::RemoteActorCredentialSharingEnabled());
  EXPECT_FALSE(features::RemoteActorCredentialSharingGeminiEnabled());
  EXPECT_TRUE(features::RemoteActorCredentialSharingSearchEnabled());

  for (const char* url : {"https://gemini.google.com",
                          "https://gemini-canary.corp.google.com"}) {
    const url::Origin origin = url::Origin::Create(GURL(url));
    SCOPED_TRACE(origin);
    EXPECT_EQ(GetRemoteActorTypeForOrigin(origin), std::nullopt);
    EXPECT_FALSE(IsRemoteActorCredentialSharingAllowedForOrigin(origin));
  }

  for (const char* url :
       {"https://search.google.com", "https://www.google.com"}) {
    const url::Origin origin = url::Origin::Create(GURL(url));
    SCOPED_TRACE(origin);
    EXPECT_EQ(GetRemoteActorTypeForOrigin(origin), RemoteActorType::kSearch);
    EXPECT_TRUE(IsRemoteActorCredentialSharingAllowedForOrigin(origin));
  }
}

TEST_F(RemoteActorCredentialSharingPolicyTest,
       DefaultOriginsAndRejectsUnlistedOrNonHttps) {
  EXPECT_EQ(GetRemoteActorConfigJson(RemoteActorType::kGemini), "");
  EXPECT_EQ(GetRemoteActorConfigJson(RemoteActorType::kSearch), "");

  for (const char* url : {
           "https://gemini.google.com",
           "https://gemini.corp.google.com",
           "https://gemini-preprod.corp.google.com",
           "https://gemini-staging.corp.google.com",
           "https://gemini-autopush.corp.google.com",
       }) {
    const url::Origin origin = url::Origin::Create(GURL(url));
    SCOPED_TRACE(origin);
    EXPECT_EQ(GetRemoteActorTypeForOrigin(origin), RemoteActorType::kGemini);
    EXPECT_TRUE(IsRemoteActorCredentialSharingAllowedForOrigin(origin));
  }

  const url::Origin search_origin =
      url::Origin::Create(GURL("https://search.google.com"));
  EXPECT_EQ(GetRemoteActorTypeForOrigin(search_origin),
            RemoteActorType::kSearch);
  EXPECT_TRUE(IsRemoteActorCredentialSharingAllowedForOrigin(search_origin));

  const url::Origin disallowed_origins[] = {
      url::Origin(),
      url::Origin::Create(GURL("https://gemini.google.com"))
          .DeriveNewOpaqueOrigin(),
      url::Origin::Create(GURL("http://gemini.google.com")),
      url::Origin::Create(GURL("http://search.google.com")),
      url::Origin::Create(GURL("https://www.google.com")),
      url::Origin::Create(GURL("https://example.com")),
      url::Origin::Create(GURL("https://gemini.google.com:8443")),
  };
  for (const auto& origin : disallowed_origins) {
    SCOPED_TRACE(origin);
    EXPECT_EQ(GetRemoteActorTypeForOrigin(origin), std::nullopt);
    EXPECT_FALSE(IsRemoteActorCredentialSharingAllowedForOrigin(origin));
  }
}

TEST_F(RemoteActorCredentialSharingPolicyTest, AdditionalAllowedHostsViaFinch) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeaturesAndParameters(
      {{features::kRemoteActorCredentialSharing,
        {{"gemini_config_json", R"({
            "allowed_hosts": [
              "gemini-canary.corp.google.com",
              "https://gemini-dev.corp.google.com"
            ]
          })"}}},
       {features::kRemoteActorCredentialSharingSearch,
        {{"search_config_json", R"({
            "allowed_hosts": [
              "www.google.com",
              "/example.com",
              "\\example.com",
              "https:///example.com",
              "https://path.example.com/signin",
              "https://query.example.com?q=1",
              "https://frag.example.com#section",
              "https://user:pass@auth.example.com",
              "http://insecure.example.com",
              "",
              "   ",
              123,
              "  https://search-autopush.corp.google.com  "
            ]
          })"}}}},
      {});

  // Compiled-in defaults remain active alongside Finch `allowed_hosts`.
  EXPECT_EQ(GetRemoteActorTypeForOrigin(
                url::Origin::Create(GURL("https://gemini.google.com"))),
            RemoteActorType::kGemini);
  EXPECT_EQ(GetRemoteActorTypeForOrigin(
                url::Origin::Create(GURL("https://search.google.com"))),
            RemoteActorType::kSearch);

  EXPECT_EQ(GetRemoteActorTypeForOrigin(url::Origin::Create(
                GURL("https://gemini-canary.corp.google.com"))),
            RemoteActorType::kGemini);
  EXPECT_EQ(GetRemoteActorTypeForOrigin(url::Origin::Create(
                GURL("https://gemini-dev.corp.google.com"))),
            RemoteActorType::kGemini);
  EXPECT_EQ(GetRemoteActorTypeForOrigin(
                url::Origin::Create(GURL("https://www.google.com"))),
            RemoteActorType::kSearch);
  EXPECT_EQ(GetRemoteActorTypeForOrigin(url::Origin::Create(
                GURL("https://search-autopush.corp.google.com"))),
            RemoteActorType::kSearch);

  for (const char* rejected_url : {
           "https://gemini-canary.corp.google.com:8443",
           "https://example.com",
           "https://path.example.com",
           "https://query.example.com",
           "https://frag.example.com",
           "https://auth.example.com",
           "https://insecure.example.com",
       }) {
    const url::Origin origin = url::Origin::Create(GURL(rejected_url));
    SCOPED_TRACE(origin);
    EXPECT_EQ(GetRemoteActorTypeForOrigin(origin), std::nullopt);
  }
}

TEST_F(RemoteActorCredentialSharingPolicyTest,
       OriginPrecedenceFinchOverDefaults) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeaturesAndParameters(
      {{features::kRemoteActorCredentialSharing,
        {{"gemini_config_json", R"({
            "allowed_hosts": [
              "https://shared.example.com"
            ]
          })"}}},
       {features::kRemoteActorCredentialSharingSearch,
        {{"search_config_json", R"({
            "allowed_hosts": [
              "https://gemini.google.com",
              "https://shared.example.com"
            ]
          })"}}}},
      {});

  // `search_config_json` takes precedence over compiled-in defaults.
  EXPECT_EQ(GetRemoteActorTypeForOrigin(
                url::Origin::Create(GURL("https://gemini.google.com"))),
            RemoteActorType::kSearch);
  // Duplicate origin across actors in config JSON resolves in
  // `kAllRemoteActorTypes` order (`kGemini` before `kSearch`).
  EXPECT_EQ(GetRemoteActorTypeForOrigin(
                url::Origin::Create(GURL("https://shared.example.com"))),
            RemoteActorType::kGemini);
}

TEST_F(RemoteActorCredentialSharingPolicyTest,
       InvalidFinchAllowedHostsFallBackToDefaults) {
  const url::Origin example_origin =
      url::Origin::Create(GURL("https://example.com"));

  for (const char* invalid_json : {
           "",
           "{not valid json",
           "[]",
           R"({"allowed_hosts": "https://example.com"})",
           R"({"allowed_hosts": [123]})",
       }) {
    SCOPED_TRACE(invalid_json);
    {
      base::test::ScopedFeatureList valid_feature_list;
      valid_feature_list.InitAndEnableFeatureWithParameters(
          features::kRemoteActorCredentialSharing,
          {{"gemini_config_json",
            R"({"allowed_hosts": ["https://example.com"]})"}});
      EXPECT_EQ(GetRemoteActorTypeForOrigin(example_origin),
                RemoteActorType::kGemini);
    }

    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndEnableFeatureWithParameters(
        features::kRemoteActorCredentialSharing,
        {{"gemini_config_json", invalid_json}});

    EXPECT_EQ(GetRemoteActorTypeForOrigin(
                  url::Origin::Create(GURL("https://gemini.google.com"))),
              RemoteActorType::kGemini);
    EXPECT_EQ(GetRemoteActorTypeForOrigin(example_origin), std::nullopt);
  }
}

#if !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_IOS)
TEST_F(RemoteActorCredentialSharingPolicyTest,
       ManualAuthenticationFlagsGateActorsIndependently) {
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitWithFeatures(
        /*enabled_features=*/{},
        /*disabled_features=*/{
            features::kRemoteActorManualAuthentication,
            features::kRemoteActorManualAuthenticationSearch});
    EXPECT_FALSE(features::RemoteActorManualAuthenticationGeminiEnabled());
    EXPECT_FALSE(features::RemoteActorManualAuthenticationSearchEnabled());
    EXPECT_FALSE(IsRemoteActorManualAuthenticationEnabledForActor(
        RemoteActorType::kGemini));
    EXPECT_FALSE(IsRemoteActorManualAuthenticationEnabledForActor(
        RemoteActorType::kSearch));
  }

  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitWithFeatures(
        /*enabled_features=*/{features::kRemoteActorManualAuthentication},
        /*disabled_features=*/{
            features::kRemoteActorManualAuthenticationSearch});
    EXPECT_TRUE(features::RemoteActorManualAuthenticationGeminiEnabled());
    EXPECT_FALSE(features::RemoteActorManualAuthenticationSearchEnabled());
    EXPECT_TRUE(IsRemoteActorManualAuthenticationEnabledForActor(
        RemoteActorType::kGemini));
    EXPECT_FALSE(IsRemoteActorManualAuthenticationEnabledForActor(
        RemoteActorType::kSearch));
  }

  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitWithFeatures(
        /*enabled_features=*/{features::kRemoteActorManualAuthenticationSearch},
        /*disabled_features=*/{features::kRemoteActorManualAuthentication});
    EXPECT_FALSE(features::RemoteActorManualAuthenticationGeminiEnabled());
    EXPECT_TRUE(features::RemoteActorManualAuthenticationSearchEnabled());
    EXPECT_FALSE(IsRemoteActorManualAuthenticationEnabledForActor(
        RemoteActorType::kGemini));
    EXPECT_TRUE(IsRemoteActorManualAuthenticationEnabledForActor(
        RemoteActorType::kSearch));
  }
}
#endif  // !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_IOS)

TEST(RemoteActorCredentialSharingPolicySaveArgsTest,
     ValidatesBoundsTargetsAndNulCharacters) {
  // Valid combinations: GPM-only, Passbox-only, both, empty username, and exact
  // inclusive upper boundaries.
  EXPECT_TRUE(AreSaveAgentPasswordArgumentsValid(
      "gaia", "example.com", u"alice", u"secret", /*save_to_passbox=*/false,
      /*save_to_gpm=*/true, std::nullopt));
  EXPECT_TRUE(AreSaveAgentPasswordArgumentsValid(
      "gaia", "example.com", u"", u"pw", /*save_to_passbox=*/true,
      /*save_to_gpm=*/false, "task_1"));
  EXPECT_TRUE(AreSaveAgentPasswordArgumentsValid(
      std::string(kMaxRemoteActorIdentifierLength, 'g'),
      std::string(kMaxRemoteActorIdentifierLength, 'd'),
      std::u16string(kMaxSaveAgentPasswordCredentialFieldLength, 'u'),
      std::u16string(kMaxSaveAgentPasswordCredentialFieldLength, 'p'),
      /*save_to_passbox=*/true, /*save_to_gpm=*/true,
      std::string(kMaxRemoteActorIdentifierLength, 't')));

  // At least one target (`save_to_passbox` or `save_to_gpm`) must be true.
  EXPECT_FALSE(AreSaveAgentPasswordArgumentsValid(
      "gaia", "example.com", u"alice", u"pw", /*save_to_passbox=*/false,
      /*save_to_gpm=*/false, "task_1"));

  // `task_id` is required non-empty when `save_to_passbox` is true.
  EXPECT_FALSE(AreSaveAgentPasswordArgumentsValid(
      "gaia", "example.com", u"alice", u"pw", /*save_to_passbox=*/true,
      /*save_to_gpm=*/false, std::nullopt));
  EXPECT_FALSE(AreSaveAgentPasswordArgumentsValid(
      "gaia", "example.com", u"alice", u"pw", /*save_to_passbox=*/true,
      /*save_to_gpm=*/true, ""));

  // Empty or whitespace-only required fields.
  EXPECT_FALSE(AreSaveAgentPasswordArgumentsValid(
      "", "example.com", u"alice", u"pw", false, true, std::nullopt));
  EXPECT_FALSE(AreSaveAgentPasswordArgumentsValid("gaia", "", u"alice", u"pw",
                                                  false, true, std::nullopt));
  EXPECT_FALSE(AreSaveAgentPasswordArgumentsValid(
      "gaia", "example.com", u"alice", u"", false, true, std::nullopt));
  EXPECT_FALSE(AreSaveAgentPasswordArgumentsValid(
      "   ", "example.com", u"alice", u"pw", false, true, std::nullopt));
  EXPECT_FALSE(AreSaveAgentPasswordArgumentsValid(
      "gaia", "   ", u"alice", u"pw", false, true, std::nullopt));
  EXPECT_FALSE(AreSaveAgentPasswordArgumentsValid(
      "gaia", "example.com", u"alice", u"pw", true, false, "   "));

  // Over-limit lengths.
  EXPECT_FALSE(AreSaveAgentPasswordArgumentsValid(
      std::string(kMaxRemoteActorIdentifierLength + 1, 'g'), "example.com",
      u"alice", u"pw", false, true, std::nullopt));
  EXPECT_FALSE(AreSaveAgentPasswordArgumentsValid(
      "gaia", std::string(kMaxRemoteActorIdentifierLength + 1, 'd'), u"alice",
      u"pw", false, true, std::nullopt));
  EXPECT_FALSE(AreSaveAgentPasswordArgumentsValid(
      "gaia", "example.com",
      std::u16string(kMaxSaveAgentPasswordCredentialFieldLength + 1, 'u'),
      u"pw", false, true, std::nullopt));
  EXPECT_FALSE(AreSaveAgentPasswordArgumentsValid(
      "gaia", "example.com", u"alice",
      std::u16string(kMaxSaveAgentPasswordCredentialFieldLength + 1, 'p'),
      false, true, std::nullopt));
  EXPECT_FALSE(AreSaveAgentPasswordArgumentsValid(
      "gaia", "example.com", u"alice", u"pw", true, false,
      std::string(kMaxRemoteActorIdentifierLength + 1, 't')));
  EXPECT_FALSE(AreSaveAgentPasswordArgumentsValid(
      "gaia", "example.com", u"alice", u"pw", false, true,
      std::string(kMaxRemoteActorIdentifierLength + 1, 't')));

  // Embedded NUL characters in every argument.
  EXPECT_FALSE(AreSaveAgentPasswordArgumentsValid(
      std::string("ga\0ia", 5), "example.com", u"alice", u"pw", false, true,
      std::nullopt));
  EXPECT_FALSE(AreSaveAgentPasswordArgumentsValid(
      "gaia", std::string("ex\0.com", 7), u"alice", u"pw", false, true,
      std::nullopt));
  EXPECT_FALSE(AreSaveAgentPasswordArgumentsValid(
      "gaia", "example.com", std::u16string(u"al\0ce", 5), u"pw", false, true,
      std::nullopt));
  EXPECT_FALSE(AreSaveAgentPasswordArgumentsValid(
      "gaia", "example.com", u"alice", std::u16string(u"p\0w", 3), false, true,
      std::nullopt));
  EXPECT_FALSE(AreSaveAgentPasswordArgumentsValid("gaia", "example.com",
                                                  u"alice", u"pw", true, false,
                                                  std::string("ta\0sk", 5)));

  // Control characters and non-ASCII bytes are rejected on identifiers, while
  // arbitrary Unicode usernames/passwords remain allowed.
  EXPECT_TRUE(AreSaveAgentPasswordArgumentsValid("gaia", "example.com", u"üser",
                                                 u"p@ss\u00E9", false, true,
                                                 std::nullopt));
  EXPECT_FALSE(AreSaveAgentPasswordArgumentsValid(
      "gaia\n1", "example.com", u"alice", u"pw", false, true, std::nullopt));
  EXPECT_FALSE(AreSaveAgentPasswordArgumentsValid(
      "gaia", "example\t.com", u"alice", u"pw", false, true, std::nullopt));
  EXPECT_FALSE(AreSaveAgentPasswordArgumentsValid(
      "gaia", "example.com", u"alice", u"pw", true, false, "task\x7f"));
  EXPECT_FALSE(AreSaveAgentPasswordArgumentsValid(
      "gaia", "münchen.de", u"alice", u"pw", false, true, std::nullopt));

  // Domain validation rejects whitespace, non-HTTPS schemes, userinfo,
  // trailing dots, and invalid host characters, while allowing HTTPS URLs.
  EXPECT_TRUE(AreSaveAgentPasswordArgumentsValid(
      "gaia", "https://example.com:8443/login", u"alice", u"pw", false, true,
      std::nullopt));
  for (std::string_view bad_domain : {
           " example.com",
           "example.com ",
           "exa mple.com",
           "http://example.com",
           "https://user:pw@example.com",
           "example.com.",
           "example<>.com",
       }) {
    SCOPED_TRACE(bad_domain);
    EXPECT_FALSE(AreSaveAgentPasswordArgumentsValid(
        "gaia", bad_domain, u"alice", u"pw", false, true, std::nullopt));
  }
}

TEST(RemoteActorCredentialSharingPolicyManualAuthArgsTest,
     ValidatesBoundsAndAsciiIdentifiers) {
  // Valid inputs and exact inclusive upper boundaries.
  EXPECT_TRUE(
      AreManualAuthenticationArgumentsValid("gaia", "example.com", "task_1"));
  EXPECT_TRUE(AreManualAuthenticationArgumentsValid(
      "gaia", "https://example.com:8443/login", "task_1"));
  EXPECT_TRUE(AreManualAuthenticationArgumentsValid(
      std::string(kMaxRemoteActorIdentifierLength, 'g'),
      std::string(kMaxRemoteActorIdentifierLength, 'd'),
      std::string(kMaxRemoteActorIdentifierLength, 't')));

  // Empty or whitespace-only required fields.
  EXPECT_FALSE(
      AreManualAuthenticationArgumentsValid("", "example.com", "task_1"));
  EXPECT_FALSE(AreManualAuthenticationArgumentsValid("gaia", "", "task_1"));
  EXPECT_FALSE(
      AreManualAuthenticationArgumentsValid("gaia", "example.com", ""));
  EXPECT_FALSE(
      AreManualAuthenticationArgumentsValid("   ", "example.com", "task_1"));
  EXPECT_FALSE(AreManualAuthenticationArgumentsValid("gaia", "   ", "task_1"));
  EXPECT_FALSE(
      AreManualAuthenticationArgumentsValid("gaia", "example.com", "   "));

  // Over-limit lengths.
  EXPECT_FALSE(AreManualAuthenticationArgumentsValid(
      std::string(kMaxRemoteActorIdentifierLength + 1, 'g'), "example.com",
      "task_1"));
  EXPECT_FALSE(AreManualAuthenticationArgumentsValid(
      "gaia", std::string(kMaxRemoteActorIdentifierLength + 1, 'd'), "task_1"));
  EXPECT_FALSE(AreManualAuthenticationArgumentsValid(
      "gaia", "example.com",
      std::string(kMaxRemoteActorIdentifierLength + 1, 't')));

  // Embedded NULs, control chars, and non-ASCII bytes are rejected.
  EXPECT_FALSE(AreManualAuthenticationArgumentsValid(std::string("ga\0ia", 5),
                                                     "example.com", "task_1"));
  EXPECT_FALSE(
      AreManualAuthenticationArgumentsValid("gaia", "example\t.com", "task_1"));
  EXPECT_FALSE(
      AreManualAuthenticationArgumentsValid("gaia", "example.com", "task\x7f"));
  EXPECT_FALSE(
      AreManualAuthenticationArgumentsValid("gaia", "münchen.de", "task_1"));

  for (std::string_view bad_domain : {
           " example.com",
           "example.com ",
           "exa mple.com",
           "http://example.com",
           "https://user:pw@example.com",
           "user:pw@example.com",
           "user@example.com",
           "//example.com",
           "/example.com",
           "\\example.com",
           "http:/example.com",
           "https:\\example.com",
           "127.0.0.1",
           "https://127.0.0.1",
           "[::1]",
           "https://[::1]",
           "localhost",
           "https://localhost:8443",
           "https://sub.localhost",
           "example.com.",
           "example<>.com",
       }) {
    SCOPED_TRACE(bad_domain);
    EXPECT_FALSE(
        AreManualAuthenticationArgumentsValid("gaia", bad_domain, "task_1"));
  }
}

}  // namespace
}  // namespace password_manager
