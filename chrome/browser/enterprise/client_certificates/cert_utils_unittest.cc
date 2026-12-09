// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/enterprise/client_certificates/cert_utils.h"

#include <memory>
#include <utility>

#include "base/memory/raw_ptr.h"
#include "base/test/scoped_feature_list.h"
#include "build/build_config.h"
#include "chrome/browser/policy/chrome_browser_policy_connector.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/profiles/profile_selections.h"
#include "chrome/test/base/testing_browser_process.h"
#include "chrome/test/base/testing_profile.h"
#include "chrome/test/base/testing_profile_manager.h"
#include "components/enterprise/browser/controller/chrome_browser_cloud_management_controller.h"
#include "components/enterprise/client_certificates/core/features.h"
#include "components/enterprise/client_certificates/core/mock_certificate_provisioning_service.h"
#include "components/enterprise/isolated_mode/isolated_mode_features.h"
#include "components/enterprise/isolated_mode/scoped_isolated_mode_override_for_testing.h"
#include "content/public/test/browser_task_environment.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace client_certificates {

class CertUtilsTest : public testing::Test {
 public:
  void SetUp() override {
    ASSERT_TRUE(profile_manager_.SetUp());
    profile_ = profile_manager_.CreateTestingProfile("test_profile");

    auto browser_provisioning_service = std::make_unique<
        testing::StrictMock<MockCertificateProvisioningService>>();
    browser_provisioning_service_ = browser_provisioning_service.get();
    TestingBrowserProcess::GetGlobal()
        ->browser_policy_connector()
        ->chrome_browser_cloud_management_controller()
        ->SetCertificateProvisioningServiceForTesting(
            std::move(browser_provisioning_service));
  }

  void TearDown() override {
    browser_provisioning_service_ = nullptr;
    TestingBrowserProcess::GetGlobal()
        ->browser_policy_connector()
        ->chrome_browser_cloud_management_controller()
        ->SetCertificateProvisioningServiceForTesting(nullptr);
  }

 protected:
  // Creates a primary off-the-record profile in Enterprise Isolated Mode.
  // Callers must have a `ScopedIsolatedModeOverrideForTesting` in scope.
  Profile* CreateIsolatedModeProfile() {
    TestingProfile* isolated_parent =
        profile_manager_.CreateTestingProfile("isolated_mode_parent");
    EXPECT_TRUE(isolated_parent);
    if (!isolated_parent) {
      return nullptr;
    }
    Profile* isolated_profile =
        isolated_parent->GetPrimaryOTRProfile(/*create_if_needed=*/true);
    EXPECT_TRUE(isolated_profile);
    if (!isolated_profile) {
      return nullptr;
    }
    EXPECT_TRUE(isolated_profile->IsEnterpriseIsolatedModeProfile());
    return isolated_profile->IsEnterpriseIsolatedModeProfile()
               ? isolated_profile
               : nullptr;
  }

  content::BrowserTaskEnvironment task_environment_;
  TestingProfileManager profile_manager_{TestingBrowserProcess::GetGlobal()};
  raw_ptr<TestingProfile> profile_ = nullptr;
  raw_ptr<MockCertificateProvisioningService> browser_provisioning_service_ =
      nullptr;
};

TEST_F(CertUtilsTest,
       GetBrowserCertificateProvisioningServiceForProfile_NullProfile) {
  EXPECT_EQ(nullptr,
            GetBrowserCertificateProvisioningServiceForProfile(nullptr));
}

TEST_F(CertUtilsTest,
       GetBrowserCertificateProvisioningServiceForProfile_RegularProfile) {
  EXPECT_EQ(profile_, CreateClientCertProfileSelections().ApplyProfileSelection(
                          profile_));
  EXPECT_EQ(browser_provisioning_service_,
            GetBrowserCertificateProvisioningServiceForProfile(profile_));
}

TEST_F(
    CertUtilsTest,
    GetBrowserCertificateProvisioningServiceForProfile_IncognitoDisabledByDefault) {
  Profile* incognito_profile =
      profile_->GetPrimaryOTRProfile(/*create_if_needed=*/true);
  ASSERT_TRUE(incognito_profile);
  ASSERT_TRUE(incognito_profile->IsIncognitoProfile());

  EXPECT_EQ(nullptr, CreateClientCertProfileSelections().ApplyProfileSelection(
                         incognito_profile));
  EXPECT_EQ(nullptr, GetBrowserCertificateProvisioningServiceForProfile(
                         incognito_profile));
}

TEST_F(
    CertUtilsTest,
    GetBrowserCertificateProvisioningServiceForProfile_GuestDisabledByDefault) {
  TestingProfile* guest_parent = profile_manager_.CreateGuestProfile();
  ASSERT_TRUE(guest_parent);
  Profile* guest_otr_profile =
      guest_parent->GetPrimaryOTRProfile(/*create_if_needed=*/true);
  ASSERT_TRUE(guest_otr_profile);
  ASSERT_TRUE(guest_otr_profile->IsGuestSession());
  ASSERT_TRUE(guest_otr_profile->IsOffTheRecord());

  EXPECT_EQ(nullptr, CreateClientCertProfileSelections().ApplyProfileSelection(
                         guest_parent));
  EXPECT_EQ(nullptr, CreateClientCertProfileSelections().ApplyProfileSelection(
                         guest_otr_profile));
  EXPECT_EQ(nullptr,
            GetBrowserCertificateProvisioningServiceForProfile(guest_parent));
  EXPECT_EQ(nullptr, GetBrowserCertificateProvisioningServiceForProfile(
                         guest_otr_profile));
}

