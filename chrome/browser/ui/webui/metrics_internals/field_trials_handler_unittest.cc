// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/metrics_internals/field_trials_handler.h"

#include <memory>
#include <optional>
#include <string>

#include "base/values.h"
#include "build/build_config.h"
#include "chrome/browser/ui/webui/metrics_internals/metrics_internals_access.h"
#include "chrome/test/base/testing_browser_process.h"
#include "chrome/test/base/testing_profile.h"
#include "chrome/test/base/testing_profile_manager.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/test_web_ui.h"
#include "testing/gtest/include/gtest/gtest.h"

#if BUILDFLAG(IS_CHROMEOS)
#include "base/memory/raw_ptr.h"
#include "chrome/browser/ash/login/users/fake_chrome_user_manager.h"
#include "chrome/browser/ash/login/users/scoped_account_id_annotator.h"
#include "chrome/browser/ash/settings/scoped_cros_settings_test_helper.h"
#include "chromeos/ash/components/install_attributes/stub_install_attributes.h"
#include "components/account_id/account_id.h"
#include "components/user_manager/scoped_user_manager.h"
#endif

namespace {

class TestFieldTrialsHandler : public FieldTrialsHandler {
 public:
  TestFieldTrialsHandler(bool show_names, bool can_modify)
      : FieldTrialsHandler(show_names, can_modify) {}

  using FieldTrialsHandler::set_web_ui;
};

class FieldTrialsHandlerTest : public testing::Test {
 public:
  void SetUp() override { ASSERT_TRUE(profile_manager_.SetUp()); }

  std::unique_ptr<TestFieldTrialsHandler> CreateHandler(Profile* profile) {
    auto handler = std::make_unique<TestFieldTrialsHandler>(
        ShouldShowMetricsInternalsTrialNames(*profile),
        CanModifyMetricsInternals(*profile));
    handler->set_web_ui(&web_ui_);
    handler->RegisterMessages();
    return handler;
  }

  std::optional<bool> TrySetEnrollState() {
    web_ui_.ClearTrackedCalls();
    base::ListValue args;
    args.Append("set-cb");
    args.Append("deadbeef");
    args.Append("cafebabe");
    args.Append(true);
    web_ui_.HandleReceivedMessage("setTrialEnrollState", args);
    if (web_ui_.call_data().empty()) {
      return std::nullopt;
    }
    const content::TestWebUI::CallData& call_data = *web_ui_.call_data().back();
    if (call_data.function_name() != "cr.webUIResponse" || !call_data.arg3()) {
      return std::nullopt;
    }
    return call_data.arg3()->GetIfBool();
  }

 protected:
  content::BrowserTaskEnvironment task_environment_;
  TestingProfileManager profile_manager_{TestingBrowserProcess::GetGlobal()};
  content::TestWebUI web_ui_;
};

#if !BUILDFLAG(IS_CHROMEOS)
TEST_F(FieldTrialsHandlerTest, RegularProfileCanModify) {
  TestingProfile* profile = profile_manager_.CreateTestingProfile("regular");

  EXPECT_TRUE(CanModifyMetricsInternals(*profile));
}
#endif

TEST_F(FieldTrialsHandlerTest, OffTheRecordProfileCannotModify) {
  TestingProfile* profile = profile_manager_.CreateTestingProfile("regular");
  Profile* otr_profile =
      profile->GetPrimaryOTRProfile(/*create_if_needed=*/true);
  auto handler = CreateHandler(otr_profile);

  EXPECT_FALSE(CanModifyMetricsInternals(*otr_profile));
  EXPECT_EQ(TrySetEnrollState(), std::optional<bool>(false));
}

TEST_F(FieldTrialsHandlerTest, GuestProfileCannotModify) {
  TestingProfile* guest_profile = profile_manager_.CreateGuestProfile();

  EXPECT_FALSE(CanModifyMetricsInternals(*guest_profile));
}

#if BUILDFLAG(IS_CHROMEOS)
class FieldTrialsHandlerChromeOSTest : public FieldTrialsHandlerTest {
 public:
  void SetUp() override {
    FieldTrialsHandlerTest::SetUp();
    auto fake_user_manager = std::make_unique<ash::FakeChromeUserManager>();
    fake_user_manager_ = fake_user_manager.get();
    scoped_user_manager_ = std::make_unique<user_manager::ScopedUserManager>(
        std::move(fake_user_manager));
  }

  void TearDown() override {
    profile_manager_.DeleteAllTestingProfiles();
    fake_user_manager_ = nullptr;
    scoped_user_manager_.reset();
    FieldTrialsHandlerTest::TearDown();
  }

  TestingProfile* CreateUserProfile(const std::string& email) {
    const AccountId account_id = AccountId::FromUserEmail(email);
    fake_user_manager_->AddUser(account_id);
    fake_user_manager_->LoginUser(account_id);
    ash::ScopedAccountIdAnnotator annotator(profile_manager_.profile_manager(),
                                            account_id);
    return profile_manager_.CreateTestingProfile(email);
  }

 protected:
  ash::ScopedCrosSettingsTestHelper cros_settings_helper_;
  raw_ptr<ash::FakeChromeUserManager> fake_user_manager_ = nullptr;
  std::unique_ptr<user_manager::ScopedUserManager> scoped_user_manager_;
};

TEST_F(FieldTrialsHandlerChromeOSTest, PrimaryOwnerCanModify) {
  const AccountId owner_id = AccountId::FromUserEmail("owner@example.com");
  fake_user_manager_->SetOwnerId(owner_id);
  TestingProfile* profile = CreateUserProfile("owner@example.com");

  EXPECT_TRUE(CanModifyMetricsInternals(*profile));
}

TEST_F(FieldTrialsHandlerChromeOSTest, PrimaryNonOwnerCannotModify) {
  fake_user_manager_->SetOwnerId(
      AccountId::FromUserEmail("other_owner@example.com"));
  TestingProfile* profile = CreateUserProfile("nonowner@example.com");

  EXPECT_FALSE(CanModifyMetricsInternals(*profile));
}

TEST_F(FieldTrialsHandlerChromeOSTest, EnterpriseManagedUserCannotModify) {
  cros_settings_helper_.InstallAttributes()->SetCloudManaged("example.com",
                                                             "device-id");
  const AccountId managed_id = AccountId::FromUserEmail("managed@example.com");
  fake_user_manager_->SetOwnerId(managed_id);
  TestingProfile* profile = CreateUserProfile("managed@example.com");

  EXPECT_FALSE(CanModifyMetricsInternals(*profile));
}

TEST_F(FieldTrialsHandlerChromeOSTest, SecondaryUserCannotModify) {
  const AccountId primary_id = AccountId::FromUserEmail("primary@example.com");
  fake_user_manager_->SetOwnerId(primary_id);
  CreateUserProfile("primary@example.com");
  TestingProfile* secondary_profile =
      CreateUserProfile("secondary@example.com");

  EXPECT_FALSE(CanModifyMetricsInternals(*secondary_profile));
}
#endif

}  // namespace
