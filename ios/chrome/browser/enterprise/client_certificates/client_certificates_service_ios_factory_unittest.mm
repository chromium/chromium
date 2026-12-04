// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/enterprise/client_certificates/client_certificates_service_ios_factory.h"

#import <memory>
#import <optional>
#import <string>
#import <utility>

#import "base/functional/callback.h"
#import "base/memory/raw_ptr.h"
#import "base/test/scoped_feature_list.h"
#import "base/test/task_environment.h"
#import "base/test/test_future.h"
#import "components/enterprise/browser/controller/chrome_browser_cloud_management_controller.h"
#import "components/enterprise/client_certificates/core/features.h"
#import "components/enterprise/client_certificates/ios/certificate_provisioning_service_ios.h"
#import "components/enterprise/client_certificates/ios/client_identity_ios.h"
#import "components/enterprise/client_certificates/ios/mock_certificate_provisioning_service_ios.h"
#import "ios/chrome/browser/enterprise/client_certificates/certificate_provisioning_service_factory_ios.h"
#import "ios/chrome/browser/enterprise/client_certificates/client_certificates_service_ios.h"
#import "ios/chrome/browser/policy/model/browser_policy_connector_ios.h"
#import "ios/chrome/browser/shared/model/profile/profile_ios.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/test/ios_chrome_scoped_testing_local_state.h"
#import "ios/chrome/test/testing_application_context.h"
#import "testing/gmock/include/gmock/gmock.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"
#import "url/gurl.h"

namespace {

using ::testing::_;
using ::testing::StrictMock;

}  // namespace

class ClientCertificatesServiceIOSFactoryTest : public PlatformTest {
 protected:
  void SetUp() override {
    PlatformTest::SetUp();
    profile_ = TestProfileIOS::Builder().Build();

    auto browser_service = std::make_unique<StrictMock<
        client_certificates::MockCertificateProvisioningServiceIOS>>();
    browser_provisioning_service_ = browser_service.get();
    TestingApplicationContext::GetGlobal()
        ->GetBrowserPolicyConnector()
        ->chrome_browser_cloud_management_controller()
        ->SetCertificateProvisioningServiceForTesting(
            std::move(browser_service));
  }

  void TearDown() override {
    profile_.reset();
    browser_provisioning_service_ = nullptr;
    TestingApplicationContext::GetGlobal()
        ->GetBrowserPolicyConnector()
        ->Shutdown();
    PlatformTest::TearDown();
  }

  base::test::TaskEnvironment task_environment_;
  IOSChromeScopedTestingLocalState scoped_testing_local_state_;
  std::unique_ptr<TestProfileIOS> profile_;
  raw_ptr<client_certificates::MockCertificateProvisioningServiceIOS>
      browser_provisioning_service_ = nullptr;
};

// Verifies that `ClientCertificatesServiceIOSFactory` creates a service
// wired to the browser provisioning service for a regular profile.
TEST_F(ClientCertificatesServiceIOSFactoryTest,
       CreateServiceForRegularProfile) {
  client_certificates::ClientCertificatesServiceIOS* service =
      client_certificates::ClientCertificatesServiceIOSFactory::GetForProfile(
          profile_.get());
  ASSERT_TRUE(service);
  EXPECT_EQ(
      service,
      client_certificates::ClientCertificatesServiceIOSFactory::GetForProfile(
          profile_.get()));

  EXPECT_CALL(*browser_provisioning_service_, GetManagedIdentityIOS(_))
      .WillOnce([](client_certificates::CertificateProvisioningServiceIOS::
                       GetManagedIdentityIOSCallback callback) {
        std::move(callback).Run(std::nullopt);
      });

  base::test::TestFuture<
      std::unique_ptr<client_certificates::ClientIdentityIOS>>
      future;
  service->GetAutoSelectedIdentity(GURL("https://www.example.com"),
                                   future.GetCallback());
  std::unique_ptr<client_certificates::ClientIdentityIOS> identity =
      future.Take();
  EXPECT_FALSE(identity);
}

