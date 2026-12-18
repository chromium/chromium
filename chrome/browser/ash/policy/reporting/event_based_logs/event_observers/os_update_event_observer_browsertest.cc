// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ash/policy/reporting/event_based_logs/event_observers/os_update_event_observer.h"

#include <cstddef>
#include <memory>

#include "base/memory/raw_ptr.h"
#include "chrome/browser/ash/login/test/login_manager_mixin.h"
#include "chrome/browser/ash/login/test/user_policy_mixin.h"
#include "chrome/browser/ash/policy/core/browser_policy_connector_ash.h"
#include "chrome/browser/ash/policy/core/device_policy_cros_browser_test.h"
#include "chrome/browser/ash/policy/reporting/event_based_logs/event_based_log_uploader.h"
#include "chrome/browser/ash/settings/scoped_testing_cros_settings.h"
#include "chrome/browser/ash/settings/stub_cros_settings_provider.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/browser_process_platform_part_ash.h"
#include "chrome/browser/policy/messaging_layer/proto/synced/log_upload_event.pb.h"
#include "chrome/browser/support_tool/data_collector_type_set.h"
#include "chrome/test/base/fake_gaia_mixin.h"
#include "chromeos/ash/components/dbus/update_engine/fake_update_engine_client.h"
#include "chromeos/ash/components/settings/cros_settings_names.h"
#include "components/account_id/account_id.h"
#include "components/account_id/account_id_literal.h"
#include "components/prefs/pref_registry_simple.h"
#include "components/reporting/util/status.h"
#include "content/public/test/browser_test.h"
#include "google_apis/gaia/gaia_id.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

using ::testing::_;
using ::testing::IsEmpty;
using ::testing::Not;
using ::testing::WithArgs;

namespace {

constexpr char kTestUserEmail[] = "test@example.com";
constexpr AccountId::Literal kTestAccountId =
    AccountId::Literal::FromUserEmailGaiaId(kTestUserEmail,
                                            GaiaId::Literal("1234567890"));
constexpr char kTestAffiliationId[] = "test_affiliation_id";

class MockLogUploader : public policy::EventBasedLogUploader {
 public:
  MockLogUploader() = default;
  ~MockLogUploader() override = default;

  MOCK_METHOD(void,
              UploadEventBasedLogs,
              (support_tool::DataCollectorTypeSet,
               ash::reporting::TriggerEventType,
               std::optional<std::string>,
               policy::EventBasedLogUploader::UploadCallback),
              (override));
};

class OsUpdateEventObserverBrowserTest
    : public policy::DevicePolicyCrosBrowserTest {
 protected:
  OsUpdateEventObserverBrowserTest() {
    login_manager_mixin_.AppendRegularUsers(1);
  }

  void SetUpOnMainThread() override {
    login_manager_mixin_.SetShouldLaunchBrowser(true);
    policy::DevicePolicyCrosBrowserTest::SetUpOnMainThread();
  }

  void SetUpInProcessBrowserTestFixture() override {
    policy::DevicePolicyCrosBrowserTest::SetUpInProcessBrowserTestFixture();
    fake_update_engine_client_ =
        ash::UpdateEngineClient::InitializeFakeForTest();

    // Set up affiliation for the test user.
    auto device_policy_update = device_state_.RequestDevicePolicyUpdate();
    auto user_policy_update = user_policy_mixin_.RequestPolicyUpdate();

    device_policy_update->policy_data()->add_device_affiliation_ids(
        kTestAffiliationId);
    user_policy_update->policy_data()->add_user_affiliation_ids(
        kTestAffiliationId);

    device_policy_update->policy_payload()
        ->mutable_device_reporting()
        ->set_report_os_update_status(true);
  }

  void TearDownOnMainThread() override {
    fake_update_engine_client_ = nullptr;
    policy::DevicePolicyCrosBrowserTest::TearDownOnMainThread();
  }

  void SendFakeUpdateFailure() {
    update_engine::StatusResult status;
    status.set_new_version("1235.0.0");
    status.set_is_enterprise_rollback(false);
    status.set_will_powerwash_after_reboot(false);
    status.set_current_operation(update_engine::Operation::ERROR);
    fake_update_engine_client_->set_default_status(status);
    fake_update_engine_client_->NotifyObserversThatStatusChanged(status);
  }

  ash::UserPolicyMixin user_policy_mixin_{&mixin_host_, kTestAccountId};

  FakeGaiaMixin fake_gaia_mixin_{&mixin_host_};

  ash::LoginManagerMixin login_manager_mixin_{
      &mixin_host_, ash::LoginManagerMixin::UserList(), &fake_gaia_mixin_};

  raw_ptr<ash::FakeUpdateEngineClient> fake_update_engine_client_ = nullptr;
};

}  // namespace

using MockLogUploaderStrict = testing::StrictMock<MockLogUploader>;

IN_PROC_BROWSER_TEST_F(OsUpdateEventObserverBrowserTest,
                       UploadLogsWhenEventObserved) {
  std::unique_ptr<MockLogUploaderStrict> mock_uploader =
      std::make_unique<MockLogUploaderStrict>();
  EXPECT_CALL(*mock_uploader,
              UploadEventBasedLogs(
                  _, ash::reporting::TriggerEventType::OS_UPDATE_FAILED, _, _))
      .WillOnce(WithArgs<2, 3>([](std::optional<std::string> upload_id,
                                  policy::EventBasedLogUploader::UploadCallback
                                      on_upload_completed) {
        // The triggered upload must have an upload ID attached.
        EXPECT_TRUE(upload_id.has_value());
        EXPECT_FALSE(upload_id.value().empty());
        std::move(on_upload_completed).Run(reporting::Status::StatusOK());
      }));

  policy::OsUpdateEventObserver event_observer(
      g_browser_process->local_state(), g_browser_process->platform_part()
                                            ->browser_policy_connector_ash()
                                            ->GetDeviceCloudPolicyManager());
  event_observer.SetLogUploaderForTesting(std::move(mock_uploader));

  SendFakeUpdateFailure();
}
