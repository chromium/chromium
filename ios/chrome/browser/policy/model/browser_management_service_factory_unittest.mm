// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/policy/model/browser_management_service_factory.h"

#import <memory>
#import <utility>

#import "components/policy/core/common/cloud/cloud_policy_constants.h"
#import "components/policy/core/common/cloud/mock_cloud_policy_store.h"
#import "components/policy/core/common/mock_policy_service.h"
#import "components/policy/core/common/schema_registry.h"
#import "components/policy/proto/device_management_backend.pb.h"
#import "ios/chrome/browser/policy/model/profile_policy_connector_mock.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/web/public/test/web_task_environment.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"

class BrowserManagementServiceFactoryTest : public PlatformTest {
 protected:
  web::WebTaskEnvironment task_environment_;
  policy::SchemaRegistry schema_registry_;
  policy::MockCloudPolicyStore policy_store_{
      policy::dm_protocol::GetChromeUserPolicyType()};
};

// Tests that the service reports the account management state of the profile's
// policy connector.
TEST_F(BrowserManagementServiceFactoryTest,
       ReportsAccountManagementOfPolicyConnector) {
  TestProfileIOS::Builder builder;
  builder.SetPolicyConnector(std::make_unique<ProfilePolicyConnectorMock>(
      std::make_unique<policy::MockPolicyService>(), &schema_registry_,
      &policy_store_));
  std::unique_ptr<TestProfileIOS> profile = std::move(builder).Build();
  policy::BrowserManagementService* service =
      policy::BrowserManagementServiceFactory::GetForProfile(profile.get());
  ASSERT_TRUE(service);
  ASSERT_FALSE(service->IsAccountManaged());

  auto policy_data = std::make_unique<enterprise_management::PolicyData>();
  policy_data->set_state(enterprise_management::PolicyData::ACTIVE);
  policy_store_.set_policy_data_for_testing(std::move(policy_data));
  EXPECT_TRUE(service->IsAccountManaged());
}

// Tests that the service does not report account management for a profile
// without a policy connector.
TEST_F(BrowserManagementServiceFactoryTest,
       NotAccountManagedWithoutPolicyConnector) {
  std::unique_ptr<TestProfileIOS> profile = TestProfileIOS::Builder().Build();
  policy::BrowserManagementService* service =
      policy::BrowserManagementServiceFactory::GetForProfile(profile.get());
  ASSERT_TRUE(service);
  EXPECT_FALSE(service->IsAccountManaged());
}
