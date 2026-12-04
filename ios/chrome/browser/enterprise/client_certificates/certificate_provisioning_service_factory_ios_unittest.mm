// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/enterprise/client_certificates/certificate_provisioning_service_factory_ios.h"

#import <Foundation/Foundation.h>

#import <memory>
#import <utility>

#import "base/functional/bind.h"
#import "base/memory/raw_ptr.h"
#import "base/test/metrics/histogram_tester.h"
#import "base/test/scoped_feature_list.h"
#import "base/values.h"
#import "components/device_signals/core/browser/mock_user_permission_service.h"
#import "components/device_signals/core/browser/user_permission_service.h"
#import "components/enterprise/browser/identifiers/profile_id_service.h"
#import "components/enterprise/client_certificates/core/constants.h"
#import "components/enterprise/client_certificates/core/features.h"
#import "components/enterprise/client_certificates/core/mock_certificate_store.h"
#import "components/enterprise/client_certificates/core/prefs.h"
#import "components/keyed_service/core/keyed_service.h"
#import "components/policy/core/common/policy_loader_ios_constants.h"
#import "components/sync_preferences/testing_pref_service_syncable.h"
#import "ios/chrome/browser/enterprise/client_certificates/certificate_store_factory.h"
#import "ios/chrome/browser/enterprise/identifiers/profile_id_service_factory_ios.h"
#import "ios/chrome/browser/enterprise/signals/model/ios_user_permission_service_factory.h"
#import "ios/chrome/browser/policy/model/browser_policy_connector_ios.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/test/ios_chrome_scoped_testing_local_state.h"
#import "ios/chrome/test/testing_application_context.h"
#import "ios/web/public/test/web_task_environment.h"
#import "services/network/public/cpp/weak_wrapper_shared_url_loader_factory.h"
#import "services/network/test/test_url_loader_factory.h"
#import "testing/gmock/include/gmock/gmock.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"

using testing::_;
using testing::Return;

namespace client_certificates {

namespace {

constexpr char kTestProfileId[] = "test-ios-profile-id";

void SetManagedAppConfiguration(NSDictionary* app_config) {
  [[NSUserDefaults standardUserDefaults]
      setObject:app_config
         forKey:kPolicyLoaderIOSConfigurationKey];
}

void ClearManagedAppConfiguration() {
  [[NSUserDefaults standardUserDefaults]
      removeObjectForKey:kPolicyLoaderIOSConfigurationKey];
}

}  // namespace

class CertificateProvisioningServiceFactoryIOSTest : public PlatformTest {
 protected:
  void SetUp() override {
    PlatformTest::SetUp();
    ClearManagedAppConfiguration();

    TestingApplicationContext* application_context =
        TestingApplicationContext::GetGlobal();
    application_context->GetBrowserPolicyConnector()->Init(
        application_context->GetLocalState(),
        test_url_loader_factory_.GetSafeWeakWrapper());

    TestProfileIOS::Builder builder;
    builder.SetSharedURLLoaderFactory(
        test_url_loader_factory_.GetSafeWeakWrapper());
    builder.AddTestingFactory(
        CertificateStoreFactory::GetInstance(),
        base::BindOnce(&CertificateProvisioningServiceFactoryIOSTest::
                           BuildMockCertificateStore,
                       base::Unretained(this)));
    builder.AddTestingFactory(
        enterprise::ProfileIdServiceFactoryIOS::GetInstance(),
        base::BindOnce([]() -> std::unique_ptr<KeyedService> {
          return std::make_unique<enterprise::ProfileIdService>(kTestProfileId);
        }));
    builder.AddTestingFactory(
        IOSUserPermissionServiceFactory::GetInstance(),
        base::BindOnce(&CertificateProvisioningServiceFactoryIOSTest::
                           BuildMockUserPermissionService,
                       base::Unretained(this)));
    builder.AddTestingFactory(
        CertificateProvisioningServiceFactoryIOS::GetInstance(),
        CertificateProvisioningServiceFactoryIOS::GetDefaultFactory());
    profile_ = std::move(builder).Build();
  }

  void TearDown() override {
    mock_user_permission_service_ = nullptr;
    mock_certificate_store_ = nullptr;
    profile_.reset();
    TestingApplicationContext::GetGlobal()
        ->GetBrowserPolicyConnector()
        ->Shutdown();
    // `NSUserDefaults` persists across tests in the same process, so clean up.
    ClearManagedAppConfiguration();
    PlatformTest::TearDown();
  }

  std::unique_ptr<KeyedService> BuildMockCertificateStore(ProfileIOS&) {
    auto store = std::make_unique<testing::StrictMock<MockCertificateStore>>();
    mock_certificate_store_ = store.get();
    return store;
  }

  std::unique_ptr<KeyedService> BuildMockUserPermissionService(ProfileIOS&) {
    auto service = std::make_unique<
        testing::StrictMock<device_signals::MockUserPermissionService>>();
    mock_user_permission_service_ = service.get();
    return service;
  }

