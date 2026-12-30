// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/device_signals/core/browser/browser_utils.h"

#include <optional>

#include "components/policy/core/common/cloud/cloud_policy_util.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace device_signals {

// Uses the real user and machine, so it can only catch a comparison with the
// DNS name if a local user runs it on a machine with a DNS suffix or a name of
// more than 15 characters.
TEST(BrowserUtilsWinTest, GetWindowsUserDomain_NotMachineName) {
  EXPECT_NE(GetWindowsUserDomain(), policy::GetMachineName());
}

TEST(BrowserUtilsWinTest, GetDomainFromSamCompatibleName_DomainAccount) {
  EXPECT_EQ(GetDomainFromSamCompatibleName("CORP\\user", "WORKSTATION01"),
            "CORP");
}

TEST(BrowserUtilsWinTest, GetDomainFromSamCompatibleName_LocalAccount) {
  EXPECT_EQ(
      GetDomainFromSamCompatibleName("WORKSTATION01\\user", "WORKSTATION01"),
      std::nullopt);
}

TEST(BrowserUtilsWinTest,
     GetDomainFromSamCompatibleName_LocalAccountIgnoresCase) {
  EXPECT_EQ(
      GetDomainFromSamCompatibleName("WORKSTATION01\\user", "workstation01"),
      std::nullopt);
}

TEST(BrowserUtilsWinTest, GetDomainFromSamCompatibleName_EmptyDomain) {
  EXPECT_EQ(GetDomainFromSamCompatibleName("\\user", "WORKSTATION01"),
            std::nullopt);
}

TEST(BrowserUtilsWinTest, GetDomainFromSamCompatibleName_NoBackslash) {
  EXPECT_EQ(GetDomainFromSamCompatibleName("user", "WORKSTATION01"),
            std::nullopt);
}

}  // namespace device_signals
