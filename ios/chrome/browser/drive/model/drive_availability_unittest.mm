// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/drive/model/drive_availability.h"

#import <memory>
#import <utility>

#import "base/functional/bind.h"
#import "base/memory/raw_ptr.h"
#import "base/test/metrics/histogram_tester.h"
#import "base/test/scoped_feature_list.h"
#import "components/prefs/pref_service.h"
#import "components/signin/public/base/signin_metrics.h"
#import "components/signin/public/base/signin_pref_names.h"
#import "ios/chrome/browser/drive/model/test_drive_service.h"
#import "ios/chrome/browser/policy/model/policy_util.h"
#import "ios/chrome/browser/shared/model/application_context/application_context.h"
#import "ios/chrome/browser/shared/model/prefs/pref_names.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_manager_ios.h"
#import "ios/chrome/browser/shared/public/features/features.h"
#import "ios/chrome/browser/signin/model/authentication_service.h"
#import "ios/chrome/browser/signin/model/authentication_service_factory.h"
#import "ios/chrome/browser/signin/model/fake_system_identity.h"
#import "ios/chrome/browser/signin/model/fake_system_identity_manager.h"
#import "ios/chrome/browser/signin/model/identity_manager_factory.h"
#import "ios/chrome/browser/sync/model/sync_service_factory.h"
#import "ios/chrome/browser/sync/model/test_sync_service_utils.h"
#import "ios/chrome/test/ios_chrome_scoped_testing_local_state.h"
#import "ios/web/public/test/fakes/fake_web_state.h"
#import "ios/web/public/test/web_task_environment.h"
#import "testing/platform_test.h"

namespace {

// Bucket values matching `FilePickerDriveDisplayed` in drive_availability.mm.
constexpr int kDisplayedBucket = 0;
constexpr int kNotSignedInBucket = 4;
constexpr int kSigninDisabledBucket = 7;

}  // namespace

// Unit tests for `drive::IsChooseFromDriveAvailable`.
class DriveAvailabilityTest : public PlatformTest {
 protected:
  void SetUp() final {
    PlatformTest::SetUp();
    TestProfileIOS::Builder builder;
    builder.AddTestingFactory(
        AuthenticationServiceFactory::GetInstance(),
        AuthenticationServiceFactory::GetDefaultFactory());
    builder.AddTestingFactory(SyncServiceFactory::GetInstance(),
                              base::BindOnce(&CreateTestSyncService));
    profile_ = profile_manager_.AddProfileWithBuilder(std::move(builder));
    web_state_ = std::make_unique<web::FakeWebState>();
  }

  bool IsChooseFromDriveAvailable() {
    return drive::IsChooseFromDriveAvailable(
        web_state_.get(), /*is_incognito=*/false,
        IdentityManagerFactory::GetForProfile(profile_), &drive_service_,
        profile_->GetPrefs(),
        AuthenticationServiceFactory::GetForProfile(profile_));
  }

  void SignIn() {
    FakeSystemIdentity* fake_identity = [FakeSystemIdentity fakeIdentity1];
    FakeSystemIdentityManager* system_identity_manager =
        FakeSystemIdentityManager::FromSystemIdentityManager(
            GetApplicationContext()->GetSystemIdentityManager());
    system_identity_manager->AddIdentity(fake_identity);
    AuthenticationServiceFactory::GetForProfile(profile_)->SignIn(
        fake_identity, signin_metrics::AccessPoint::kStartPage);
  }

  web::WebTaskEnvironment task_environment_;
  IOSChromeScopedTestingLocalState scoped_testing_local_state_;
  TestProfileManagerIOS profile_manager_;
  raw_ptr<TestProfileIOS> profile_ = nullptr;
  drive::TestDriveService drive_service_;
  std::unique_ptr<web::FakeWebState> web_state_;
};

// Tests that Choose from Drive is available when signed out if
// `kIOSChooseFromDriveSignedOut` is enabled and sign-in is allowed.
TEST_F(DriveAvailabilityTest, ChooseFromDriveAvailableWhenSignedOut) {
  base::test::ScopedFeatureList feature_list(kIOSChooseFromDriveSignedOut);
  base::HistogramTester histogram_tester;

  EXPECT_TRUE(IsChooseFromDriveAvailable());
  histogram_tester.ExpectUniqueSample("IOS.FilePicker.Drive.Displayed",
                                      kDisplayedBucket, 1);
}

// Tests that Choose from Drive is unavailable when sign-in is disabled by the
// user, even if `kIOSChooseFromDriveSignedOut` is enabled.
TEST_F(DriveAvailabilityTest, ChooseFromDriveUnavailableWhenSigninDisallowed) {
  base::test::ScopedFeatureList feature_list(kIOSChooseFromDriveSignedOut);
  GetApplicationContext()->GetLocalState()->SetBoolean(
      prefs::kSigninAllowedOnDevice, false);
  base::HistogramTester histogram_tester;

  EXPECT_FALSE(IsChooseFromDriveAvailable());
  histogram_tester.ExpectUniqueSample("IOS.FilePicker.Drive.Displayed",
                                      kSigninDisabledBucket, 1);
}

// Tests that Choose from Drive is unavailable when sign-in is disabled by
// enterprise policy, even if `kIOSChooseFromDriveSignedOut` is enabled.
TEST_F(DriveAvailabilityTest,
       ChooseFromDriveUnavailableWhenSigninDisabledByPolicy) {
  base::test::ScopedFeatureList feature_list(kIOSChooseFromDriveSignedOut);
  GetApplicationContext()->GetLocalState()->SetInteger(
      prefs::kBrowserSigninPolicy,
      static_cast<int>(BrowserSigninMode::kDisabled));
  base::HistogramTester histogram_tester;

  EXPECT_FALSE(IsChooseFromDriveAvailable());
  histogram_tester.ExpectUniqueSample("IOS.FilePicker.Drive.Displayed",
                                      kSigninDisabledBucket, 1);
}

// Tests that Choose from Drive is unavailable when signed out and
// `kIOSChooseFromDriveSignedOut` is disabled, and available once signed in.
TEST_F(DriveAvailabilityTest, ChooseFromDriveRequiresSigninWhenFlagDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(kIOSChooseFromDriveSignedOut);
  base::HistogramTester histogram_tester;

  EXPECT_FALSE(IsChooseFromDriveAvailable());
  histogram_tester.ExpectBucketCount("IOS.FilePicker.Drive.Displayed",
                                     kNotSignedInBucket, 1);

  SignIn();
  EXPECT_TRUE(IsChooseFromDriveAvailable());
  histogram_tester.ExpectBucketCount("IOS.FilePicker.Drive.Displayed",
                                     kDisplayedBucket, 1);
}
