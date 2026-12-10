// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/enterprise/net/core/utils.h"

#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "base/containers/flat_map.h"
#include "base/json/json_reader.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "base/strings/stringprintf.h"
#include "base/test/scoped_feature_list.h"
#include "base/time/time.h"
#include "base/values.h"
#include "build/build_config.h"
#include "components/enterprise/net/core/features.h"
#include "components/enterprise/net/core/prefs.h"
#include "components/prefs/testing_pref_service.h"
#include "net/base/auth.h"
#include "net/base/proxy_chain.h"
#include "net/base/proxy_server.h"
#include "net/base/proxy_string_util.h"
#include "net/http/http_response_headers.h"
#include "net/proxy_resolution/proxy_config.h"
#include "net/proxy_resolution/proxy_host_matching_rules.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"
#include "url/url_constants.h"

namespace enterprise_net {

namespace {

using ::testing::ElementsAre;
using ::testing::Eq;
using ::testing::Pair;
using ::testing::UnorderedElementsAre;

// Constants for test values.
constexpr char kTestPvdId[] = "api.example.com";

constexpr char kTestProxyHost1[] = "proxy1.example.com:443";
constexpr char kTestProxyHost2[] = "proxy2.example.com:443";
constexpr char kTestProxyHost3[] = "proxy3.example.com:443";

constexpr char kTestProxyIdentity1[] = "test-proxy-1";
constexpr char kTestProxyIdentity2[] = "test-proxy-2";
constexpr char kTestProxyIdentity3[] = "test-proxy-3";

constexpr char kTestDomain[] = "test.domain.com";
constexpr char kTestSubnet[] = "10.0.0.0/8";
constexpr uint16_t kTestPort = 443;
constexpr char kTestProfileId[] = "test-profile-id";
constexpr char kTestAcceptLanguages[] = "en-US,en;q=0.9";

constexpr char kTestHeaderKeyResourceKey[] = "x-resource-key";
constexpr char kTestHeaderKeyProfileId[] = "x-profile-id";
constexpr char kTestHeaderKeyLanguages[] = "x-languages";

net::ProxyChain MakeHttpsProxyChain(const std::string& host_and_port) {
  return net::ProxyChain(net::ProxyUriToProxyServer(
      host_and_port, net::ProxyServer::SCHEME_HTTPS));
}

net::ProxyChain MakeHttpProxyChain(const std::string& host_and_port) {
  return net::ProxyChain(
      net::ProxyUriToProxyServer(host_and_port, net::ProxyServer::SCHEME_HTTP));
}

net::ProxyChain MakeSocks5ProxyChain(const std::string& host_and_port) {
  return net::ProxyChain(net::ProxyUriToProxyServer(
      host_and_port, net::ProxyServer::SCHEME_SOCKS5));
}

ProvisioningDomainProxyConfig::RoutingRule MakeRoutingRule(
    std::vector<std::string> proxies,
    net::ProxyHostMatchingRules matchers) {
  return ProvisioningDomainProxyConfig::RoutingRule(std::move(proxies),
                                                    std::move(matchers));
}

// Returns the destination matcher expected for `host` combined with `port`.
// Platforms that do not support port matchers strip the port at parse time and
// match the whole host instead.
std::string ExpectedPortMatcher(std::string_view host, uint16_t port) {
#if BUILDFLAG(IS_IOS)
  return std::string(host);
#else
  return base::StrCat({host, ":", base::NumberToString(port)});
#endif
}

// Returns the destination matchers expected for a plain `host` entry in
// `domains`. iOS widens plain hosts to `*.<host>` to mirror WebKit's suffix
// matching, and the wildcard entry keeps matching `host` itself.
std::vector<std::string> ExpectedDomainMatchers(std::string_view host) {
#if BUILDFLAG(IS_IOS)
  return {base::StrCat({"*.", host}), std::string(host)};
#else
  return {std::string(host)};
#endif
}

// Returns the string form of every rule in `matchers`, in evaluation order.
std::vector<std::string> MatcherStrings(
    const net::ProxyHostMatchingRules& matchers) {
  std::vector<std::string> strings;
  for (const auto& rule : matchers.rules()) {
    strings.push_back(rule->ToString());
  }
  return strings;
}

// Returns a "proxy-match" rule dictionary routing `domains` through "proxy1".
base::DictValue MakeDomainMatchDict(const std::vector<std::string>& domains) {
  base::ListValue domains_list;
  for (const std::string& domain : domains) {
    domains_list.Append(domain);
  }
  base::ListValue proxies;
  proxies.Append("proxy1");

  base::DictValue match_dict;
  match_dict.Set("domains", std::move(domains_list));
  match_dict.Set("proxies", std::move(proxies));
  return match_dict;
}

// Constructs a comprehensive valid PvD JSON response string matching the
// official protocol draft.
std::string GetValidPvdJsonResponse() {
  return base::StringPrintf(
      R"({
  "identifier": "%s",
  "expires": "2026-03-01T12:00:00Z",
  "proxies": [
    {
      "protocol": "https-connect",
      "proxy": "%s",
      "identifier": "%s",
      "google_chrome": {
        "auth": {
          "type": "profile_bearer_token",
          "scope": "cloud_secure_gateway"
        },
        "extra_headers": [
          {
            "key": "x-chrome-custom",
            "constant": "custom-value"
          },
          {
            "key": "x-profile-id",
            "variable": "${profile_id}"
          }
        ]
      }
    },
    {
      "protocol": "https-connect",
      "proxy": "%s",
      "identifier": "%s"
    },
    {
      "protocol": "https-connect",
      "proxy": "%s",
      "identifier": "%s"
    }
  ],
  "proxy-match": [
    {
      "domains": ["%s"],
      "subnets": ["%s"],
      "ports": [%d],
      "proxies": ["%s"]
    },
    {
      "domains": ["multi.domain.com"],
      "proxies": ["%s", "%s", "%s"]
    },
    {
      "domains": ["bypass.domain.com"],
      "proxies": []
    },
    {
      "proxies": ["%s", "%s"]
    }
  ]
})",
      kTestPvdId, kTestProxyHost1, kTestProxyIdentity1, kTestProxyHost2,
      kTestProxyIdentity2, kTestProxyHost3, kTestProxyIdentity3, kTestDomain,
      kTestSubnet, kTestPort, kTestProxyIdentity1, kTestProxyIdentity1,
      kTestProxyIdentity2, kTestProxyIdentity3, kTestProxyIdentity2,
      kTestProxyIdentity3);
}

void ExpectHeader(const net::HttpRequestHeaders& headers,
                  const std::string& key,
                  const std::string& expected_value) {
  std::optional<std::string> val = headers.GetHeader(key);
  ASSERT_TRUE(val.has_value());
  EXPECT_EQ(*val, expected_value);
}

TEST(ParseProvisioningDomainProxyProtocolTest, MapsProtocolStringsCorrectly) {
  EXPECT_EQ(net::ProxyServer::SCHEME_HTTP,
            ParseProvisioningDomainProxyProtocol("http-connect"));
  EXPECT_EQ(net::ProxyServer::SCHEME_HTTPS,
            ParseProvisioningDomainProxyProtocol("https-connect"));
  EXPECT_EQ(net::ProxyServer::SCHEME_SOCKS5,
            ParseProvisioningDomainProxyProtocol("socks5"));
  EXPECT_EQ(net::ProxyServer::SCHEME_HTTP,
            ParseProvisioningDomainProxyProtocol("HTTP-CONNECT"));
  EXPECT_EQ(net::ProxyServer::SCHEME_HTTPS,
            ParseProvisioningDomainProxyProtocol("HTTPS-CONNECT"));

  // Unsupported or invalid protocols return SCHEME_INVALID.
  EXPECT_EQ(net::ProxyServer::SCHEME_INVALID,
            ParseProvisioningDomainProxyProtocol("connect-udp"));
  EXPECT_EQ(net::ProxyServer::SCHEME_INVALID,
            ParseProvisioningDomainProxyProtocol("connect-ip"));
  EXPECT_EQ(net::ProxyServer::SCHEME_INVALID,
            ParseProvisioningDomainProxyProtocol("connect-tcp"));
  EXPECT_EQ(net::ProxyServer::SCHEME_INVALID,
            ParseProvisioningDomainProxyProtocol("ftp"));
  EXPECT_EQ(net::ProxyServer::SCHEME_INVALID,
            ParseProvisioningDomainProxyProtocol("invalid"));
}

TEST(ResolveExtraHeadersTest, ExpandsPlaceholdersAndEnforcesTypes) {
  std::vector<ProxyExtraHeader> extra_headers = {
      // Constant header
      ProxyExtraHeader(kTestHeaderKeyResourceKey, "static_value",
                       ProxyExtraHeader::HeaderType::kConstant),

      // Constant header with placeholder (unexpanded)
      ProxyExtraHeader("X-Constant-Literal-Placeholder", "prefix-${profile_id}",
                       ProxyExtraHeader::HeaderType::kConstant),

      // kVariable header with supported placeholder (expanded)
      ProxyExtraHeader(kTestHeaderKeyProfileId, "profile_${profile_id}",
                       ProxyExtraHeader::HeaderType::kVariable),
      ProxyExtraHeader(kTestHeaderKeyLanguages, "${accept_language}",
                       ProxyExtraHeader::HeaderType::kVariable),
      ProxyExtraHeader("X-Isolated-Placeholder", "${is_isolated_mode}",
                       ProxyExtraHeader::HeaderType::kVariable),
      ProxyExtraHeader("X-Isolated-Camel-Placeholder", "${isIsolatedMode}",
                       ProxyExtraHeader::HeaderType::kVariable),

      // kVariable header with direct variable names (expanded)
      ProxyExtraHeader("X-Profile-Camel", "profileId",
                       ProxyExtraHeader::HeaderType::kVariable),
      ProxyExtraHeader("X-Profile-Snake", "profile_id",
                       ProxyExtraHeader::HeaderType::kVariable),
      ProxyExtraHeader("X-Lang-Camel", "acceptLanguage",
                       ProxyExtraHeader::HeaderType::kVariable),
      ProxyExtraHeader("X-Lang-Snake", "accept_language",
                       ProxyExtraHeader::HeaderType::kVariable),
      ProxyExtraHeader("X-Isolated-Camel", "isIsolatedMode",
                       ProxyExtraHeader::HeaderType::kVariable),
      ProxyExtraHeader("X-Isolated-Snake", "is_isolated_mode",
                       ProxyExtraHeader::HeaderType::kVariable),

      // kVariable header with static value (kept)
      ProxyExtraHeader("X-Variable-Static", "hello",
                       ProxyExtraHeader::HeaderType::kVariable),

      // kVariable header with unsupported placeholder (dropped)
      ProxyExtraHeader("X-Variable-Unknown", "val_${unknown_var}",
                       ProxyExtraHeader::HeaderType::kVariable),
  };

  net::HttpRequestHeaders headers = ResolveExtraHeadersWithValues(
      extra_headers, kTestProfileId, kTestAcceptLanguages,
      /*is_isolated_mode=*/false);

  ExpectHeader(headers, kTestHeaderKeyResourceKey, "static_value");
  ExpectHeader(headers, "X-Constant-Literal-Placeholder",
               "prefix-${profile_id}");
  ExpectHeader(headers, kTestHeaderKeyProfileId,
               "profile_" + std::string(kTestProfileId));
  ExpectHeader(headers, kTestHeaderKeyLanguages, kTestAcceptLanguages);
  ExpectHeader(headers, "X-Isolated-Placeholder", "false");
  ExpectHeader(headers, "X-Isolated-Camel-Placeholder", "false");
  ExpectHeader(headers, "X-Profile-Camel", kTestProfileId);
  ExpectHeader(headers, "X-Profile-Snake", kTestProfileId);
  ExpectHeader(headers, "X-Lang-Camel", kTestAcceptLanguages);
  ExpectHeader(headers, "X-Lang-Snake", kTestAcceptLanguages);
  ExpectHeader(headers, "X-Isolated-Camel", "false");
  ExpectHeader(headers, "X-Isolated-Snake", "false");
  ExpectHeader(headers, "X-Variable-Static", "hello");
  EXPECT_FALSE(headers.HasHeader("X-Variable-Unknown"));

  net::HttpRequestHeaders isolated_headers = ResolveExtraHeadersWithValues(
      extra_headers, kTestProfileId, kTestAcceptLanguages,
      /*is_isolated_mode=*/true);
  ExpectHeader(isolated_headers, "X-Isolated-Placeholder", "true");
  ExpectHeader(isolated_headers, "X-Isolated-Camel-Placeholder", "true");
  ExpectHeader(isolated_headers, "X-Isolated-Camel", "true");
  ExpectHeader(isolated_headers, "X-Isolated-Snake", "true");
}