#if !BUILDFLAG(IS_ANDROID)
TEST_F(
    CertUtilsTest,
    GetBrowserCertificateProvisioningServiceForProfile_SystemDisabledByDefault) {
  TestingProfile* system_parent = profile_manager_.CreateSystemProfile();
  ASSERT_TRUE(system_parent);
  Profile* system_otr_profile =
      system_parent->GetPrimaryOTRProfile(/*create_if_needed=*/true);
  ASSERT_TRUE(system_otr_profile);
  ASSERT_TRUE(system_otr_profile->IsSystemProfile());

  EXPECT_EQ(nullptr, CreateClientCertProfileSelections().ApplyProfileSelection(
                         system_parent));
  EXPECT_EQ(nullptr, CreateClientCertProfileSelections().ApplyProfileSelection(
                         system_otr_profile));
  EXPECT_EQ(nullptr,
            GetBrowserCertificateProvisioningServiceForProfile(system_parent));
  EXPECT_EQ(nullptr, GetBrowserCertificateProvisioningServiceForProfile(
                         system_otr_profile));
}
#endif  // !BUILDFLAG(IS_ANDROID)

TEST_F(
    CertUtilsTest,
    GetBrowserCertificateProvisioningServiceForProfile_IncognitoAllowedWhenFeatureDisabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(
      features::kDisableBrowserClientCertificatesInIncognito);

  Profile* incognito_profile =
      profile_->GetPrimaryOTRProfile(/*create_if_needed=*/true);
  ASSERT_TRUE(incognito_profile);
  ASSERT_TRUE(incognito_profile->IsIncognitoProfile());

  EXPECT_EQ(
      browser_provisioning_service_,
      GetBrowserCertificateProvisioningServiceForProfile(incognito_profile));
}

TEST_F(CertUtilsTest,
       CreateClientCertProfileSelections_IsolatedModeMilestone2) {
  enterprise_isolated_mode::ScopedIsolatedModeOverrideForTesting
      scoped_isolated_mode;
  Profile* isolated_profile = CreateIsolatedModeProfile();
  ASSERT_TRUE(isolated_profile);

  {
    base::test::ScopedFeatureList scoped_feature_list;
    scoped_feature_list.InitAndDisableFeature(
        enterprise_isolated_mode::kEnterpriseIsolatedModeMilestone2);
    EXPECT_EQ(nullptr,
              CreateClientCertProfileSelections().ApplyProfileSelection(
                  isolated_profile));
  }

  {
    base::test::ScopedFeatureList scoped_feature_list;
    scoped_feature_list.InitAndEnableFeature(
        enterprise_isolated_mode::kEnterpriseIsolatedModeMilestone2);
    EXPECT_EQ(isolated_profile->GetOriginalProfile(),
              CreateClientCertProfileSelections().ApplyProfileSelection(
                  isolated_profile));
  }
}

TEST_F(
    CertUtilsTest,
    GetBrowserCertificateProvisioningServiceForProfile_IsolatedModeMilestone2Disabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(
      enterprise_isolated_mode::kEnterpriseIsolatedModeMilestone2);
  enterprise_isolated_mode::ScopedIsolatedModeOverrideForTesting
      scoped_isolated_mode;

  Profile* isolated_profile = CreateIsolatedModeProfile();
  ASSERT_TRUE(isolated_profile);

  EXPECT_EQ(nullptr, GetBrowserCertificateProvisioningServiceForProfile(
                         isolated_profile));
}

TEST_F(
    CertUtilsTest,
    GetBrowserCertificateProvisioningServiceForProfile_IncognitoDisallowedWhenMilestone2Enabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(
      enterprise_isolated_mode::kEnterpriseIsolatedModeMilestone2);

  Profile* incognito_profile =
      profile_->GetPrimaryOTRProfile(/*create_if_needed=*/true);
  ASSERT_TRUE(incognito_profile);
  ASSERT_TRUE(incognito_profile->IsIncognitoProfile());

  EXPECT_EQ(nullptr, GetBrowserCertificateProvisioningServiceForProfile(
                         incognito_profile));
}

TEST_F(
    CertUtilsTest,
    GetBrowserCertificateProvisioningServiceForProfile_IsolatedModeMilestone2Enabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(
      enterprise_isolated_mode::kEnterpriseIsolatedModeMilestone2);
  enterprise_isolated_mode::ScopedIsolatedModeOverrideForTesting
      scoped_isolated_mode;

  Profile* isolated_profile = CreateIsolatedModeProfile();
  ASSERT_TRUE(isolated_profile);

  EXPECT_EQ(
      browser_provisioning_service_,
      GetBrowserCertificateProvisioningServiceForProfile(isolated_profile));
}

}  // namespace client_certificates
