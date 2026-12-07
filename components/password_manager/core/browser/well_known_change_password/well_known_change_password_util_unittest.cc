// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/password_manager/core/browser/well_known_change_password/well_known_change_password_util.h"

#include <optional>

#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace password_manager {

TEST(WellKnownChangePasswordUtilTest, IsWellKnownChangePasswordUrl) {
  EXPECT_TRUE(IsWellKnownChangePasswordUrl(
      GURL("https://google.com/.well-known/change-password")));

  EXPECT_TRUE(IsWellKnownChangePasswordUrl(
      GURL("https://google.com/.well-known/change-password/")));

  EXPECT_FALSE(IsWellKnownChangePasswordUrl(
      GURL("https://google.com/.well-known/time")));

  EXPECT_FALSE(IsWellKnownChangePasswordUrl(GURL("https://google.com/foo")));

  EXPECT_FALSE(IsWellKnownChangePasswordUrl(GURL("chrome://settings/")));

  EXPECT_FALSE(IsWellKnownChangePasswordUrl(GURL("mailto:?subject=test")));
}

TEST(WellKnownChangePasswordUtilTest, CreateChangePasswordUrl) {
  EXPECT_EQ(CreateChangePasswordUrl(GURL("https://example.com/some-path")),
            GURL("https://example.com/.well-known/change-password"));
  EXPECT_EQ(CreateChangePasswordUrl(GURL("http://example.com/some-path")),
            GURL("http://example.com/.well-known/change-password"));
  EXPECT_EQ(CreateChangePasswordUrl(GURL("chrome://flags/")), std::nullopt);
  EXPECT_EQ(CreateChangePasswordUrl(GURL("ftp://example.com/")), std::nullopt);
  EXPECT_EQ(CreateChangePasswordUrl(GURL("file:///etc/passwd")), std::nullopt);
  EXPECT_EQ(CreateChangePasswordUrl(GURL("javascript:alert(1)")), std::nullopt);
  EXPECT_EQ(CreateChangePasswordUrl(
                GURL("filesystem:https://example.com/temporary/foo")),
            std::nullopt);
  EXPECT_EQ(CreateChangePasswordUrl(GURL("blob:https://example.com/uuid")),
            std::nullopt);
  EXPECT_EQ(CreateChangePasswordUrl(GURL("invalid")), std::nullopt);
  EXPECT_EQ(CreateChangePasswordUrl(GURL()), std::nullopt);
}

TEST(WellKnownChangePasswordUtilTest, CreateWellKnownNonExistingResourceURL) {
  EXPECT_EQ(CreateWellKnownNonExistingResourceURL(GURL("https://google.com")),
            GURL("https://google.com/.well-known/"
                 "resource-that-should-not-exist-whose-status-code-should-not-"
                 "be-200"));

  EXPECT_EQ(
      CreateWellKnownNonExistingResourceURL(GURL("https://foo.google.com/bar")),
      GURL("https://foo.google.com/.well-known/"
           "resource-that-should-not-exist-whose-status-code-should-not-"
           "be-200"));
}

}  // namespace password_manager