// Verifies that `ClientCertificatesServiceIOSFactory` returns null for an
// off-the-record profile by default when neither profile nor browser
// provisioning services are allowed.
TEST_F(ClientCertificatesServiceIOSFactoryTest,
       OffTheRecordProfileReturnsNullByDefault) {
  client_certificates::ClientCertificatesServiceIOS* regular_service =
      client_certificates::ClientCertificatesServiceIOSFactory::GetForProfile(
          profile_.get());
  ASSERT_TRUE(regular_service);

  ProfileIOS* otr_profile = profile_->GetOffTheRecordProfile();
  ASSERT_TRUE(otr_profile);

  EXPECT_FALSE(
      client_certificates::ClientCertificatesServiceIOSFactory::GetForProfile(
          otr_profile));
}

// Verifies that `ClientCertificatesServiceIOSFactory` wires the browser
// provisioning service into an off-the-record profile when
// `kDisableBrowserClientCertificatesInIncognito` is disabled.
TEST_F(ClientCertificatesServiceIOSFactoryTest,
       OffTheRecordProfileUsesBrowserServiceWhenFeatureDisabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(
      client_certificates::features::
          kDisableBrowserClientCertificatesInIncognito);

  ProfileIOS* otr_profile = profile_->GetOffTheRecordProfile();
  ASSERT_TRUE(otr_profile);

  client_certificates::ClientCertificatesServiceIOS* otr_service =
      client_certificates::ClientCertificatesServiceIOSFactory::GetForProfile(
          otr_profile);
  ASSERT_TRUE(otr_service);

  EXPECT_CALL(*browser_provisioning_service_, GetManagedIdentityIOS(_))
      .WillOnce([](client_certificates::CertificateProvisioningServiceIOS::
                       GetManagedIdentityIOSCallback callback) {
        std::move(callback).Run(std::nullopt);
      });

  base::test::TestFuture<
      std::unique_ptr<client_certificates::ClientIdentityIOS>>
      future;
  otr_service->GetAutoSelectedIdentity(GURL("https://www.example.com"),
                                       future.GetCallback());
  std::unique_ptr<client_certificates::ClientIdentityIOS> identity =
      future.Take();
  EXPECT_FALSE(identity);
}

// Verifies that `ClientCertificatesServiceIOSFactory` returns null when given a
// null profile.
TEST_F(ClientCertificatesServiceIOSFactoryTest, NullProfileReturnsNull) {
  EXPECT_FALSE(
      client_certificates::ClientCertificatesServiceIOSFactory::GetForProfile(
          nullptr));
}

// Verifies `GetBrowserCertificateProvisioningServiceForProfile()` across null,
// regular, off-the-record, flag-disabled, and post-shutdown states.
TEST_F(ClientCertificatesServiceIOSFactoryTest,
       GetBrowserCertificateProvisioningServiceForProfile) {
  EXPECT_EQ(nullptr,
            GetBrowserCertificateProvisioningServiceForProfile(nullptr));
  EXPECT_EQ(browser_provisioning_service_,
            GetBrowserCertificateProvisioningServiceForProfile(profile_.get()));

  ProfileIOS* otr_profile = profile_->GetOffTheRecordProfile();
  ASSERT_TRUE(otr_profile);
  EXPECT_EQ(nullptr,
            GetBrowserCertificateProvisioningServiceForProfile(otr_profile));

  {
    base::test::ScopedFeatureList scoped_feature_list;
    scoped_feature_list.InitAndDisableFeature(
        client_certificates::features::
            kDisableBrowserClientCertificatesInIncognito);
    EXPECT_EQ(browser_provisioning_service_,
              GetBrowserCertificateProvisioningServiceForProfile(otr_profile));
  }

  browser_provisioning_service_ = nullptr;
  TestingApplicationContext::GetGlobal()
      ->GetBrowserPolicyConnector()
      ->Shutdown();
  EXPECT_EQ(nullptr,
            GetBrowserCertificateProvisioningServiceForProfile(profile_.get()));
}
