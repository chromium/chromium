// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/metrics/model/ios_supervised_user_session_metrics_provider.h"

#import <memory>
#import <utility>

#import "base/functional/bind.h"
#import "base/memory/raw_ptr.h"
#import "base/test/metrics/histogram_tester.h"
#import "base/test/scoped_feature_list.h"
#import "components/metrics/metrics_features.h"
#import "components/signin/public/base/consent_level.h"
#import "components/signin/public/base/signin_metrics.h"
#import "components/signin/public/identity_manager/account_capabilities_test_mutator.h"
#import "components/signin/public/identity_manager/account_info.h"
#import "components/signin/public/identity_manager/identity_manager.h"
#import "components/signin/public/identity_manager/identity_test_utils.h"
#import "components/signin/public/identity_manager/tribool.h"
#import "components/supervised_user/core/common/supervised_user_constants.h"
#import "ios/chrome/browser/shared/model/application_context/application_context.h"
#import "ios/chrome/browser/shared/model/profile/profile_ios.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_manager_ios.h"
#import "ios/chrome/browser/signin/model/authentication_service.h"
#import "ios/chrome/browser/signin/model/authentication_service_factory.h"
#import "ios/chrome/browser/signin/model/fake_system_identity.h"
#import "ios/chrome/browser/signin/model/fake_system_identity_manager.h"
#import "ios/chrome/browser/signin/model/identity_manager_factory.h"
#import "ios/chrome/browser/signin/model/signin_test_util.h"
#import "ios/chrome/browser/signin/model/system_identity.h"
#import "ios/chrome/browser/supervised_user/model/child_account_service_factory.h"
#import "ios/chrome/browser/sync/model/sync_service_factory.h"
#import "ios/chrome/browser/sync/model/test_sync_service_utils.h"
#import "ios/chrome/test/ios_chrome_scoped_testing_local_state.h"
#import "ios/web/public/test/web_task_environment.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"
#import "third_party/metrics_proto/chrome_user_metrics_extension.pb.h"

namespace {

class IOSSupervisedUserSessionMetricsProviderTest : public PlatformTest {
 protected:
  IOSSupervisedUserSessionMetricsProviderTest() {
    personal_profile_ =
        profile_manager_.AddProfileWithBuilder(CreateProfileBuilder());
  }

  IOSSupervisedUserSessionMetricsProvider* metrics_provider() {
    return &metrics_provider_;
  }

  void ProvideCurrentSessionData() {
    metrics::ChromeUserMetricsExtension uma_proto;
    metrics_provider_.ProvideCurrentSessionData(&uma_proto);
  }

  void SignIn(ProfileIOS* profile,
              id<SystemIdentity> identity,
              bool is_subject_to_parental_controls) {
    FakeSystemIdentityManager* system_identity_manager =
        FakeSystemIdentityManager::FromSystemIdentityManager(
            GetApplicationContext()->GetSystemIdentityManager());
    if (!system_identity_manager->ContainsIdentity(identity)) {
      system_identity_manager->AddIdentity(identity);
    }
    AuthenticationServiceFactory::GetForProfile(profile)->SignIn(
        identity, signin_metrics::AccessPoint::kStartPage);
    SetParentalControlsForPrimaryAccount(profile,
                                         is_subject_to_parental_controls);
  }

  void SetParentalControlsForPrimaryAccount(
      ProfileIOS* profile,
      bool is_subject_to_parental_controls) {
    CHECK(ChildAccountServiceFactory::GetForProfile(profile));

    signin::IdentityManager* identity_manager =
        IdentityManagerFactory::GetForProfile(profile);
    AccountInfo account = identity_manager->FindExtendedAccountInfo(
        identity_manager->GetPrimaryAccountInfo(signin::ConsentLevel::kSignin));
    AccountCapabilitiesTestMutator mutator(&account);
    mutator.set_is_subject_to_parental_controls(
        is_subject_to_parental_controls);
    account = AccountInfo::Builder(account)
                  .SetIsChildAccount(
                      signin::TriboolFromBool(is_subject_to_parental_controls))
                  .Build();
    signin::UpdateAccountInfoForAccount(identity_manager, account);
  }

