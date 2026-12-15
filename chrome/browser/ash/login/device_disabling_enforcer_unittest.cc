// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ash/login/device_disabling_enforcer.h"

#include <memory>
#include <string>
#include <string_view>

#include "base/scoped_observation.h"
#include "chrome/browser/ash/settings/scoped_testing_cros_settings.h"
#include "chrome/browser/ash/settings/stub_cros_settings_provider.h"
#include "chrome/browser/ash/system/device_disabled_state_tracker.h"
#include "chrome/browser/browser_process_platform_part.h"
#include "chrome/browser/ui/ash/login/mock_login_display_host.h"
#include "chrome/browser/ui/webui/ash/login/device_disabled_screen_handler.h"
#include "chrome/test/base/testing_browser_process.h"
#include "chromeos/ash/components/install_attributes/stub_install_attributes.h"
#include "chromeos/ash/components/settings/cros_settings.h"
#include "chromeos/ash/components/settings/cros_settings_names.h"
#include "components/account_id/account_id.h"
#include "components/session_manager/core/session_manager.h"
#include "components/session_manager/core/session_manager_observer.h"
#include "components/session_manager/test/user_session_test_environment.h"
#include "content/public/test/browser_task_environment.h"
#include "google_apis/gaia/gaia_id.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace ash {

namespace {

using testing::_;
using testing::Mock;

constexpr char kTestUser[] = "user@example.com";
constexpr char kTestGaiaId[] = "1234567890";
constexpr char kEnrollmentDomain[] = "example.com";
constexpr char kDeviceId[] = "fake-id";
constexpr char kDisabledMessage1[] = "Device disabled 1.";
constexpr char kDisabledMessage2[] = "Device disabled 2.";

class MockSessionManagerObserver
    : public session_manager::SessionManagerObserver {
 public:
  MOCK_METHOD(void, OnSignOutRequested, (), (override));
};

class DeviceDisablingEnforcerTest : public testing::Test {
 public:
  DeviceDisablingEnforcerTest() = default;
  DeviceDisablingEnforcerTest(const DeviceDisablingEnforcerTest&) = delete;
  DeviceDisablingEnforcerTest& operator=(const DeviceDisablingEnforcerTest&) =
      delete;
  ~DeviceDisablingEnforcerTest() override = default;

  void SetUp() override {
    // DeviceDisablingEnforcer queries/calls SessionManager, and the test
    // observes sign-out requests.
    user_session_test_environment_ =
        std::make_unique<test::UserSessionTestEnvironment>(
            TestingBrowserProcess::GetGlobal()->local_state());
    session_manager_observation_.Observe(
        session_manager::SessionManager::Get());

    // DeviceDisabledStateTracker depends on
    // DeviceRestrictionScheduleController.
    TestingBrowserProcess::GetGlobal()
        ->platform_part()
        ->InitializeDeviceRestrictionScheduleController();

    // DeviceDisablingEnforcer uses LoginDisplayHost::default_host() to check
    // ExistingUserController and show the device disabled screen.
    mock_login_display_host_ =
        std::make_unique<testing::NiceMock<MockLoginDisplayHost>>();
  }

  void TearDown() override {
    device_disabling_enforcer_.reset();
    device_disabled_state_tracker_.reset();
    mock_login_display_host_.reset();
    TestingBrowserProcess::GetGlobal()
        ->platform_part()
        ->ShutdownDeviceRestrictionScheduleController();
    session_manager_observation_.Reset();
    user_session_test_environment_.reset();
  }

  void CreateTrackerAndEnforcer() {
    device_disabled_state_tracker_ =
        std::make_unique<system::DeviceDisabledStateTracker>(
            TestingBrowserProcess::GetGlobal()->local_state(),
            TestingBrowserProcess::GetGlobal()
                ->platform_part()
                ->device_restriction_schedule_controller(),
            CrosSettings::Get());
    device_disabling_enforcer_ = std::make_unique<DeviceDisablingEnforcer>(
        session_manager::SessionManager::Get(),
        device_disabled_state_tracker_.get());
  }

  void SetDeviceDisabled(bool disabled) {
    cros_settings_.device_settings()->SetBoolean(kDeviceDisabled, disabled);
  }

  void SetDisabledMessage(std::string_view disabled_message) {
    cros_settings_.device_settings()->SetString(kDeviceDisabledMessage,
                                                std::string(disabled_message));
  }

