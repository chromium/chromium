// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/enterprise/reporting/extension_request/extension_request_notification_handler_android.h"

#include <array>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/run_loop.h"
#include "base/strings/strcat.h"
#include "base/test/bind.h"
#include "base/test/gtest_util.h"
#include "base/values.h"
#include "chrome/browser/enterprise/reporting/extension_request/extension_request_notification.h"
#include "chrome/browser/enterprise/reporting/extension_request/extension_request_observer.h"
#include "chrome/browser/notifications/notification_display_service_tester.h"
#include "chrome/test/base/testing_browser_process.h"
#include "chrome/test/base/testing_profile.h"
#include "chrome/test/base/testing_profile_manager.h"
#include "components/enterprise/browser/reporting/common_pref_names.h"
#include "components/prefs/pref_service.h"
#include "components/prefs/scoped_user_pref_update.h"
#include "components/sync_preferences/testing_pref_service_syncable.h"
#include "content/public/test/browser_task_environment.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

namespace enterprise_reporting {

namespace {
constexpr char kExtensionId1[] = "abcdefghijklmnopabcdefghijklmnop";
constexpr char kExtensionId2[] = "bcdefghijklmnopabcdefghijklmnopa";
}  // namespace

class ExtensionRequestNotificationHandlerTest : public ::testing::Test {
 public:
  ExtensionRequestNotificationHandlerTest()
      : profile_manager_(TestingBrowserProcess::GetGlobal()) {}
  ~ExtensionRequestNotificationHandlerTest() override = default;

  void SetUp() override {
    ASSERT_TRUE(profile_manager_.SetUp());
    profile_ = profile_manager_.CreateTestingProfile("TestProfile");
  }

  void TearDown() override {
    profile_ = nullptr;
    profile_manager_.DeleteAllTestingProfiles();
  }

  void SetPendingList(const std::vector<std::string>& ids) {
    SetPendingListForProfile(profile_, ids);
  }

  void SetPendingListForProfile(TestingProfile* target_profile,
                                const std::vector<std::string>& ids) {
    base::DictValue id_values;
    for (const auto& id : ids) {
      id_values.Set(id, base::DictValue());
    }
    target_profile->GetTestingPrefService()->SetUserPref(
        enterprise_reporting::kCloudExtensionRequestIds, std::move(id_values));
  }

  std::vector<std::string> GetPendingList() const {
    return GetPendingListForProfile(profile_);
  }

  std::vector<std::string> GetPendingListForProfile(
      TestingProfile* target_profile) const {
    std::vector<std::string> ids;
    const base::DictValue& pending_requests =
        target_profile->GetPrefs()->GetDict(
            enterprise_reporting::kCloudExtensionRequestIds);
    for (auto it : pending_requests) {
      ids.push_back(it.first);
    }
    return ids;
  }

  TestingProfile* CreateSecondaryProfile(const std::string& name) {
    return profile_manager_.CreateTestingProfile(name);
  }

  TestingProfile* profile() { return profile_; }