TEST(ResolveExtraHeadersTest, DropsInvalidHeaderNamesAndValuesWithoutCrashing) {
  std::vector<ProxyExtraHeader> extra_headers = {
      // Valid entries that must still be resolved.
      ProxyExtraHeader("X-Valid-Const", "ok-value",
                       ProxyExtraHeader::HeaderType::kConstant),
      ProxyExtraHeader("X-Valid-Var", "${profile_id}",
                       ProxyExtraHeader::HeaderType::kVariable),
      // Invalid header names (must not trigger SetHeader CHECK).
      ProxyExtraHeader("", "value", ProxyExtraHeader::HeaderType::kConstant),
      ProxyExtraHeader("Invalid Key", "value",
                       ProxyExtraHeader::HeaderType::kConstant),
      ProxyExtraHeader("X-Colon:Key", "value",
                       ProxyExtraHeader::HeaderType::kConstant),
      ProxyExtraHeader("X-Bad\r\nKey", "value",
                       ProxyExtraHeader::HeaderType::kVariable),
      // Invalid constant header values (CR, LF, NUL).
      ProxyExtraHeader("X-Crlf-Const", "ok\r\nX-Injected: 1",
                       ProxyExtraHeader::HeaderType::kConstant),
      ProxyExtraHeader("X-Lf-Const", "ok\nline2",
                       ProxyExtraHeader::HeaderType::kConstant),
      ProxyExtraHeader("X-Cr-Const", "ok\rline2",
                       ProxyExtraHeader::HeaderType::kConstant),
      ProxyExtraHeader("X-Nul-Const", std::string("ok\0nul", 6),
                       ProxyExtraHeader::HeaderType::kConstant),
      // Invalid variable header value after placeholder expansion.
      ProxyExtraHeader("X-Crlf-Template", "prefix\r\n${profile_id}",
                       ProxyExtraHeader::HeaderType::kVariable),
  };

  net::HttpRequestHeaders headers = ResolveExtraHeadersWithValues(
      extra_headers, kTestProfileId, kTestAcceptLanguages,
      /*is_isolated_mode=*/false);
  ExpectHeader(headers, "X-Valid-Const", "ok-value");
  ExpectHeader(headers, "X-Valid-Var", kTestProfileId);
  EXPECT_FALSE(headers.HasHeader("X-Crlf-Const"));
  EXPECT_FALSE(headers.HasHeader("X-Lf-Const"));
  EXPECT_FALSE(headers.HasHeader("X-Cr-Const"));
  EXPECT_FALSE(headers.HasHeader("X-Nul-Const"));
  EXPECT_FALSE(headers.HasHeader("X-Crlf-Template"));

  // Runtime-expanded dynamic values containing CRLF must also be dropped
  // safely rather than crashing SetHeader().
  net::HttpRequestHeaders poisoned_headers = ResolveExtraHeadersWithValues(
      {ProxyExtraHeader("X-Profile", "${profile_id}",
                        ProxyExtraHeader::HeaderType::kVariable),
       ProxyExtraHeader("X-Lang", "accept_language",
                        ProxyExtraHeader::HeaderType::kVariable),
       ProxyExtraHeader("X-Safe", "still-valid",
                        ProxyExtraHeader::HeaderType::kConstant)},
      "bad-profile\r\nX-Injected: 1", "en-US\nX-Injected: 2",
      /*is_isolated_mode=*/false);
  EXPECT_FALSE(poisoned_headers.HasHeader("X-Profile"));
  EXPECT_FALSE(poisoned_headers.HasHeader("X-Lang"));
  ExpectHeader(poisoned_headers, "X-Safe", "still-valid");
}

TEST(ParseProxyProvisioningDomainPolicyTest, ParsesValidPolicyDict) {
  std::string policy_json = R"({
    "pvd_id": "example.pvd.com",
    "auth_config": {
      "type": "PROFILE_BEARER_TOKEN",
      "scope": "CLOUD_SECURE_GATEWAY"
    },
    "extra_headers": [
      {
        "key": "x-custom-key",
        "value": "custom-value"
      }
    ]
  })";

  std::optional<base::DictValue> domain_dict =
      base::JSONReader::ReadDict(policy_json, 0);
  ASSERT_TRUE(domain_dict.has_value());

  std::optional<ProvisioningDomainConfig> policy =
      ParseProxyProvisioningDomainPolicy(*domain_dict);

  ASSERT_TRUE(policy.has_value());

  ProvisioningDomainConfig expected;
  expected.pvd_id = "example.pvd.com";
  expected.auth_config = ProxyAuthConfig{AuthType::kProfileBearerToken,
                                         AuthScope::kCloudSecureGateway};
  expected.extra_headers = {ProxyExtraHeader("x-custom-key", "custom-value")};

  EXPECT_EQ(*policy, expected);
}

TEST(ParseProxyProvisioningDomainPolicyTest, ParsesPolicyDictWithHyphenKey) {
  std::string policy_json = R"({
    "pvd_id": "example.pvd.com",
    "auth_config": {
      "type": "PROFILE_BEARER_TOKEN",
      "scope": "CLOUD_SECURE_GATEWAY"
    },
    "extra-headers": [
      {
        "key": "x-custom-key",
        "value": "custom-value"
      }
    ]
  })";

  std::optional<base::DictValue> domain_dict =
      base::JSONReader::ReadDict(policy_json, 0);
  ASSERT_TRUE(domain_dict.has_value());

  std::optional<ProvisioningDomainConfig> policy =
      ParseProxyProvisioningDomainPolicy(*domain_dict);

  ASSERT_TRUE(policy.has_value());

  ProvisioningDomainConfig expected;
  expected.pvd_id = "example.pvd.com";
  expected.auth_config = ProxyAuthConfig{AuthType::kProfileBearerToken,
                                         AuthScope::kCloudSecureGateway};
  expected.extra_headers = {ProxyExtraHeader("x-custom-key", "custom-value")};

  EXPECT_EQ(*policy, expected);
}

TEST(ParseProxyProvisioningDomainPolicyTest,
     ParsesAndResolvesVariablePlaceholdersInPolicy) {
  std::string policy_json = R"({
    "pvd_id": "example.pvd.com",
    "auth_config": {
      "type": "profile_bearer_token",
      "scope": "cloud_secure_gateway"
    },
    "extra_headers": [
      {
        "key": "x-resource-key",
        "value": "arbitrary-resource-key-value"
      },
      {
        "key": "x-profile-id",
        "value": "${profile_id}"
      },
      {
        "key": "x-prefixed-profile-id",
        "value": "prefix-${profile_id}"
      },
      {
        "key": "accept-language",
        "value": "${accept_language}"
      },
      {
        "key": "x-unknown",
        "value": "${unknown_var}"
      },
      {
        "key": "x-explicit-constant-placeholder",
        "value": "${profile_id}",
        "type": "constant"
      }
    ]
  })";

  std::optional<base::DictValue> domain_dict =
      base::JSONReader::ReadDict(policy_json, 0);
  ASSERT_TRUE(domain_dict.has_value());

  std::optional<ProvisioningDomainConfig> policy =
      ParseProxyProvisioningDomainPolicy(*domain_dict);
  ASSERT_TRUE(policy.has_value());

  std::vector<ProxyExtraHeader> expected_headers = {
      ProxyExtraHeader("x-resource-key", "arbitrary-resource-key-value",
                       ProxyExtraHeader::HeaderType::kConstant),
      ProxyExtraHeader("x-profile-id", "${profile_id}",
                       ProxyExtraHeader::HeaderType::kVariable),
      ProxyExtraHeader("x-prefixed-profile-id", "prefix-${profile_id}",
                       ProxyExtraHeader::HeaderType::kVariable),
      ProxyExtraHeader("accept-language", "${accept_language}",
                       ProxyExtraHeader::HeaderType::kVariable),
      ProxyExtraHeader("x-unknown", "${unknown_var}",
                       ProxyExtraHeader::HeaderType::kVariable),
      ProxyExtraHeader("x-explicit-constant-placeholder", "${profile_id}",
                       ProxyExtraHeader::HeaderType::kConstant),
  };
  EXPECT_EQ(policy->extra_headers, expected_headers);

  net::HttpRequestHeaders resolved = ResolveExtraHeadersWithValues(
      policy->extra_headers, kTestProfileId, kTestAcceptLanguages,
      /*is_isolated_mode=*/false);

  ExpectHeader(resolved, "x-resource-key", "arbitrary-resource-key-value");
  ExpectHeader(resolved, "x-profile-id", kTestProfileId);
  ExpectHeader(resolved, "x-prefixed-profile-id",
               "prefix-" + std::string(kTestProfileId));
  ExpectHeader(resolved, "accept-language", kTestAcceptLanguages);
  EXPECT_FALSE(resolved.HasHeader("x-unknown"));
  ExpectHeader(resolved, "x-explicit-constant-placeholder", "${profile_id}");
}

TEST(IsValidProvisioningDomainIdTest, AcceptsValidAuthorities) {
  EXPECT_TRUE(IsValidProvisioningDomainId("api.prod.securegateway.goog"));
  EXPECT_TRUE(IsValidProvisioningDomainId("api.prod.securegateway.goog:443"));
  EXPECT_TRUE(IsValidProvisioningDomainId("API.PROD.SECUREGATEWAY.GOOG:443"));
  EXPECT_TRUE(IsValidProvisioningDomainId("xn--bcher-kva.example.com"));
  EXPECT_TRUE(IsValidProvisioningDomainId("xn--bcher-kva.example.com:8443"));
  EXPECT_TRUE(IsValidProvisioningDomainId("pvd.example.com."));
  EXPECT_TRUE(IsValidProvisioningDomainId("localhost:8443"));
  EXPECT_TRUE(IsValidProvisioningDomainId("127.0.0.1:8443"));
  EXPECT_TRUE(IsValidProvisioningDomainId("[::1]"));
  EXPECT_TRUE(IsValidProvisioningDomainId("[::1]:8443"));

  // Maximum valid DNS label length (63 octets).
  EXPECT_TRUE(IsValidProvisioningDomainId(std::string(63, 'a') + ".com"));

  // Maximum valid DNS hostname length: 253 octets without trailing dot, and
  // 254 octets with trailing dot.
  const std::string label63(63, 'a');
  const std::string max_host_253 =
      label63 + "." + label63 + "." + label63 + "." + std::string(61, 'b');
  ASSERT_EQ(253u, max_host_253.size());
  EXPECT_TRUE(IsValidProvisioningDomainId(max_host_253));
  EXPECT_TRUE(IsValidProvisioningDomainId(max_host_253 + ":443"));
  EXPECT_TRUE(IsValidProvisioningDomainId(max_host_253 + "."));
}

TEST(IsValidProvisioningDomainIdTest, RejectsInvalidAuthorities) {
  // Embedded NUL byte and control / non-ASCII bytes.
  EXPECT_FALSE(
      IsValidProvisioningDomainId(std::string_view("pvd.example.com\0a", 17)));
  EXPECT_FALSE(IsValidProvisioningDomainId("pvd.example.com\x01"));
  EXPECT_FALSE(IsValidProvisioningDomainId("pvd.example.com\x7f"));
  EXPECT_FALSE(
      IsValidProvisioningDomainId("b\xc3\xbc"
                                  "cher.example.com"));
  EXPECT_FALSE(IsValidProvisioningDomainId("pvd.example.com\x80"));

  // DNS label > 63 octets and total hostname length > 253 (or > 254 with
  // trailing dot).
  EXPECT_FALSE(IsValidProvisioningDomainId(std::string(64, 'a') + ".com"));
  const std::string label63(63, 'a');
  const std::string overlong_host_254 =
      label63 + "." + label63 + "." + label63 + "." + std::string(62, 'b');
  ASSERT_EQ(254u, overlong_host_254.size());
  EXPECT_FALSE(IsValidProvisioningDomainId(overlong_host_254));
  EXPECT_FALSE(IsValidProvisioningDomainId(overlong_host_254 + "."));

  // Schemes, paths, queries, fragments, userinfo, whitespace, percent-encoding,
  // wildcards, empty labels, and invalid ports.
  const char* const kInvalidIds[] = {
      "",
      "https://api.prod.securegateway.goog:443",
      "api.prod.securegateway.goog/path",
      "api.prod.securegateway.goog?q=1",
      "api.prod.securegateway.goog#frag",
      "user@api.prod.securegateway.goog",
      " api.prod.securegateway.goog",
      "api.prod.securegateway.goog\\path",
      "api.prod.securegateway.goog%20",
      "api%2eprod.securegateway.goog",
      "*.securegateway.goog",
      ".",
      "example..com",
      "foo!bar",
      "api.prod.securegateway.goog:",
      "api.prod.securegateway.goog:0",
      "api.prod.securegateway.goog:99999",
      ":443",
      "::1",
  };
  for (const char* invalid_id : kInvalidIds) {
    SCOPED_TRACE(invalid_id);
    EXPECT_FALSE(IsValidProvisioningDomainId(invalid_id));
  }
}

