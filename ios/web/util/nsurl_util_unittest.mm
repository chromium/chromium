// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/web/util/nsurl_util.h"

#import <Foundation/Foundation.h>

#import <string>
#import <vector>

#import "base/strings/sys_string_conversions.h"
#import "ios/web/test/test_url_constants.h"
#import "net/base/apple/url_conversions.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"
#import "url/gurl.h"

namespace web {

using NSURLUtilTest = PlatformTest;

// Tests that canonical `<scheme>://<host>` URLs with valid authority
// terminators match their converted `GURL`.
TEST_F(NSURLUtilTest, MatchesCanonicalAuthority) {
  const std::string scheme(kTestWebUIScheme);
  const std::vector<std::string> valid_urls = {
      scheme + "://testpage",
      scheme + "://testpage/",
      scheme + "://testpage/sub/file.js",
      scheme + "://testpage?query=1",
      scheme + "://testpage#fragment",
      "TESTWEBUI://testpage/Index.html",
      "https://example.com/path",
  };

  for (const std::string& url_str : valid_urls) {
    NSURL* ns_url = [NSURL URLWithString:base::SysUTF8ToNSString(url_str)];
    ASSERT_TRUE(ns_url) << url_str;
    const GURL gurl = net::GURLWithNSURL(ns_url);
    EXPECT_TRUE(NSURLMatchesGURLAuthority(ns_url, gurl)) << url_str;
  }
}

// Tests that `nil`, invalid, opaque, or empty-host URLs are rejected.
TEST_F(NSURLUtilTest, RejectsInvalidOrEmptyAuthority) {
  EXPECT_FALSE(NSURLMatchesGURLAuthority(nil, GURL("https://example.com/")));
  EXPECT_FALSE(NSURLMatchesGURLAuthority(
      [NSURL URLWithString:@"https://example.com/"], GURL()));

  const std::vector<std::string> invalid_authority_urls = {
      "about:blank",
      "data:text/plain,hello",
      "file:///tmp/page.html",
  };
  for (const std::string& url_str : invalid_authority_urls) {
    NSURL* ns_url = [NSURL URLWithString:base::SysUTF8ToNSString(url_str)];
    ASSERT_TRUE(ns_url) << url_str;
    EXPECT_FALSE(NSURLMatchesGURLAuthority(ns_url, net::GURLWithNSURL(ns_url)))
        << url_str;
  }
}

// Tests that ports, userinfo, backslash differentials, mixed-case hosts, and
// percent-encoded hosts are rejected even when `GURL` strips, lowercases, or
// decodes them to the same host.
TEST_F(NSURLUtilTest, RejectsAuthorityDifferentials) {
  const std::string scheme(kTestWebUIScheme);
  const std::vector<std::string> rejected_urls = {
      scheme + "://testpage:8080/",        scheme + "://testpage:/",
      scheme + "://user@testpage/",        scheme + "://@testpage/",
      scheme + "://testpage\\@otherpage/", scheme + "://%74estpage/",
      scheme + "://%72esources/js/cr.js",  scheme + "://TestPage/Index.html",
      scheme + "://RESOURCES/js/cr.js",    "https://Example.COM/",
      "https://example.com:8443/",         "https://user:pass@example.com/",
  };

  for (const std::string& url_str : rejected_urls) {
    NSURL* ns_url = [NSURL URLWithString:base::SysUTF8ToNSString(url_str)];
    ASSERT_TRUE(ns_url) << url_str;
    const GURL gurl = net::GURLWithNSURL(ns_url);
    EXPECT_FALSE(NSURLMatchesGURLAuthority(ns_url, gurl)) << url_str;
  }
}

// Tests that mismatched schemes, hosts, subdomain prefixes, and `GURL`
// port/userinfo components are rejected.
TEST_F(NSURLUtilTest, RejectsMismatchedAuthorities) {
  NSURL* testpage_url =
      [NSURL URLWithString:base::SysUTF8ToNSString(
                               std::string(kTestWebUIScheme) + "://testpage/")];
  ASSERT_TRUE(testpage_url);
  EXPECT_FALSE(
      NSURLMatchesGURLAuthority(testpage_url, GURL("https://testpage/")));
  EXPECT_FALSE(NSURLMatchesGURLAuthority(
      testpage_url, GURL(std::string(kTestWebUIScheme) + "://otherpage/")));

  NSURL* subdomain_url = [NSURL
      URLWithString:base::SysUTF8ToNSString(std::string(kTestWebUIScheme) +
                                            "://testpage.evil.com/")];
  ASSERT_TRUE(subdomain_url);
  EXPECT_FALSE(NSURLMatchesGURLAuthority(
      subdomain_url, GURL(std::string(kTestWebUIScheme) + "://testpage/")));

  NSURL* https_url = [NSURL URLWithString:@"https://example.com/"];
  ASSERT_TRUE(https_url);
  EXPECT_FALSE(
      NSURLMatchesGURLAuthority(https_url, GURL("https://example.com:8443/")));
  EXPECT_FALSE(
      NSURLMatchesGURLAuthority(https_url, GURL("https://user@example.com/")));
}

}  // namespace web