 protected:
  content::BrowserTaskEnvironment task_environment_;
  // DeviceDisabledStateTracker honors disabling only on enterprise-managed
  // devices.
  ScopedStubInstallAttributes install_attributes_{
      StubInstallAttributes::CreateCloudManaged(kEnrollmentDomain, kDeviceId)};
  ScopedTestingCrosSettings cros_settings_;
  std::unique_ptr<test::UserSessionTestEnvironment>
      user_session_test_environment_;
  MockSessionManagerObserver session_manager_observer_;
  base::ScopedObservation<session_manager::SessionManager,
                          session_manager::SessionManagerObserver>
      session_manager_observation_{&session_manager_observer_};
  std::unique_ptr<testing::NiceMock<MockLoginDisplayHost>>
      mock_login_display_host_;
  std::unique_ptr<system::DeviceDisabledStateTracker>
      device_disabled_state_tracker_;
  std::unique_ptr<DeviceDisablingEnforcer> device_disabling_enforcer_;
};

// Verifies that the device disabled screen is shown immediately when the device
// is already marked as disabled on start-up.
TEST_F(DeviceDisablingEnforcerTest, DisabledOnLoginScreen) {
  SetDisabledMessage(kDisabledMessage1);
  SetDeviceDisabled(true);

  EXPECT_CALL(session_manager_observer_, OnSignOutRequested()).Times(0);
  EXPECT_CALL(*mock_login_display_host_, StartWizard(_)).Times(0);
  CreateTrackerAndEnforcer();
  Mock::VerifyAndClearExpectations(&session_manager_observer_);
  Mock::VerifyAndClearExpectations(mock_login_display_host_.get());

  EXPECT_CALL(session_manager_observer_, OnSignOutRequested()).Times(0);
  EXPECT_CALL(*mock_login_display_host_,
              StartWizard(DeviceDisabledScreenView::kScreenId.AsId()))
      .Times(1);
  device_disabling_enforcer_->Start();
}

// Verifies that the device disabled screen is shown immediately when the device
// becomes disabled while the login screen is showing. Also verifies that Chrome
// requests sign-out when the device becomes enabled again.
TEST_F(DeviceDisablingEnforcerTest, DisableAndReEnableOnLoginScreen) {
  SetDisabledMessage(kDisabledMessage1);

  // Verify that initially, the disabled screen is not shown and sign-out is not
  // requested.
  EXPECT_CALL(session_manager_observer_, OnSignOutRequested()).Times(0);
  EXPECT_CALL(*mock_login_display_host_, StartWizard(_)).Times(0);
  CreateTrackerAndEnforcer();
  device_disabling_enforcer_->Start();
  Mock::VerifyAndClearExpectations(&session_manager_observer_);
  Mock::VerifyAndClearExpectations(mock_login_display_host_.get());

  // Mark the device as disabled. Verify that the device disabled screen is
  // shown.
  EXPECT_CALL(session_manager_observer_, OnSignOutRequested()).Times(0);
  EXPECT_CALL(*mock_login_display_host_,
              StartWizard(DeviceDisabledScreenView::kScreenId.AsId()))
      .Times(1);
  SetDeviceDisabled(true);
  Mock::VerifyAndClearExpectations(&session_manager_observer_);
  Mock::VerifyAndClearExpectations(mock_login_display_host_.get());

  // Update the disabled message. Verify that neither sign-out nor showing the
  // screen again is triggered.
  EXPECT_CALL(session_manager_observer_, OnSignOutRequested()).Times(0);
  EXPECT_CALL(*mock_login_display_host_, StartWizard(_)).Times(0);
  SetDisabledMessage(kDisabledMessage2);
  Mock::VerifyAndClearExpectations(&session_manager_observer_);
  Mock::VerifyAndClearExpectations(mock_login_display_host_.get());

  // Mark the device as enabled again. Verify that sign-out is requested.
  EXPECT_CALL(session_manager_observer_, OnSignOutRequested()).Times(1);
  EXPECT_CALL(*mock_login_display_host_, StartWizard(_)).Times(0);
  SetDeviceDisabled(false);
}

// Verifies that sign-out is requested when the device becomes disabled while a
// session is in progress.
TEST_F(DeviceDisablingEnforcerTest, DisableDuringSession) {
  SetDisabledMessage(kDisabledMessage1);
  const AccountId account_id =
      AccountId::FromUserEmailGaiaId(kTestUser, GaiaId(kTestGaiaId));
  ASSERT_TRUE(user_session_test_environment_->AddRegularUser(account_id));
  user_session_test_environment_->LogIn(account_id);

  // Verify that initially, the disabled screen is not shown and sign-out is not
  // requested.
  EXPECT_CALL(session_manager_observer_, OnSignOutRequested()).Times(0);
  EXPECT_CALL(*mock_login_display_host_, StartWizard(_)).Times(0);
  CreateTrackerAndEnforcer();
  device_disabling_enforcer_->Start();
  Mock::VerifyAndClearExpectations(&session_manager_observer_);
  Mock::VerifyAndClearExpectations(mock_login_display_host_.get());

  // Mark the device as disabled. Verify that sign-out is requested.
  EXPECT_CALL(session_manager_observer_, OnSignOutRequested()).Times(1);
  EXPECT_CALL(*mock_login_display_host_, StartWizard(_)).Times(0);
  SetDeviceDisabled(true);
}

}  // namespace

}  // namespace ash