TEST(ParseProxyProvisioningDomainPolicyTest, RejectsInvalidPolicyDict) {
  base::DictValue missing_pvd_id;
  missing_pvd_id.Set("some_other_key", "value");

  std::optional<ProvisioningDomainConfig> policy =
      ParseProxyProvisioningDomainPolicy(missing_pvd_id);
  EXPECT_FALSE(policy.has_value());

  base::DictValue scheme_prefixed_pvd_id;
  scheme_prefixed_pvd_id.Set("pvd_id", "https://example.pvd.com:443");
  EXPECT_FALSE(
      ParseProxyProvisioningDomainPolicy(scheme_prefixed_pvd_id).has_value());
}

TEST(ParseProxyProvisioningDomainPolicyTest, DropsInvalidExtraHeaders) {
  base::ListValue extra_headers;
  extra_headers.Append(
      base::DictValue().Set("key", "x-valid").Set("value", "ok"));
  extra_headers.Append(
      base::DictValue().Set("key", "Invalid Key").Set("value", "ok"));
  extra_headers.Append(
      base::DictValue().Set("key", "x-colon:key").Set("value", "ok"));
  extra_headers.Append(base::DictValue()
                           .Set("key", "x-crlf-val")
                           .Set("value", "ok\r\nX-Injected: 1"));
  extra_headers.Append(base::DictValue()
                           .Set("key", "x-nul-val")
                           .Set("value", std::string("ok\0nul", 6)));

  base::DictValue dict;
  dict.Set("pvd_id", "example.pvd.com");
  dict.Set("extra_headers", std::move(extra_headers));

  std::optional<ProvisioningDomainConfig> policy =
      ParseProxyProvisioningDomainPolicy(dict);
  ASSERT_TRUE(policy.has_value());
  ASSERT_EQ(1u, policy->extra_headers.size());
  EXPECT_EQ("x-valid", policy->extra_headers[0].key);
  EXPECT_EQ("ok", policy->extra_headers[0].value);

  net::HttpRequestHeaders resolved = ResolveExtraHeadersWithValues(
      policy->extra_headers, kTestProfileId, kTestAcceptLanguages,
      /*is_isolated_mode=*/false);
  ExpectHeader(resolved, "x-valid", "ok");
}

TEST(ParseProvisioningDomainConfigTest, DropsInvalidProxyExtraHeaders) {
  constexpr char kPvdJsonWithInvalidExtraHeaders[] = R"({
    "identifier": "api.prod.securegateway.goog:443",
    "proxies": [
      {
        "protocol": "https-connect",
        "proxy": "via.prod.securegateway.goog:443",
        "identifier": "proxy1",
        "google_chrome": {
          "extra_headers": [
            {"key": "x-valid-const", "constant": "good"},
            {"key": "x-valid-var", "variable": "${profile_id}"},
            {"key": "Invalid Key", "constant": "bad-key"},
            {"key": "X-Colon:Key", "value": "bad-colon"},
            {"key": "", "value": "empty-key"},
            {"key": "x-bad-const", "constant": "bad\r\nX-Injected: 1"},
            {"key": "x-bad-var", "variable": "${profile_id}\n"},
            {"key": "x-bad-val", "value": "bad\rvalue"}
          ]
        }
      }
    ],
    "proxy-match": [
      {
        "proxies": ["proxy1"],
        "domains": ["example.com"]
      }
    ]
  })";

  std::optional<ProvisioningDomainProxyConfig> config =
      ParseProvisioningDomainConfig(kPvdJsonWithInvalidExtraHeaders);
  ASSERT_TRUE(config.has_value());
  auto it = config->proxy_endpoints.find("proxy1");
  ASSERT_NE(config->proxy_endpoints.end(), it);
  EXPECT_THAT(
      it->second.extra_headers,
      ElementsAre(ProxyExtraHeader("x-valid-const", "good",
                                   ProxyExtraHeader::HeaderType::kConstant),
                  ProxyExtraHeader("x-valid-var", "${profile_id}",
                                   ProxyExtraHeader::HeaderType::kVariable)));

  net::HttpRequestHeaders resolved = ResolveExtraHeadersWithValues(
      it->second.extra_headers, kTestProfileId, kTestAcceptLanguages,
      /*is_isolated_mode=*/false);
  ExpectHeader(resolved, "x-valid-const", "good");
  ExpectHeader(resolved, "x-valid-var", kTestProfileId);
}

TEST(ParseProvisioningDomainConfigTest, ParsesValidPvdResponse) {
  std::optional<ProvisioningDomainProxyConfig> config =
      ParseProvisioningDomainConfig(GetValidPvdJsonResponse());

  ASSERT_TRUE(config.has_value());

  ProvisioningDomainProxyConfig expected;
  expected.pvd_id = kTestPvdId;
  ASSERT_TRUE(
      base::Time::FromString("2026-03-01T12:00:00Z", &expected.expires));
  expected.state = ProvisioningDomainProxyConfig::State::kRefreshNeeded;

  using ProxyEndpoint = ProvisioningDomainProxyConfig::ProxyEndpoint;

  expected.proxy_endpoints.insert(
      {kTestProxyIdentity1,
       ProxyEndpoint(
           MakeHttpsProxyChain(kTestProxyHost1),
           ProxyAuthConfig{AuthType::kProfileBearerToken,
                           AuthScope::kCloudSecureGateway},
           {
               ProxyExtraHeader("x-chrome-custom", "custom-value",
                                ProxyExtraHeader::HeaderType::kConstant),
               ProxyExtraHeader("x-profile-id", "${profile_id}",
                                ProxyExtraHeader::HeaderType::kVariable),
           })});

  expected.proxy_endpoints.insert(
      {kTestProxyIdentity2,
       ProxyEndpoint(MakeHttpsProxyChain(kTestProxyHost2))});
  expected.proxy_endpoints.insert(
      {kTestProxyIdentity3,
       ProxyEndpoint(MakeHttpsProxyChain(kTestProxyHost3))});

  net::ProxyHostMatchingRules matchers1;
  for (const std::string& matcher : ExpectedDomainMatchers(kTestDomain)) {
    matchers1.AddRuleFromString(ExpectedPortMatcher(matcher, kTestPort));
  }
  matchers1.AddRuleFromString(ExpectedPortMatcher(kTestSubnet, kTestPort));
  matchers1.AddRulesToSubtractImplicit();
  expected.routing_rules.push_back(
      MakeRoutingRule({kTestProxyIdentity1}, std::move(matchers1)));

  net::ProxyHostMatchingRules matchers2;
  for (const std::string& matcher :
       ExpectedDomainMatchers("multi.domain.com")) {
    matchers2.AddRuleFromString(matcher);
  }
  matchers2.AddRulesToSubtractImplicit();
  expected.routing_rules.push_back(MakeRoutingRule(
      {kTestProxyIdentity1, kTestProxyIdentity2, kTestProxyIdentity3},
      std::move(matchers2)));

  net::ProxyHostMatchingRules matchers3;
  for (const std::string& matcher :
       ExpectedDomainMatchers("bypass.domain.com")) {
    matchers3.AddRuleFromString(matcher);
  }
  matchers3.AddRulesToSubtractImplicit();
  expected.routing_rules.push_back(
      MakeRoutingRule({"DIRECT"}, std::move(matchers3)));

  net::ProxyHostMatchingRules matchers4;
  matchers4.AddRuleFromString("*");
  matchers4.AddRulesToSubtractImplicit();
  expected.routing_rules.push_back(MakeRoutingRule(
      {kTestProxyIdentity2, kTestProxyIdentity3}, std::move(matchers4)));

  EXPECT_EQ(*config, expected);

  // Verify that ToDynamicRoutingConfig exports clean network stack rules.
  net::ProxyConfig::DynamicRoutingConfig dynamic_config =
      config->ToDynamicRoutingConfig();
  ASSERT_EQ(4u, dynamic_config.routing_rules.size());
  EXPECT_EQ(expected.routing_rules[0].destination_matchers,
            dynamic_config.routing_rules[0].destination_matchers);
  EXPECT_EQ(MakeHttpsProxyChain(kTestProxyHost1),
            dynamic_config.routing_rules[0].proxy_list.First());
}

TEST(ParseProvisioningDomainConfigTest, SupportsExtraHeadersHyphenKey) {
  std::string pvd_json = R"({
    "identifier": "example.com",
    "proxies": [
      {
        "protocol": "https-connect",
        "proxy": "proxy.example.com:443",
        "identifier": "test-proxy",
        "google_chrome": {
          "auth": {
            "type": "PROFILE_BEARER_TOKEN",
            "scope": "CLOUD_SECURE_GATEWAY"
          },
          "extra-headers": [
            {
              "key": "x-resource-key",
              "constant": "projects/test/locations/global/securityGateways/gw"
            },
            {
              "key": "x-profile-id",
              "variable": "profileId"
            }
          ]
        }
      }
    ],
    "proxy-match": [
      {
        "domains": ["*.example.com"],
        "proxies": ["test-proxy"]
      }
    ]
  })";

  std::optional<ProvisioningDomainProxyConfig> config =
      ParseProvisioningDomainConfig(pvd_json);
  ASSERT_TRUE(config.has_value());
  auto it = config->proxy_endpoints.find("test-proxy");
  ASSERT_NE(it, config->proxy_endpoints.end());
  ASSERT_EQ(2u, it->second.extra_headers.size());
  EXPECT_EQ("x-resource-key", it->second.extra_headers[0].key);
  EXPECT_EQ("projects/test/locations/global/securityGateways/gw",
            it->second.extra_headers[0].value);
  EXPECT_EQ(ProxyExtraHeader::HeaderType::kConstant,
            it->second.extra_headers[0].type);
  EXPECT_EQ("x-profile-id", it->second.extra_headers[1].key);
  EXPECT_EQ("profileId", it->second.extra_headers[1].value);
  EXPECT_EQ(ProxyExtraHeader::HeaderType::kVariable,
            it->second.extra_headers[1].type);
}

