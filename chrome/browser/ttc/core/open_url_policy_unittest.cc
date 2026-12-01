// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ttc/core/open_url_policy.h"

#include <string>
#include <string_view>

#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

namespace ttc {

namespace {

struct AllowTestCase {
  const char* name;
  std::string_view url;
};

struct RejectTestCase {
  const char* name;
  std::string_view url;
  OpenUrlPolicyAction expected_action;
  OpenUrlPolicyReason expected_reason;
};

struct FallbackTestCase {
  const char* name;
  std::string_view url;
  std::string_view expected_query;
  OpenUrlPolicyReason expected_reason;
};

template <typename T>
std::string CaseName(const testing::TestParamInfo<T>& info) {
  return info.param.name;
}

class OpenUrlPolicyAllowTest : public testing::TestWithParam<AllowTestCase> {};

TEST_P(OpenUrlPolicyAllowTest, AllowsCleanUrl) {
  const AllowTestCase& test_case = GetParam();
  OpenUrlPolicyDecision decision = EvaluateOpenUrlPolicy(GURL(test_case.url));
  EXPECT_EQ(decision.action, OpenUrlPolicyAction::kAllow);
  EXPECT_EQ(decision.reason, OpenUrlPolicyReason::kAllowed);
  EXPECT_TRUE(decision.fallback_search_query.empty());
}

INSTANTIATE_TEST_SUITE_P(
    All,
    OpenUrlPolicyAllowTest,
    testing::Values(
        AllowTestCase{"ApexDomain", "https://netflix.com"},
        AllowTestCase{"ApexTrailingSlash", "https://netflix.com/"},
        AllowTestCase{"SinglePathSegment", "https://netflix.com/tv8"},
        AllowTestCase{"SinglePathTrailingSlash", "https://netflix.com/tv8/"},
        AllowTestCase{"SingleLabelIntranet", "http://go/teams"},
        AllowTestCase{"SingleLabelWithPunctuation", "http://go/my-team_1"},
        AllowTestCase{"WwwSubdomain", "https://www.google.com"},
        AllowTestCase{"ShortSubdomainWithPath",
                      "https://docs.google.com/forms"},
        AllowTestCase{"FileExtensionInPath", "https://example.com/title2.html"},
        AllowTestCase{"UppercaseHostAndPath", "https://EXAMPLE.COM/News"},
        AllowTestCase{"MultiPartPublicSuffix", "https://bbc.co.uk/news"},
        AllowTestCase{"ExplicitPortOnPublicHost",
                      "https://example.com:8443/page"},
        AllowTestCase{"Localhost", "http://localhost/"},
        AllowTestCase{"LocalhostWithPortAndPath", "http://localhost:8080/page"},
        // Bare WebUI New Tab Page origins (matching kRequireHttpsOrHttpOrNtp).
        AllowTestCase{"ChromeNewTab", "chrome://newtab"},
        AllowTestCase{"ChromeNewTabTrailingSlash", "chrome://newtab/"},
        AllowTestCase{"ChromeNewTabPage", "chrome://new-tab-page/"},
        AllowTestCase{"ChromeNewTabPageThirdParty",
                      "chrome://new-tab-page-third-party/"},
        // Exact boundary lengths: 16-char single-label host, 16-char subdomain,
        // and 24-char path segment.
        AllowTestCase{"MaxSingleLabelHost", "http://abcdefghijklmnop/teams"},
        AllowTestCase{"MaxSubdomainLabel",
                      "https://abcdefghijklmnop.example.com/tv8"},
        AllowTestCase{"MaxPathSegment",
                      "https://example.com/abcdefghijklmnopqrstuvwx"},
        // Safe non-spoof IDN domain (münchen.de).
        AllowTestCase{"SafeIdnDomain", "https://xn--mnchen-3ya.de/"}),
    &CaseName<AllowTestCase>);

class OpenUrlPolicyRejectTest : public testing::TestWithParam<RejectTestCase> {
};

TEST_P(OpenUrlPolicyRejectTest, RejectsUrl) {
  const RejectTestCase& test_case = GetParam();
  OpenUrlPolicyDecision decision = EvaluateOpenUrlPolicy(GURL(test_case.url));
  EXPECT_EQ(decision.action, test_case.expected_action);
  EXPECT_EQ(decision.reason, test_case.expected_reason);
  EXPECT_TRUE(decision.fallback_search_query.empty());
}

INSTANTIATE_TEST_SUITE_P(
    All,
    OpenUrlPolicyRejectTest,
    testing::Values(
        // Invalid URLs.
        RejectTestCase{"EmptyUrl", "", OpenUrlPolicyAction::kRejectInvalid,
                       OpenUrlPolicyReason::kInvalidUrl},
        RejectTestCase{"NotAUrl", "not a url",
                       OpenUrlPolicyAction::kRejectInvalid,
                       OpenUrlPolicyReason::kInvalidUrl},
        RejectTestCase{"MissingHost", "https://",
                       OpenUrlPolicyAction::kRejectInvalid,
                       OpenUrlPolicyReason::kInvalidUrl},
        // Embedded credentials.
        RejectTestCase{"UsernameAndPassword", "https://user:pass@example.com/",
                       OpenUrlPolicyAction::kRejectInvalid,
                       OpenUrlPolicyReason::kEmbeddedCredentials},
        RejectTestCase{"UsernameOnly", "https://user@example.com/path",
                       OpenUrlPolicyAction::kRejectInvalid,
                       OpenUrlPolicyReason::kEmbeddedCredentials},
        RejectTestCase{"PasswordOnly", "https://:pass@example.com/",
                       OpenUrlPolicyAction::kRejectInvalid,
                       OpenUrlPolicyReason::kEmbeddedCredentials},
        // Disallowed schemes.
        RejectTestCase{"FileScheme", "file:///etc/passwd",
                       OpenUrlPolicyAction::kRejectScheme,
                       OpenUrlPolicyReason::kDisallowedScheme},
        RejectTestCase{"JavascriptScheme", "javascript:alert(1)",
                       OpenUrlPolicyAction::kRejectScheme,
                       OpenUrlPolicyReason::kDisallowedScheme},
        RejectTestCase{"ChromeSettings", "chrome://settings",
                       OpenUrlPolicyAction::kRejectScheme,
                       OpenUrlPolicyReason::kDisallowedScheme},
        RejectTestCase{"DataScheme", "data:text/html,<h1>hi</h1>",
                       OpenUrlPolicyAction::kRejectScheme,
                       OpenUrlPolicyReason::kDisallowedScheme},
        RejectTestCase{"AboutBlank", "about:blank",
                       OpenUrlPolicyAction::kRejectScheme,
                       OpenUrlPolicyReason::kDisallowedScheme},
        RejectTestCase{"FtpScheme", "ftp://example.com/file",
                       OpenUrlPolicyAction::kRejectScheme,
                       OpenUrlPolicyReason::kDisallowedScheme},
        // WebUI NTP URLs with query, fragment, or subpath.
        RejectTestCase{"NewTabWithQuery", "chrome://newtab/?secret=1",
                       OpenUrlPolicyAction::kRejectInvalid,
                       OpenUrlPolicyReason::kDisallowedPathShape},
        RejectTestCase{"NewTabWithFragment", "chrome://newtab/#fragment",
                       OpenUrlPolicyAction::kRejectInvalid,
                       OpenUrlPolicyReason::kDisallowedPathShape},
        RejectTestCase{"NewTabWithSubpath", "chrome://newtab/subpath",
                       OpenUrlPolicyAction::kRejectInvalid,
                       OpenUrlPolicyReason::kDisallowedPathShape},
        // IP literals.
        RejectTestCase{"Ipv4Loopback", "https://127.0.0.1/status",
                       OpenUrlPolicyAction::kRejectInvalid,
                       OpenUrlPolicyReason::kIpAddress},
        RejectTestCase{"Ipv6Loopback", "https://[::1]/status",
                       OpenUrlPolicyAction::kRejectInvalid,
                       OpenUrlPolicyReason::kIpAddress},
        RejectTestCase{"Ipv4Private", "http://192.168.1.1/",
                       OpenUrlPolicyAction::kRejectInvalid,
                       OpenUrlPolicyReason::kIpAddress},
        // Trailing-dot hosts.
        RejectTestCase{"TrailingDotTopDomain", "https://google.com./",
                       OpenUrlPolicyAction::kRejectInvalid,
                       OpenUrlPolicyReason::kTrailingDotHost},
        RejectTestCase{"TrailingDotLookalike", "https://goog1e.com./",
                       OpenUrlPolicyAction::kRejectInvalid,
                       OpenUrlPolicyReason::kTrailingDotHost},
        RejectTestCase{"TrailingDotExample", "https://example.com./",
                       OpenUrlPolicyAction::kRejectInvalid,
                       OpenUrlPolicyReason::kTrailingDotHost},
        RejectTestCase{"DoubleTrailingDot", "https://secret.attacker.com../",
                       OpenUrlPolicyAction::kRejectInvalid,
                       OpenUrlPolicyReason::kTrailingDotHost},
        RejectTestCase{"TrailingDotSingleLabel", "http://go./teams",
                       OpenUrlPolicyAction::kRejectInvalid,
                       OpenUrlPolicyReason::kTrailingDotHost},
        // IDN and top-10K skeleton spoofs.
        RejectTestCase{"IdnHomograph", "https://xn--80ak6aa92e.com/",
                       OpenUrlPolicyAction::kRejectLookalike,
                       OpenUrlPolicyReason::kTopDomainSpoof},
        RejectTestCase{"AsciiSkeletonGoogle", "https://goog1e.com/",
                       OpenUrlPolicyAction::kRejectLookalike,
                       OpenUrlPolicyReason::kTopDomainSpoof},
        RejectTestCase{"AsciiSkeletonPaypal", "https://paypa1.com/",
                       OpenUrlPolicyAction::kRejectLookalike,
                       OpenUrlPolicyReason::kTopDomainSpoof},
        RejectTestCase{"AsciiSkeletonMicrosoft", "https://rnicrosoft.com/",
                       OpenUrlPolicyAction::kRejectLookalike,
                       OpenUrlPolicyReason::kTopDomainSpoof},
        // Unsanitizable hosts.
        RejectTestCase{"OverlongSingleLabelHost",
                       "http://abcdefghijklmnopq/teams",
                       OpenUrlPolicyAction::kRejectInvalid,
                       OpenUrlPolicyReason::kUnsanitizableHost},
        RejectTestCase{"LeadingHyphenSingleLabel", "http://-go/teams",
                       OpenUrlPolicyAction::kRejectInvalid,
                       OpenUrlPolicyReason::kUnsanitizableHost},
        RejectTestCase{"TrailingHyphenSingleLabel", "http://go-/teams",
                       OpenUrlPolicyAction::kRejectInvalid,
                       OpenUrlPolicyReason::kUnsanitizableHost},
        RejectTestCase{"UnderscoreSingleLabel", "http://my_host/teams",
                       OpenUrlPolicyAction::kRejectInvalid,
                       OpenUrlPolicyReason::kUnsanitizableHost},
        RejectTestCase{"NonLdhRegistrableLabel", "https://my_host.com/teams",
                       OpenUrlPolicyAction::kRejectInvalid,
                       OpenUrlPolicyReason::kUnsanitizableHost},
        RejectTestCase{"UnknownTld", "https://secret.sub.notatld/page",
                       OpenUrlPolicyAction::kRejectInvalid,
                       OpenUrlPolicyReason::kUnsanitizableHost},
        RejectTestCase{"OverlongRegistrableLabel",
                       "https://abcdefghijklmnopqrstuvwxyz0123456.com/",
                       OpenUrlPolicyAction::kRejectInvalid,
                       OpenUrlPolicyReason::kUnsanitizableHost},
        RejectTestCase{"OverlongPrivateRegistryLabel",
                       "https://abcdefghijklmnopqrstuvwxyz0123456.workers.dev/",
                       OpenUrlPolicyAction::kRejectInvalid,
                       OpenUrlPolicyReason::kUnsanitizableHost}),
    &CaseName<RejectTestCase>);

class OpenUrlPolicyFallbackTest
    : public testing::TestWithParam<FallbackTestCase> {};

TEST_P(OpenUrlPolicyFallbackTest, FallsBackToSanitizedSearch) {
  const FallbackTestCase& test_case = GetParam();
  OpenUrlPolicyDecision decision = EvaluateOpenUrlPolicy(GURL(test_case.url));
  EXPECT_EQ(decision.action, OpenUrlPolicyAction::kFallbackToSearch);
  EXPECT_EQ(decision.fallback_search_query, test_case.expected_query);
  EXPECT_EQ(decision.reason, test_case.expected_reason);
}

INSTANTIATE_TEST_SUITE_P(
    All,
    OpenUrlPolicyFallbackTest,
    testing::Values(
        // Query and fragment stripping.
        FallbackTestCase{"QueryParamsWithCleanPath",
                         "https://netflix.com/tv8?secret=token123",
                         "netflix.com/tv8", OpenUrlPolicyReason::kHasQuery},
        FallbackTestCase{"FragmentWithCleanPath",
                         "https://netflix.com/tv8#exfil=secret",
                         "netflix.com/tv8", OpenUrlPolicyReason::kHasRef},
        FallbackTestCase{"AllowedSubdomainPreservedAndPortOmitted",
                         "https://docs.google.com:8443/forms?secret=1",
                         "docs.google.com/forms",
                         OpenUrlPolicyReason::kHasQuery},
        FallbackTestCase{"QueryOnRootPath", "https://example.com/?secret=123",
                         "example.com", OpenUrlPolicyReason::kHasQuery},
        // Complex paths.
        FallbackTestCase{"MultiSegmentPath",
                         "https://example.com/shop/checkout/secret_payload",
                         "example.com/shop",
                         OpenUrlPolicyReason::kDisallowedPathShape},
        FallbackTestCase{"SingleLabelHostDeepPath", "http://go/teams/foo",
                         "go/teams", OpenUrlPolicyReason::kDisallowedPathShape},
        FallbackTestCase{"OverlongPathSegment",
                         "https://example.com/abcdefghijklmnopqrstuvwxy",
                         "example.com",
                         OpenUrlPolicyReason::kDisallowedPathShape},
        FallbackTestCase{"PercentEncodedPathSegment",
                         "https://example.com/secret%20data/more",
                         "example.com",
                         OpenUrlPolicyReason::kDisallowedPathShape},
        FallbackTestCase{"PathTraversal", "https://example.com/a..b",
                         "example.com",
                         OpenUrlPolicyReason::kDisallowedPathShape},
        FallbackTestCase{"DoubleSlashPath", "https://example.com//",
                         "example.com",
                         OpenUrlPolicyReason::kDisallowedPathShape},
        FallbackTestCase{"LeadingDoubleSlashWithSegment",
                         "https://example.com//tv8", "example.com",
                         OpenUrlPolicyReason::kDisallowedPathShape},
        // Disallowed subdomains stripped to eTLD+1.
        FallbackTestCase{
            "MultiLabelSubdomain", "https://secret.sub.attacker.com/page",
            "attacker.com/page", OpenUrlPolicyReason::kDisallowedHostShape},
        FallbackTestCase{"OverlongSubdomainLabel",
                         "https://abcdefghijklmnopq.attacker.com/ok",
                         "attacker.com/ok",
                         OpenUrlPolicyReason::kDisallowedHostShape},
        FallbackTestCase{"TrailingHyphenSubdomain",
                         "https://sub-.example.com/ok", "example.com/ok",
                         OpenUrlPolicyReason::kDisallowedHostShape}),
    &CaseName<FallbackTestCase>);

}  // namespace

}  // namespace ttc
