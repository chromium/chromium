// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/policy/chrome_browser_cloud_management_controller_android.h"

#include <string>

#include "base/command_line.h"
#include "base/test/bind.h"
#include "base/test/scoped_command_line.h"
#include "base/test/scoped_feature_list.h"
#include "base/values.h"
#include "chrome/browser/net/system_network_context_manager.h"
#include "chrome/browser/policy/chrome_browser_policy_connector.h"
#include "chrome/test/base/testing_browser_process.h"
#include "components/enterprise/browser/controller/browser_dm_token_storage.h"
#include "components/enterprise/browser/controller/fake_browser_dm_token_storage.h"
#include "components/enterprise/browser/reporting/saas_usage/saas_usage_reporting_delegate_factory.h"
#include "components/enterprise/client_certificates/core/certificate_provisioning_service.h"
#include "components/enterprise/client_certificates/core/features.h"
#include "components/policy/buildflags/buildflags.h"
#include "components/policy/core/browser/browser_policy_connector_base.h"
#include "components/policy/core/common/features.h"
#include "components/policy/core/common/mock_policy_service.h"
#include "components/policy/core/common/policy_switches.h"
#include "components/policy/core/common/policy_types.h"
#include "components/policy/policy_constants.h"
#include "content/public/test/browser_task_environment.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

using ::testing::_;
using ::testing::IsEmpty;
using ::testing::ReturnRef;
using ::testing::SaveArg;

namespace policy {

class ChromeBrowserCloudManagementControllerAndroidTest : public testing::Test {
 public:
  ChromeBrowserCloudManagementControllerAndroidTest() = default;
  ~ChromeBrowserCloudManagementControllerAndroidTest() override = default;

  void SetUp() override {
    storage_.SetClientId("client_id");
    // SystemNetworkContextManager is a dependency for the provisioning service.
    // It must be initialized for the test.
    SystemNetworkContextManager::CreateInstance(
        TestingBrowserProcess::GetGlobal()->local_state());
    BrowserPolicyConnectorBase::SetPolicyServiceForTesting(
        &mock_policy_service_);
  }

  void TearDown() override {
    BrowserPolicyConnectorBase::SetPolicyServiceForTesting(nullptr);
    // Clean up the SystemNetworkContextManager.
    SystemNetworkContextManager::DeleteInstance();
  }

 protected:
  MockPolicyService mock_policy_service_;
  FakeBrowserDMTokenStorage storage_;