  TestProfileIOS* AddManagedTestProfile(id<SystemIdentity> managed_identity,
                                        bool is_subject_to_parental_controls) {
    TestProfileIOS* profile =
        AddManagedTestProfileWithBuilder(managed_identity);
    SetParentalControlsForPrimaryAccount(profile,
                                         is_subject_to_parental_controls);
    return profile;
  }

  TestProfileIOS* AddManagedTestProfileWithUnknownCapabilities(
      id<SystemIdentity> managed_identity) {
    FakeSystemIdentityManager::FromSystemIdentityManager(
        GetApplicationContext()->GetSystemIdentityManager())
        ->AddIdentityWithUnknownCapabilities(managed_identity);
    return AddManagedTestProfileWithBuilder(managed_identity);
  }

  ProfileIOS* personal_profile() { return personal_profile_.get(); }

 private:
  TestProfileIOS* AddManagedTestProfileWithBuilder(
      id<SystemIdentity> managed_identity) {
    TestProfileIOS::Builder builder;
    builder.AddTestingFactory(ChildAccountServiceFactory::GetInstance(),
                              ChildAccountServiceFactory::GetDefaultFactory());
    return AddManagedProfileWithBuilder(profile_manager_, managed_identity,
                                        std::move(builder));
  }
  TestProfileIOS::Builder CreateProfileBuilder() {
    TestProfileIOS::Builder builder;
    builder.AddTestingFactory(
        AuthenticationServiceFactory::GetInstance(),
        AuthenticationServiceFactory::GetDefaultFactory());
    builder.AddTestingFactory(ChildAccountServiceFactory::GetInstance(),
                              ChildAccountServiceFactory::GetDefaultFactory());
    builder.AddTestingFactory(SyncServiceFactory::GetInstance(),
                              base::BindOnce(&CreateTestSyncService));
    return builder;
  }

  web::WebTaskEnvironment task_environment_;
  IOSChromeScopedTestingLocalState scoped_testing_local_state_;
  TestProfileManagerIOS profile_manager_;
  raw_ptr<ProfileIOS> personal_profile_ = nullptr;
  IOSSupervisedUserSessionMetricsProvider metrics_provider_;
};

// Verifies that a signed-in profile with unknown capabilities does not emit on
// log open and retries when closing the log once capabilities resolve.
TEST_F(IOSSupervisedUserSessionMetricsProviderTest,
       RetriesOnCloseWhenCapabilitiesUnknownAtLogOpen) {
  FakeSystemIdentity* identity = [FakeSystemIdentity fakeIdentity1];
  FakeSystemIdentityManager::FromSystemIdentityManager(
      GetApplicationContext()->GetSystemIdentityManager())
      ->AddIdentityWithUnknownCapabilities(identity);
  AuthenticationServiceFactory::GetForProfile(personal_profile())
      ->SignIn(identity, signin_metrics::AccessPoint::kStartPage);

  {
    base::HistogramTester histogram_tester;
    metrics_provider()->OnDidCreateMetricsLog();
    histogram_tester.ExpectTotalCount(
        supervised_user::kSupervisedByAccountHistogramName, 0);

    SetParentalControlsForPrimaryAccount(
        personal_profile(),
        /*is_subject_to_parental_controls=*/true);
    ProvideCurrentSessionData();
    histogram_tester.ExpectUniqueSample(
        supervised_user::kSupervisedByAccountHistogramName,
        supervised_user::AccountSupervisionState::kSupervised, 1);
  }

  base::HistogramTester histogram_tester;
  metrics_provider()->OnDidCreateMetricsLog();
  histogram_tester.ExpectUniqueSample(
      supervised_user::kSupervisedByAccountHistogramName,
      supervised_user::AccountSupervisionState::kSupervised, 1);
  ProvideCurrentSessionData();
  histogram_tester.ExpectUniqueSample(
      supervised_user::kSupervisedByAccountHistogramName,
      supervised_user::AccountSupervisionState::kSupervised, 1);
}

// Verifies that signed-out and adult profiles log kUnsupervised to the base
// account histogram without emitting a per-profile suffix, even when
// kPerProfileMetrics is enabled.
TEST_F(IOSSupervisedUserSessionMetricsProviderTest,
       SignedOutAndAdultProfilesLoggedAsUnsupervisedWithoutProfileSuffix) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(
      metrics::features::kPerProfileMetrics);