// Test that the parsing function handles various protocols correctly.
// - http-connect, socks5, etc. should be parsed correctly.
// - Unknown/unsupported protocols should be ignored.
TEST(ParseProvisioningDomainConfigTest, HandlesVariousProtocols) {
  std::string http_json = R"({
    "identifier": "example.com",
    "proxies": [
      {
        "protocol": "http-connect",
        "proxy": "proxy1.example.com:80",
        "identifier": "http-proxy"
      },
      {
        "protocol": "http-connect",
        "proxy": "proxy-none.example.com:80",
        "identifier": "http-none-auth-proxy",
        "google_chrome": {
          "auth": { "type": "none" }
        }
      },
      {
        "protocol": "http-connect",
        "proxy": "proxy-auth.example.com:80",
        "identifier": "http-bearer-proxy",
        "google_chrome": {
          "auth": {
            "type": "profile_bearer_token",
            "scope": "cloud_secure_gateway"
          }
        }
      },
      {
        "protocol": "http-connect",
        "proxy": "proxy-empty-auth.example.com:80",
        "identifier": "http-empty-auth-proxy",
        "google_chrome": {
          "auth": {}
        }
      },
      {
        "protocol": "http-connect",
        "proxy": "proxy-unknown-auth.example.com:80",
        "identifier": "http-unknown-auth-proxy",
        "google_chrome": {
          "auth": { "type": "unknown" }
        }
      },
      {
        "protocol": "socks5",
        "proxy": "proxy2.example.com:1080",
        "identifier": "socks-proxy"
      },
      {
        "protocol": "socks5",
        "proxy": "proxy2-auth.example.com:1080",
        "identifier": "socks-bearer-proxy",
        "google_chrome": {
          "auth": {
            "type": "profile_bearer_token",
            "scope": "cloud_secure_gateway"
          }
        }
      }
    ],
    "proxy-match": [
      {
        "domains": ["blocked-auth.example.com"],
        "proxies": ["http-bearer-proxy", "socks-bearer-proxy"]
      },
      {
        "domains": ["malformed-non-string-proxies.example.com"],
        "proxies": [123]
      },
      {
        "domains": ["malformed-scalar-proxies.example.com"],
        "proxies": "http-proxy"
      },
      {
        "domains": ["unauth-http.example.com"],
        "proxies": ["http-bearer-proxy", "http-proxy"]
      },
      {
        "domains": ["explicit-direct.example.com"],
        "proxies": []
      }
    ]
  })";

  std::optional<ProvisioningDomainProxyConfig> config =
      ParseProvisioningDomainConfig(http_json);
  ASSERT_TRUE(config.has_value());
  EXPECT_EQ(3u, config->proxy_endpoints.size());
  EXPECT_FALSE(config->proxy_endpoints.contains("http-bearer-proxy"));
  EXPECT_FALSE(config->proxy_endpoints.contains("http-empty-auth-proxy"));
  EXPECT_FALSE(config->proxy_endpoints.contains("http-unknown-auth-proxy"));
  EXPECT_FALSE(config->proxy_endpoints.contains("socks-bearer-proxy"));

  EXPECT_EQ(MakeHttpProxyChain("proxy1.example.com:80"),
            config->proxy_endpoints["http-proxy"].proxy_chain);
  EXPECT_EQ(MakeHttpProxyChain("proxy-none.example.com:80"),
            config->proxy_endpoints["http-none-auth-proxy"].proxy_chain);
  EXPECT_EQ(MakeSocks5ProxyChain("proxy2.example.com:1080"),
            config->proxy_endpoints["socks-proxy"].proxy_chain);

  // Rules whose proxies were all rejected due to non-HTTPS browser auth or had
  // malformed `proxies` values (`[123]`, `"http-proxy"`) are dropped at parse
  // time, fallback to an unauthenticated HTTP proxy is pruned down to the valid
  // endpoint, and explicit DIRECT (`"proxies": []`) rules are preserved.
  ASSERT_EQ(2u, config->routing_rules.size());
  EXPECT_THAT(config->routing_rules[0].proxies, ElementsAre("http-proxy"));
  EXPECT_THAT(config->routing_rules[1].proxies, ElementsAre("DIRECT"));

  net::ProxyConfig::DynamicRoutingConfig dynamic_config =
      config->ToDynamicRoutingConfig();
  ASSERT_EQ(2u, dynamic_config.routing_rules.size());
  EXPECT_EQ(MakeHttpProxyChain("proxy1.example.com:80"),
            dynamic_config.routing_rules[0].proxy_list.First());
  EXPECT_EQ(net::ProxyChain::Direct(),
            dynamic_config.routing_rules[1].proxy_list.First());

  std::string invalid_proto_json = R"({
    "identifier": "example.com",
    "proxies": [
      {
        "protocol": "ftp",
        "proxy": "proxy.example.com:21",
        "identifier": "ftp-proxy"
      }
    ],
    "proxy-match": []
  })";
  std::optional<ProvisioningDomainProxyConfig> invalid_config =
      ParseProvisioningDomainConfig(invalid_proto_json);
  ASSERT_TRUE(invalid_config.has_value());
  EXPECT_TRUE(invalid_config->proxy_endpoints.empty());

  std::string missing_proto_json = R"({
    "identifier": "example.com",
    "proxies": [
      {
        "proxy": "proxy.example.com:443",
        "identifier": "missing-proto-proxy"
      }
    ],
    "proxy-match": []
  })";
  std::optional<ProvisioningDomainProxyConfig> missing_proto_config =
      ParseProvisioningDomainConfig(missing_proto_json);
  ASSERT_TRUE(missing_proto_config.has_value());
  EXPECT_TRUE(missing_proto_config->proxy_endpoints.empty());
}

TEST(ParseProvisioningDomainConfigTest, HandlesMissingOptionalFields) {
  std::string minimal_json = R"({
    "identifier": "example.com",
    "proxies": [
      {
        "protocol": "https-connect",
        "proxy": "proxy1.example.com:443"
      }
    ],
    "proxy-match": []
  })";

  std::optional<ProvisioningDomainProxyConfig> config =
      ParseProvisioningDomainConfig(minimal_json);
  ASSERT_TRUE(config.has_value());
  ASSERT_EQ(1u, config->proxy_endpoints.size());

  // Identifier omitted in "proxies", so it falls back to the proxy URI string.
  const auto& endpoint = config->proxy_endpoints["proxy1.example.com:443"];
  EXPECT_EQ(MakeHttpsProxyChain("proxy1.example.com:443"),
            endpoint.proxy_chain);
  EXPECT_FALSE(endpoint.auth.has_value());
  EXPECT_TRUE(endpoint.extra_headers.empty());
}

TEST(ParseProvisioningDomainConfigTest, HandlesOmittedProxiesAndProxyMatch) {
  // Valid 200 OK PvD response with zero applications where protobuf JSON
  // serialization omits "proxy-match".
  std::string omitted_proxy_match_json = R"({
    "identifier": "api.prod.securegateway.goog:443",
    "expires": "2030-01-01T00:00:00Z",
    "proxies": [
      {
        "protocol": "https-connect",
        "proxy": "via.prod.securegateway.goog:443",
        "identifier": "proxy1"
      }
    ]
  })";
  std::optional<ProvisioningDomainProxyConfig> omitted_match_config =
      ParseProvisioningDomainConfig(omitted_proxy_match_json);
  ASSERT_TRUE(omitted_match_config.has_value());
  EXPECT_EQ("api.prod.securegateway.goog:443", omitted_match_config->pvd_id);
  EXPECT_EQ(1u, omitted_match_config->proxy_endpoints.size());
  EXPECT_TRUE(omitted_match_config->routing_rules.empty());

  // Valid PvD response where "proxies" is omitted (only DIRECT rules or empty
  // proxy-match).
  std::optional<ProvisioningDomainProxyConfig> omitted_proxies_config =
      ParseProvisioningDomainConfig(R"({
    "identifier": "example.com",
    "proxy-match": [
      {
        "domains": ["direct.example.com"]
      }
    ]
  })");
  ASSERT_TRUE(omitted_proxies_config.has_value());
  EXPECT_TRUE(omitted_proxies_config->proxy_endpoints.empty());
  ASSERT_EQ(1u, omitted_proxies_config->routing_rules.size());
  EXPECT_EQ(std::vector<std::string>({"DIRECT"}),
            omitted_proxies_config->routing_rules[0].proxies);

  // Valid PvD response where both "proxies" and "proxy-match" are omitted.
  std::optional<ProvisioningDomainProxyConfig> both_omitted_config =
      ParseProvisioningDomainConfig(R"({
    "identifier": "api.prod.securegateway.goog:443",
    "expires": "2030-01-01T00:00:00Z"
  })");
  ASSERT_TRUE(both_omitted_config.has_value());
  EXPECT_EQ("api.prod.securegateway.goog:443", both_omitted_config->pvd_id);
  EXPECT_TRUE(both_omitted_config->proxy_endpoints.empty());
  EXPECT_TRUE(both_omitted_config->routing_rules.empty());
}

TEST(ParseProvisioningDomainConfigTest, HandlesMalformedJson) {
  EXPECT_FALSE(ParseProvisioningDomainConfig("{invalid json").has_value());

  // Empty or unrelated JSON objects omitting both "proxies" and "proxy-match"
  // must be rejected unless they carry both a non-empty "identifier" and a
  // valid "expires" timestamp.
  EXPECT_FALSE(ParseProvisioningDomainConfig("{}").has_value());
  EXPECT_FALSE(
      ParseProvisioningDomainConfig(R"({"identifier": ""})").has_value());
  EXPECT_FALSE(ParseProvisioningDomainConfig(
                   R"({"identifier": "", "expires": "2030-01-01T00:00:00Z"})")
                   .has_value());
  EXPECT_FALSE(
      ParseProvisioningDomainConfig(R"({"expires": "2030-01-01T00:00:00Z"})")
          .has_value());
  EXPECT_FALSE(
      ParseProvisioningDomainConfig(R"({"error": "unavailable"})").has_value());
  EXPECT_FALSE(ParseProvisioningDomainConfig(
                   R"({"identifier": "req-123", "error": "unavailable"})")
                   .has_value());
  EXPECT_FALSE(
      ParseProvisioningDomainConfig(
          R"({"identifier": "example.com", "expires": "not-a-timestamp"})")
          .has_value());

  // Present keys with wrong JSON types must be rejected.
  EXPECT_FALSE(ParseProvisioningDomainConfig(
                   R"({"identifier": "example.com", "proxies": "not-a-list"})")
                   .has_value());
  EXPECT_FALSE(ParseProvisioningDomainConfig(
                   R"({"identifier": "example.com", "proxy-match": {}})")
                   .has_value());
  EXPECT_FALSE(ParseProvisioningDomainConfig(
                   R"({"identifier": "example.com", "proxy-match": null})")
                   .has_value());
  EXPECT_FALSE(ParseProvisioningDomainConfig(
                   R"({"identifier": 123, "proxies": [], "proxy-match": []})")
                   .has_value());
}

TEST(FindMatchingProxyEndpointTest, FindsFirstMatchingEndpoint) {
  std::optional<ProvisioningDomainProxyConfig> config =
      ParseProvisioningDomainConfig(GetValidPvdJsonResponse());
  ASSERT_TRUE(config.has_value());

  // Request to test.domain.com:443 via proxy1 should match the first routing
  // rule.
  const auto* endpoint1 =
      FindMatchingProxyEndpoint(*config, GURL("https://test.domain.com/path"),
                                MakeHttpsProxyChain(kTestProxyHost1));
  ASSERT_NE(nullptr, endpoint1);
  EXPECT_EQ(MakeHttpsProxyChain(kTestProxyHost1), endpoint1->proxy_chain);
  ASSERT_TRUE(endpoint1->auth.has_value());
  EXPECT_EQ(AuthType::kProfileBearerToken, endpoint1->auth->type);

  // Request to any other domain should fall through to the wildcard ("*") rule
  // matching proxy2 or proxy3.
  const auto* endpoint2 =
      FindMatchingProxyEndpoint(*config, GURL("https://other.domain.com/path"),
                                MakeHttpsProxyChain(kTestProxyHost2));
  ASSERT_NE(nullptr, endpoint2);
  EXPECT_EQ(MakeHttpsProxyChain(kTestProxyHost2), endpoint2->proxy_chain);

  // Loopback and link-local destinations must never match PvD rules (even a
  // catch-all `*` rule).
  EXPECT_EQ(nullptr, FindMatchingProxyEndpoint(
                         *config, GURL("http://localhost:8080/path"),
                         MakeHttpsProxyChain(kTestProxyHost2)));
  EXPECT_EQ(nullptr, FindMatchingProxyEndpoint(
                         *config, GURL("http://127.0.0.1:8080/path"),
                         MakeHttpsProxyChain(kTestProxyHost2)));

  // Request for a proxy chain that is not in any matching rule should return
  // nullptr.
  const auto* non_matching =
      FindMatchingProxyEndpoint(*config, GURL("https://test.domain.com/path"),
                                MakeHttpsProxyChain("unknown.proxy.com:443"));
  EXPECT_EQ(nullptr, non_matching);

  // Request with an invalid URL should return nullptr.
  const auto* invalid_url_endpoint = FindMatchingProxyEndpoint(
      *config, GURL(), MakeHttpsProxyChain(kTestProxyHost1));
  EXPECT_EQ(nullptr, invalid_url_endpoint);
}

TEST(ProvisioningDomainConfigToDictTest, SerializesConfigToDict) {
  ProvisioningDomainConfig policy;
  policy.pvd_id = "example.pvd.com";
  policy.auth_config = ProxyAuthConfig{AuthType::kProfileBearerToken,
                                       AuthScope::kCloudSecureGateway};
  policy.extra_headers = {ProxyExtraHeader("x-custom-key", "custom-value")};

  base::DictValue dict = ProvisioningDomainConfigToDict(policy);
  EXPECT_EQ("example.pvd.com", dict.FindStr("pvd_id"));
  ASSERT_NE(nullptr, dict.FindDict("auth_config"));
  EXPECT_EQ("profile_bearer_token",
            dict.FindDict("auth_config")->FindStr("type"));
  EXPECT_EQ("cloud_secure_gateway",
            dict.FindDict("auth_config")->FindStr("scope"));
  ASSERT_NE(nullptr, dict.FindList("extra_headers"));
  EXPECT_EQ(1u, dict.FindList("extra_headers")->size());
}

