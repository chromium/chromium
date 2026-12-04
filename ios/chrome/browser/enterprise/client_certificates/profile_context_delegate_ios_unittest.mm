// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/enterprise/client_certificates/profile_context_delegate_ios.h"

#import <Foundation/Foundation.h>

#import <string>

#import "base/memory/scoped_refptr.h"
#import "base/test/metrics/histogram_tester.h"
#import "base/test/scoped_feature_list.h"
#import "base/time/time.h"
#import "base/values.h"
#import "components/device_signals/core/browser/mock_user_permission_service.h"
#import "components/device_signals/core/browser/user_permission_service.h"
#import "components/enterprise/browser/identifiers/profile_id_service.h"
#import "components/enterprise/client_certificates/core/constants.h"
#import "components/enterprise/client_certificates/core/features.h"
#import "components/enterprise/client_certificates/core/metrics_util.h"
#import "components/enterprise/client_certificates/core/prefs.h"
#import "components/policy/core/common/cloud/cloud_policy_util.h"
#import "components/policy/core/common/policy_loader_ios_constants.h"
#import "components/prefs/testing_pref_service.h"
#import "net/cert/x509_certificate.h"
#import "net/test/cert_builder.h"
#import "testing/gmock/include/gmock/gmock.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"

namespace client_certificates {

namespace {

constexpr char kFakeProfileId[] = "fake-ios-profile-id";

void SetManagedAppConfiguration(NSDictionary* app_config) {
  [[NSUserDefaults standardUserDefaults]
      setObject:app_config
         forKey:kPolicyLoaderIOSConfigurationKey];
}

void ClearManagedAppConfiguration() {
  [[NSUserDefaults standardUserDefaults]
      removeObjectForKey:kPolicyLoaderIOSConfigurationKey];
}

scoped_refptr<net::X509Certificate> CreateCert(const std::string& common_name,
                                               base::Time not_before,
                                               base::Time not_after) {
  auto [leaf, root] = net::CertBuilder::CreateSimpleChain2();
  leaf->SetSubjectCommonName(common_name);
  leaf->SetValidity(not_before, not_after);
  return leaf->GetX509Certificate();
}

}  // namespace

class ProfileContextDelegateIOSTest : public PlatformTest {
 protected:
  void SetUp() override {
    PlatformTest::SetUp();
    ClearManagedAppConfiguration();
    RegisterProfilePrefs(profile_prefs_.registry());
    ON_CALL(mock_user_permission_service_, CanCollectUserScopedSignals())
        .WillByDefault(
            testing::Return(device_signals::UserPermission::kGranted));
  }

  void TearDown() override {
    // `NSUserDefaults` persists across tests in the same process, so clean up.
    ClearManagedAppConfiguration();
    PlatformTest::TearDown();
  }

  ProfileContextDelegateIOS CreateDelegate() {
    return ProfileContextDelegateIOS(&profile_prefs_, &profile_id_service_,
                                     &mock_user_permission_service_);
  }