 private:
  content::BrowserTaskEnvironment task_environment_;
  TestingProfileManager profile_manager_;
  raw_ptr<TestingProfile> profile_ = nullptr;
};

// Verifies that `ParseExtensionIds()` reads the comma-separated extension IDs
// after the last `|`, trims them, and skips empty ones.
TEST_F(ExtensionRequestNotificationHandlerTest, ParseExtensionIds) {
  EXPECT_THAT(
      ExtensionRequestNotificationHandler::ParseExtensionIds(
          "ext_req|TestProfile|extension_approved_notification|id1,id2"),
      ::testing::ElementsAre("id1", "id2"));
  EXPECT_THAT(ExtensionRequestNotificationHandler::ParseExtensionIds(
                  "ext_req|extension_approved_notification|id1,id2"),
              ::testing::ElementsAre("id1", "id2"));
  EXPECT_THAT(ExtensionRequestNotificationHandler::ParseExtensionIds(
                  "ext_req|extension_approved_notification|id1"),
              ::testing::ElementsAre("id1"));
  EXPECT_THAT(ExtensionRequestNotificationHandler::ParseExtensionIds(
                  "ext_req|id1 , id2 "),
              ::testing::ElementsAre("id1", "id2"));
  EXPECT_TRUE(ExtensionRequestNotificationHandler::ParseExtensionIds(
                  "ext_req||id1,,id2")
                  .size() == 2);
  EXPECT_DCHECK_DEATH(ExtensionRequestNotificationHandler::ParseExtensionIds(
      "invalid_prefix|id1,id2"));
  EXPECT_TRUE(ExtensionRequestNotificationHandler::ParseExtensionIds("ext_req|")
                  .empty());
}

// Verifies that two profiles get different notification IDs for the same
// notification type and extensions.
TEST_F(ExtensionRequestNotificationHandlerTest,
       CreateNotificationIdScopedPerProfile) {
  TestingProfile* second_profile = CreateSecondaryProfile("Profile 1");
  const ExtensionRequestNotification::ExtensionIds extension_ids = {
      kExtensionId1, kExtensionId2};
  const std::string expected_ids =
      base::StrCat({kExtensionId1, ",", kExtensionId2});

  static constexpr auto kCases = std::to_array<
      std::pair<ExtensionRequestNotification::NotifyType, const char*>>({
      {ExtensionRequestNotification::kApproved,
       "extension_approved_notification"},
      {ExtensionRequestNotification::kRejected,
       "extension_rejected_notification"},
      {ExtensionRequestNotification::kForceInstalled,
       "extension_installed_notification"},
  });

  for (const auto& [notify_type, type_id] : kCases) {
    std::string first_id = ExtensionRequestNotification::CreateNotificationId(
        profile(), notify_type, extension_ids);
    std::string second_id = ExtensionRequestNotification::CreateNotificationId(
        second_profile, notify_type, extension_ids);

    EXPECT_EQ(first_id, base::StrCat({"ext_req|TestProfile|", type_id, "|",
                                      expected_ids}));
    EXPECT_EQ(second_id,
              base::StrCat({"ext_req|Profile 1|", type_id, "|", expected_ids}));
    EXPECT_NE(first_id, second_id);

    // The click and close handlers read the extension IDs back out of the
    // notification ID, so the profile segment must not change what they read.
    EXPECT_THAT(ExtensionRequestNotification::ParseExtensionIds(first_id),
                ::testing::ElementsAre(kExtensionId1, kExtensionId2));
    EXPECT_THAT(ExtensionRequestNotification::ParseExtensionIds(second_id),
                ::testing::ElementsAre(kExtensionId1, kExtensionId2));
  }

  // `GetNotificationId()` scopes the ID to the notification's own profile.
  ExtensionRequestNotification first_notification(
      profile(), ExtensionRequestNotification::kApproved, extension_ids);
  ExtensionRequestNotification second_notification(
      second_profile, ExtensionRequestNotification::kApproved, extension_ids);
  EXPECT_NE(first_notification.GetNotificationId(),
            second_notification.GetNotificationId());
}

// Verifies that dismissing a notification removes its extensions from the
// pending requests.
TEST_F(ExtensionRequestNotificationHandlerTest, OnCloseByUserRemovesRequests) {
  SetPendingList({kExtensionId1, kExtensionId2});
  EXPECT_EQ(2u, GetPendingList().size());

  ExtensionRequestNotificationHandler handler;
  base::RunLoop run_loop;
  handler.OnClose(
      profile(), GURL("https://chrome.google.com"),
      ExtensionRequestNotification::CreateNotificationId(
          profile(), ExtensionRequestNotification::kApproved, {kExtensionId1}),
      /*by_user=*/true, run_loop.QuitClosure());
  run_loop.Run();

  std::vector<std::string> remaining = GetPendingList();
  EXPECT_EQ(1u, remaining.size());
  EXPECT_EQ(kExtensionId2, remaining[0]);
}

// Verifies that a notification closed without the user dismissing it leaves
// the pending requests unchanged.
TEST_F(ExtensionRequestNotificationHandlerTest,
       OnCloseNotByUserLeavesRequests) {
  SetPendingList({kExtensionId1, kExtensionId2});
  EXPECT_EQ(2u, GetPendingList().size());

  ExtensionRequestNotificationHandler handler;
  base::RunLoop run_loop;
  handler.OnClose(
      profile(), GURL("https://chrome.google.com"),
      ExtensionRequestNotification::CreateNotificationId(
          profile(), ExtensionRequestNotification::kApproved, {kExtensionId1}),
      /*by_user=*/false, run_loop.QuitClosure());
  run_loop.Run();

  EXPECT_EQ(2u, GetPendingList().size());
}

class TestExtensionRequestNotificationHandler
    : public ExtensionRequestNotificationHandler {
 public:
  using LaunchedRequest = std::pair<raw_ptr<Profile>, std::vector<std::string>>;

  void LaunchWebStoreUrls(
      Profile* profile,
      const std::vector<std::string>& extension_ids) override {
    launched_requests_.emplace_back(profile, extension_ids);
  }

  const std::vector<LaunchedRequest>& launched_requests() const {
    return launched_requests_;
  }

 private:
  std::vector<LaunchedRequest> launched_requests_;
};

// Verifies that clicking a notification launches its extensions for the clicked
// profile and removes them from that profile's pending requests.
TEST_F(ExtensionRequestNotificationHandlerTest, OnClickRemovesRequests) {
  SetPendingList({kExtensionId1, kExtensionId2});
  EXPECT_EQ(2u, GetPendingList().size());

  TestExtensionRequestNotificationHandler handler;
  base::RunLoop run_loop;
  handler.OnClick(
      profile(), GURL("https://chrome.google.com"),
      ExtensionRequestNotification::CreateNotificationId(
          profile(), ExtensionRequestNotification::kApproved, {kExtensionId1}),
      /*action_index=*/std::nullopt, /*reply=*/std::nullopt,
      run_loop.QuitClosure());
  run_loop.Run();

  EXPECT_THAT(GetPendingList(), ::testing::ElementsAre(kExtensionId2));
  EXPECT_THAT(handler.launched_requests(),
              ::testing::ElementsAre(::testing::Pair(
                  profile(), std::vector<std::string>{kExtensionId1})));
}

// Verifies that clicking or dismissing a notification in one profile leaves the
// other profile's notification and pending requests unchanged.
TEST_F(ExtensionRequestNotificationHandlerTest,
       OnClickAndOnCloseIsolatedPerProfile) {
  TestingProfile* second_profile = CreateSecondaryProfile("Profile 1");
  NotificationDisplayServiceTester first_display_tester(profile());
  NotificationDisplayServiceTester second_display_tester(second_profile);

  // Both profiles have the same pending requests and show an approved
  // notification for `kExtensionId1`.
  SetPendingListForProfile(profile(), {kExtensionId1, kExtensionId2});
  SetPendingListForProfile(second_profile, {kExtensionId1, kExtensionId2});

  ExtensionRequestNotification first_notification(
      profile(), ExtensionRequestNotification::kApproved, {kExtensionId1});
  ExtensionRequestNotification second_notification(
      second_profile, ExtensionRequestNotification::kApproved, {kExtensionId1});
  first_notification.Show(base::DoNothing());
  second_notification.Show(base::DoNothing());
  ASSERT_TRUE(first_display_tester
                  .GetNotification(first_notification.GetNotificationId())
                  .has_value());
  ASSERT_TRUE(second_display_tester
                  .GetNotification(second_notification.GetNotificationId())
                  .has_value());

  // Clicking the second profile's notification launches `kExtensionId1` for the
  // second profile, removes it from that profile's pending requests, and closes
  // only that profile's notification.
  TestExtensionRequestNotificationHandler handler;
  {
    base::RunLoop run_loop;
    handler.OnClick(second_profile, GURL("https://chrome.google.com"),
                    second_notification.GetNotificationId(),
                    /*action_index=*/std::nullopt, /*reply=*/std::nullopt,
                    run_loop.QuitClosure());
    run_loop.Run();
  }

  EXPECT_TRUE(first_display_tester
                  .GetNotification(first_notification.GetNotificationId())
                  .has_value());
  EXPECT_FALSE(second_display_tester
                   .GetNotification(second_notification.GetNotificationId())
                   .has_value());
  EXPECT_THAT(GetPendingListForProfile(profile()),
              ::testing::UnorderedElementsAre(kExtensionId1, kExtensionId2));
  EXPECT_THAT(GetPendingListForProfile(second_profile),
              ::testing::ElementsAre(kExtensionId2));
  EXPECT_THAT(handler.launched_requests(),
              ::testing::ElementsAre(::testing::Pair(
                  second_profile, std::vector<std::string>{kExtensionId1})));

  // Dismissing a rejected notification for `kExtensionId2` in the first profile
  // removes `kExtensionId2` from the first profile's pending requests only.
  {
    base::RunLoop run_loop;
    handler.OnClose(profile(), GURL("https://chrome.google.com"),
                    ExtensionRequestNotification::CreateNotificationId(
                        profile(), ExtensionRequestNotification::kRejected,
                        {kExtensionId2}),
                    /*by_user=*/true, run_loop.QuitClosure());
    run_loop.Run();
  }

  EXPECT_THAT(GetPendingListForProfile(profile()),
              ::testing::ElementsAre(kExtensionId1));
  EXPECT_THAT(GetPendingListForProfile(second_profile),
              ::testing::ElementsAre(kExtensionId2));
}

}  // namespace enterprise_reporting