 private:
  content::BrowserTaskEnvironment task_environment_;
};

TEST_F(ChromeBrowserCloudManagementControllerAndroidTest,
       ReadyToCreatePolicyManager_DMToken) {
  PolicyMap policy_map;
  EXPECT_CALL(mock_policy_service_, GetPolicies(_))
      .WillRepeatedly(ReturnRef(policy_map));

  ChromeBrowserCloudManagementControllerAndroid delegate;
  // Not ready to create policy manager when the DMToken is empty and the
  // enrollment token is not available in the policy service.
  EXPECT_FALSE(delegate.ReadyToCreatePolicyManager());

  storage_.SetDMToken("dm-token");
  storage_.ResetForTesting();
  // Ready to create policy manager because the DMToken is set.
  EXPECT_TRUE(delegate.ReadyToCreatePolicyManager());
}

TEST_F(ChromeBrowserCloudManagementControllerAndroidTest,
       ReadyToCreatePolicyManager_EnrollmentToken) {
  PolicyMap policy_map;
  EXPECT_CALL(mock_policy_service_, GetPolicies(_))
      .WillRepeatedly(ReturnRef(policy_map));

  ChromeBrowserCloudManagementControllerAndroid delegate;
  // Not ready to create policy manager when the DMToken is empty and the
  // enrollment token is not available in the policy service.
  EXPECT_FALSE(delegate.ReadyToCreatePolicyManager());

  // Ready to create policy manager after enrollment token available in the
  // policy service.
  policy_map.Set(key::kCloudManagementEnrollmentToken, PolicyMap::Entry());
  EXPECT_TRUE(delegate.ReadyToCreatePolicyManager());
}

TEST_F(ChromeBrowserCloudManagementControllerAndroidTest, ReadyToInit_DMToken) {
  PolicyMap policy_map;
  EXPECT_CALL(mock_policy_service_, GetPolicies(_))
      .WillRepeatedly(ReturnRef(policy_map));

  ChromeBrowserCloudManagementControllerAndroid delegate;
  // Not ready to initialize controller when the DMToken is empty and the
  // enrollment token is not available in the policy service.
  EXPECT_FALSE(delegate.ReadyToInit());

  storage_.SetDMToken("dm-token");
  storage_.ResetForTesting();
  // Ready to initialize controller because DMToken is available.
  EXPECT_TRUE(delegate.ReadyToInit());
}

TEST_F(ChromeBrowserCloudManagementControllerAndroidTest,
       ReadyToInit_EnrollmentToken) {
  PolicyMap policy_map;
  EXPECT_CALL(mock_policy_service_, GetPolicies(_))
      .WillRepeatedly(ReturnRef(policy_map));

  ChromeBrowserCloudManagementControllerAndroid delegate;
  // Not ready to initialize controller when the DMToken is empty and the
  // enrollment token is not available in the policy service.
  EXPECT_FALSE(delegate.ReadyToInit());

  // Ready to initialize controller after enrollment token available in the
  // policy service.
  policy_map.Set(key::kCloudManagementEnrollmentToken, PolicyMap::Entry());
  EXPECT_TRUE(delegate.ReadyToInit());
}

TEST_F(ChromeBrowserCloudManagementControllerAndroidTest, DeferInitialization) {
  // Capture the ProviderUpdateObserver that will be created by
  // DeferInitialization.
  PolicyMap policy_map;
  EXPECT_CALL(mock_policy_service_, GetPolicies(_))
      .WillRepeatedly(ReturnRef(policy_map));
  PolicyService::ProviderUpdateObserver* captured_observer = nullptr;
  EXPECT_CALL(mock_policy_service_, AddProviderUpdateObserver(_))
      .WillOnce(SaveArg<0>(&captured_observer));

  ChromeBrowserCloudManagementControllerAndroid delegate;
  bool callback_invoked = false;
  delegate.DeferInitialization(
      base::BindOnce([](bool* b) { *b = true; }, &callback_invoked));
  ASSERT_NE(captured_observer, nullptr);
  // The callback passed to DeferInitialization is only expected to be called
  // when the platform provider produces an enrollment token.
  EXPECT_FALSE(callback_invoked);

  // Forces a call to OnProviderUpdatePropagated with a policy provider
  // different from the platform provider and expect it to trigger the
  // registered callback invocation.
  captured_observer->OnProviderUpdatePropagated(
      g_browser_process->browser_policy_connector()
          ->command_line_policy_provider());
  EXPECT_FALSE(callback_invoked);

  // Forces a call to OnProviderUpdatePropagated with the platform policy
  // provider. Expect it to trigger the registered callback invocation only
  // after the enrollment token policy is set.
  captured_observer->OnProviderUpdatePropagated(
      g_browser_process->browser_policy_connector()->GetPlatformProvider());
  EXPECT_FALSE(callback_invoked);

  // Forces a call to OnProviderUpdatePropagated with the platform policy
  // provider and expect it to trigger the registered callback invocation.
  policy_map.Set(key::kCloudManagementEnrollmentToken, PolicyMap::Entry());
  captured_observer->OnProviderUpdatePropagated(
      g_browser_process->browser_policy_connector()->GetPlatformProvider());
  EXPECT_TRUE(callback_invoked);
}

// `ReadyToInit()` checks for a DM token, which makes `BrowserDMTokenStorage`
// cache the enrollment token available at that time. On first launch, the
// platform policies carrying the token haven't arrived yet, so the cached
// token is empty. The deferred initialization must not use that stale value
// once the token becomes available.
TEST_F(ChromeBrowserCloudManagementControllerAndroidTest,
       DeferInitialization_RefreshesEnrollmentToken) {
  constexpr char kEnrollmentToken[] = "enrollment-token";
  PolicyMap policy_map;
  EXPECT_CALL(mock_policy_service_, GetPolicies(_))
      .WillRepeatedly(ReturnRef(policy_map));
  PolicyService::ProviderUpdateObserver* captured_observer = nullptr;
  EXPECT_CALL(mock_policy_service_, AddProviderUpdateObserver(_))
      .WillOnce(SaveArg<0>(&captured_observer));

  ChromeBrowserCloudManagementControllerAndroid delegate;
  EXPECT_FALSE(delegate.ReadyToInit());
  EXPECT_THAT(BrowserDMTokenStorage::Get()->RetrieveEnrollmentToken(),
              IsEmpty());

  bool callback_invoked = false;
  std::string enrollment_token_on_init;
  delegate.DeferInitialization(base::BindLambdaForTesting([&]() {
    callback_invoked = true;
    enrollment_token_on_init =
        BrowserDMTokenStorage::Get()->RetrieveEnrollmentToken();
  }));
  ASSERT_NE(captured_observer, nullptr);

  // The enrollment token arrives with the platform policies. In production,
  // the storage reads it from the `PolicyService`; the fake storage doesn't, so
  // set it on the fake as well.
  policy_map.Set(key::kCloudManagementEnrollmentToken, POLICY_LEVEL_MANDATORY,
                 POLICY_SCOPE_MACHINE, POLICY_SOURCE_PLATFORM,
                 base::Value(kEnrollmentToken), nullptr);
  storage_.SetEnrollmentToken(kEnrollmentToken);
  captured_observer->OnProviderUpdatePropagated(
      g_browser_process->browser_policy_connector()->GetPlatformProvider());

  EXPECT_TRUE(callback_invoked);
  EXPECT_EQ(kEnrollmentToken, enrollment_token_on_init);
}

// With `kCbcmRefreshEnrollmentTokenBeforeDeferredInit` disabled, the deferred
// initialization keeps using the enrollment token cached before the platform
// policies arrived.
TEST_F(ChromeBrowserCloudManagementControllerAndroidTest,
       DeferInitialization_DoesNotRefreshEnrollmentTokenWhenFeatureDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      features::kCbcmRefreshEnrollmentTokenBeforeDeferredInit);
  constexpr char kEnrollmentToken[] = "enrollment-token";
  PolicyMap policy_map;
  EXPECT_CALL(mock_policy_service_, GetPolicies(_))
      .WillRepeatedly(ReturnRef(policy_map));
  PolicyService::ProviderUpdateObserver* captured_observer = nullptr;
  EXPECT_CALL(mock_policy_service_, AddProviderUpdateObserver(_))
      .WillOnce(SaveArg<0>(&captured_observer));