  base::test::ScopedFeatureList scoped_feature_list_{
      features::kClientCertCommonNameAttribute};
  TestingPrefServiceSimple profile_prefs_;
  enterprise::ProfileIdService profile_id_service_{kFakeProfileId};
  testing::NiceMock<device_signals::MockUserPermissionService>
      mock_user_permission_service_;
};

TEST_F(ProfileContextDelegateIOSTest, GetExpectedCommonName_DefaultUnset) {
  base::HistogramTester histogram_tester;
  EXPECT_CALL(mock_user_permission_service_, CanCollectUserScopedSignals())
      .Times(0);
  EXPECT_EQ(kFakeProfileId, CreateDelegate().GetExpectedCommonName());
  histogram_tester.ExpectTotalCount(
      "Enterprise.ClientCertificate.Profile.ComputerNamePermission", 0);
}

TEST_F(ProfileContextDelegateIOSTest, GetExpectedCommonName_DefaultIdentifier) {
  base::HistogramTester histogram_tester;
  EXPECT_CALL(mock_user_permission_service_, CanCollectUserScopedSignals())
      .Times(0);
  profile_prefs_.SetDict(
      prefs::kManagedClientCertificateForUserConfigPrefs,
      base::DictValue().Set(kCommonNameSourceKey, kCommonNameSourceProfileId));
  EXPECT_EQ(kFakeProfileId, CreateDelegate().GetExpectedCommonName());
  histogram_tester.ExpectTotalCount(
      "Enterprise.ClientCertificate.Profile.ComputerNamePermission", 0);
}

TEST_F(ProfileContextDelegateIOSTest, GetExpectedCommonName_ComputerName) {
  base::HistogramTester histogram_tester;
  profile_prefs_.SetDict(prefs::kManagedClientCertificateForUserConfigPrefs,
                         base::DictValue().Set(kCommonNameSourceKey,
                                               kCommonNameSourceComputerName));
  ProfileContextDelegateIOS delegate = CreateDelegate();
  delegate.SetComputerNameForTesting("  Work iPad 01  ");
  EXPECT_EQ("Work iPad 01", delegate.GetExpectedCommonName());
  // Repeated checks within the same profile session should not record again.
  EXPECT_EQ("Work iPad 01", delegate.GetExpectedCommonName());
  histogram_tester.ExpectUniqueSample(
      "Enterprise.ClientCertificate.Profile.ComputerNamePermission",
      device_signals::UserPermission::kGranted, 1);
}

TEST_F(ProfileContextDelegateIOSTest,
       GetExpectedCommonName_ManagedAppConfigDeviceName) {
  base::HistogramTester histogram_tester;
  SetManagedAppConfiguration(
      @{kPolicyLoaderIOSDeviceNameKey : @"  Work iPad 01  "});
  profile_prefs_.SetDict(prefs::kManagedClientCertificateForUserConfigPrefs,
                         base::DictValue().Set(kCommonNameSourceKey,
                                               kCommonNameSourceComputerName));
  EXPECT_EQ("Work iPad 01", CreateDelegate().GetExpectedCommonName());
  histogram_tester.ExpectUniqueSample(
      "Enterprise.ClientCertificate.Profile.ComputerNamePermission",
      device_signals::UserPermission::kGranted, 1);
}

TEST_F(
    ProfileContextDelegateIOSTest,
    GetExpectedCommonName_ManagedAppConfigDeviceNameIgnoresReportMachineNameFlag) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(policy::kIOSReportMachineName);

  SetManagedAppConfiguration(
      @{kPolicyLoaderIOSDeviceNameKey : @"  Work iPad 01  "});
  profile_prefs_.SetDict(prefs::kManagedClientCertificateForUserConfigPrefs,
                         base::DictValue().Set(kCommonNameSourceKey,
                                               kCommonNameSourceComputerName));
  EXPECT_EQ("Work iPad 01", CreateDelegate().GetExpectedCommonName());
}

TEST_F(ProfileContextDelegateIOSTest,
       GetExpectedCommonName_NoManagedAppConfigDeviceNameFallsBackToProfileId) {
  profile_prefs_.SetDict(prefs::kManagedClientCertificateForUserConfigPrefs,
                         base::DictValue().Set(kCommonNameSourceKey,
                                               kCommonNameSourceComputerName));
  EXPECT_EQ(kFakeProfileId, CreateDelegate().GetExpectedCommonName());
}

TEST_F(ProfileContextDelegateIOSTest,
       GetExpectedCommonName_ComputerNameEmptyFallbackToProfileId) {
  profile_prefs_.SetDict(prefs::kManagedClientCertificateForUserConfigPrefs,
                         base::DictValue().Set(kCommonNameSourceKey,
                                               kCommonNameSourceComputerName));
  ProfileContextDelegateIOS delegate = CreateDelegate();
  delegate.SetComputerNameForTesting("   \t\r\n   ");
  EXPECT_EQ(kFakeProfileId, delegate.GetExpectedCommonName());
}

