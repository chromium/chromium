// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/intelligence/actor/public/host_suffix.h"

#import <optional>

#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"

namespace actor {
namespace {

using HostSuffixTest = PlatformTest;

// Tests that `Parse()` accepts valid registrable hosts and normalizes case,
// leading `www.`, trailing `.`, and IDNs.
TEST_F(HostSuffixTest, ParseValidAndNormalizes) {
  std::optional<HostSuffix> simple = HostSuffix::Parse("chase.com");
  ASSERT_TRUE(simple.has_value());
  EXPECT_EQ(simple->host(), "chase.com");

  std::optional<HostSuffix> uppercase = HostSuffix::Parse("CHASE.COM");
  ASSERT_TRUE(uppercase.has_value());
  EXPECT_EQ(uppercase->host(), "chase.com");

  std::optional<HostSuffix> with_www = HostSuffix::Parse("www.chase.com");
  ASSERT_TRUE(with_www.has_value());
  EXPECT_EQ(with_www->host(), "chase.com");

  std::optional<HostSuffix> upper_www = HostSuffix::Parse("WWW.Chase.Com.");
  ASSERT_TRUE(upper_www.has_value());
  EXPECT_EQ(upper_www->host(), "chase.com");

  std::optional<HostSuffix> subdomain =
      HostSuffix::Parse("myaccount.google.com");
  ASSERT_TRUE(subdomain.has_value());
  EXPECT_EQ(subdomain->host(), "myaccount.google.com");

  std::optional<HostSuffix> multi_part_tld = HostSuffix::Parse("bank.co.uk");
  ASSERT_TRUE(multi_part_tld.has_value());
  EXPECT_EQ(multi_part_tld->host(), "bank.co.uk");

  std::optional<HostSuffix> private_registry_subdomain =
      HostSuffix::Parse("mybank.appspot.com");
  ASSERT_TRUE(private_registry_subdomain.has_value());
  EXPECT_EQ(private_registry_subdomain->host(), "mybank.appspot.com");

  std::optional<HostSuffix> idn = HostSuffix::Parse("bücher.de");
  ASSERT_TRUE(idn.has_value());
  EXPECT_EQ(idn->host(), "xn--bcher-kva.de");
}

// Tests that `Parse()` rejects empty inputs, bare TLDs, multi-label and
// private public suffixes, localhost, IP literals, and malformed hostnames.
TEST_F(HostSuffixTest, ParseRejectsInvalidInputs) {
  constexpr const char* kInvalidInputs[] = {
      "",
      ".",
      "..",
      ".chase.com",
      "chase.com..",
      "chase..com",
      "com",
      "co.uk",
      "www.com",
      "www.co.uk",
      "appspot.com",
      "www.appspot.com",
      "localhost",
      "sub.localhost",
      "127.0.0.1",
      "www.127.1",
      "[::1]",
      "::1",
      "bank.local",
      "site.internal",
      "https://chase.com",
      "chase.com/login",
      "chase.com:443",
      "chase .com",
      " chase.com",
      "chase.com ",
      "*.chase.com",
      "chase%2ecom",
  };

  for (const char* input : kInvalidInputs) {
    EXPECT_EQ(HostSuffix::Parse(input), std::nullopt) << "Input: " << input;
  }
}

// Tests equality comparisons between `HostSuffix` instances.
TEST_F(HostSuffixTest, Equality) {
  std::optional<HostSuffix> a = HostSuffix::Parse("chase.com");
  std::optional<HostSuffix> a_upper = HostSuffix::Parse("WWW.CHASE.COM.");
  std::optional<HostSuffix> b = HostSuffix::Parse("myaccount.google.com");
  ASSERT_TRUE(a.has_value());
  ASSERT_TRUE(a_upper.has_value());
  ASSERT_TRUE(b.has_value());

  EXPECT_EQ(*a, *a_upper);
  EXPECT_NE(*a, *b);
}

}  // namespace
}  // namespace actor