// Tests that the hash of a fixed config matches a hard-coded value. The hash
// keys configs persisted in `kProvisioningDomainProxyConfigs`, so it must not
// depend on per-process state or change between releases: a different value
// drops every cached config on the next launch.
TEST(ComputePolicyHashTest, MatchesGoldenValue) {
  ProvisioningDomainConfig policy;
  policy.pvd_id = "example.pvd.com";
  policy.auth_config = ProxyAuthConfig{AuthType::kProfileBearerToken,
                                       AuthScope::kCloudSecureGateway};
  policy.extra_headers = {ProxyExtraHeader("x-custom-key", "custom-value")};

  EXPECT_EQ("2098268777", ComputePolicyHash(policy));
}

TEST(ProvisioningDomainProxyConfigToDictTest, ParseAndSerializeRoundtrip) {
  std::optional<ProvisioningDomainProxyConfig> config =
      ParseProvisioningDomainConfig(GetValidPvdJsonResponse());
  ASSERT_TRUE(config.has_value());

  base::DictValue dict = ProvisioningDomainProxyConfigToDict(*config);
  EXPECT_EQ("api.example.com", dict.FindStr("identifier"));
  EXPECT_EQ("RefreshNeeded", dict.FindStr("state"));

  const base::ListValue* proxies = dict.FindList("proxies");
  ASSERT_NE(nullptr, proxies);
  EXPECT_EQ(3u, proxies->size());

  // Verify detailed values of proxy endpoint "test-proxy-1".
  const base::DictValue* proxy1_dict = nullptr;
  for (const auto& entry : *proxies) {
    if (entry.is_dict() && entry.GetDict().FindStr("identifier") &&
        *entry.GetDict().FindStr("identifier") == kTestProxyIdentity1) {
      proxy1_dict = &entry.GetDict();
      break;
    }
  }
  ASSERT_NE(nullptr, proxy1_dict);
  EXPECT_EQ(kTestProxyIdentity1, proxy1_dict->FindStr("identifier"));
  EXPECT_EQ("https-connect", proxy1_dict->FindStr("protocol"));
  EXPECT_EQ("https://proxy1.example.com:443", proxy1_dict->FindStr("proxy"));

  const base::DictValue* chrome_dict = proxy1_dict->FindDict("google_chrome");
  ASSERT_NE(nullptr, chrome_dict);

  const base::DictValue* auth_dict = chrome_dict->FindDict("auth");
  ASSERT_NE(nullptr, auth_dict);
  EXPECT_EQ("profile_bearer_token", auth_dict->FindStr("type"));
  EXPECT_EQ("cloud_secure_gateway", auth_dict->FindStr("scope"));

  const base::ListValue* headers = chrome_dict->FindList("extra_headers");
  ASSERT_NE(nullptr, headers);
  EXPECT_EQ(2u, headers->size());
  EXPECT_EQ("x-chrome-custom", (*headers)[0].GetDict().FindStr("key"));
  EXPECT_EQ("custom-value", (*headers)[0].GetDict().FindStr("value"));
  EXPECT_EQ("constant", (*headers)[0].GetDict().FindStr("type"));

  // Verify detailed values of proxy-match routing rules.
  const base::ListValue* rules = dict.FindList("proxy-match");
  ASSERT_NE(nullptr, rules);
  EXPECT_EQ(4u, rules->size());

  const base::DictValue& rule0 = (*rules)[0].GetDict();
  const base::ListValue* rule0_proxies = rule0.FindList("proxies");
  ASSERT_NE(nullptr, rule0_proxies);
  EXPECT_EQ(1u, rule0_proxies->size());
  EXPECT_EQ(kTestProxyIdentity1, (*rule0_proxies)[0].GetStr());

  const base::ListValue* rule0_matchers = rule0.FindList("domains");
  ASSERT_NE(nullptr, rule0_matchers);
  std::vector<std::string> rule0_matcher_strings;
  for (const auto& matcher : *rule0_matchers) {
    rule0_matcher_strings.emplace_back(matcher.GetStr());
  }
#if BUILDFLAG(IS_IOS)
  // Stripping the port also preserves the subnet matcher: `10.0.0.0/8:443` is
  // not a pattern `net::ProxyHostMatchingRules` accepts, while `10.0.0.0/8` is.
  EXPECT_THAT(
      rule0_matcher_strings,
      ElementsAre(base::StrCat({"*.", kTestDomain}), kTestDomain, kTestSubnet));
#else
  EXPECT_THAT(rule0_matcher_strings,
              ElementsAre(base::StrCat(
                  {kTestDomain, ":", base::NumberToString(kTestPort)})));
#endif  // BUILDFLAG(IS_IOS)

  // Verify 2-way roundtrip: parse serialized dict back into
  // ProvisioningDomainProxyConfig.
  std::optional<ProvisioningDomainProxyConfig> roundtrip_config =
      ParseProvisioningDomainConfig(dict);
  ASSERT_TRUE(roundtrip_config.has_value());
  EXPECT_EQ(config->pvd_id, roundtrip_config->pvd_id);
  EXPECT_EQ(config->proxy_endpoints.size(),
            roundtrip_config->proxy_endpoints.size());
  EXPECT_EQ(config->routing_rules.size(),
            roundtrip_config->routing_rules.size());
}

// Test that re-parsing a serialized config, as done when loading the pref
// cache, yields the same destination matchers as the original parse.
TEST(ProvisioningDomainProxyConfigToDictTest,
     RoundtripKeepsDomainMatchersStable) {
  std::optional<ProvisioningDomainProxyConfig> config =
      ParseProvisioningDomainConfig(GetValidPvdJsonResponse());
  ASSERT_TRUE(config.has_value());

  std::optional<ProvisioningDomainProxyConfig> roundtrip_config =
      ParseProvisioningDomainConfig(
          ProvisioningDomainProxyConfigToDict(*config));
  ASSERT_TRUE(roundtrip_config.has_value());
  ASSERT_EQ(config->routing_rules.size(),
            roundtrip_config->routing_rules.size());

  for (size_t i = 0; i < config->routing_rules.size(); ++i) {
    SCOPED_TRACE(testing::Message() << "routing rule index: " << i);
    EXPECT_EQ(MatcherStrings(config->routing_rules[i].destination_matchers),
              MatcherStrings(
                  roundtrip_config->routing_rules[i].destination_matchers));
  }
}

TEST(ProvisioningDomainProxyConfigToDictTest,
     SkipsRulesWithoutPositiveMatchers) {
  ProvisioningDomainProxyConfig config;
  config.pvd_id = kTestPvdId;
  config.proxy_endpoints.insert(
      {"proxy1", ProvisioningDomainProxyConfig::ProxyEndpoint(
                     MakeHttpsProxyChain(kTestProxyHost1))});

  // Programmatically constructed rules with empty or `<-loopback>`-only
  // `destination_matchers` must not serialize as `"domains": []`, which would
  // re-parse as a global `"*"` wildcard rule on cache reload.
  config.routing_rules.push_back(
      MakeRoutingRule({"proxy1"}, net::ProxyHostMatchingRules()));

  net::ProxyHostMatchingRules subtract_only;
  subtract_only.AddRulesToSubtractImplicit();
  config.routing_rules.push_back(
      MakeRoutingRule({"proxy1"}, std::move(subtract_only)));

  net::ProxyHostMatchingRules valid_matchers;
  for (const std::string& matcher : ExpectedDomainMatchers(kTestDomain)) {
    valid_matchers.AddRuleFromString(matcher);
  }
  valid_matchers.AddRulesToSubtractImplicit();
  config.routing_rules.push_back(
      MakeRoutingRule({"proxy1"}, std::move(valid_matchers)));

  base::DictValue dict = ProvisioningDomainProxyConfigToDict(config);
  const base::ListValue* rules_list = dict.FindList("proxy-match");
  ASSERT_TRUE(rules_list);
  ASSERT_EQ(1u, rules_list->size());
  const base::ListValue* serialized_domains =
      (*rules_list)[0].GetDict().FindList("domains");
  ASSERT_TRUE(serialized_domains);
  EXPECT_THAT(*serialized_domains,
              testing::Not(testing::Contains(
                  net::ProxyHostMatchingRules::kSubtractImplicitBypasses)));

  std::optional<ProvisioningDomainProxyConfig> roundtrip =
      ParseProvisioningDomainConfig(dict);
  ASSERT_TRUE(roundtrip.has_value());
  ASSERT_EQ(1u, roundtrip->routing_rules.size());
  EXPECT_TRUE(roundtrip->routing_rules[0].destination_matchers.Matches(
      GURL(base::StrCat({"https://", kTestDomain, "/"}))));
  EXPECT_FALSE(roundtrip->routing_rules[0].destination_matchers.Matches(
      GURL("https://unmatched.example.com/")));
}

TEST(ProvisioningDomainProxyConfigToDictTest,
     PreservesHttpAndSocks5ProtocolsAcrossRoundtrip) {
  constexpr char kMultiProtocolJson[] = R"({
    "identifier": "api.example.com",
    "proxies": [
      {
        "protocol": "http-connect",
        "proxy": "http-proxy.example.com:8080",
        "identifier": "http-proxy"
      },
      {
        "protocol": "socks5",
        "proxy": "socks-proxy.example.com:1080",
        "identifier": "socks-proxy"
      },
      {
        "protocol": "https-connect",
        "proxy": "https-proxy.example.com:443",
        "identifier": "https-proxy"
      }
    ],
    "proxy-match": [
      {
        "domains": ["corp.example.com"],
        "proxies": ["http-proxy", "socks-proxy", "https-proxy"]
      }
    ]
  })";

  std::optional<ProvisioningDomainProxyConfig> config =
      ParseProvisioningDomainConfig(kMultiProtocolJson);
  ASSERT_TRUE(config.has_value());

  base::DictValue dict = ProvisioningDomainProxyConfigToDict(*config);
  const base::ListValue* serialized_proxies = dict.FindList("proxies");
  ASSERT_NE(nullptr, serialized_proxies);
  base::flat_map<std::string, std::string> serialized_protocols;
  for (const base::Value& entry : *serialized_proxies) {
    ASSERT_TRUE(entry.is_dict());
    std::optional<std::string_view> id = entry.GetDict().FindStr("identifier");
    std::optional<std::string_view> protocol =
        entry.GetDict().FindStr("protocol");
    ASSERT_TRUE(id.has_value());
    ASSERT_TRUE(protocol.has_value());
    serialized_protocols[std::string(*id)] = std::string(*protocol);
  }
  EXPECT_THAT(serialized_protocols,
              UnorderedElementsAre(Pair("http-proxy", "http-connect"),
                                   Pair("socks-proxy", "socks5"),
                                   Pair("https-proxy", "https-connect")));

  std::optional<ProvisioningDomainProxyConfig> roundtrip =
      ParseProvisioningDomainConfig(dict);
  ASSERT_TRUE(roundtrip.has_value());
  ASSERT_EQ(3u, roundtrip->proxy_endpoints.size());
  EXPECT_EQ(MakeHttpProxyChain("http-proxy.example.com:8080"),
            roundtrip->proxy_endpoints["http-proxy"].proxy_chain);
  EXPECT_EQ(MakeSocks5ProxyChain("socks-proxy.example.com:1080"),
            roundtrip->proxy_endpoints["socks-proxy"].proxy_chain);
  EXPECT_EQ(MakeHttpsProxyChain("https-proxy.example.com:443"),
            roundtrip->proxy_endpoints["https-proxy"].proxy_chain);
}

TEST(ParseRoutingRuleTest, WildcardApexDomainExpansion) {
  base::DictValue match_dict;
  base::ListValue domains;
  domains.Append("*.ifconfig.co");
  match_dict.Set("domains", std::move(domains));

  base::ListValue proxies;
  proxies.Append("proxy1");
  match_dict.Set("proxies", std::move(proxies));

  std::optional<ProvisioningDomainProxyConfig::RoutingRule> rule =
      ParseRoutingRule(match_dict);
  ASSERT_TRUE(rule.has_value());

  // Verify that both subdomains (sub.ifconfig.co) and the apex domain
  // (ifconfig.co) match.
  EXPECT_TRUE(
      rule->destination_matchers.Matches(GURL("https://sub.ifconfig.co/")));
  EXPECT_TRUE(rule->destination_matchers.Matches(GURL("https://ifconfig.co/")));
  EXPECT_FALSE(
      rule->destination_matchers.Matches(GURL("https://notifconfig.co/")));
  EXPECT_FALSE(
      rule->destination_matchers.Matches(GURL("https://otherdomain.co/")));
}

