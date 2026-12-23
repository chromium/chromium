// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ash/login/local_build_stamp.h"

#include <string>

#include "base/time/time.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace ash {

TEST(LocalBuildStampTest, Format) {
  base::Time link_time;
  ASSERT_TRUE(base::Time::FromUTCString("2 Dec 2026 10:41:59", &link_time));
  EXPECT_EQ(
      "Local build: 2026-12-02 10:41 UTC | my-host | 0123456789ab (my-branch)",
      FormatLocalBuildStamp(link_time, "my-host | 0123456789ab (my-branch)"));
}

TEST(LocalBuildStampTest, FormatPadsWithZeros) {
  base::Time link_time;
  ASSERT_TRUE(base::Time::FromUTCString("3 Jan 2027 04:05:06", &link_time));
  EXPECT_EQ("Local build: 2027-01-03 04:05 UTC | my-host",
            FormatLocalBuildStamp(link_time, "my-host"));
}

TEST(LocalBuildStampTest, FormatWithoutLinkTime) {
  EXPECT_EQ("Local build: unknown time | my-host",
            FormatLocalBuildStamp(base::Time(), "my-host"));
}

// The time of the stamp is the modification time of the test binary.
TEST(LocalBuildStampTest, ReadsTimeOfRunningBinary) {
  const std::string stamp = ReadLocalBuildStamp("my-host");
  EXPECT_TRUE(stamp.starts_with("Local build: 20")) << stamp;
  EXPECT_TRUE(stamp.ends_with(" UTC | my-host")) << stamp;
}

}  // namespace ash