TEST_F(ProfileContextDelegateIOSTest,
       GetExpectedCommonName_ComputerNameWithoutPermissionFallbackToProfileId) {
  base::HistogramTester histogram_tester;
  ON_CALL(mock_user_permission_service_, CanCollectUserScopedSignals())
      .WillByDefault(
          testing::Return(device_signals::UserPermission::kMissingConsent));
  profile_prefs_.SetDict(prefs::kManagedClientCertificateForUserConfigPrefs,
                         base::DictValue().Set(kCommonNameSourceKey,
                                               kCommonNameSourceComputerName));
  ProfileContextDelegateIOS delegate = CreateDelegate();
  delegate.SetComputerNameForTesting("Work iPad 01");
  EXPECT_EQ(kFakeProfileId, delegate.GetExpectedCommonName());
  // Repeated checks within the same profile session should not record again.
  EXPECT_EQ(kFakeProfileId, delegate.GetExpectedCommonName());
  histogram_tester.ExpectUniqueSample(
      "Enterprise.ClientCertificate.Profile.ComputerNamePermission",
      device_signals::UserPermission::kMissingConsent, 1);
  histogram_tester.ExpectTotalCount(
      "Enterprise.ClientCertificate.CommonNameSanitization", 0);
}

TEST_F(
    ProfileContextDelegateIOSTest,
    GetExpectedCommonName_ComputerNameNullPermissionServiceFallbackToProfileId) {
  base::HistogramTester histogram_tester;
  profile_prefs_.SetDict(prefs::kManagedClientCertificateForUserConfigPrefs,
                         base::DictValue().Set(kCommonNameSourceKey,
                                               kCommonNameSourceComputerName));
  ProfileContextDelegateIOS delegate(&profile_prefs_, &profile_id_service_,
                                     /*user_permission_service=*/nullptr);
  delegate.SetComputerNameForTesting("Work iPad 01");
  EXPECT_EQ(kFakeProfileId, delegate.GetExpectedCommonName());
  EXPECT_EQ(kFakeProfileId, delegate.GetExpectedCommonName());
  histogram_tester.ExpectTotalCount(
      "Enterprise.ClientCertificate.Profile.ComputerNamePermission", 0);
  histogram_tester.ExpectTotalCount(
      "Enterprise.ClientCertificate.CommonNameSanitization", 0);
}

TEST_F(ProfileContextDelegateIOSTest,
       GetExpectedCommonName_FeatureDisabledIgnoresComputerNamePolicy) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(
      features::kClientCertCommonNameAttribute);

  base::HistogramTester histogram_tester;
  EXPECT_CALL(mock_user_permission_service_, CanCollectUserScopedSignals())
      .Times(0);
  profile_prefs_.SetDict(prefs::kManagedClientCertificateForUserConfigPrefs,
                         base::DictValue().Set(kCommonNameSourceKey,
                                               kCommonNameSourceComputerName));
  ProfileContextDelegateIOS delegate = CreateDelegate();
  delegate.SetComputerNameForTesting("Work iPad 01");
  EXPECT_EQ(kFakeProfileId, delegate.GetExpectedCommonName());
  histogram_tester.ExpectTotalCount(
      "Enterprise.ClientCertificate.Profile.ComputerNamePermission", 0);
}

TEST_F(ProfileContextDelegateIOSTest,
       ShouldCertificateBeRenewed_MatchingProfileId) {
  base::HistogramTester histogram_tester;
  ProfileContextDelegateIOS delegate = CreateDelegate();
  scoped_refptr<net::X509Certificate> cert =
      CreateCert(kFakeProfileId, base::Time::Now() - base::Days(1),
                 base::Time::Now() + base::Days(30));
  EXPECT_FALSE(delegate.ShouldCertificateBeRenewed(
      *cert, delegate.GetExpectedCommonName()));
  histogram_tester.ExpectUniqueSample(
      "Enterprise.ClientCertificate.Profile.CertificateValidation.Result",
      CertificateValidationResult::kValid, 1);
}

