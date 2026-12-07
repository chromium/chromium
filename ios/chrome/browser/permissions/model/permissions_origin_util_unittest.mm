// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/permissions/model/permissions_origin_util.h"

#import "testing/platform_test.h"
#import "url/gurl.h"

using PermissionsOriginUtilTest = PlatformTest;

// Tests that URLs on the same origin match, whatever their path.
TEST_F(PermissionsOriginUtilTest, SameOrigin) {
  EXPECT_TRUE(IsSameOriginOrSameURL(GURL("https://example.com/other_page"),
                                    GURL("https://example.com/")));
}

// Tests that URLs on different origins do not match, including when only the
// scheme, host or port differs.
TEST_F(PermissionsOriginUtilTest, DifferentOrigin) {
  const GURL initial_url("https://example.com/");
  EXPECT_FALSE(
      IsSameOriginOrSameURL(GURL("https://attacker.test/"), initial_url));
  EXPECT_FALSE(IsSameOriginOrSameURL(GURL("http://example.com/"), initial_url));
  EXPECT_FALSE(
      IsSameOriginOrSameURL(GURL("https://example.com:8443/"), initial_url));
  EXPECT_FALSE(
      IsSameOriginOrSameURL(GURL("https://sub.example.com/"), initial_url));
}

// Tests that an unchanged URL with an opaque origin matches, while a different
// one does not.
TEST_F(PermissionsOriginUtilTest, OpaqueOrigin) {
  EXPECT_TRUE(IsSameOriginOrSameURL(GURL("about:blank"), GURL("about:blank")));
  EXPECT_TRUE(IsSameOriginOrSameURL(GURL(), GURL()));
  EXPECT_FALSE(IsSameOriginOrSameURL(GURL("data:text/html,a"),
                                     GURL("data:text/html,b")));
  EXPECT_FALSE(
      IsSameOriginOrSameURL(GURL("about:blank"), GURL("https://example.com/")));
}
