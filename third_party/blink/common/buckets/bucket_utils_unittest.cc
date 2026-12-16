// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/public/common/buckets/bucket_utils.h"

#include <string>
#include <string_view>

#include "testing/gtest/include/gtest/gtest.h"

namespace blink {

TEST(BucketUtilsTest, IsValidCustomBucketName) {
  EXPECT_FALSE(IsValidCustomBucketName(""));
  EXPECT_FALSE(IsValidCustomBucketName(std::string(64, 'a')));
  EXPECT_FALSE(IsValidCustomBucketName("-dash"));
  EXPECT_FALSE(IsValidCustomBucketName("_default"));
  EXPECT_FALSE(IsValidCustomBucketName("Upper"));
  EXPECT_FALSE(IsValidCustomBucketName("aUpper"));
  EXPECT_FALSE(IsValidCustomBucketName("a!"));
  EXPECT_FALSE(IsValidCustomBucketName("a\xc3\xa9"));
  EXPECT_FALSE(IsValidCustomBucketName(std::string_view("a\0b", 3)));

  EXPECT_TRUE(IsValidCustomBucketName("a"));
  EXPECT_TRUE(IsValidCustomBucketName("0"));
  EXPECT_TRUE(IsValidCustomBucketName(std::string(63, 'a')));
  EXPECT_TRUE(IsValidCustomBucketName("should-be_valid-123"));
}

}  // namespace blink