  {
    base::HistogramTester histogram_tester;
    metrics_provider()->OnDidCreateMetricsLog();
    ProvideCurrentSessionData();
    histogram_tester.ExpectUniqueSample(
        supervised_user::kSupervisedByAccountHistogramName,
        supervised_user::AccountSupervisionState::kUnsupervised, 1);
    histogram_tester.ExpectTotalCount(
        "SupervisedUsers.SupervisedByAccount.Profile0", 0);
  }

  SignIn(personal_profile(), [FakeSystemIdentity fakeIdentity1],
         /*is_subject_to_parental_controls=*/false);
  base::HistogramTester histogram_tester;
  metrics_provider()->OnDidCreateMetricsLog();
  ProvideCurrentSessionData();
  histogram_tester.ExpectUniqueSample(
      supervised_user::kSupervisedByAccountHistogramName,
      supervised_user::AccountSupervisionState::kUnsupervised, 1);
}

// Verifies that a profile signed in with parental controls logs kSupervised.
TEST_F(IOSSupervisedUserSessionMetricsProviderTest,
       SupervisedProfileLoggedAsSupervised) {
  SignIn(personal_profile(), [FakeSystemIdentity fakeIdentity1],
         /*is_subject_to_parental_controls=*/true);

  base::HistogramTester histogram_tester;
  metrics_provider()->OnDidCreateMetricsLog();
  ProvideCurrentSessionData();
  histogram_tester.ExpectUniqueSample(
      supervised_user::kSupervisedByAccountHistogramName,
      supervised_user::AccountSupervisionState::kSupervised, 1);
}

// Verifies that subsequent logs reflect sign-out state changes.
TEST_F(IOSSupervisedUserSessionMetricsProviderTest,
       SnapshotsMultipleLoadedProfilesPerLog) {
  SignIn(personal_profile(), [FakeSystemIdentity fakeIdentity1],
         /*is_subject_to_parental_controls=*/true);
  FakeSystemIdentity* managed_identity =
      [FakeSystemIdentity fakeManagedIdentity];
  AddManagedTestProfile(managed_identity,
                        /*is_subject_to_parental_controls=*/false);

  {
    base::HistogramTester histogram_tester;
    metrics_provider()->OnDidCreateMetricsLog();
    ProvideCurrentSessionData();
    histogram_tester.ExpectBucketCount(
        supervised_user::kSupervisedByAccountHistogramName,
        supervised_user::AccountSupervisionState::kSupervised, 1);
    histogram_tester.ExpectBucketCount(
        supervised_user::kSupervisedByAccountHistogramName,
        supervised_user::AccountSupervisionState::kUnsupervised, 1);
  }

  // Signing out of the supervised personal profile is reflected on the next
  // log open.
  AuthenticationServiceFactory::GetForProfile(personal_profile())
      ->SignOut(signin_metrics::ProfileSignout::kTest);
  base::HistogramTester histogram_tester;
  metrics_provider()->OnDidCreateMetricsLog();
  ProvideCurrentSessionData();
  histogram_tester.ExpectUniqueSample(
      supervised_user::kSupervisedByAccountHistogramName,
      supervised_user::AccountSupervisionState::kUnsupervised, 2);
}

