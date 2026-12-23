// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/password_manager/core/common/remote_actor/remote_actor_credential_sharing_policy.h"

#include <algorithm>
#include <optional>
#include <string>
#include <vector>

#include "base/containers/flat_set.h"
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
  feature_list.InitWithFeatures(
      /*enabled_features=*/{features::kRemoteActorCredentialSharing},
      /*disabled_features=*/{features::kRemoteActorCredentialSharingSearch});
  EXPECT_TRUE(features::RemoteActorCredentialSharingEnabled());
  EXPECT_TRUE(features::RemoteActorCredentialSharingGeminiEnabled());
  EXPECT_FALSE(features::RemoteActorCredentialSharingSearchEnabled());

  const url::Origin gemini_origin =
      url::Origin::Create(GURL("https://gemini.google.com"));
  EXPECT_EQ(GetRemoteActorTypeForOrigin(gemini_origin),
            RemoteActorType::kGemini);
  EXPECT_TRUE(IsRemoteActorCredentialSharingAllowedForOrigin(gemini_origin));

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
  feature_list.InitWithFeatures(
      /*enabled_features=*/{features::kRemoteActorCredentialSharingSearch},
      /*disabled_features=*/{features::kRemoteActorCredentialSharing});
  EXPECT_TRUE(features::RemoteActorCredentialSharingEnabled());
  EXPECT_FALSE(features::RemoteActorCredentialSharingGeminiEnabled());
  EXPECT_TRUE(features::RemoteActorCredentialSharingSearchEnabled());

  for (const char* url :
       {"https://gemini.google.com", "https://www.google.com"}) {
    const url::Origin origin = url::Origin::Create(GURL(url));
    SCOPED_TRACE(origin);
    EXPECT_EQ(GetRemoteActorTypeForOrigin(origin), std::nullopt);
    EXPECT_FALSE(IsRemoteActorCredentialSharingAllowedForOrigin(origin));
  }

  const url::Origin search_origin =
      url::Origin::Create(GURL("https://search.google.com"));
  EXPECT_EQ(GetRemoteActorTypeForOrigin(search_origin),
            RemoteActorType::kSearch);
  EXPECT_TRUE(IsRemoteActorCredentialSharingAllowedForOrigin(search_origin));
}

