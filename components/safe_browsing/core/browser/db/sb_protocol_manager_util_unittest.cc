// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/safe_browsing/core/browser/db/sb_protocol_manager_util.h"

#include <algorithm>
#include <array>
#include <string_view>
#include <vector>

#include "base/base64.h"
#include "base/logging.h"
#include "base/strings/escape.h"
#include "base/strings/string_view_util.h"
#include "base/strings/stringprintf.h"
#include "base/test/scoped_feature_list.h"
#include "base/time/time.h"
#include "components/safe_browsing/core/browser/db/sb_protocol_config.h"
#include "components/safe_browsing/core/browser/db/sb_test_util.h"
#include "components/safe_browsing/core/common/features.h"
#include "crypto/hash.h"
#include "net/http/http_request_headers.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

using base::Time;

namespace safe_browsing {

class SBProtocolManagerUtilTest : public testing::Test {};

TEST_F(SBProtocolManagerUtilTest, TestBackOffLogic) {
  size_t error_count = 0, back_off_multiplier = 1;

  // 1 error.
  base::TimeDelta next = SBProtocolManagerUtil::GetNextBackOffInterval(
      &error_count, &back_off_multiplier);
  EXPECT_EQ(1U, error_count);
  EXPECT_EQ(1U, back_off_multiplier);
  EXPECT_LE(base::Minutes(15), next);
  EXPECT_GE(base::Minutes(30), next);

  // 2 errors.
  next = SBProtocolManagerUtil::GetNextBackOffInterval(&error_count,
                                                       &back_off_multiplier);
  EXPECT_EQ(2U, error_count);
  EXPECT_EQ(2U, back_off_multiplier);
  EXPECT_LE(base::Minutes(30), next);
  EXPECT_GE(base::Minutes(60), next);

  // 3 errors.
  next = SBProtocolManagerUtil::GetNextBackOffInterval(&error_count,
                                                       &back_off_multiplier);
  EXPECT_EQ(3U, error_count);
  EXPECT_EQ(4U, back_off_multiplier);
  EXPECT_LE(base::Minutes(60), next);
  EXPECT_GE(base::Minutes(120), next);

  // 4 errors.
  next = SBProtocolManagerUtil::GetNextBackOffInterval(&error_count,
                                                       &back_off_multiplier);
  EXPECT_EQ(4U, error_count);
  EXPECT_EQ(8U, back_off_multiplier);
  EXPECT_LE(base::Minutes(120), next);
  EXPECT_GE(base::Minutes(240), next);

  // 5 errors.
  next = SBProtocolManagerUtil::GetNextBackOffInterval(&error_count,
                                                       &back_off_multiplier);
  EXPECT_EQ(5U, error_count);
  EXPECT_EQ(16U, back_off_multiplier);
  EXPECT_LE(base::Minutes(240), next);
  EXPECT_GE(base::Minutes(480), next);

  // 6 errors.
  next = SBProtocolManagerUtil::GetNextBackOffInterval(&error_count,
                                                       &back_off_multiplier);
  EXPECT_EQ(6U, error_count);
  EXPECT_EQ(32U, back_off_multiplier);
  EXPECT_LE(base::Minutes(480), next);
  EXPECT_GE(base::Minutes(960), next);

  // 7 errors.
  next = SBProtocolManagerUtil::GetNextBackOffInterval(&error_count,
                                                       &back_off_multiplier);
  EXPECT_EQ(7U, error_count);
  EXPECT_EQ(64U, back_off_multiplier);
  EXPECT_LE(base::Minutes(960), next);
  EXPECT_GE(base::Minutes(1920), next);

  // 8 errors, reached max backoff.
  next = SBProtocolManagerUtil::GetNextBackOffInterval(&error_count,
                                                       &back_off_multiplier);
  EXPECT_EQ(8U, error_count);
  EXPECT_EQ(128U, back_off_multiplier);
  EXPECT_EQ(base::Hours(24), next);

  // 9 errors, reached max backoff and multiplier capped.
  next = SBProtocolManagerUtil::GetNextBackOffInterval(&error_count,
                                                       &back_off_multiplier);
  EXPECT_EQ(9U, error_count);
  EXPECT_EQ(128U, back_off_multiplier);
  EXPECT_EQ(base::Hours(24), next);
}

// TODO(crbug.com/372395685): Deprecate with v4.
TEST_F(SBProtocolManagerUtilTest, TestGetRequestUrlAndUpdateHeaders) {
  net::HttpRequestHeaders headers;
  GURL gurl;
  SBProtocolManagerUtil::GetRequestUrlAndHeaders("request_base64", "someMethod",
                                                 GetTestSBProtocolConfig(),
                                                 &gurl, &headers);
  std::string expectedUrl =
      "https://safebrowsing.googleapis.com/v4/someMethod?"
      "$req=request_base64&$ct=application/x-protobuf&key=test_key_param";
  EXPECT_EQ(expectedUrl, gurl.spec());
  EXPECT_THAT(headers.GetHeader("X-HTTP-Method-Override"),
              testing::Optional(std::string("POST")));
}

class SBProtocolManagerUtilUrlParsingTest
    : public testing::TestWithParam<bool> {
 public:
  SBProtocolManagerUtilUrlParsingTest() {
    if (GetParam()) {
      scoped_feature_list_.InitAndEnableFeature(kLocalListsUseSBv5);
    } else {
      scoped_feature_list_.InitAndDisableFeature(kLocalListsUseSBv5);
    }
  }

 protected:
  base::test::ScopedFeatureList scoped_feature_list_;
};

INSTANTIATE_TEST_SUITE_P(All,
                         SBProtocolManagerUtilUrlParsingTest,
                         testing::Bool());

// Tests that we generate the required host/path combinations for testing
// according to the Safe Browsing spec for both v4 and v5.
// See: https://developers.google.com/safe-browsing/v4/urls-hashing
// See: https://developers.google.com/safe-browsing/reference/URLs.and.Hashing
// TODO(crbug.com/372395685): make description v5-only
TEST_P(SBProtocolManagerUtilUrlParsingTest, UrlParsing) {
  std::vector<std::string> hosts, paths;

  GURL url("http://a.b.c/1/2.html?param=1");
  SBProtocolManagerUtil::GenerateHostsToCheck(url, &hosts);
  SBProtocolManagerUtil::GeneratePathsToCheck(url, &paths);
  EXPECT_EQ(hosts.size(), 2u);
  EXPECT_EQ(paths.size(), 4u);
  EXPECT_EQ(hosts[0], "b.c");
  EXPECT_EQ(hosts[1], "a.b.c");

  EXPECT_TRUE(std::ranges::contains(paths, "/1/2.html?param=1"));
  EXPECT_TRUE(std::ranges::contains(paths, "/1/2.html"));
  EXPECT_TRUE(std::ranges::contains(paths, "/1/"));
  EXPECT_TRUE(std::ranges::contains(paths, "/"));

  url = GURL("http://a.b.c.d.e.f.g/1.html");
  SBProtocolManagerUtil::GenerateHostsToCheck(url, &hosts);
  SBProtocolManagerUtil::GeneratePathsToCheck(url, &paths);
  EXPECT_EQ(hosts.size(), 5u);
  EXPECT_EQ(paths.size(), 2u);
  EXPECT_EQ(hosts[0], "f.g");
  EXPECT_EQ(hosts[1], "e.f.g");
  EXPECT_EQ(hosts[2], "d.e.f.g");
  EXPECT_EQ(hosts[3], "c.d.e.f.g");
  EXPECT_EQ(hosts[4], "a.b.c.d.e.f.g");
  EXPECT_TRUE(std::ranges::contains(paths, "/1.html"));
  EXPECT_TRUE(std::ranges::contains(paths, "/"));

  url = GURL("http://a.b/saw-cgi/eBayISAPI.dll/");
  SBProtocolManagerUtil::GeneratePathsToCheck(url, &paths);
  EXPECT_EQ(paths.size(), 3u);
  EXPECT_TRUE(std::ranges::contains(paths, "/saw-cgi/eBayISAPI.dll/"));
  EXPECT_TRUE(std::ranges::contains(paths, "/saw-cgi/"));
  EXPECT_TRUE(std::ranges::contains(paths, "/"));

  url = GURL("http://maps.google.example.com/1");
  SBProtocolManagerUtil::GenerateHostsToCheck(url, &hosts);
  EXPECT_EQ(hosts.size(), 3u);
  EXPECT_EQ(hosts[0], "example.com");
  EXPECT_EQ(hosts[1], "google.example.com");
  EXPECT_EQ(hosts[2], "maps.google.example.com");

  url = GURL("http://some.example.co.uk/1");
  SBProtocolManagerUtil::GenerateHostsToCheck(url, &hosts);
  if (GetParam()) {
    EXPECT_EQ(hosts.size(), 2u);
    EXPECT_EQ(hosts[0], "example.co.uk");
    EXPECT_EQ(hosts[1], "some.example.co.uk");
  } else {
    EXPECT_EQ(hosts.size(), 3u);
    EXPECT_EQ(hosts[0], "co.uk");
    EXPECT_EQ(hosts[1], "example.co.uk");
    EXPECT_EQ(hosts[2], "some.example.co.uk");
  }

  url = GURL("http://a.b.c.d.e.f.co.uk/1");
  SBProtocolManagerUtil::GenerateHostsToCheck(url, &hosts);
  EXPECT_EQ(hosts.size(), 5u);
  if (GetParam()) {
    EXPECT_EQ(hosts[0], "f.co.uk");
    EXPECT_EQ(hosts[1], "e.f.co.uk");
    EXPECT_EQ(hosts[2], "d.e.f.co.uk");
    EXPECT_EQ(hosts[3], "c.d.e.f.co.uk");
    EXPECT_EQ(hosts[4], "a.b.c.d.e.f.co.uk");
  } else {
    EXPECT_EQ(hosts[0], "co.uk");
    EXPECT_EQ(hosts[1], "f.co.uk");
    EXPECT_EQ(hosts[2], "e.f.co.uk");
    EXPECT_EQ(hosts[3], "d.e.f.co.uk");
    EXPECT_EQ(hosts[4], "a.b.c.d.e.f.co.uk");
  }

  url = GURL("http://example.com/1");
  SBProtocolManagerUtil::GenerateHostsToCheck(url, &hosts);
  EXPECT_EQ(hosts.size(), 1u);
  EXPECT_EQ(hosts[0], "example.com");

  url = GURL("http://localhost/1");
  SBProtocolManagerUtil::GenerateHostsToCheck(url, &hosts);
  EXPECT_EQ(hosts.size(), 1u);
  EXPECT_EQ(hosts[0], "localhost");

  // An internal registry does not count as the eTLD, so appspot.com is the
  // eTLD+1 for v5.
  url = GURL("http://a.foo.appspot.com/1");
  SBProtocolManagerUtil::GenerateHostsToCheck(url, &hosts);
  EXPECT_EQ(hosts.size(), 3u);
  EXPECT_EQ(hosts[0], "appspot.com");
  EXPECT_EQ(hosts[1], "foo.appspot.com");
  EXPECT_EQ(hosts[2], "a.foo.appspot.com");

  // A case where it's not in the registry at all, so v5 falls back to the
  // TLD+1.
  url = GURL("http://a.b.c.domain.test/1");
  SBProtocolManagerUtil::GenerateHostsToCheck(url, &hosts);
  EXPECT_EQ(hosts.size(), 4u);
  EXPECT_EQ(hosts[0], "domain.test");
  EXPECT_EQ(hosts[1], "c.domain.test");
  EXPECT_EQ(hosts[2], "b.c.domain.test");
  EXPECT_EQ(hosts[3], "a.b.c.domain.test");

  url = GURL("http://co.uk/1");
  SBProtocolManagerUtil::GenerateHostsToCheck(url, &hosts);
  EXPECT_EQ(hosts.size(), 1u);
  EXPECT_EQ(hosts[0], "co.uk");

  // Case that is not canonicalized initially.
  url = GURL("http://a.b.example.com./1");
  SBProtocolManagerUtil::GenerateHostsToCheck(url, &hosts);
  EXPECT_EQ(hosts.size(), 3u);
  EXPECT_EQ(hosts[0], "example.com");
  EXPECT_EQ(hosts[1], "b.example.com");
  EXPECT_EQ(hosts[2], "a.b.example.com");

  // Another case that is not canonicalized initially.
  url = GURL("http://.a.co.uk/1");
  SBProtocolManagerUtil::GenerateHostsToCheck(url, &hosts);
  if (GetParam()) {
    EXPECT_EQ(hosts.size(), 1u);
    EXPECT_EQ(hosts[0], "a.co.uk");
  } else {
    EXPECT_EQ(hosts.size(), 2u);
    EXPECT_EQ(hosts[0], "co.uk");
    EXPECT_EQ(hosts[1], "a.co.uk");
  }

  // Host containing '*' (which GURL escapes to "%2A", while Safe Browsing
  // canonicalization unescapes it back to '*') and '%20' (which Safe Browsing
  // canonicalization keeps escaped as "%20").
  url = GURL("http://a.%20b*c.co.uk/1");
  SBProtocolManagerUtil::GenerateHostsToCheck(url, &hosts);
  if (GetParam()) {
    EXPECT_EQ(hosts.size(), 2u);
    EXPECT_EQ(hosts[0], "%20b*c.co.uk");
    EXPECT_EQ(hosts[1], "a.%20b*c.co.uk");
  } else {
    EXPECT_EQ(hosts.size(), 3u);
    EXPECT_EQ(hosts[0], "co.uk");
    EXPECT_EQ(hosts[1], "%20b*c.co.uk");
    EXPECT_EQ(hosts[2], "a.%20b*c.co.uk");
  }
}

TEST_P(SBProtocolManagerUtilUrlParsingTest, NonCanonicalizableUrls) {
  struct TestCase {
    std::string_view url;
    bool expected_is_standard;
    bool expected_has_host;
  };
  static constexpr std::array<TestCase, 10> kTests = {{
      {"https://./", /*expected_is_standard=*/true, /*expected_has_host=*/true},
      {"https://./Foo.Bar/baz", /*expected_is_standard=*/true,
       /*expected_has_host=*/true},
      {"http://.../Foo.Bar/baz?q=1", /*expected_is_standard=*/true,
       /*expected_has_host=*/true},
      {"https://.:8080/Foo.Bar", /*expected_is_standard=*/true,
       /*expected_has_host=*/true},
      {"file:///Foo.Bar/baz", /*expected_is_standard=*/true,
       /*expected_has_host=*/false},
      {"file://example.com/Foo.Bar/baz", /*expected_is_standard=*/true,
       /*expected_has_host=*/true},
      {"file://1.2.3.4/Foo.Bar", /*expected_is_standard=*/true,
       /*expected_has_host=*/true},
      {"file://..localhost../C:/Foo.Bar", /*expected_is_standard=*/true,
       /*expected_has_host=*/true},
      {"filesystem:https://example.com/temporary/Foo.Bar",
       /*expected_is_standard=*/true, /*expected_has_host=*/false},
      {"git://Example.Com/Foo.Bar", /*expected_is_standard=*/false,
       /*expected_has_host=*/true},
  }};
  for (const TestCase& test : kTests) {
    SCOPED_TRACE(test.url);
    GURL url(test.url);
    ASSERT_TRUE(url.is_valid());
    ASSERT_EQ(url.IsStandard(), test.expected_is_standard);
    ASSERT_EQ(url.has_host(), test.expected_has_host);

    // Pre-populate outputs to verify they are left unchanged.
    std::string canonicalized_hostname = "existing_host";
    std::string canonicalized_path = "/existing_path";
    std::string canonicalized_query = "existing_query";
    SBProtocolManagerUtil::CanonicalizeUrl(url, &canonicalized_hostname,
                                           &canonicalized_path,
                                           &canonicalized_query);
    EXPECT_EQ(canonicalized_hostname, "existing_host");
    EXPECT_EQ(canonicalized_path, "/existing_path");
    EXPECT_EQ(canonicalized_query, "existing_query");

    std::vector<FullHashStr> full_hashes = {"existing_hash"};
    SBProtocolManagerUtil::UrlToFullHashes(url, &full_hashes);
    EXPECT_THAT(full_hashes, testing::ElementsAre("existing_hash"));
  }
}

TEST_P(SBProtocolManagerUtilUrlParsingTest,
       UrlToFullHashes_CanonicalizableEdgeCases) {
  std::vector<FullHashStr> ip_hashes;
  SBProtocolManagerUtil::UrlToFullHashes(GURL("http://1.2.3.4/Foo.Bar"),
                                         &ip_hashes);
  EXPECT_THAT(
      ip_hashes,
      testing::UnorderedElementsAre(
          std::string(base::as_string_view(crypto::hash::Sha256("1.2.3.4/"))),
          std::string(
              base::as_string_view(crypto::hash::Sha256("1.2.3.4/Foo.Bar")))));

  std::vector<FullHashStr> dotted_host_hashes;
  SBProtocolManagerUtil::UrlToFullHashes(
      GURL("https://..example.com../Foo.Bar"), &dotted_host_hashes);
  EXPECT_THAT(dotted_host_hashes,
              testing::UnorderedElementsAre(
                  std::string(base::as_string_view(
                      crypto::hash::Sha256("example.com/"))),
                  std::string(base::as_string_view(
                      crypto::hash::Sha256("example.com/Foo.Bar")))));
}

// Tests the url canonicalization according to the Safe Browsing spec.
// For v4, see: https://developers.google.com/safe-browsing/v4/urls-hashing
// For v5, see:
// https://developers.google.com/safe-browsing/reference/URLs.and.Hashing
// TODO(crbug.com/372395685): remove v4 references in this file.
TEST_F(SBProtocolManagerUtilTest, CanonicalizeUrl) {
  struct TestCase {
    std::string_view input_url;
    std::string_view expected_canonicalized_hostname;
    std::string_view expected_canonicalized_path;
    std::string_view expected_canonicalized_query;
  };
  constexpr std::array<TestCase, 37> tests = {{
      {"http://host/%25%32%35", "host", "/%25", ""},
      {"http://host/%25%32%35%25%32%35", "host", "/%25%25", ""},
      {"http://host/%2525252525252525", "host", "/%25", ""},
      {"http://host/asdf%25%32%35asd", "host", "/asdf%25asd", ""},
      {"http://host/%%%25%32%35asd%%", "host", "/%25%25%25asd%25%25", ""},
      {"http://host/%%%25%32%35asd%%", "host", "/%25%25%25asd%25%25", ""},
      {"http://www.google.com/", "www.google.com", "/", ""},
      {"http://%31%36%38%2e%31%38%38%2e%39%39%2e%32%36/"
       "%2E%73%65%63%75%72%65/"
       "%77"
       "%77%77%2E%65%62%61%79%2E%63%6F%6D/",
       "168.188.99.26", "/.secure/www.ebay.com/", ""},
      {"http://195.127.0.11/uploads/%20%20%20%20/.verify/"
       ".eBaysecure=updateuserd"
       "ataxplimnbqmn-xplmvalidateinfoswqpcmlx=hgplmcx/",
       "195.127.0.11",
       "/uploads/%20%20%20%20/.verify/"
       ".eBaysecure=updateuserdataxplimnbqmn-xplmv"
       "alidateinfoswqpcmlx=hgplmcx/",
       ""},
      {"http://host.com/"
       "%257Ea%2521b%2540c%2523d%2524e%25f%255E00%252611%252A"
       "22%252833%252944_55%252B",
       "host.com", "/~a!b@c%23d$e%25f^00&11*22(33)44_55+", ""},
      {"http://3279880203/blah", "195.127.0.11", "/blah", ""},
      {"http://www.google.com/blah/..", "www.google.com", "/", ""},
      {"http://www.google.com/blah#fraq", "www.google.com", "/blah", ""},
      {"http://www.GOOgle.com/", "www.google.com", "/", ""},
      {"http://www.google.com.../", "www.google.com", "/", ""},
      {"http://www.google.com/q?", "www.google.com", "/q", ""},
      {"http://www.google.com/q?r?", "www.google.com", "/q", "r?"},
      {"http://www.google.com/q?r?s", "www.google.com", "/q", "r?s"},
      {"http://evil.com/foo#bar#baz", "evil.com", "/foo", ""},
      {"http://evil.com/foo;", "evil.com", "/foo;", ""},
      {"http://evil.com/foo?bar;", "evil.com", "/foo", "bar;"},
      {"http://notrailingslash.com", "notrailingslash.com", "/", ""},
      {"http://www.gotaport.com:1234/", "www.gotaport.com", "/", ""},
      {"  http://www.google.com/  ", "www.google.com", "/", ""},
      {"http:// leadingspace.com/", "%20leadingspace.com", "/", ""},
      {"http://%20leadingspace.com/", "%20leadingspace.com", "/", ""},
      {"https://www.securesite.com/", "www.securesite.com", "/", ""},
      {"http://host.com/ab%23cd", "host.com", "/ab%23cd", ""},
      {"http://host%7d.com//twoslashes?more//slashes", "host}.com",
       "/twoslashes", "more//slashes"},
      {"http://host.com/abc?val=xyz#anything", "host.com", "/abc", "val=xyz"},
      {"http://abc:def@host.com/xyz", "host.com", "/xyz", ""},
      {"http://host%7d.com/abc/%2e%2e%2fdef", "host}.com", "/def", ""},
      {"http://.......host...com.....//abc/////def%2F%2F%2Fxyz", "host.com",
       "/abc/def/xyz", ""},
      {"ftp://host.com/foo?bar", "host.com", "/foo", "bar"},
      {"data:text/html;charset=utf-8,%0D%0A", "", "", ""},
      {"javascript:alert()", "", "", ""},
      {"mailto:abc@example.com", "", "", ""},
  }};
  for (const TestCase& test : tests) {
    SCOPED_TRACE(base::StringPrintf("Test: %s", test.input_url.data()));
    GURL url(test.input_url);

    std::string canonicalized_hostname;
    std::string canonicalized_path;
    std::string canonicalized_query;
    SBProtocolManagerUtil::CanonicalizeUrl(url, &canonicalized_hostname,
                                           &canonicalized_path,
                                           &canonicalized_query);

    EXPECT_EQ(test.expected_canonicalized_hostname, canonicalized_hostname);
    EXPECT_EQ(test.expected_canonicalized_path, canonicalized_path);
    EXPECT_EQ(test.expected_canonicalized_query, canonicalized_query);
  }
}

TEST_F(SBProtocolManagerUtilTest, TestFullHashToHashPrefix) {
  const std::string full_hash = "abcdefgh";
  std::vector<std::tuple<bool, std::string, PrefixSize, std::string>>
      test_cases = {
          std::make_tuple(true, "", 0, ""),
          std::make_tuple(false, "", kMinHashPrefixLength, ""),
          std::make_tuple(true, "a", 1, full_hash),
          std::make_tuple(true, "abcd", kMinHashPrefixLength, full_hash),
          std::make_tuple(true, "abcde", kMinHashPrefixLength + 1, full_hash)};
  for (size_t i = 0; i < test_cases.size(); i++) {
    DVLOG(1) << "Running case: " << i;
    bool success = std::get<0>(test_cases[i]);
    const auto& expected_prefix = std::get<1>(test_cases[i]);
    const PrefixSize& prefix_size = std::get<2>(test_cases[i]);
    const auto& input_full_hash = std::get<3>(test_cases[i]);
    std::string prefix;
    ASSERT_EQ(success, SBProtocolManagerUtil::FullHashToHashPrefix(
                           input_full_hash, prefix_size, &prefix));
    if (success) {
      ASSERT_EQ(expected_prefix, prefix);
    }
  }
}

TEST_F(SBProtocolManagerUtilTest, TestGetHashPrefix) {
  EXPECT_EQ(
      SBProtocolManagerUtil::GetHashPrefix("abcd1111111111111111111111111111"),
      "abcd");
  EXPECT_EQ(
      SBProtocolManagerUtil::GetHashPrefix("dcba1111111111111111111111111111"),
      "dcba");
}

TEST_F(SBProtocolManagerUtilTest, SetV5UserAgentHeader) {
  SBProtocolConfig config(/*client_name=*/"client",
                          /*disable_auto_update=*/false,
                          /*key_param=*/"",
                          /*version=*/"1.0");
  net::HttpRequestHeaders headers;
  SBProtocolManagerUtil::SetV5UserAgentHeader(&headers, config);
  std::optional<std::string> user_agent =
      headers.GetHeader(net::HttpRequestHeaders::kUserAgent);
  ASSERT_TRUE(user_agent.has_value());
  EXPECT_EQ(*user_agent, "client 1.0");
}

}  // namespace safe_browsing