TEST(ParseRoutingRuleTest, NormalizesBareWildcardDotCatchAll) {
  // Secure Gateway emits "*." for catch-all applications. It must normalize to
  // "*" rather than expanding to {"*.", ""} and silently failing to match.
  std::optional<ProvisioningDomainProxyConfig::RoutingRule> rule =
      ParseRoutingRule(MakeDomainMatchDict({"*."}));
  ASSERT_TRUE(rule.has_value());
  EXPECT_THAT(MatcherStrings(rule->destination_matchers),
              ElementsAre("*", "<-loopback>"));
  EXPECT_TRUE(rule->destination_matchers.Matches(GURL("https://example.com/")));
  EXPECT_TRUE(
      rule->destination_matchers.Matches(GURL("https://sub.example.com/")));
  EXPECT_TRUE(
      rule->destination_matchers.Matches(GURL("http://example.com:8080/")));
  EXPECT_FALSE(rule->destination_matchers.Matches(GURL("http://localhost/")));
  EXPECT_FALSE(rule->destination_matchers.Matches(GURL("http://127.0.0.1/")));

  // Whitespace-padded "*." also normalizes to "*".
  std::optional<ProvisioningDomainProxyConfig::RoutingRule> padded_rule =
      ParseRoutingRule(MakeDomainMatchDict({"  *.  "}));
  ASSERT_TRUE(padded_rule.has_value());
  EXPECT_THAT(MatcherStrings(padded_rule->destination_matchers),
              ElementsAre("*", "<-loopback>"));

  // Port-scoped "*." rule preserves port filtering on non-iOS and strips ports
  // on iOS.
  base::DictValue port_scoped_dict = MakeDomainMatchDict({"*."});
  base::ListValue ports;
  ports.Append(443);
  port_scoped_dict.Set("ports", std::move(ports));
  std::optional<ProvisioningDomainProxyConfig::RoutingRule> port_scoped_rule =
      ParseRoutingRule(port_scoped_dict);
  ASSERT_TRUE(port_scoped_rule.has_value());
  EXPECT_TRUE(port_scoped_rule->destination_matchers.Matches(
      GURL("https://example.com:443/")));
  EXPECT_FALSE(port_scoped_rule->destination_matchers.Matches(
      GURL("https://localhost:443/")));
  EXPECT_THAT(MatcherStrings(port_scoped_rule->destination_matchers),
              ElementsAre(BUILDFLAG(IS_IOS) ? "*" : "*:443", "<-loopback>"));
  EXPECT_EQ(BUILDFLAG(IS_IOS) ? true : false,
            port_scoped_rule->destination_matchers.Matches(
                GURL("http://example.com:80/")));

  // End-to-end PvD parsing + endpoint lookup matches arbitrary hostnames.
  constexpr char kCatchAllPvdJson[] = R"({
    "identifier": "api.prod.securegateway.goog:443",
    "proxies": [
      {
        "protocol": "https-connect",
        "proxy": "via.prod.securegateway.goog:443",
        "identifier": "proxy1"
      }
    ],
    "proxy-match": [
      {
        "proxies": ["proxy1"],
        "domains": ["*."]
      }
    ]
  })";
  std::optional<ProvisioningDomainProxyConfig> config =
      ParseProvisioningDomainConfig(kCatchAllPvdJson);
  ASSERT_TRUE(config.has_value());
  const net::ProxyChain expected_chain =
      MakeHttpsProxyChain("via.prod.securegateway.goog:443");
  const ProvisioningDomainProxyConfig::ProxyEndpoint* endpoint =
      FindMatchingProxyEndpoint(*config, GURL("https://example.com/"),
                                expected_chain);
  ASSERT_NE(nullptr, endpoint);
  EXPECT_EQ(expected_chain, endpoint->proxy_chain);
}

// Tests that parsed routing rules never match loopback, link-local, or
// unspecified IP destinations, even when listed explicitly.
TEST(ParseRoutingRuleTest, SubtractsImplicitLoopbackAndLinkLocalRules) {
  std::optional<ProvisioningDomainProxyConfig::RoutingRule> domain_rule =
      ParseRoutingRule(MakeDomainMatchDict({"corp.example.com"}));
  ASSERT_TRUE(domain_rule.has_value());

  base::DictValue wildcard_dict;
  base::ListValue proxies;
  proxies.Append("proxy1");
  wildcard_dict.Set("proxies", std::move(proxies));
  std::optional<ProvisioningDomainProxyConfig::RoutingRule> wildcard_rule =
      ParseRoutingRule(wildcard_dict);
  ASSERT_TRUE(wildcard_rule.has_value());

  // Even if a PvD rule explicitly lists loopback or link-local entries, the
  // trailing `<-loopback>` subtraction rule still excludes them.
  base::DictValue explicit_local_dict =
      MakeDomainMatchDict({"localhost", "corp.example.com"});
  base::ListValue explicit_local_subnets;
  explicit_local_subnets.Append("127.0.0.0/8");
  explicit_local_subnets.Append("169.254.0.0/16");
  explicit_local_dict.Set("subnets", std::move(explicit_local_subnets));
  std::optional<ProvisioningDomainProxyConfig::RoutingRule>
      explicit_local_rule = ParseRoutingRule(explicit_local_dict);
  ASSERT_TRUE(explicit_local_rule.has_value());
  EXPECT_TRUE(explicit_local_rule->destination_matchers.Matches(
      GURL("https://corp.example.com/")));

  for (const char* local_url : {
           "http://localhost:8080/",
           "http://sub.localhost/",
           "http://127.0.0.1:9222/",
           "http://[::1]:8080/",
           "http://169.254.169.254/latest/meta-data/",
           "http://[fe80::1]:8080/",
           "http://0.0.0.0:8000/",
           "http://[::]:8000/",
       }) {
    SCOPED_TRACE(local_url);
    EXPECT_FALSE(domain_rule->destination_matchers.Matches(GURL(local_url)));
    EXPECT_FALSE(wildcard_rule->destination_matchers.Matches(GURL(local_url)));
    EXPECT_FALSE(
        explicit_local_rule->destination_matchers.Matches(GURL(local_url)));
  }
}

// Tests that malformed `domains` and `subnets` matcher values (non-list fields,
// special `<...>` WinInet tokens, `,`/`;` list delimiters, and unparsable
// entries) are rejected without widening to a catch-all `*` rule or surviving
// `RoutingRule` copies.
TEST(ParseRoutingRuleTest, RejectsInvalidDestinationMatchers) {
  // Non-list `domains` or `subnets` values must be rejected rather than
  // widening the rule into a global `"*"` catch-all.
  for (const char* non_list_json : {
           R"({"domains": "corp.example.com", "proxies": ["proxy1"]})",
           R"({"subnets": "10.0.0.0/8", "proxies": ["proxy1"]})",
       }) {
    SCOPED_TRACE(non_list_json);
    std::optional<base::DictValue> dict =
        base::JSONReader::ReadDict(non_list_json, base::JSON_PARSE_RFC);
    ASSERT_TRUE(dict.has_value());
    EXPECT_FALSE(ParseRoutingRule(*dict).has_value());
  }

  // Special WinInet `<...>` tokens (including `"*.<local>"`) and `,`/`;`
  // delimiters are rejected from `domains` and `subnets`, and must not widen a
  // rule into a global `"*"` catch-all or split into WinInet tokens on copy.
  for (const char* invalid_domain : {
           "<-loopback>",
           " <-loopback> ",
           "<local>",
           "*.<local>",
           "example.com;<local>",
           ";<-loopback>",
           "example.com,<local>",
           "example.com:99999",
           "example.com/invalid",
       }) {
    SCOPED_TRACE(invalid_domain);
    EXPECT_FALSE(
        ParseRoutingRule(MakeDomainMatchDict({invalid_domain})).has_value());
  }

  for (const char* invalid_subnet : {
           "<-loopback>",
           "<local>",
           "10.0.0.0/8;<local>",
           "10.0.0.0/8,<local>",
       }) {
    SCOPED_TRACE(invalid_subnet);
    base::ListValue subnets;
    subnets.Append(invalid_subnet);
    base::ListValue subnet_proxies;
    subnet_proxies.Append("proxy1");
    base::DictValue subnet_dict;
    subnet_dict.Set("subnets", std::move(subnets));
    subnet_dict.Set("proxies", std::move(subnet_proxies));
    EXPECT_FALSE(ParseRoutingRule(subnet_dict).has_value());
  }

  std::optional<ProvisioningDomainProxyConfig::RoutingRule> mixed_rule =
      ParseRoutingRule(MakeDomainMatchDict(
          {"<local>", "*.<local>", "example.com;<local>", "corp.example.com"}));
  ASSERT_TRUE(mixed_rule.has_value());
  // Copying `RoutingRule` round-trips `destination_matchers` through
  // `ParseFromString(ToString())`; verify no injected WinInet tokens survive.
  ProvisioningDomainProxyConfig::RoutingRule copied_rule = *mixed_rule;
  EXPECT_FALSE(
      copied_rule.destination_matchers.Matches(GURL("http://intranet/")));
  EXPECT_TRUE(copied_rule.destination_matchers.Matches(
      GURL("https://corp.example.com/")));
}

TEST(ParseRoutingRuleTest, RejectsRulesWithNoValidPositiveMatchers) {
  const char* const kInvalidRuleJsons[] = {
      R"({"domains": [""], "proxies": ["proxy1"]})",
      R"({"domains": ["<-loopback>"], "proxies": ["proxy1"]})",
      R"({"domains": ["[2001:db8:: ]/32"], "proxies": ["proxy1"]})",
      R"({"domains": [123], "proxies": ["proxy1"]})",
      R"({"domains": "corp.example.com", "proxies": ["proxy1"]})",
      R"({"subnets": ["not-a-cidr"], "proxies": ["proxy1"]})",
      R"({"subnets": ["10.0.0.0/99"], "proxies": ["proxy1"]})",
      R"({"subnets": ["[2001:db8:: ]/32"], "proxies": ["proxy1"]})",
      R"({"subnets": [123], "proxies": ["proxy1"]})",
      R"({"subnets": "10.0.0.0/8", "proxies": ["proxy1"]})",
      R"({"ports": ["8000-8005"], "proxies": ["proxy1"]})",
      (R"({"domains": ["corp.example.com"], "ports": ["invalid"], )"
       R"("proxies": ["proxy1"]})"),
      R"({"ports": 443, "proxies": ["proxy1"]})",
#if !BUILDFLAG(IS_IOS)
      // `net::ParseCIDRBlock()` does not accept `:port` suffixes, so a
      // subnet-only rule with ports produces zero valid matchers on non-iOS
      // platforms and must be dropped rather than disconnecting the Mojo pipe.
      R"({"subnets": ["10.0.0.0/8"], "ports": [443], "proxies": ["proxy1"]})",
#endif
  };

  for (const char* rule_json : kInvalidRuleJsons) {
    SCOPED_TRACE(rule_json);
    std::optional<base::DictValue> dict =
        base::JSONReader::ReadDict(rule_json, base::JSON_PARSE_RFC);
    ASSERT_TRUE(dict.has_value());
    EXPECT_FALSE(ParseRoutingRule(*dict).has_value());
  }

  // Defense-in-depth: `ToDynamicRoutingConfig()` also omits programmatically
  // constructed rules with empty or `<-loopback>`-only matchers or empty
  // `proxy_list`.
  ProvisioningDomainProxyConfig manual_config;
  manual_config.proxy_endpoints.insert(
      {"proxy1", ProvisioningDomainProxyConfig::ProxyEndpoint(
                     MakeHttpsProxyChain(kTestProxyHost1))});
  manual_config.routing_rules.push_back(
      MakeRoutingRule({"proxy1"}, net::ProxyHostMatchingRules()));
  net::ProxyHostMatchingRules subtract_only;
  subtract_only.AddRulesToSubtractImplicit();
  manual_config.routing_rules.push_back(
      MakeRoutingRule({"proxy1"}, std::move(subtract_only)));
  net::ProxyHostMatchingRules valid_matchers;
  valid_matchers.AddRuleFromString("corp.example.com");
  valid_matchers.AddRulesToSubtractImplicit();
  manual_config.routing_rules.push_back(
      MakeRoutingRule({"missing-proxy"}, std::move(valid_matchers)));

  EXPECT_TRUE(manual_config.ToDynamicRoutingConfig().routing_rules.empty());
}

