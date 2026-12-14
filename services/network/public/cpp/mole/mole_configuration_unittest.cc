// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "services/network/public/cpp/mole/mole_configuration.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace network::mole {
namespace {

MoleCredentialKey MakeValidKey(bool issuance = true,
                               std::vector<uint8_t> pk = {0x01, 0x02},
                               std::vector<uint8_t> ctx = {'c', 't', 'x'}) {
  return MoleCredentialKey::Create(/*credential_type=*/1, "P256-SHA256",
                                   std::move(pk), std::move(ctx),
                                   /*balance_width=*/16, issuance)
      .value();
}

TEST(MoleConfigurationTest, ConfigurationConstantsWithinExpectedBounds) {
  EXPECT_EQ(kMinBalanceWidth, 16);
  EXPECT_EQ(kMaxBalanceWidth, 64);
}

TEST(MoleConfigurationTest, CanonicalizesValidHttpsAndLoopbackOriginsAndUrls) {
  EXPECT_EQ(ParseAllowedMoleOrigin("HTTPS://MOD.EXAMPLE:443"),
            url::Origin::Create(GURL("https://mod.example/")));
  EXPECT_EQ(ParseAllowedMoleOrigin("https://mod.example/"),
            url::Origin::Create(GURL("https://mod.example/")));
  EXPECT_EQ(ParseAllowedMoleOrigin("http://127.0.0.1:8080"),
            url::Origin::Create(GURL("http://127.0.0.1:8080/")));
  EXPECT_EQ(ParseAllowedMoleOrigin("http://[::1]:9090"),
            url::Origin::Create(GURL("http://[::1]:9090/")));
  EXPECT_TRUE(
      IsAllowedMoleOrigin(url::Origin::Create(GURL("https://mod.example/"))));
  EXPECT_TRUE(
      IsAllowedMoleOrigin(url::Origin::Create(GURL("http://127.0.0.1:8080/"))));

  EXPECT_EQ(ParseAllowedMoleUrl("HTTPS://MOD.EXAMPLE:443"),
            GURL("https://mod.example/"));
  EXPECT_EQ(ParseAllowedMoleUrl("https://mod.example/v1"),
            GURL("https://mod.example/v1"));
  EXPECT_TRUE(IsAllowedMoleUrl(GURL("https://mod.example/")));
  EXPECT_TRUE(IsAllowedMoleUrl(GURL("https://mod.example/v1")));
  // Loopback HTTP URLs are potentially trustworthy per W3C Secure Contexts.
  EXPECT_EQ(ParseAllowedMoleUrl("http://127.0.0.1:8080"),
            GURL("http://127.0.0.1:8080/"));
  EXPECT_EQ(ParseAllowedMoleUrl("http://localhost:8080/mod"),
            GURL("http://localhost:8080/mod"));
  EXPECT_EQ(ParseAllowedMoleUrl("http://sub.localhost:8080/mod"),
            GURL("http://sub.localhost:8080/mod"));
  EXPECT_EQ(ParseAllowedMoleUrl("http://[::1]:9090/mod"),
            GURL("http://[::1]:9090/mod"));
  EXPECT_TRUE(IsAllowedMoleUrl(GURL("http://127.0.0.1:8080/")));
  // URLs whose canonicalized spec exceeds kMaxMoleUrlLength after encoding are
  // rejected even when the raw input is <= kMaxMoleUrlLength.
  const std::string expanded_url =
      "https://mod.example/" + std::string(1000, '<') + "x";
  EXPECT_LE(expanded_url.size(), kMaxMoleUrlLength);
  EXPECT_FALSE(ParseAllowedMoleUrl(expanded_url).has_value());
  EXPECT_FALSE(IsAllowedMoleUrl(GURL(expanded_url)));
}

TEST(MoleConfigurationTest, RejectsDisallowedModeratorOriginsAndUrls) {
  static constexpr std::string_view kBadUrls[] = {
      "http://mod.example/path",
      "http://192.168.1.1/path",
      "http://localhost.evil.example/path",
      "http://foo.linux.test/path",
      "https://mod.example:0/path",
      "http://127.0.0.1:0/path",
      "file:///etc/passwd",
      "file://localhost/etc/passwd",
      "javascript:alert(1)",
      "data:text/plain,hello",
      "ftp://mod.example/path",
      "https://user:pass@mod.example/path",
      "https://user@mod.example/path",
      "https://mod.example/path#fragment",
      "https://mod.example/path?query=1",
      "https://mod.example/?k=v",
      "not-a-url",
      "",
  };

  for (std::string_view bad_url : kBadUrls) {
    SCOPED_TRACE(bad_url);
    EXPECT_FALSE(ParseAllowedMoleUrl(bad_url).has_value());
    EXPECT_FALSE(IsAllowedMoleUrl(GURL(bad_url)));
    EXPECT_FALSE(ParseAllowedMoleOrigin(bad_url).has_value());
  }

  // Control characters, whitespace, and embedded CR/LF/TAB are rejected before
  // WHATWG GURL canonicalization can strip them.
  static constexpr std::string_view kControlOrWhitespaceUrls[] = {
      " https://mod.example/path",
      "https://mod.example/path ",
      "https://mod\r\n.example/path",
      "https://mod.example/pa\tth",
      std::string_view("https://mod.example/\x01path", 25),
      std::string_view("https://mod.example/\x7fpath", 25),
      std::string_view("https://mod.example/\0path", 25),
  };
  for (std::string_view raw : kControlOrWhitespaceUrls) {
    EXPECT_FALSE(ParseAllowedMoleUrl(raw).has_value());
    EXPECT_FALSE(ParseAllowedMoleOrigin(raw).has_value());
  }

  // Non-root paths, empty userinfo markers, backslashes, and dot-segments are
  // rejected for origins even if GURL would normalize them to root.
  EXPECT_FALSE(ParseAllowedMoleOrigin("https://mod.example/api").has_value());
  EXPECT_FALSE(ParseAllowedMoleOrigin("http://127.0.0.1:8080/mod").has_value());
  EXPECT_FALSE(ParseAllowedMoleOrigin("https://@mod.example").has_value());
  EXPECT_FALSE(ParseAllowedMoleOrigin("https://mod.example/a/..").has_value());
  EXPECT_FALSE(ParseAllowedMoleOrigin("https://mod.example\\").has_value());
  EXPECT_FALSE(ParseAllowedMoleOrigin("https://mod.example\\.").has_value());
  EXPECT_FALSE(
      ParseAllowedMoleOrigin("https://mod.example\\a\\..").has_value());
  EXPECT_FALSE(ParseAllowedMoleOrigin("https://mod.example:0").has_value());
  EXPECT_FALSE(IsAllowedMoleOrigin(url::Origin()));
  EXPECT_FALSE(
      IsAllowedMoleOrigin(url::Origin::Create(GURL("http://mod.example/"))));
  EXPECT_FALSE(
      IsAllowedMoleOrigin(url::Origin::Create(GURL("http://foo.linux.test/"))));
  EXPECT_FALSE(
      IsAllowedMoleOrigin(url::Origin::Create(GURL("https://mod.example:0/"))));
  EXPECT_FALSE(
      IsAllowedMoleOrigin(url::Origin::Create(GURL("file:///etc/passwd"))));

  // Origin length cap aligns with canonical URL spec (including trailing '/').
  std::string exact_2048_origin = "https://";
  while (exact_2048_origin.size() + 4 < kMaxMoleUrlLength) {
    exact_2048_origin += "a.";
  }
  exact_2048_origin.resize(kMaxMoleUrlLength - 4, 'a');
  exact_2048_origin += ".com";
  ASSERT_EQ(exact_2048_origin.size(), kMaxMoleUrlLength);
  // Adding the canonical trailing '/' pushes spec size to kMaxMoleUrlLength+1.
  EXPECT_FALSE(ParseAllowedMoleOrigin(exact_2048_origin).has_value());
  EXPECT_FALSE(
      IsAllowedMoleOrigin(url::Origin::Create(GURL(exact_2048_origin))));

  const std::string oversized =
      "https://mod.example/" + std::string(kMaxMoleUrlLength, 'a');
  EXPECT_FALSE(ParseAllowedMoleUrl(oversized).has_value());
  EXPECT_FALSE(IsAllowedMoleUrl(GURL(oversized)));
}

TEST(MoleConfigurationTest, FindModeratorLookupAndFindIssuanceKey) {
  const url::Origin origin = url::Origin::Create(GURL("https://mod.example/"));
  std::vector<MoleCredentialKey> keys = {
      MakeValidKey(/*issuance=*/false, {0x01}, {'v', '1'}),
      MakeValidKey(/*issuance=*/true, {0x02}, {'v', '2'}),
  };

  std::optional<MoleModeratorConfiguration> moderator =
      MoleModeratorConfiguration::Create(
          origin, GURL("https://mod.example/issue"),
          GURL("https://mod.example/present"),
          GURL("https://mod.example/finalize"), std::move(keys));
  ASSERT_TRUE(moderator.has_value());

  std::optional<MoleConfigurationBundle> bundle =
      MoleConfigurationBundle::Create({std::move(*moderator)});
  ASSERT_TRUE(bundle.has_value());

  const MoleModeratorConfiguration* mod = bundle->FindModerator(origin);
  ASSERT_NE(mod, nullptr);
  EXPECT_EQ(mod, bundle->FindModerator(url::Origin::Create(
                     GURL("HTTPS://MOD.EXAMPLE:443/path"))));
  EXPECT_EQ(mod->moderator_origin(), origin);
  EXPECT_EQ(mod->issue_url(), GURL("https://mod.example/issue"));
  EXPECT_EQ(mod->present_url(), GURL("https://mod.example/present"));
  EXPECT_EQ(mod->finalize_url(), GURL("https://mod.example/finalize"));
  ASSERT_EQ(mod->credential_keys().size(), 2u);

  const MoleCredentialKey* issuance_key = mod->FindIssuanceKey();
  ASSERT_NE(issuance_key, nullptr);
  EXPECT_EQ(issuance_key->public_key(), std::vector<uint8_t>{0x02});
  EXPECT_TRUE(issuance_key->issuance());

  EXPECT_EQ(bundle->FindModerator(
                url::Origin::Create(GURL("https://unknown.example"))),
            nullptr);
  EXPECT_EQ(
      bundle->FindModerator(url::Origin::Create(GURL("http://mod.example"))),
      nullptr);
  EXPECT_EQ(bundle->FindModerator(url::Origin()), nullptr);
}

TEST(MoleConfigurationTest, ValidatedFactoriesEnforceInvariants) {
  // Reserved credential_type == 0 is rejected.
  EXPECT_FALSE(MoleCredentialKey::Create(/*credential_type=*/0, "P256-SHA256",
                                         {0x01}, {'c'}, 16, true)
                   .has_value());
  // Empty fields, non-printable/whitespace ciphersuites, and out-of-bounds
  // balance_width are rejected.
  EXPECT_FALSE(
      MoleCredentialKey::Create(1, "", {0x01}, {'c'}, 16, true).has_value());
  EXPECT_FALSE(
      MoleCredentialKey::Create(1, "P256 SHA256", {0x01}, {'c'}, 16, true)
          .has_value());
  EXPECT_FALSE(
      MoleCredentialKey::Create(1, "P256\nSHA256", {0x01}, {'c'}, 16, true)
          .has_value());
  EXPECT_FALSE(MoleCredentialKey::Create(1, std::string("P256\0SHA", 8), {0x01},
                                         {'c'}, 16, true)
                   .has_value());
  EXPECT_FALSE(
      MoleCredentialKey::Create(1, "P256-\xFF", {0x01}, {'c'}, 16, true)
          .has_value());
  EXPECT_FALSE(MoleCredentialKey::Create(1, "P256-SHA256", {}, {'c'}, 16, true)
                   .has_value());
  EXPECT_FALSE(MoleCredentialKey::Create(1, "P256-SHA256", {0x01}, {}, 16, true)
                   .has_value());
  EXPECT_FALSE(
      MoleCredentialKey::Create(1, "P256-SHA256", {0x01}, {'c'}, 15, true)
          .has_value());
  EXPECT_FALSE(
      MoleCredentialKey::Create(1, "P256-SHA256", {0x01}, {'c'}, 65, true)
          .has_value());

  const url::Origin origin = url::Origin::Create(GURL("https://mod.example"));
  // HTTPS moderator with loopback HTTP endpoint is rejected.
  EXPECT_FALSE(MoleModeratorConfiguration::Create(
                   origin, GURL("http://127.0.0.1:8080/issue"),
                   GURL("https://mod.example/present"),
                   GURL("https://mod.example/finalize"), {MakeValidKey()})
                   .has_value());
  // Multiple issuance=true keys for the same (credential_type, ciphersuite)
  // are rejected.
  EXPECT_FALSE(MoleModeratorConfiguration::Create(
                   origin, GURL("https://mod.example/issue"),
                   GURL("https://mod.example/present"),
                   GURL("https://mod.example/finalize"),
                   {MakeValidKey(true, {0x01}, {'a'}),
                    MakeValidKey(true, {0x02}, {'b'})})
                   .has_value());
  // Retiring-only key set is valid; FindIssuanceKey returns nullptr.
  std::optional<MoleModeratorConfiguration> retiring =
      MoleModeratorConfiguration::Create(
          origin, GURL("https://mod.example/issue"),
          GURL("https://mod.example/present"),
          GURL("https://mod.example/finalize"), {MakeValidKey(false)});
  ASSERT_TRUE(retiring.has_value());
  EXPECT_EQ(retiring->FindIssuanceKey(), nullptr);

  // Exceeding kMaxCredentialKeysPerModerator is rejected.
  std::vector<MoleCredentialKey> too_many_keys;
  for (size_t i = 0; i <= kMaxCredentialKeysPerModerator; ++i) {
    too_many_keys.push_back(MakeValidKey(
        /*issuance=*/i == 0, {static_cast<uint8_t>(i + 1)}, {'c'}));
  }
  EXPECT_FALSE(MoleModeratorConfiguration::Create(
                   origin, GURL("https://mod.example/issue"),
                   GURL("https://mod.example/present"),
                   GURL("https://mod.example/finalize"),
                   std::move(too_many_keys))
                   .has_value());

  // Duplicate moderator origins in bundle are rejected.
  MoleModeratorConfiguration mod1 = *retiring;
  MoleModeratorConfiguration mod2 = *retiring;
  EXPECT_FALSE(MoleConfigurationBundle::Create({mod1, mod2}).has_value());
}

}  // namespace
}  // namespace network::mole
