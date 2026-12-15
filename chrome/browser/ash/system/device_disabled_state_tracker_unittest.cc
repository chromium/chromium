// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ash/system/device_disabled_state_tracker.h"

#include <memory>
#include <optional>

#include "ash/constants/ash_policy_pref_names.h"
#include "ash/constants/ash_switches.h"
#include "base/command_line.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/ref_counted.h"
#include "base/run_loop.h"
#include "chrome/browser/ash/policy/server_backed_state/server_backed_device_state.h"
#include "chrome/browser/ash/settings/device_settings_service.h"
#include "chrome/browser/ash/settings/scoped_cros_settings_test_helper.h"
#include "chrome/browser/browser_process_platform_part.h"
#include "chrome/test/base/testing_browser_process.h"
#include "chromeos/ash/components/dbus/session_manager/fake_session_manager_client.h"
#include "chromeos/ash/components/policy/device_policy/device_policy_builder.h"
#include "chromeos/ash/components/settings/cros_settings.h"
#include "components/ownership/mock_owner_key_util.h"
#include "components/policy/core/common/cloud/cloud_policy_constants.h"
#include "components/policy/proto/device_management_backend.pb.h"
#include "components/prefs/scoped_user_pref_update.h"
#include "components/prefs/testing_pref_service.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/test_utils.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

using testing::_;
using testing::Mock;

namespace ash {
namespace system {

namespace {

const char kEnrollmentDomain[] = "example.com";
const char kDeviceId[] = "fake-id";
const char kDisabledMessage1[] = "Device disabled 1.";
const char kDisabledMessage2[] = "Device disabled 2.";

}  // namespace

class DeviceDisabledStateTrackerTestBase : public testing::Test {
 public:
  DeviceDisabledStateTrackerTestBase();

  DeviceDisabledStateTrackerTestBase(
      const DeviceDisabledStateTrackerTestBase&) = delete;
  DeviceDisabledStateTrackerTestBase& operator=(
      const DeviceDisabledStateTrackerTestBase&) = delete;

  // testing::Test:
  void SetUp() override;
  void TearDown() override;

  virtual void CreateDeviceDisabledStateTracker();
  virtual void DestroyDeviceDisabledStateTracker();

  DeviceDisabledStateTracker* GetDeviceDisabledStateTracker() {
    return device_disabled_state_tracker_.get();
  }

  // Configure install attributes.
  void SetUnowned();
  void SetEnterpriseOwned();
  void SetConsumerOwned();