TEST(ParseRoutingRuleTest, NormalizesBareIpv6LiteralsAndBracketedCidrs) {
  constexpr char kIpv6RuleJson[] = R"({
    "domains": ["2001:db8::1"],
    "subnets": ["[2001:DB8:ABCD::]/48"],
    "proxies": ["proxy1"]
  })";
  std::optional<base::DictValue> dict =
      base::JSONReader::ReadDict(kIpv6RuleJson, base::JSON_PARSE_RFC);
  ASSERT_TRUE(dict.has_value());

  std::optional<ProvisioningDomainProxyConfig::RoutingRule> rule =
      ParseRoutingRule(*dict);
  ASSERT_TRUE(rule.has_value());
  EXPECT_THAT(
      MatcherStrings(rule->destination_matchers),
      ElementsAre("[2001:db8::1]", "2001:db8:abcd::/48", "<-loopback>"));
  EXPECT_TRUE(
      rule->destination_matchers.Matches(GURL("https://[2001:db8::1]/")));
  EXPECT_TRUE(
      rule->destination_matchers.Matches(GURL("https://[2001:db8:abcd::42]/")));
  EXPECT_FALSE(
      rule->destination_matchers.Matches(GURL("https://[2001:db8::2]/")));

#if !BUILDFLAG(IS_IOS)
  constexpr char kIpv6WithPortJson[] = R"({
    "domains": ["2001:db8::1"],
    "ports": [8443],
    "proxies": ["proxy1"]
  })";
  std::optional<base::DictValue> port_dict =
      base::JSONReader::ReadDict(kIpv6WithPortJson, base::JSON_PARSE_RFC);
  ASSERT_TRUE(port_dict.has_value());
  std::optional<ProvisioningDomainProxyConfig::RoutingRule> port_rule =
      ParseRoutingRule(*port_dict);
  ASSERT_TRUE(port_rule.has_value());
  EXPECT_TRUE(port_rule->destination_matchers.Matches(
      GURL("https://[2001:db8::1]:8443/")));
  EXPECT_FALSE(port_rule->destination_matchers.Matches(
      GURL("https://[2001:db8::1]:443/")));
#endif
}

#if BUILDFLAG(IS_IOS)

// Test that port matchers are dropped from a rule scoped to domains, widening
// it to every port of those domains.
TEST(ParseRoutingRuleTest, StripsPortMatchersFromDomainRule) {
  base::DictValue match_dict;
  base::ListValue domains;
  domains.Append("example.com");
  match_dict.Set("domains", std::move(domains));

  base::ListValue ports;
  ports.Append("80");
  ports.Append(8080);
  match_dict.Set("ports", std::move(ports));

  base::ListValue proxies;
  proxies.Append("proxy1");
  match_dict.Set("proxies", std::move(proxies));

  std::optional<ProvisioningDomainProxyConfig::RoutingRule> rule =
      ParseRoutingRule(match_dict);
  ASSERT_TRUE(rule.has_value());

  // The declared ports still match, and so does every other port.
  EXPECT_TRUE(
      rule->destination_matchers.Matches(GURL("http://example.com:80/")));
  EXPECT_TRUE(
      rule->destination_matchers.Matches(GURL("http://example.com:8080/")));
  EXPECT_TRUE(
      rule->destination_matchers.Matches(GURL("https://example.com:443/")));
  EXPECT_TRUE(
      rule->destination_matchers.Matches(GURL("http://example.com:9999/")));

  // Stripping ports must not widen the rule beyond the declared domain.
  EXPECT_FALSE(rule->destination_matchers.Matches(GURL("https://other.com/")));
}

// Test that a rule declaring only ports matches every destination once its
// ports are stripped.
TEST(ParseRoutingRuleTest, StripsPortMatchersFromWildcardRule) {
  base::DictValue match_dict;
  base::ListValue ports;
  ports.Append(kTestPort);
  match_dict.Set("ports", std::move(ports));

  base::ListValue proxies;
  proxies.Append("proxy1");
  match_dict.Set("proxies", std::move(proxies));

  std::optional<ProvisioningDomainProxyConfig::RoutingRule> rule =
      ParseRoutingRule(match_dict);
  ASSERT_TRUE(rule.has_value());

  EXPECT_TRUE(
      rule->destination_matchers.Matches(GURL("https://example.com:443/")));
  EXPECT_TRUE(
      rule->destination_matchers.Matches(GURL("http://other.com:8080/")));
}

// Test that port matchers are also dropped from subnet rules.
TEST(ParseRoutingRuleTest, StripsPortMatchersFromSubnetRule) {
  base::DictValue match_dict;
  base::ListValue subnets;
  subnets.Append(kTestSubnet);
  match_dict.Set("subnets", std::move(subnets));

  base::ListValue ports;
  ports.Append(kTestPort);
  match_dict.Set("ports", std::move(ports));

  base::ListValue proxies;
  proxies.Append("proxy1");
  match_dict.Set("proxies", std::move(proxies));

  std::optional<ProvisioningDomainProxyConfig::RoutingRule> rule =
      ParseRoutingRule(match_dict);
  ASSERT_TRUE(rule.has_value());

  EXPECT_TRUE(rule->destination_matchers.Matches(GURL("https://10.1.2.3/")));
  EXPECT_TRUE(
      rule->destination_matchers.Matches(GURL("http://10.1.2.3:8080/")));
  EXPECT_FALSE(
      rule->destination_matchers.Matches(GURL("http://192.168.1.1:443/")));
}

// Test that a plain domain is widened to match the domain and all of its
// subdomains, mirroring WebKit's suffix-based matching.
TEST(ParseRoutingRuleTest, WidensPlainDomainToSubdomains) {
  std::optional<ProvisioningDomainProxyConfig::RoutingRule> rule =
      ParseRoutingRule(MakeDomainMatchDict({"example.com"}));
  ASSERT_TRUE(rule.has_value());

  EXPECT_THAT(MatcherStrings(rule->destination_matchers),
              ElementsAre("*.example.com", "example.com", "<-loopback>"));
  EXPECT_TRUE(rule->destination_matchers.Matches(GURL("https://example.com/")));
  EXPECT_TRUE(
      rule->destination_matchers.Matches(GURL("https://sub.example.com/")));
  EXPECT_TRUE(rule->destination_matchers.Matches(
      GURL("https://admin.test.example.com/")));
  EXPECT_FALSE(
      rule->destination_matchers.Matches(GURL("https://notexample.com/")));
  EXPECT_FALSE(rule->destination_matchers.Matches(GURL("https://other.com/")));
}

// Test that entries already carrying a wildcard are not widened further.
TEST(ParseRoutingRuleTest, KeepsWildcardDomainsUnchanged) {
  std::optional<ProvisioningDomainProxyConfig::RoutingRule> wildcard_rule =
      ParseRoutingRule(MakeDomainMatchDict({"*.example.com"}));
  ASSERT_TRUE(wildcard_rule.has_value());
  EXPECT_THAT(MatcherStrings(wildcard_rule->destination_matchers),
              ElementsAre("*.example.com", "example.com", "<-loopback>"));

  std::optional<ProvisioningDomainProxyConfig::RoutingRule> match_all_rule =
      ParseRoutingRule(MakeDomainMatchDict({"*"}));
  ASSERT_TRUE(match_all_rule.has_value());
  EXPECT_THAT(MatcherStrings(match_all_rule->destination_matchers),
              ElementsAre("*", "<-loopback>"));
}

// Test that subnets and IP literals, which reach `domains` when a cached
// config is parsed, are not widened.
TEST(ParseRoutingRuleTest, DoesNotWidenSubnetsOrIpLiterals) {
  std::optional<ProvisioningDomainProxyConfig::RoutingRule> rule =
      ParseRoutingRule(MakeDomainMatchDict(
          {"10.0.0.0/8", "2001:db8::/32", "10.1.2.3", "[2001:db8::1]"}));
  ASSERT_TRUE(rule.has_value());

  EXPECT_THAT(MatcherStrings(rule->destination_matchers),
              ElementsAre("10.0.0.0/8", "2001:db8::/32", "10.1.2.3",
                          "[2001:db8::1]", "<-loopback>"));
  EXPECT_TRUE(rule->destination_matchers.Matches(GURL("https://10.4.5.6/")));
  EXPECT_TRUE(rule->destination_matchers.Matches(GURL("https://10.1.2.3/")));
}

// Test that listing both the plain and the wildcard form of a domain does not
// produce duplicate matchers once the plain form is widened.
TEST(ParseRoutingRuleTest, CollapsesPlainAndWildcardDomainPair) {
  std::optional<ProvisioningDomainProxyConfig::RoutingRule> rule =
      ParseRoutingRule(MakeDomainMatchDict({"example.com", "*.example.com"}));
  ASSERT_TRUE(rule.has_value());

  EXPECT_THAT(MatcherStrings(rule->destination_matchers),
              ElementsAre("*.example.com", "example.com", "<-loopback>"));
}

// Test that a plain and a wildcard form of a domain that differ only in case
// collapse into a single pair of matchers, since `net` lowercases patterns.
TEST(ParseRoutingRuleTest, CollapsesDomainPairCaseInsensitively) {
  std::optional<ProvisioningDomainProxyConfig::RoutingRule> rule =
      ParseRoutingRule(MakeDomainMatchDict({"Example.com", "*.example.com"}));
  ASSERT_TRUE(rule.has_value());

  EXPECT_THAT(MatcherStrings(rule->destination_matchers),
              ElementsAre("*.example.com", "example.com", "<-loopback>"));
}

// Test that empty and leading-dot entries are not widened into malformed
// `*.` or `*..` patterns.
TEST(ParseRoutingRuleTest, DoesNotWidenEmptyOrLeadingDotDomains) {
  std::optional<ProvisioningDomainProxyConfig::RoutingRule> rule =
      ParseRoutingRule(MakeDomainMatchDict({"", ".example.com"}));
  ASSERT_TRUE(rule.has_value());

  EXPECT_THAT(MatcherStrings(rule->destination_matchers),
              ElementsAre("*.example.com", "<-loopback>"));
}

// Test that an auth challenge for a subdomain of a plain PvD domain resolves to
// the endpoint of that domain's rule, since WebKit routes subdomains through
// the same proxy.
TEST(FindMatchingProxyEndpointTest, MatchesSubdomainOfPlainDomain) {
  std::optional<ProvisioningDomainProxyConfig> config =
      ParseProvisioningDomainConfig(GetValidPvdJsonResponse());
  ASSERT_TRUE(config.has_value());

  const ProvisioningDomainProxyConfig::ProxyEndpoint* endpoint =
      FindMatchingProxyEndpoint(*config,
                                GURL("https://admin.sub.test.domain.com/path"),
                                MakeHttpsProxyChain(kTestProxyHost1));
  ASSERT_NE(nullptr, endpoint);
  EXPECT_EQ(MakeHttpsProxyChain(kTestProxyHost1), endpoint->proxy_chain);
  ASSERT_TRUE(endpoint->auth.has_value());
  EXPECT_EQ(AuthType::kProfileBearerToken, endpoint->auth->type);
}