// Verifies that device supervision emits at current-session log close on iOS.
TEST_F(IOSSupervisedUserSessionMetricsProviderTest,
       EmitsDeviceSupervisionAtLogClose) {
  base::HistogramTester histogram_tester;
  ProvideCurrentSessionData();
  histogram_tester.ExpectUniqueSample(
      supervised_user::kSupervisedByDeviceHistogramName, false, 1);
}

// Verifies that a late-resolving profile emits on log close without
// double-emitting an already-recorded profile from the same log.
TEST_F(IOSSupervisedUserSessionMetricsProviderTest,
       EmitsLateResolvingProfileWithoutDoubleEmittingReadyProfile) {
  TestProfileIOS* late_profile = AddManagedTestProfileWithUnknownCapabilities(
      [FakeSystemIdentity fakeManagedIdentity]);

  {
    base::HistogramTester histogram_tester;
    metrics_provider()->OnDidCreateMetricsLog();
    histogram_tester.ExpectUniqueSample(
        supervised_user::kSupervisedByAccountHistogramName,
        supervised_user::AccountSupervisionState::kUnsupervised, 1);

    SetParentalControlsForPrimaryAccount(
        late_profile, /*is_subject_to_parental_controls=*/true);
    ProvideCurrentSessionData();
    histogram_tester.ExpectBucketCount(
        supervised_user::kSupervisedByAccountHistogramName,
        supervised_user::AccountSupervisionState::kUnsupervised, 1);
    histogram_tester.ExpectBucketCount(
        supervised_user::kSupervisedByAccountHistogramName,
        supervised_user::AccountSupervisionState::kSupervised, 1);
    histogram_tester.ExpectTotalCount(
        supervised_user::kSupervisedByAccountHistogramName, 2);
    histogram_tester.ExpectUniqueSample(
        supervised_user::kSupervisedByDeviceHistogramName, false, 1);
  }

  base::HistogramTester histogram_tester;
  metrics_provider()->OnDidCreateMetricsLog();
  ProvideCurrentSessionData();
  histogram_tester.ExpectBucketCount(
      supervised_user::kSupervisedByAccountHistogramName,
      supervised_user::AccountSupervisionState::kUnsupervised, 1);
  histogram_tester.ExpectBucketCount(
      supervised_user::kSupervisedByAccountHistogramName,
      supervised_user::AccountSupervisionState::kSupervised, 1);
  histogram_tester.ExpectTotalCount(
      supervised_user::kSupervisedByAccountHistogramName, 2);
  histogram_tester.ExpectUniqueSample(
      supervised_user::kSupervisedByDeviceHistogramName, false, 1);
}

// Verifies that a profile loaded mid-log emits on log close without
// double-emitting profiles already recorded when the log opened.
TEST_F(IOSSupervisedUserSessionMetricsProviderTest,
       EmitsMidLogLoadedProfileWithoutDoubleEmittingReadyProfile) {
  SignIn(personal_profile(), [FakeSystemIdentity fakeIdentity1],
         /*is_subject_to_parental_controls=*/true);

  base::HistogramTester histogram_tester;
  metrics_provider()->OnDidCreateMetricsLog();
  histogram_tester.ExpectUniqueSample(
      supervised_user::kSupervisedByAccountHistogramName,
      supervised_user::AccountSupervisionState::kSupervised, 1);

  AddManagedTestProfile([FakeSystemIdentity fakeManagedIdentity],
                        /*is_subject_to_parental_controls=*/false);
  ProvideCurrentSessionData();
  histogram_tester.ExpectBucketCount(
      supervised_user::kSupervisedByAccountHistogramName,
      supervised_user::AccountSupervisionState::kSupervised, 1);
  histogram_tester.ExpectBucketCount(
      supervised_user::kSupervisedByAccountHistogramName,
      supervised_user::AccountSupervisionState::kUnsupervised, 1);
  histogram_tester.ExpectTotalCount(
      supervised_user::kSupervisedByAccountHistogramName, 2);
  histogram_tester.ExpectUniqueSample(
      supervised_user::kSupervisedByDeviceHistogramName, false, 1);
}

}  // namespace