TEST_F(RemoteActorCredentialSharingPolicyTest,
       DefaultOriginsAndRejectsUnlistedOrNonHttps) {
  EXPECT_EQ(features::kRemoteActorGeminiConfigJson.Get(), "");
  EXPECT_EQ(features::kRemoteActorSearchConfigJson.Get(), "");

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

TEST_F(RemoteActorCredentialSharingPolicyTest,
       IgnoresFinchAllowedHostsOverrides) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeaturesAndParameters(
      {{features::kRemoteActorCredentialSharing,
        {{"gemini_config_json",
          R"({"allowed_hosts": ["https://gemini-canary.corp.google.com"]})"}}},
       {features::kRemoteActorCredentialSharingSearch,
        {{"search_config_json",
          R"({"allowed_hosts": ["https://www.google.com", "https://gemini.google.com"]})"}}}},
      {});

  EXPECT_EQ(features::kRemoteActorGeminiConfigJson.Get(),
            R"({"allowed_hosts": ["https://gemini-canary.corp.google.com"]})");
  EXPECT_EQ(
      features::kRemoteActorSearchConfigJson.Get(),
      R"({"allowed_hosts": ["https://www.google.com", "https://gemini.google.com"]})");

  // Hardcoded defaults remain mapped to their compiled-in actor types and
  // cannot be augmented or remapped via Finch `allowed_hosts`.
  EXPECT_EQ(GetRemoteActorTypeForOrigin(
                url::Origin::Create(GURL("https://gemini.google.com"))),
            RemoteActorType::kGemini);
  EXPECT_EQ(GetRemoteActorTypeForOrigin(
                url::Origin::Create(GURL("https://search.google.com"))),
            RemoteActorType::kSearch);
  EXPECT_EQ(GetRemoteActorTypeForOrigin(url::Origin::Create(
                GURL("https://gemini-canary.corp.google.com"))),
            std::nullopt);
  EXPECT_EQ(GetRemoteActorTypeForOrigin(
                url::Origin::Create(GURL("https://www.google.com"))),
            std::nullopt);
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

TEST_F(RemoteActorCredentialSharingPolicyTest,
       DedicatedProcessOriginsFollowFlags) {
#if BUILDFLAG(IS_IOS)
  EXPECT_TRUE(GetRemoteActorOriginsRequiringDedicatedProcess().empty());
#else
  auto to_origin_set = [](const std::vector<url::Origin>& origins) {
    return base::flat_set<url::Origin>(origins.begin(), origins.end());
  };
  const base::flat_set<url::Origin> kGeminiOrigins = {
      url::Origin::Create(GURL("https://gemini.google.com")),
      url::Origin::Create(GURL("https://gemini.corp.google.com")),
      url::Origin::Create(GURL("https://gemini-preprod.corp.google.com")),
      url::Origin::Create(GURL("https://gemini-staging.corp.google.com")),
      url::Origin::Create(GURL("https://gemini-autopush.corp.google.com")),
  };
  const url::Origin kSearchOrigin =
      url::Origin::Create(GURL("https://search.google.com"));
  base::flat_set<url::Origin> all_origins = kGeminiOrigins;
  all_origins.insert(kSearchOrigin);

  // Default state on Desktop: both parent flags are enabled by the fixture and
  // the origin isolation kill switch is enabled by default.
  EXPECT_EQ(to_origin_set(GetRemoteActorOriginsRequiringDedicatedProcess()),
            all_origins);

  // Disabling Gemini leaves only Search.
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndDisableFeature(features::kRemoteActorCredentialSharing);
    EXPECT_EQ(GetRemoteActorOriginsRequiringDedicatedProcess(),
              std::vector<url::Origin>{kSearchOrigin});
  }

  // Disabling Search leaves only Gemini origins.
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndDisableFeature(
        features::kRemoteActorCredentialSharingSearch);
    EXPECT_EQ(to_origin_set(GetRemoteActorOriginsRequiringDedicatedProcess()),
              kGeminiOrigins);
  }

  // Disabling the origin isolation kill switch returns empty.
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndDisableFeature(
        features::kRemoteActorCredentialSharingOriginIsolation);
    EXPECT_TRUE(GetRemoteActorOriginsRequiringDedicatedProcess().empty());
  }
#endif  // BUILDFLAG(IS_IOS)
}

TEST_F(RemoteActorCredentialSharingPolicyTest,
       AllowedSearchIframeEmbedderOrigin) {
  EXPECT_TRUE(IsAllowedSearchIframeEmbedderOrigin(
      url::Origin::Create(GURL("https://www.google.com"))));
  EXPECT_TRUE(IsAllowedSearchIframeEmbedderOrigin(
      url::Origin::Create(GURL("https://www.google.com:443"))));

  const url::Origin disallowed_origins[] = {
      url::Origin(),
      url::Origin::Create(GURL("https://www.google.com"))
          .DeriveNewOpaqueOrigin(),
      url::Origin::Create(GURL("http://www.google.com")),
      url::Origin::Create(GURL("https://www.google.com:8443")),
      url::Origin::Create(GURL("https://google.com")),
      url::Origin::Create(GURL("https://sub.www.google.com")),
      url::Origin::Create(GURL("https://www.google.co.uk")),
      url::Origin::Create(GURL("https://search.google.com")),
      url::Origin::Create(GURL("https://example.com")),
  };
  for (const auto& origin : disallowed_origins) {
    SCOPED_TRACE(origin);
    EXPECT_FALSE(IsAllowedSearchIframeEmbedderOrigin(origin));
  }
}

TEST_F(RemoteActorCredentialSharingPolicyTest,
       AllowedSearchSubframeOriginPair) {
  const url::Origin kSearchOrigin =
      url::Origin::Create(GURL("https://search.google.com"));
  const url::Origin kGoogleOrigin =
      url::Origin::Create(GURL("https://www.google.com"));
  const url::Origin kGeminiOrigin =
      url::Origin::Create(GURL("https://gemini.google.com"));

  EXPECT_TRUE(IsAllowedSearchSubframeOriginPair(kSearchOrigin, kGoogleOrigin));
  EXPECT_FALSE(IsAllowedSearchSubframeOriginPair(
      kSearchOrigin.DeriveNewOpaqueOrigin(), kGoogleOrigin));
  EXPECT_FALSE(IsAllowedSearchSubframeOriginPair(kGeminiOrigin, kGoogleOrigin));
  EXPECT_FALSE(IsAllowedSearchSubframeOriginPair(kGoogleOrigin, kGoogleOrigin));
  EXPECT_FALSE(IsAllowedSearchSubframeOriginPair(
      kSearchOrigin, url::Origin::Create(GURL("https://example.com"))));

  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      features::kRemoteActorCredentialSharingSearch);
  EXPECT_FALSE(IsAllowedSearchSubframeOriginPair(kSearchOrigin, kGoogleOrigin));
}

TEST_F(RemoteActorCredentialSharingPolicyTest,
       SearchIframeFlagRequiresSearchAndOriginIsolation) {
#if BUILDFLAG(IS_IOS)
  EXPECT_FALSE(features::RemoteActorCredentialSharingSearchIframeEnabled());
#else
  EXPECT_TRUE(features::RemoteActorCredentialSharingSearchIframeEnabled());

  // Disabling the iframe kill switch turns off iframe exposure while keeping
  // dedicated process isolation active for `https://search.google.com`.
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndDisableFeature(
        features::kRemoteActorCredentialSharingSearchIframe);
    EXPECT_FALSE(features::RemoteActorCredentialSharingSearchIframeEnabled());
    EXPECT_TRUE(features::RemoteActorCredentialSharingOriginIsolationEnabled());
    EXPECT_TRUE(std::ranges::contains(
        GetRemoteActorOriginsRequiringDedicatedProcess(),
        url::Origin::Create(GURL("https://search.google.com"))));
  }

  // Disabling origin isolation also turns off iframe exposure.
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndDisableFeature(
        features::kRemoteActorCredentialSharingOriginIsolation);
    EXPECT_FALSE(features::RemoteActorCredentialSharingSearchIframeEnabled());
  }

  // Disabling Search credential sharing also turns off iframe exposure.
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndDisableFeature(
        features::kRemoteActorCredentialSharingSearch);
    EXPECT_FALSE(features::RemoteActorCredentialSharingSearchIframeEnabled());
  }

  // Disabling Gemini credential sharing does not affect Search iframe exposure.
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndDisableFeature(features::kRemoteActorCredentialSharing);
    EXPECT_TRUE(features::RemoteActorCredentialSharingSearchIframeEnabled());
  }
#endif  // BUILDFLAG(IS_IOS)
}

}  // namespace
}  // namespace password_manager