TEST_F(ProfileContextDelegateIOSTest,
       ShouldCertificateBeRenewed_MatchingDeviceName) {
  constexpr char kTestDeviceName[] = "Work iPad 01";
  profile_prefs_.SetDict(prefs::kManagedClientCertificateForUserConfigPrefs,
                         base::DictValue().Set(kCommonNameSourceKey,
                                               kCommonNameSourceComputerName));
  ProfileContextDelegateIOS delegate = CreateDelegate();
  delegate.SetComputerNameForTesting(kTestDeviceName);

  base::HistogramTester histogram_tester;
  scoped_refptr<net::X509Certificate> cert =
      CreateCert(kTestDeviceName, base::Time::Now() - base::Days(1),
                 base::Time::Now() + base::Days(30));
  EXPECT_FALSE(delegate.ShouldCertificateBeRenewed(
      *cert, delegate.GetExpectedCommonName()));
  histogram_tester.ExpectUniqueSample(
      "Enterprise.ClientCertificate.Profile.CertificateValidation.Result",
      CertificateValidationResult::kValid, 1);
}

TEST_F(ProfileContextDelegateIOSTest,
       ShouldCertificateBeRenewed_DeviceNameRejectedWhenPermissionMissing) {
  constexpr char kTestDeviceName[] = "Work iPad 01";
  ON_CALL(mock_user_permission_service_, CanCollectUserScopedSignals())
      .WillByDefault(
          testing::Return(device_signals::UserPermission::kMissingConsent));
  profile_prefs_.SetDict(prefs::kManagedClientCertificateForUserConfigPrefs,
                         base::DictValue().Set(kCommonNameSourceKey,
                                               kCommonNameSourceComputerName));
  ProfileContextDelegateIOS delegate = CreateDelegate();
  delegate.SetComputerNameForTesting(kTestDeviceName);

  base::HistogramTester histogram_tester;
  scoped_refptr<net::X509Certificate> cert =
      CreateCert(kTestDeviceName, base::Time::Now() - base::Days(1),
                 base::Time::Now() + base::Days(30));
  EXPECT_TRUE(delegate.ShouldCertificateBeRenewed(
      *cert, delegate.GetExpectedCommonName()));
  histogram_tester.ExpectUniqueSample(
      "Enterprise.ClientCertificate.Profile.CertificateValidation.Result",
      CertificateValidationResult::kIdentityMismatch, 1);
}

TEST_F(
    ProfileContextDelegateIOSTest,
    ShouldCertificateBeRenewed_DeviceNameRejectedWhenPolicyIsDefaultIdentifier) {
  constexpr char kTestDeviceName[] = "Work iPad 01";
  profile_prefs_.SetDict(
      prefs::kManagedClientCertificateForUserConfigPrefs,
      base::DictValue().Set(kCommonNameSourceKey, kCommonNameSourceProfileId));
  ProfileContextDelegateIOS delegate = CreateDelegate();
  delegate.SetComputerNameForTesting(kTestDeviceName);

  base::HistogramTester histogram_tester;
  scoped_refptr<net::X509Certificate> cert =
      CreateCert(kTestDeviceName, base::Time::Now() - base::Days(1),
                 base::Time::Now() + base::Days(30));
  EXPECT_TRUE(delegate.ShouldCertificateBeRenewed(
      *cert, delegate.GetExpectedCommonName()));
  histogram_tester.ExpectUniqueSample(
      "Enterprise.ClientCertificate.Profile.CertificateValidation.Result",
      CertificateValidationResult::kIdentityMismatch, 1);
}

TEST_F(ProfileContextDelegateIOSTest, GetIdentityName) {
  EXPECT_EQ(kManagedProfileIdentityName, CreateDelegate().GetIdentityName());
}

TEST_F(ProfileContextDelegateIOSTest, GetTemporaryIdentityName) {
  EXPECT_EQ(kTemporaryManagedProfileIdentityName,
            CreateDelegate().GetTemporaryIdentityName());
}

TEST_F(ProfileContextDelegateIOSTest, GetPolicyPref) {
  EXPECT_EQ(prefs::kProvisionManagedClientCertificateForUserPrefs,
            CreateDelegate().GetPolicyPref());
}

TEST_F(ProfileContextDelegateIOSTest, GetConfigPolicyPref) {
  EXPECT_EQ(prefs::kManagedClientCertificateForUserConfigPrefs,
            CreateDelegate().GetConfigPolicyPref());
}

TEST_F(ProfileContextDelegateIOSTest, GetLoggingContext) {
  EXPECT_EQ("Profile", CreateDelegate().GetLoggingContext());
}

}  // namespace client_certificates