// Test that an auth challenge for a hostname with a single trailing FQDN dot
// resolves to the endpoint of the bare domain's rule on iOS, since WebKit
// routes trailing-dot hostnames through the same proxy.
TEST(FindMatchingProxyEndpointTest, MatchesTrailingDotHostname) {
  std::optional<ProvisioningDomainProxyConfig> config =
      ParseProvisioningDomainConfig(GetValidPvdJsonResponse());
  ASSERT_TRUE(config.has_value());

  const net::ProxyChain expected_chain = MakeHttpsProxyChain(kTestProxyHost1);

  // Exact domain with a trailing dot (`test.domain.com.`) matches `proxy1`.
  const ProvisioningDomainProxyConfig::ProxyEndpoint* exact_endpoint =
      FindMatchingProxyEndpoint(*config, GURL("https://test.domain.com./path"),
                                expected_chain);
  ASSERT_NE(nullptr, exact_endpoint);
  EXPECT_EQ(expected_chain, exact_endpoint->proxy_chain);

  // Subdomain with a trailing dot (`sub.test.domain.com.`) also matches
  // `proxy1` after subdomain widening.
  const ProvisioningDomainProxyConfig::ProxyEndpoint* subdomain_endpoint =
      FindMatchingProxyEndpoint(
          *config, GURL("https://sub.test.domain.com.:8443/path?query=1"),
          expected_chain);
  ASSERT_NE(nullptr, subdomain_endpoint);
  EXPECT_EQ(expected_chain, subdomain_endpoint->proxy_chain);

  // Unrelated trailing-dot hostnames, bare-dot hostnames, and malformed
  // double-trailing-dot hostnames do not match `proxy1`'s domain rule.
  EXPECT_EQ(nullptr, FindMatchingProxyEndpoint(
                         *config, GURL("https://other.domain.com./path"),
                         expected_chain));
  EXPECT_EQ(nullptr, FindMatchingProxyEndpoint(*config, GURL("https://./path"),
                                               expected_chain));
  EXPECT_EQ(nullptr, FindMatchingProxyEndpoint(
                         *config, GURL("https://test.domain.com../path"),
                         expected_chain));

  // Even if a PvD rule itself lists a trailing-dot domain (`example.com.`),
  // a double-dot URL (`https://example.com../`) must not strip one dot and
  // match it.
  constexpr char kTrailingDotRuleJson[] = R"({
    "identifier": "api.example.com",
    "proxies": [{
      "protocol": "https-connect",
      "proxy": "proxy1.example.com:443",
      "identifier": "test-proxy-1"
    }],
    "proxy-match": [{
      "domains": ["example.com."],
      "proxies": ["test-proxy-1"]
    }]
  })";
  std::optional<ProvisioningDomainProxyConfig> trailing_dot_rule_config =
      ParseProvisioningDomainConfig(kTrailingDotRuleJson);
  ASSERT_TRUE(trailing_dot_rule_config.has_value());
  EXPECT_EQ(nullptr, FindMatchingProxyEndpoint(
                         *trailing_dot_rule_config,
                         GURL("https://example.com../path"), expected_chain));

  // Stripping one dot from a double-dot numeric host (`10.0.0.1..`) must not
  // turn it into `10.0.0.1.` (which GURL canonicalizes to IPv4 `10.0.0.1`) and
  // match the `10.0.0.0/8` subnet rule on `proxy1`.
  ASSERT_NE(nullptr, FindMatchingProxyEndpoint(
                         *config, GURL("https://10.0.0.1/"), expected_chain));
  EXPECT_EQ(nullptr, FindMatchingProxyEndpoint(
                         *config, GURL("https://10.0.0.1../"), expected_chain));
}

#else

TEST(ParseRoutingRuleTest, SinglePortParsingAndIgnoredPortRanges) {
  base::DictValue match_dict;
  base::ListValue domains;
  domains.Append("example.com");
  match_dict.Set("domains", std::move(domains));

  base::ListValue ports;
  // Single string port and integer port should work as expected.
  ports.Append("80");
  ports.Append(8080);
  // TODO(crbug.com/538199264): Port range strings like "80-82" are required
  // by the PvD standard. Support to be added, but we are ignoring these for
  // now.
  ports.Append("8000-8005");
  match_dict.Set("ports", std::move(ports));

  base::ListValue proxies;
  proxies.Append("proxy1");
  match_dict.Set("proxies", std::move(proxies));

  std::optional<ProvisioningDomainProxyConfig::RoutingRule> rule =
      ParseRoutingRule(match_dict);
  ASSERT_TRUE(rule.has_value());

  // Single ports match.
  EXPECT_TRUE(
      rule->destination_matchers.Matches(GURL("http://example.com:80/")));
  EXPECT_TRUE(
      rule->destination_matchers.Matches(GURL("http://example.com:8080/")));

  // Unlisted single ports and ignored port ranges do not match.
  EXPECT_FALSE(
      rule->destination_matchers.Matches(GURL("http://example.com:81/")));
  EXPECT_FALSE(
      rule->destination_matchers.Matches(GURL("http://example.com:8001/")));
}

// Test that, per the PvD standard, a plain domain only matches that exact host.
TEST(ParseRoutingRuleTest, PlainDomainDoesNotMatchSubdomains) {
  std::optional<ProvisioningDomainProxyConfig::RoutingRule> rule =
      ParseRoutingRule(MakeDomainMatchDict({"example.com"}));
  ASSERT_TRUE(rule.has_value());

  EXPECT_THAT(MatcherStrings(rule->destination_matchers),
              ElementsAre("example.com", "<-loopback>"));
  EXPECT_TRUE(rule->destination_matchers.Matches(GURL("https://example.com/")));
  EXPECT_FALSE(
      rule->destination_matchers.Matches(GURL("https://sub.example.com/")));
}

// Test that on non-iOS platforms, a trailing FQDN dot is neither routed nor
// matched for proxy authentication against a dot-less PvD domain rule.
TEST(FindMatchingProxyEndpointTest, DoesNotMatchTrailingDotHostname) {
  std::optional<ProvisioningDomainProxyConfig> config =
      ParseProvisioningDomainConfig(GetValidPvdJsonResponse());
  ASSERT_TRUE(config.has_value());

  EXPECT_EQ(nullptr, FindMatchingProxyEndpoint(
                         *config, GURL("https://test.domain.com./path"),
                         MakeHttpsProxyChain(kTestProxyHost1)));
}

#endif  // BUILDFLAG(IS_IOS)

#if BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_IOS)
// Tests that `IsSecureGatewayEnabled` returns true only when both the
// `kProxyProvisioningDomains` preference is non-empty and the dynamic route
// fetching feature is enabled.
TEST(UtilsTest, IsSecureGatewayEnabled) {
  TestingPrefServiceSimple prefs;
  RegisterProfilePrefs(prefs.registry());

  // Empty preference list should return false regardless of feature state.
  EXPECT_FALSE(IsSecureGatewayEnabled(&prefs));
  {
    base::test::ScopedFeatureList scoped_feature_list;
    scoped_feature_list.InitAndEnableFeature(kEnableDynamicRouteFetching);
    EXPECT_FALSE(IsSecureGatewayEnabled(&prefs));
  }
  {
    base::test::ScopedFeatureList scoped_feature_list;
    scoped_feature_list.InitAndDisableFeature(kEnableDynamicRouteFetching);
    EXPECT_FALSE(IsSecureGatewayEnabled(&prefs));
  }

  base::ListValue domains;
  domains.Append("example.com");
  prefs.SetList(kProxyProvisioningDomains, std::move(domains));
#if BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_IOS)
  EXPECT_TRUE(IsSecureGatewayEnabled(&prefs));
#else
  EXPECT_FALSE(IsSecureGatewayEnabled(&prefs));
#endif

  {
    base::test::ScopedFeatureList scoped_feature_list;
    scoped_feature_list.InitAndEnableFeature(kEnableDynamicRouteFetching);
    EXPECT_TRUE(IsSecureGatewayEnabled(&prefs));
  }
  {
    base::test::ScopedFeatureList scoped_feature_list;
    scoped_feature_list.InitAndDisableFeature(kEnableDynamicRouteFetching);
    EXPECT_FALSE(IsSecureGatewayEnabled(&prefs));
  }
}
#endif  // BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_IOS)

TEST(BasicAuthChallengeParamsTest, ParseBasicAuthChallengeParams) {
  std::optional<BasicAuthChallengeParams> params =
      ParseBasicAuthChallengeParams(
          "basic REALM=\"403\","
          "URL=\"https://error.example.com/blocked.html?txid=test-txid\","
          "message=\"Your company's policy restricts access.\"");
  ASSERT_TRUE(params.has_value());
  EXPECT_THAT(
      *params,
      testing::UnorderedElementsAre(
          testing::Pair("realm", "403"),
          testing::Pair(
              "url", "https://error.example.com/blocked.html?txid=test-txid"),
          testing::Pair("message", "Your company's policy restricts access.")));

  std::optional<BasicAuthChallengeParams> unquoted_token_params =
      ParseBasicAuthChallengeParams("Basic realm=403, ext=token123");
  ASSERT_TRUE(unquoted_token_params.has_value());
  EXPECT_THAT(*unquoted_token_params,
              testing::UnorderedElementsAre(testing::Pair("realm", "403"),
                                            testing::Pair("ext", "token123")));

  const char* const kInvalidChallenges[] = {
      "",
      "Basic",
      "Basic   ",
      "Bearer realm=\"403\",url=\"https://error.example.com/blocked.html\"",
      "Basic realm=\"403\",url=\"https://error.example.com/unclosed",
      "Basic realm=\"403\",flag_without_value",
      "Basic realm=\"403\",realm=\"502\"",
      ("Basic realm=\"403\",url=\"https://a.example.com/\","
       "URL=\"https://b.example.com/\""),
      // Comma-coalesced multi-challenge produces a non-token `"Bearer realm"`
      // parameter name and must be rejected so parameters from a second
      // challenge cannot be smuggled into the `Basic` challenge.
      ("Basic realm=\"403\", Bearer realm=\"corp\", "
       "url=\"https://evil.example.com/\""),
      "Basic realm=\"403\", bad key=\"value\"",
      // Mid-value quote in an unquoted parameter value must be rejected because
      // RFC 9110 requires unquoted auth-param values to be `token`s; otherwise
      // `NameValuePairsIterator` skips `StrictUnquote()` and can smuggle a
      // subsequent challenge's `url=`.
      ("Basic realm=\"403\", foo=bar\"x, Bearer realm=\"corp, "
       "url=\"https://evil.example.com/\""),
      "Basic realm=\"403\", ext=bad value",
  };
  for (const char* challenge : kInvalidChallenges) {
    SCOPED_TRACE(challenge);
    EXPECT_FALSE(ParseBasicAuthChallengeParams(challenge).has_value());
  }
}

TEST(BasicAuthChallengeParamsTest, ExtractMatchingBasicAuthChallengeParams) {
  net::AuthChallengeInfo auth_info;
  auth_info.is_proxy = true;
  auth_info.scheme = "basic";
  auth_info.realm = "502";

  auto headers = net::HttpResponseHeaders::TryToCreate(
      "HTTP/1.1 407 Proxy Authentication Required\r\n"
      "Proxy-Authenticate: Negotiate\r\n"
      "Proxy-Authenticate: Basic realm=\"403\", "
      "url=\"https://other.example.com/\"\r\n"
      "Proxy-Authenticate: Basic realm=\"502\", "
      "url=\"https://error.example.com/gateway.html?txid=99\"\r\n\r\n");
  ASSERT_TRUE(headers);

  std::optional<BasicAuthChallengeParams> params =
      ExtractMatchingBasicAuthChallengeParams(auth_info, headers.get());
  ASSERT_TRUE(params.has_value());
  EXPECT_EQ("https://error.example.com/gateway.html?txid=99", (*params)["url"]);

  // Duplicate `Proxy-Authenticate` headers claiming the same realm are
  // rejected to prevent header smuggling, even when `auth_info.challenge` is
  // populated (as on Desktop/Android).
  auth_info.challenge = "Basic realm=\"502\", url=\"https://a.example.com/\"";
  auto duplicate_realm_headers = net::HttpResponseHeaders::TryToCreate(
      "HTTP/1.1 407 Proxy Authentication Required\r\n"
      "Proxy-Authenticate: Basic realm=\"502\", "
      "url=\"https://a.example.com/\"\r\n"
      "Proxy-Authenticate: Basic realm=\"502\", "
      "url=\"https://b.example.com/\"\r\n\r\n");
  ASSERT_TRUE(duplicate_realm_headers);
  EXPECT_FALSE(ExtractMatchingBasicAuthChallengeParams(
                   auth_info, duplicate_realm_headers.get())
                   .has_value());

  // If any `Basic` challenge header fails strict parsing, extraction must fail
  // closed instead of continuing to a later `Basic` header (which could
  // diverge from `//net`'s non-strict challenge selection).
  auth_info.challenge.clear();
  auto malformed_first_basic_headers = net::HttpResponseHeaders::TryToCreate(
      "HTTP/1.1 407 Proxy Authentication Required\r\n"
      "Proxy-Authenticate: Basic realm=\"502\", "
      "url=\"https://unclosed.example.com/\r\n"
      "Proxy-Authenticate: Basic realm=\"502\", "
      "url=\"https://second.example.com/\"\r\n\r\n");
  ASSERT_TRUE(malformed_first_basic_headers);
  EXPECT_FALSE(ExtractMatchingBasicAuthChallengeParams(
                   auth_info, malformed_first_basic_headers.get())
                   .has_value());

  // Non-Basic or empty `auth_info.scheme` must not match a `Basic` response
  // header.
  auth_info.scheme = "bearer";
  auth_info.challenge.clear();
  EXPECT_FALSE(ExtractMatchingBasicAuthChallengeParams(auth_info, headers.get())
                   .has_value());
  auth_info.scheme.clear();
  EXPECT_FALSE(ExtractMatchingBasicAuthChallengeParams(auth_info, headers.get())
                   .has_value());
}

}  // namespace
}  // namespace enterprise_net