  ChromeBrowserCloudManagementControllerAndroid delegate;
  EXPECT_FALSE(delegate.ReadyToInit());
  EXPECT_THAT(BrowserDMTokenStorage::Get()->RetrieveEnrollmentToken(),
              IsEmpty());

  bool callback_invoked = false;
  std::string enrollment_token_on_init;
  delegate.DeferInitialization(base::BindLambdaForTesting([&]() {
    callback_invoked = true;
    enrollment_token_on_init =
        BrowserDMTokenStorage::Get()->RetrieveEnrollmentToken();
  }));
  ASSERT_NE(captured_observer, nullptr);

  policy_map.Set(key::kCloudManagementEnrollmentToken, POLICY_LEVEL_MANDATORY,
                 POLICY_SCOPE_MACHINE, POLICY_SOURCE_PLATFORM,
                 base::Value(kEnrollmentToken), nullptr);
  storage_.SetEnrollmentToken(kEnrollmentToken);
  captured_observer->OnProviderUpdatePropagated(
      g_browser_process->browser_policy_connector()->GetPlatformProvider());

  EXPECT_TRUE(callback_invoked);
  EXPECT_THAT(enrollment_token_on_init, IsEmpty());
}

TEST_F(ChromeBrowserCloudManagementControllerAndroidTest,
       GetSaasUsageReportingDelegateFactory) {
  ChromeBrowserCloudManagementControllerAndroid delegate;
  auto factory = delegate.GetSaasUsageReportingDelegateFactory();
  EXPECT_NE(factory, nullptr);
}

#if BUILDFLAG(ALLOW_FAKE_DMSERVER)
TEST_F(ChromeBrowserCloudManagementControllerAndroidTest,
       ReadyWithFakeDmserverAlwaysEnroll) {
  PolicyMap policy_map;
  EXPECT_CALL(mock_policy_service_, GetPolicies(_))
      .WillRepeatedly(ReturnRef(policy_map));

  ChromeBrowserCloudManagementControllerAndroid delegate;
  EXPECT_FALSE(delegate.ReadyToCreatePolicyManager());
  EXPECT_FALSE(delegate.ReadyToInit());

  {
    base::test::ScopedCommandLine scoped_command_line;
    scoped_command_line.GetProcessCommandLine()->AppendSwitch(
        switches::kUseFakeDmserver);
    EXPECT_FALSE(delegate.ReadyToCreatePolicyManager());
    EXPECT_FALSE(delegate.ReadyToInit());
  }

  base::test::ScopedCommandLine scoped_command_line;
  scoped_command_line.GetProcessCommandLine()->AppendSwitchASCII(
      switches::kUseFakeDmserver, "always-enroll");
  EXPECT_TRUE(delegate.ReadyToCreatePolicyManager());
  EXPECT_TRUE(delegate.ReadyToInit());
}
#endif  // BUILDFLAG(ALLOW_FAKE_DMSERVER)

}  // namespace policy