 private:
  content::BrowserTaskEnvironment task_environment_;
  ScopedCrosSettingsTestHelper cros_settings_test_helper_;
  std::unique_ptr<DeviceDisabledStateTracker> device_disabled_state_tracker_;
};

DeviceDisabledStateTrackerTestBase::DeviceDisabledStateTrackerTestBase() =
    default;

void DeviceDisabledStateTrackerTestBase::SetUp() {
  // DeviceDisabledStateTracker depends on DeviceRestrictionScheduleController.
  TestingBrowserProcess::GetGlobal()
      ->platform_part()
      ->InitializeDeviceRestrictionScheduleController();
}

void DeviceDisabledStateTrackerTestBase::TearDown() {
  DestroyDeviceDisabledStateTracker();

  TestingBrowserProcess::GetGlobal()
      ->platform_part()
      ->ShutdownDeviceRestrictionScheduleController();
}

void DeviceDisabledStateTrackerTestBase::CreateDeviceDisabledStateTracker() {
  device_disabled_state_tracker_ = std::make_unique<DeviceDisabledStateTracker>(
      TestingBrowserProcess::GetGlobal()->local_state(),
      TestingBrowserProcess::GetGlobal()
          ->platform_part()
          ->device_restriction_schedule_controller(),
      CrosSettings::Get());
}

void DeviceDisabledStateTrackerTestBase::DestroyDeviceDisabledStateTracker() {
  device_disabled_state_tracker_.reset();
}

void DeviceDisabledStateTrackerTestBase::SetUnowned() {
  cros_settings_test_helper_.InstallAttributes()->Clear();
}

void DeviceDisabledStateTrackerTestBase::SetEnterpriseOwned() {
  cros_settings_test_helper_.InstallAttributes()->SetCloudManaged(
      kEnrollmentDomain, kDeviceId);
}

void DeviceDisabledStateTrackerTestBase::SetConsumerOwned() {
  cros_settings_test_helper_.InstallAttributes()->SetConsumerOwned();
}

// Base class for tests that verify device disabling behavior during OOBE, when
// the device is not owned yet.
class DeviceDisabledStateTrackerOOBETest
    : public DeviceDisabledStateTrackerTestBase {
 public:
  DeviceDisabledStateTrackerOOBETest();

  DeviceDisabledStateTrackerOOBETest(
      const DeviceDisabledStateTrackerOOBETest&) = delete;
  DeviceDisabledStateTrackerOOBETest& operator=(
      const DeviceDisabledStateTrackerOOBETest&) = delete;

  // DeviceDisabledStateTrackerTestBase:
  void SetUp() override;

  bool device_disabled() const { return device_disabled_; }

  void CheckWhetherDeviceDisabledDuringOOBE();

  void SetDeviceDisabled(
      bool disabled,
      std::optional<bool> location_tracking_enabled = std::nullopt);

 private:
  void OnDeviceDisabledChecked(bool device_disabled);

  bool device_disabled_ = false;
};

DeviceDisabledStateTrackerOOBETest::DeviceDisabledStateTrackerOOBETest() =
    default;

void DeviceDisabledStateTrackerOOBETest::SetUp() {
  DeviceDisabledStateTrackerTestBase::SetUp();
  CreateDeviceDisabledStateTracker();
}

void DeviceDisabledStateTrackerOOBETest::
    CheckWhetherDeviceDisabledDuringOOBE() {
  base::RunLoop run_loop;
  GetDeviceDisabledStateTracker()->CheckWhetherDeviceDisabledDuringOOBE(
      base::BindOnce(
          [](DeviceDisabledStateTrackerOOBETest* test, base::RunLoop* run_loop,
             bool device_disabled) {
            test->OnDeviceDisabledChecked(device_disabled);
            run_loop->Quit();
          },
          base::Unretained(this), base::Unretained(&run_loop)));
  run_loop.Run();
}

void DeviceDisabledStateTrackerOOBETest::SetDeviceDisabled(
    bool disabled,
    std::optional<bool> location_tracking_enabled) {
  ScopedDictPrefUpdate dict(TestingBrowserProcess::GetGlobal()->local_state(),
                            ash::prefs::kServerBackedDeviceState);
  if (disabled) {
    dict->Set(policy::kDeviceStateMode, policy::kDeviceStateModeDisabled);
  } else {
    dict->Remove(policy::kDeviceStateMode);
  }
  dict->Set(policy::kDeviceStateManagementDomain, kEnrollmentDomain);
  dict->Set(policy::kDeviceStateDisabledMessage, kDisabledMessage1);
  if (location_tracking_enabled.has_value()) {
    dict->Set(policy::kDeviceStateLocationTrackingEnabled,
              location_tracking_enabled.value());
  }
}

void DeviceDisabledStateTrackerOOBETest::OnDeviceDisabledChecked(
    bool device_disabled) {
  device_disabled_ = device_disabled;
}

// Verifies that the device is not considered disabled during OOBE by default.
TEST_F(DeviceDisabledStateTrackerOOBETest, NotDisabledByDefault) {
  CheckWhetherDeviceDisabledDuringOOBE();
  EXPECT_FALSE(device_disabled());
  EXPECT_FALSE(GetDeviceDisabledStateTracker()
                   ->device_disabled_during_normal_operation());
}

// Verifies that the device is not considered disabled during OOBE when it is
// explicitly marked as not disabled.
TEST_F(DeviceDisabledStateTrackerOOBETest,
       NotDisabledWhenExplicitlyNotDisabled) {
  SetDeviceDisabled(false);
  CheckWhetherDeviceDisabledDuringOOBE();
  EXPECT_FALSE(device_disabled());
  EXPECT_FALSE(GetDeviceDisabledStateTracker()
                   ->device_disabled_during_normal_operation());
}

// Verifies that the device is not considered disabled during OOBE when device
// disabling is turned off by switch, even if the device is marked as disabled.
TEST_F(DeviceDisabledStateTrackerOOBETest, NotDisabledWhenTurnedOffBySwitch) {
  base::CommandLine::ForCurrentProcess()->AppendSwitch(
      switches::kDisableDeviceDisabling);
  SetDeviceDisabled(true);
  CheckWhetherDeviceDisabledDuringOOBE();
  EXPECT_FALSE(device_disabled());
  EXPECT_FALSE(GetDeviceDisabledStateTracker()
                   ->device_disabled_during_normal_operation());
}

// Verifies that the device is considered disabled during OOBE when it is marked
// as disabled, device disabling is not turned off by flag and the device is not
// owned yet.
TEST_F(DeviceDisabledStateTrackerOOBETest, ShowWhenDisabledAndNotOwned) {
  SetUnowned();

  SetDeviceDisabled(true, true);
  CheckWhetherDeviceDisabledDuringOOBE();
  EXPECT_TRUE(device_disabled());
  EXPECT_FALSE(GetDeviceDisabledStateTracker()
                   ->device_disabled_during_normal_operation());
  EXPECT_EQ(kEnrollmentDomain,
            GetDeviceDisabledStateTracker()->enrollment_domain());
  EXPECT_EQ(kDisabledMessage1,
            GetDeviceDisabledStateTracker()->disabled_message());
  EXPECT_TRUE(GetDeviceDisabledStateTracker()->location_tracking_enabled());

  SetDeviceDisabled(true, false);
  CheckWhetherDeviceDisabledDuringOOBE();
  EXPECT_FALSE(GetDeviceDisabledStateTracker()
                   ->device_disabled_during_normal_operation());
  EXPECT_FALSE(GetDeviceDisabledStateTracker()->location_tracking_enabled());
}

// Base class for tests that verify device disabling behavior once the device is
// owned.
class DeviceDisabledStateTrackerTest
    : public DeviceDisabledStateTrackerTestBase,
      public DeviceDisabledStateTracker::Observer {
 public:
  DeviceDisabledStateTrackerTest();

  DeviceDisabledStateTrackerTest(const DeviceDisabledStateTrackerTest&) =
      delete;
  DeviceDisabledStateTrackerTest& operator=(
      const DeviceDisabledStateTrackerTest&) = delete;

  // DeviceDisabledStateTrackerTestBase:
  void TearDown() override;
  void CreateDeviceDisabledStateTracker() override;
  void DestroyDeviceDisabledStateTracker() override;

  // DeviceDisabledStateTracker::Observer:
  MOCK_METHOD(void,
              OnDeviceDisabledDuringNormalOperationChanged,
              (bool),
              (override));
  MOCK_METHOD(void, OnDisabledMessageChanged, (const std::string&), (override));
  MOCK_METHOD(void, OnLocationTrackingEnabledChanged, (bool), (override));

  void MakeCrosSettingsTrusted();

  void SetDeviceDisabled(bool disabled);
  void SetDisabledMessage(const std::string& disabled_message);

  void SetLocationTrackingEnabled(bool location_tracking_enabled);

 private:
  void SimulatePolicyFetch();

  FakeSessionManagerClient session_manager_client_;
  policy::DevicePolicyBuilder device_policy_;
};

DeviceDisabledStateTrackerTest::DeviceDisabledStateTrackerTest() = default;

void DeviceDisabledStateTrackerTest::TearDown() {
  DeviceSettingsService::Get()->StopProcessing();
  DeviceDisabledStateTrackerTestBase::TearDown();
}

void DeviceDisabledStateTrackerTest::CreateDeviceDisabledStateTracker() {
  DeviceDisabledStateTrackerTestBase::CreateDeviceDisabledStateTracker();
  GetDeviceDisabledStateTracker()->AddObserver(this);
}

void DeviceDisabledStateTrackerTest::DestroyDeviceDisabledStateTracker() {
  if (GetDeviceDisabledStateTracker()) {
    GetDeviceDisabledStateTracker()->RemoveObserver(this);
  }
  DeviceDisabledStateTrackerTestBase::DestroyDeviceDisabledStateTracker();
}

void DeviceDisabledStateTrackerTest::MakeCrosSettingsTrusted() {
  scoped_refptr<ownership::MockOwnerKeyUtil> owner_key_util(
      new ownership::MockOwnerKeyUtil);
  owner_key_util->SetPublicKeyFromPrivateKey(*device_policy_.GetSigningKey());
  DeviceSettingsService::Get()->StartProcessing(
      TestingBrowserProcess::GetGlobal()->local_state(),
      &session_manager_client_, owner_key_util);
  SimulatePolicyFetch();
}

void DeviceDisabledStateTrackerTest::SetDeviceDisabled(bool disabled) {
  if (disabled) {
    device_policy_.policy_data().mutable_device_state()->set_device_mode(
        enterprise_management::DeviceState::DEVICE_MODE_DISABLED);
  } else {
    device_policy_.policy_data().mutable_device_state()->clear_device_mode();
  }
  SimulatePolicyFetch();
}

void DeviceDisabledStateTrackerTest::SetDisabledMessage(
    const std::string& disabled_message) {
  device_policy_.policy_data()
      .mutable_device_state()
      ->mutable_disabled_state()
      ->set_message(disabled_message);
  SimulatePolicyFetch();
}

void DeviceDisabledStateTrackerTest::SetLocationTrackingEnabled(
    bool location_tracking_enabled) {
  device_policy_.policy_data()
      .mutable_device_state()
      ->mutable_disabled_state()
      ->set_location_tracking_enabled(location_tracking_enabled);
  SimulatePolicyFetch();
}

void DeviceDisabledStateTrackerTest::SimulatePolicyFetch() {
  device_policy_.Build();
  session_manager_client_.set_device_policy(device_policy_.GetBlob());
  DeviceSettingsService::Get()->OwnerKeySet(true);
  content::RunAllTasksUntilIdle();
}

// Verifies that the device is not considered disabled by default when it is
// enrolled for enterprise management.
TEST_F(DeviceDisabledStateTrackerTest, NotDisabledByDefault) {
  SetEnterpriseOwned();
  MakeCrosSettingsTrusted();

  EXPECT_CALL(*this, OnDeviceDisabledDuringNormalOperationChanged(_)).Times(0);
  EXPECT_CALL(*this, OnDisabledMessageChanged(_)).Times(0);
  EXPECT_CALL(*this, OnLocationTrackingEnabledChanged(_)).Times(0);
  CreateDeviceDisabledStateTracker();
  EXPECT_FALSE(GetDeviceDisabledStateTracker()
                   ->device_disabled_during_normal_operation());
}

// Verifies that the device is not considered disabled when it is explicitly
// marked as not disabled.
TEST_F(DeviceDisabledStateTrackerTest, NotDisabledWhenExplicitlyNotDisabled) {
  SetEnterpriseOwned();
  MakeCrosSettingsTrusted();
  SetDeviceDisabled(false);

  EXPECT_CALL(*this, OnDeviceDisabledDuringNormalOperationChanged(_)).Times(0);
  EXPECT_CALL(*this, OnDisabledMessageChanged(_)).Times(0);
  EXPECT_CALL(*this, OnLocationTrackingEnabledChanged(_)).Times(0);
  CreateDeviceDisabledStateTracker();
  EXPECT_FALSE(GetDeviceDisabledStateTracker()
                   ->device_disabled_during_normal_operation());
}

// Verifies that the device is not considered disabled when device disabling is
// turned off by switch, even if the device is marked as disabled.
TEST_F(DeviceDisabledStateTrackerTest,
       NotDisabledWhenTurnedOffBySwitchEnterpriseManaged) {
  base::CommandLine::ForCurrentProcess()->AppendSwitch(
      switches::kDisableDeviceDisabling);
  SetEnterpriseOwned();
  MakeCrosSettingsTrusted();
  SetDeviceDisabled(true);

  EXPECT_CALL(*this, OnDeviceDisabledDuringNormalOperationChanged(_)).Times(0);
  EXPECT_CALL(*this, OnDisabledMessageChanged(_)).Times(0);
  EXPECT_CALL(*this, OnLocationTrackingEnabledChanged(_)).Times(0);
  CreateDeviceDisabledStateTracker();
  EXPECT_FALSE(GetDeviceDisabledStateTracker()
                   ->device_disabled_during_normal_operation());
}

// Verifies that the device is not considered disabled when it is owned by a
// consumer, even if the device is marked as disabled.
TEST_F(DeviceDisabledStateTrackerTest, NotDisabledWhenConsumerOwned) {
  SetConsumerOwned();
  MakeCrosSettingsTrusted();
  SetDeviceDisabled(true);

  EXPECT_CALL(*this, OnDeviceDisabledDuringNormalOperationChanged(_)).Times(0);
  EXPECT_CALL(*this, OnDisabledMessageChanged(_)).Times(0);
  EXPECT_CALL(*this, OnLocationTrackingEnabledChanged(_)).Times(0);
  CreateDeviceDisabledStateTracker();
  EXPECT_FALSE(GetDeviceDisabledStateTracker()
                   ->device_disabled_during_normal_operation());
}

// Verifies that the device is marked as disabled immediately when it is already
// disabled on start-up.
TEST_F(DeviceDisabledStateTrackerTest, DisabledOnStartup) {
  SetEnterpriseOwned();
  MakeCrosSettingsTrusted();
  SetDisabledMessage(kDisabledMessage1);
  SetDeviceDisabled(true);

  CreateDeviceDisabledStateTracker();
  EXPECT_TRUE(GetDeviceDisabledStateTracker()
                  ->device_disabled_during_normal_operation());
  EXPECT_EQ(kEnrollmentDomain,
            GetDeviceDisabledStateTracker()->enrollment_domain());
  EXPECT_EQ(kDisabledMessage1,
            GetDeviceDisabledStateTracker()->disabled_message());
}

// Verifies that observers are notified when the device becomes disabled, when
// the disabled message changes, and when the device becomes enabled again.
TEST_F(DeviceDisabledStateTrackerTest, DisableAndReEnable) {
  SetEnterpriseOwned();
  MakeCrosSettingsTrusted();
  SetDisabledMessage(kDisabledMessage1);

  // Verify that initially, the device is not disabled and no observer methods
  // are called.
  EXPECT_CALL(*this, OnDeviceDisabledDuringNormalOperationChanged(_)).Times(0);
  EXPECT_CALL(*this, OnDisabledMessageChanged(_)).Times(0);
  EXPECT_CALL(*this, OnLocationTrackingEnabledChanged(_)).Times(0);
  CreateDeviceDisabledStateTracker();
  Mock::VerifyAndClearExpectations(this);
  EXPECT_FALSE(GetDeviceDisabledStateTracker()
                   ->device_disabled_during_normal_operation());

  // Mark the device as disabled. Verify that the message is updated before
  // observers are notified of the disabled state change.
  EXPECT_CALL(*this, OnDeviceDisabledDuringNormalOperationChanged(_)).Times(0);
  EXPECT_CALL(*this, OnDisabledMessageChanged(_)).Times(0);
  EXPECT_CALL(*this, OnLocationTrackingEnabledChanged(_)).Times(0);
  {
    testing::InSequence seq;
    EXPECT_CALL(*this, OnDisabledMessageChanged(kDisabledMessage1)).Times(1);
    EXPECT_CALL(*this, OnDeviceDisabledDuringNormalOperationChanged(true))
        .Times(1);
  }
  SetDeviceDisabled(true);
  Mock::VerifyAndClearExpectations(this);
  EXPECT_TRUE(GetDeviceDisabledStateTracker()
                  ->device_disabled_during_normal_operation());
  EXPECT_EQ(kEnrollmentDomain,
            GetDeviceDisabledStateTracker()->enrollment_domain());
  EXPECT_EQ(kDisabledMessage1,
            GetDeviceDisabledStateTracker()->disabled_message());
  EXPECT_FALSE(GetDeviceDisabledStateTracker()->location_tracking_enabled());

  // Update the disabled message. Verify that only the message observer is
  // notified.
  EXPECT_CALL(*this, OnDeviceDisabledDuringNormalOperationChanged(_)).Times(0);
  EXPECT_CALL(*this, OnDisabledMessageChanged(_)).Times(0);
  EXPECT_CALL(*this, OnDisabledMessageChanged(kDisabledMessage2)).Times(1);
  EXPECT_CALL(*this, OnLocationTrackingEnabledChanged(_)).Times(0);
  SetDisabledMessage(kDisabledMessage2);
  Mock::VerifyAndClearExpectations(this);
  EXPECT_TRUE(GetDeviceDisabledStateTracker()
                  ->device_disabled_during_normal_operation());
  EXPECT_EQ(kDisabledMessage2,
            GetDeviceDisabledStateTracker()->disabled_message());
  EXPECT_FALSE(GetDeviceDisabledStateTracker()->location_tracking_enabled());

  // Mark the device as enabled again. Verify that observers are notified.
  EXPECT_CALL(*this, OnDeviceDisabledDuringNormalOperationChanged(false))
      .Times(1);
  EXPECT_CALL(*this, OnDisabledMessageChanged(_)).Times(0);
  EXPECT_CALL(*this, OnLocationTrackingEnabledChanged(_)).Times(0);
  SetDeviceDisabled(false);
  EXPECT_FALSE(GetDeviceDisabledStateTracker()
                   ->device_disabled_during_normal_operation());
}

// Verifies that the HonorDeviceDisablingDuringNormalOperation() method returns
// true iff the device is enterprise enrolled and device disabling is not turned
// off by switch.
TEST_F(DeviceDisabledStateTrackerTest,
       HonorDeviceDisablingDuringNormalOperation) {
  // Not enterprise owned, not disabled by switch.
  EXPECT_FALSE(
      DeviceDisabledStateTracker::HonorDeviceDisablingDuringNormalOperation());

  // Enterprise owned, not disabled by switch.
  SetEnterpriseOwned();
  EXPECT_TRUE(
      DeviceDisabledStateTracker::HonorDeviceDisablingDuringNormalOperation());

  // Enterprise owned, disabled by switch.
  base::CommandLine::ForCurrentProcess()->AppendSwitch(
      switches::kDisableDeviceDisabling);
  EXPECT_FALSE(
      DeviceDisabledStateTracker::HonorDeviceDisablingDuringNormalOperation());

  // Not enterprise owned, disabled by switch.
  SetUnowned();
  EXPECT_FALSE(
      DeviceDisabledStateTracker::HonorDeviceDisablingDuringNormalOperation());
}

// Tests the IsDeviceDisabledDuringNormalOperation() method, when device
// disabling is turned off by switch.
TEST_F(DeviceDisabledStateTrackerTest, IsDeviceDisabledWhenTurnedOffBySwitch) {
  base::CommandLine::ForCurrentProcess()->AppendSwitch(
      switches::kDisableDeviceDisabling);
  MakeCrosSettingsTrusted();
  SetDeviceDisabled(true);

  // Not enterprise owned.
  SetConsumerOwned();
  EXPECT_FALSE(
      DeviceDisabledStateTracker::IsDeviceDisabledDuringNormalOperation());

  // Enterprise owned.
  SetEnterpriseOwned();
  EXPECT_FALSE(
      DeviceDisabledStateTracker::IsDeviceDisabledDuringNormalOperation());
}

// Tests the IsDeviceDisabledDuringNormalOperation() method, when device
// is not enterprise owned.
TEST_F(DeviceDisabledStateTrackerTest, IsDeviceDisabledNotEnterpriseOwned) {
  SetConsumerOwned();
  MakeCrosSettingsTrusted();
  SetDeviceDisabled(true);

  EXPECT_FALSE(
      DeviceDisabledStateTracker::IsDeviceDisabledDuringNormalOperation());
}

// Tests the IsDeviceDisabledDuringNormalOperation() method, when device is
// enterprise owned.
TEST_F(DeviceDisabledStateTrackerTest, IsDeviceDisabledEnterpriseOwned) {
  SetEnterpriseOwned();
  MakeCrosSettingsTrusted();
  SetDeviceDisabled(false);

  EXPECT_FALSE(
      DeviceDisabledStateTracker::IsDeviceDisabledDuringNormalOperation());

  SetDeviceDisabled(true);

  EXPECT_TRUE(
      DeviceDisabledStateTracker::IsDeviceDisabledDuringNormalOperation());
}

TEST_F(DeviceDisabledStateTrackerTest, LocationTracking) {
  SetEnterpriseOwned();
  MakeCrosSettingsTrusted();
  SetDeviceDisabled(true);

  // The initial state is false.
  CreateDeviceDisabledStateTracker();
  EXPECT_TRUE(GetDeviceDisabledStateTracker()
                  ->device_disabled_during_normal_operation());
  EXPECT_FALSE(GetDeviceDisabledStateTracker()->location_tracking_enabled());

  // Enable location tracking.
  EXPECT_CALL(*this, OnDeviceDisabledDuringNormalOperationChanged(_)).Times(0);
  EXPECT_CALL(*this, OnLocationTrackingEnabledChanged(true)).Times(1);
  SetLocationTrackingEnabled(true);
  EXPECT_TRUE(GetDeviceDisabledStateTracker()->location_tracking_enabled());
  Mock::VerifyAndClearExpectations(this);

  // Disable location tracking.
  EXPECT_CALL(*this, OnDeviceDisabledDuringNormalOperationChanged(_)).Times(0);
  EXPECT_CALL(*this, OnLocationTrackingEnabledChanged(false)).Times(1);
  SetLocationTrackingEnabled(false);
  EXPECT_FALSE(GetDeviceDisabledStateTracker()->location_tracking_enabled());
  Mock::VerifyAndClearExpectations(this);
}

}  // namespace system
}  // namespace ash