  base::test::ScopedFeatureList scoped_feature_list_{
      features::kClientCertCommonNameAttribute};
  web::WebTaskEnvironment task_environment_;
  IOSChromeScopedTestingLocalState scoped_testing_local_state_;
  network::TestURLLoaderFactory test_url_loader_factory_;
  std::unique_ptr<TestProfileIOS> profile_;
  raw_ptr<MockCertificateStore> mock_certificate_store_ = nullptr;
  raw_ptr<device_signals::MockUserPermissionService>
      mock_user_permission_service_ = nullptr;
};

// Verifies that the factory wires `IOSUserPermissionServiceFactory` and
// profile prefs into `ProfileContextDelegateIOS` so provisioning evaluates
// `CanCollectUserScopedSignals()` when `computer_name` is configured.
TEST_F(CertificateProvisioningServiceFactoryIOSTest,
       WiresUserPermissionServiceForComputerName) {
  ASSERT_TRUE(
      CertificateProvisioningServiceFactoryIOS::GetForProfile(profile_.get()));
  ASSERT_TRUE(mock_user_permission_service_);
  ASSERT_TRUE(mock_certificate_store_);

  profile_->GetTestingPrefService()->SetManagedPref(
      prefs::kManagedClientCertificateForUserConfigPrefs,
      base::DictValue().Set(kCommonNameSourceKey,
                            kCommonNameSourceComputerName));

  base::HistogramTester histogram_tester;
  EXPECT_CALL(*mock_user_permission_service_, CanCollectUserScopedSignals())
      .WillOnce(Return(device_signals::UserPermission::kGranted));
  EXPECT_CALL(*mock_certificate_store_,
              GetIdentity(kManagedProfileIdentityName, _))
      .Times(1);

  profile_->GetTestingPrefService()->SetManagedPref(
      prefs::kProvisionManagedClientCertificateForUserPrefs, base::Value(1));

  histogram_tester.ExpectUniqueSample(
      "Enterprise.ClientCertificate.Profile.ComputerNamePermission",
      device_signals::UserPermission::kGranted, 1);
}

// Verifies that dynamically updating `ManagedClientCertificateForUserConfig`
// after provisioning is already enabled cancels the in-flight provisioning and
// restarts with the updated expected CN through `ProfileContextDelegateIOS`.
TEST_F(CertificateProvisioningServiceFactoryIOSTest,
       ObservesConfigPolicyPrefUpdates) {
  ASSERT_TRUE(
      CertificateProvisioningServiceFactoryIOS::GetForProfile(profile_.get()));
  ASSERT_TRUE(mock_user_permission_service_);
  ASSERT_TRUE(mock_certificate_store_);

  EXPECT_CALL(*mock_user_permission_service_, CanCollectUserScopedSignals())
      .Times(0);
  EXPECT_CALL(*mock_certificate_store_,
              GetIdentity(kManagedProfileIdentityName, _))
      .Times(1);
  profile_->GetTestingPrefService()->SetManagedPref(
      prefs::kProvisionManagedClientCertificateForUserPrefs, base::Value(1));
  testing::Mock::VerifyAndClearExpectations(mock_user_permission_service_);
  testing::Mock::VerifyAndClearExpectations(mock_certificate_store_);

  SetManagedAppConfiguration(
      @{kPolicyLoaderIOSDeviceNameKey : @"Work iPad 01"});

  base::HistogramTester histogram_tester;
  EXPECT_CALL(*mock_user_permission_service_, CanCollectUserScopedSignals())
      .WillOnce(Return(device_signals::UserPermission::kGranted));
  EXPECT_CALL(*mock_certificate_store_,
              GetIdentity(kManagedProfileIdentityName, _))
      .Times(1);

  profile_->GetTestingPrefService()->SetManagedPref(
      prefs::kManagedClientCertificateForUserConfigPrefs,
      base::DictValue().Set(kCommonNameSourceKey,
                            kCommonNameSourceComputerName));

  histogram_tester.ExpectUniqueSample(
      "Enterprise.ClientCertificate.Profile.ComputerNamePermission",
      device_signals::UserPermission::kGranted, 1);
}

// Verifies that off-the-record profiles do not receive a service instance.
TEST_F(CertificateProvisioningServiceFactoryIOSTest, OffTheRecordReturnsNull) {
  ProfileIOS* otr_profile = profile_->GetOffTheRecordProfile();
  ASSERT_TRUE(otr_profile);
  EXPECT_FALSE(
      CertificateProvisioningServiceFactoryIOS::GetForProfile(otr_profile));
}

// Verifies that testing profiles do not instantiate a service by default
// unless explicitly configured via `AddTestingFactory()`.
TEST_F(CertificateProvisioningServiceFactoryIOSTest,
       TestingProfileReturnsNullByDefault) {
  std::unique_ptr<TestProfileIOS> unconfigured_profile =
      TestProfileIOS::Builder().Build();
  EXPECT_FALSE(CertificateProvisioningServiceFactoryIOS::GetForProfile(
      unconfigured_profile.get()));
}

}  // namespace client_certificates
