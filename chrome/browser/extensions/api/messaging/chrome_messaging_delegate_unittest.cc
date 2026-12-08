// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/extensions/api/messaging/chrome_messaging_delegate.h"

#include <utility>

#include "base/values.h"
#include "chrome/test/base/testing_profile.h"
#include "components/sync_preferences/testing_pref_service_syncable.h"
#include "content/public/test/browser_task_environment.h"
#include "extensions/browser/api/messaging/messaging_delegate.h"
#include "extensions/browser/pref_names.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace extensions {
namespace {

class ChromeMessagingDelegateTest : public testing::Test {
 protected:
  content::BrowserTaskEnvironment task_environment_;
  TestingProfile profile_;
  ChromeMessagingDelegate delegate_;
};

TEST_F(ChromeMessagingDelegateTest, NativeMessagingBlocklistSelective) {
  base::ListValue blocklist;
  blocklist.Append("host.name");
  profile_.GetTestingPrefService()->SetManagedPref(
      pref_names::kNativeMessagingBlocklist, std::move(blocklist));

  EXPECT_EQ(MessagingDelegate::PolicyPermission::DISALLOW,
            delegate_.IsNativeMessagingHostAllowed(&profile_, "host.name"));
  EXPECT_EQ(
      MessagingDelegate::PolicyPermission::ALLOW_ALL,
      delegate_.IsNativeMessagingHostAllowed(&profile_, "other.host.name"));
}

TEST_F(ChromeMessagingDelegateTest, NativeMessagingBlocklistWildcard) {
  base::ListValue blocklist;
  blocklist.Append("*");
  profile_.GetTestingPrefService()->SetManagedPref(
      pref_names::kNativeMessagingBlocklist, std::move(blocklist));

  EXPECT_EQ(MessagingDelegate::PolicyPermission::DISALLOW,
            delegate_.IsNativeMessagingHostAllowed(&profile_, "host.name"));
  EXPECT_EQ(
      MessagingDelegate::PolicyPermission::DISALLOW,
      delegate_.IsNativeMessagingHostAllowed(&profile_, "other.host.name"));
}

TEST_F(ChromeMessagingDelegateTest, NativeMessagingAllowlist) {
  base::ListValue blocklist;
  blocklist.Append("*");
  base::ListValue allowlist;
  allowlist.Append("host.name");
  profile_.GetTestingPrefService()->SetManagedPref(
      pref_names::kNativeMessagingBlocklist, std::move(blocklist));
  profile_.GetTestingPrefService()->SetManagedPref(
      pref_names::kNativeMessagingAllowlist, std::move(allowlist));

  EXPECT_EQ(MessagingDelegate::PolicyPermission::ALLOW_ALL,
            delegate_.IsNativeMessagingHostAllowed(&profile_, "host.name"));
  EXPECT_EQ(
      MessagingDelegate::PolicyPermission::DISALLOW,
      delegate_.IsNativeMessagingHostAllowed(&profile_, "other.host.name"));
}

}  // namespace
}  // namespace extensions
