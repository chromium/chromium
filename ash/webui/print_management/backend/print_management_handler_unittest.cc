// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ash/webui/print_management/backend/print_management_handler.h"

#include <memory>
#include <string>

#include "ash/webui/settings/public/constants/routes.mojom.h"
#include "base/memory/raw_ptr.h"
#include "base/test/metrics/histogram_tester.h"
#include "chromeos/ash/experiences/settings_ui/settings_app_manager.h"
#include "components/account_id/account_id.h"
#include "components/account_id/account_id_literal.h"
#include "components/prefs/testing_pref_service.h"
#include "components/session_manager/test/user_session_test_environment.h"
#include "components/user_manager/user.h"
#include "google_apis/gaia/gaia_id.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace ash::printing::printing_manager {

namespace {

constexpr char kRecordUserActionMetric[] =
    "ChromeOS.PrintManagement.PrinterSettingsLaunchSource";

using chromeos::printing::printing_manager::mojom::LaunchSource;

class FakeSettingsAppManager : public SettingsAppManager {
 public:
  FakeSettingsAppManager() = default;
  ~FakeSettingsAppManager() override = default;

  // SettingsAppManager:
  void Open(const user_manager::User& user, OpenParams params) override {
    open_count_++;
    last_opened_user_ = &user;
    last_sub_page_ = std::string(params.sub_page);
  }

  int open_count() const { return open_count_; }
  const user_manager::User* last_opened_user() const {
    return last_opened_user_;
  }
  const std::string& last_sub_page() const { return last_sub_page_; }

 private:
  int open_count_ = 0;
  raw_ptr<const user_manager::User> last_opened_user_ = nullptr;
  std::string last_sub_page_;
};

}  // namespace

class PrintManagementHandlerTest : public testing::Test {
 public:
  PrintManagementHandlerTest() = default;
  ~PrintManagementHandlerTest() override = default;

  // Test:
  void SetUp() override {
    test::UserSessionTestEnvironment::RegisterLocalStatePrefs(
        local_state_.registry());
    user_session_test_environment_ =
        std::make_unique<test::UserSessionTestEnvironment>(&local_state_);
    static constexpr AccountId::Literal kTestAccountId =
        AccountId::Literal::FromUserEmailGaiaId("user1test@gmail.com",
                                                GaiaId::Literal("111"));
    user_ = user_session_test_environment_->AddRegularUser(kTestAccountId);
    ASSERT_TRUE(user_);
    settings_app_manager_ = std::make_unique<FakeSettingsAppManager>();
    handler_ = std::make_unique<PrintManagementHandler>(user_);
  }

  void TearDown() override {
    handler_.reset();
    settings_app_manager_.reset();
    user_ = nullptr;
    user_session_test_environment_.reset();
    Test::TearDown();
  }

  const user_manager::User* user() const { return user_; }
  FakeSettingsAppManager* settings_app_manager() {
    return settings_app_manager_.get();
  }
  PrintManagementHandler* handler() { return handler_.get(); }

 private:
  TestingPrefServiceSimple local_state_;
  std::unique_ptr<test::UserSessionTestEnvironment>
      user_session_test_environment_;
  raw_ptr<const user_manager::User> user_ = nullptr;
  std::unique_ptr<FakeSettingsAppManager> settings_app_manager_;
  std::unique_ptr<PrintManagementHandler> handler_;
};

// Verifies handler opens printer settings for the associated user.
TEST_F(PrintManagementHandlerTest, LaunchPrinterSettingsOpensSettings) {
  EXPECT_EQ(0, settings_app_manager()->open_count());

  handler()->LaunchPrinterSettings(LaunchSource::kEmptyStateButton);

  EXPECT_EQ(1, settings_app_manager()->open_count());
  EXPECT_EQ(user(), settings_app_manager()->last_opened_user());
  EXPECT_EQ(chromeos::settings::mojom::kPrintingDetailsSubpagePath,
            settings_app_manager()->last_sub_page());
}

// Verifies handler records expected metrics when launch printer settings
// called.
TEST_F(PrintManagementHandlerTest, LaunchPrinterSettingsTriggersMetric) {
  base::HistogramTester tester;
  tester.ExpectBucketCount(kRecordUserActionMetric,
                           LaunchSource::kEmptyStateButton,
                           /*expected_count=*/0);
  tester.ExpectBucketCount(kRecordUserActionMetric, LaunchSource::kHeaderButton,
                           /*expected_count=*/0);

  // Simulate launch from empty state 'manage printers' button.
  handler()->LaunchPrinterSettings(LaunchSource::kEmptyStateButton);

  tester.ExpectBucketCount(kRecordUserActionMetric,
                           LaunchSource::kEmptyStateButton,
                           /*expected_count=*/1);
  tester.ExpectBucketCount(kRecordUserActionMetric, LaunchSource::kHeaderButton,
                           /*expected_count=*/0);

  // Simulate launch from header 'manage printers' button.
  handler()->LaunchPrinterSettings(LaunchSource::kHeaderButton);

  tester.ExpectBucketCount(kRecordUserActionMetric,
                           LaunchSource::kEmptyStateButton,
                           /*expected_count=*/1);
  tester.ExpectBucketCount(kRecordUserActionMetric, LaunchSource::kHeaderButton,
                           /*expected_count=*/1);
}

}  // namespace ash::printing::printing_manager
