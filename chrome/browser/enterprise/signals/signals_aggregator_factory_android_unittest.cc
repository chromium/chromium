// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/enterprise/signals/signals_aggregator_factory.h"

#include <memory>
#include <optional>
#include <utility>

#include "base/files/file_path.h"
#include "base/memory/scoped_refptr.h"
#include "base/task/sequenced_task_runner.h"
#include "base/test/bind.h"
#include "base/test/test_future.h"
#include "chrome/browser/enterprise/connectors/device_trust/device_trust_connector_service_factory.h"
#include "chrome/browser/policy/chrome_browser_policy_connector.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/test/base/testing_browser_process.h"
#include "chrome/test/base/testing_profile.h"
#include "components/device_signals/core/browser/signals_aggregator.h"
#include "components/device_signals/core/browser/signals_types.h"
#include "components/enterprise/device_trust/core/device_trust_connector_service.h"
#include "components/keyed_service/core/keyed_service.h"
#include "components/policy/core/common/cloud/cloud_external_data_manager.h"
#include "components/policy/core/common/cloud/cloud_policy_constants.h"
#include "components/policy/core/common/cloud/dm_token.h"
#include "components/policy/core/common/cloud/machine_level_user_cloud_policy_manager.h"
#include "components/policy/core/common/cloud/machine_level_user_cloud_policy_store.h"
#include "components/policy/proto/device_management_backend.pb.h"
#include "content/public/browser/browser_context.h"
#include "content/public/test/browser_task_environment.h"
#include "services/network/public/cpp/network_connection_tracker.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace enterprise_signals {

namespace {

constexpr char kDeviceEnrollmentDomain[] = "probe.example.com";

}  // namespace

class SignalsAggregatorFactoryAndroidTest : public testing::Test {
 protected:
  SignalsAggregatorFactoryAndroidTest() {
    profile_ = TestingProfile::Builder().Build();

    // `TestingProfile` doesn't create a `DeviceTrustConnectorService` by
    // default, and the `UserPermissionService` used by the aggregator needs
    // it.
    enterprise_connectors::DeviceTrustConnectorServiceFactory::GetInstance()
        ->SetTestingFactory(
            profile_.get(),
            base::BindLambdaForTesting([](content::BrowserContext* context)
                                           -> std::unique_ptr<KeyedService> {
              return std::make_unique<
                  enterprise_connectors::DeviceTrustConnectorService>(
                  Profile::FromBrowserContext(context)->GetPrefs());
            }));
  }

  ~SignalsAggregatorFactoryAndroidTest() override {
    RemoveMachineLevelPolicyManager();
  }

  policy::ChromeBrowserPolicyConnector* browser_policy_connector() {
    return TestingBrowserProcess::GetGlobal()->browser_policy_connector();
  }

  // Installs a machine-level policy manager whose policy is managed by
  // `kDeviceEnrollmentDomain`, as when the browser enrolls mid-session.
  void InstallMachineLevelPolicyManager() {
    auto store = std::make_unique<policy::MachineLevelUserCloudPolicyStore>(
        policy::DMToken::CreateValidToken("dm-token"), "client-id",
        base::FilePath(), base::FilePath(), base::FilePath(), base::FilePath(),
        policy::dm_protocol::kChromeMachineLevelUserCloudPolicyType,
        /*background_task_runner=*/nullptr);
    auto policy_data = std::make_unique<enterprise_management::PolicyData>();
    policy_data->set_managed_by(kDeviceEnrollmentDomain);
    store->set_policy_data_for_testing(std::move(policy_data));

    machine_level_policy_manager_ =
        std::make_unique<policy::MachineLevelUserCloudPolicyManager>(
            std::move(store), /*extension_install_store=*/nullptr,
            /*external_data_manager=*/nullptr, /*policy_dir=*/base::FilePath(),
            scoped_refptr<base::SequencedTaskRunner>(),
            network::NetworkConnectionTrackerGetter());
    browser_policy_connector()->SetMachineLevelUserCloudPolicyManagerForTesting(
        machine_level_policy_manager_.get());
  }

  void RemoveMachineLevelPolicyManager() {
    browser_policy_connector()->SetMachineLevelUserCloudPolicyManagerForTesting(
        nullptr);
    machine_level_policy_manager_.reset();
  }

  device_signals::SignalsAggregationResponse CollectOsSignals(
      device_signals::SignalsAggregator& aggregator) {
    device_signals::SignalsAggregationRequest request;
    request.signal_names.Put(device_signals::SignalName::kOsSignals);
    base::test::TestFuture<device_signals::SignalsAggregationResponse> future;
    aggregator.GetSignals(request, future.GetCallback());
    return future.Take();
  }

  content::BrowserTaskEnvironment task_environment_;
  std::unique_ptr<TestingProfile> profile_;
  std::unique_ptr<policy::MachineLevelUserCloudPolicyManager>
      machine_level_policy_manager_;
};

// Tests that the device enrollment domain is reported when the machine-level
// policy manager is created after the profile's aggregator was built, and no
// longer reported once that manager is gone.
TEST_F(SignalsAggregatorFactoryAndroidTest,
       DeviceEnrollmentDomainReadOnEveryCollection) {
  ASSERT_FALSE(
      browser_policy_connector()->machine_level_user_cloud_policy_manager());
  device_signals::SignalsAggregator* aggregator =
      SignalsAggregatorFactory::GetForProfile(profile_.get());
  ASSERT_TRUE(aggregator);

  device_signals::SignalsAggregationResponse unmanaged_response =
      CollectOsSignals(*aggregator);
  ASSERT_TRUE(unmanaged_response.os_signals_response);
  EXPECT_EQ(unmanaged_response.os_signals_response->device_enrollment_domain,
            std::nullopt);

  InstallMachineLevelPolicyManager();
  device_signals::SignalsAggregationResponse managed_response =
      CollectOsSignals(*aggregator);
  ASSERT_TRUE(managed_response.os_signals_response);
  EXPECT_THAT(managed_response.os_signals_response->device_enrollment_domain,
              testing::Optional(testing::StrEq(kDeviceEnrollmentDomain)));

  RemoveMachineLevelPolicyManager();
  device_signals::SignalsAggregationResponse removed_response =
      CollectOsSignals(*aggregator);
  ASSERT_TRUE(removed_response.os_signals_response);
  EXPECT_EQ(removed_response.os_signals_response->device_enrollment_domain,
            std::nullopt);
}

}  // namespace enterprise_signals
