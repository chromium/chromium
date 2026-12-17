// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/permissions/model/permissions_util.h"

#import <memory>
#import <optional>

#import "base/functional/bind.h"
#import "base/memory/raw_ptr.h"
#import "base/memory/scoped_refptr.h"
#import "components/content_settings/core/browser/host_content_settings_map.h"
#import "components/content_settings/core/common/content_settings.h"
#import "components/content_settings/core/common/content_settings_types.h"
#import "components/signin/public/identity_manager/identity_manager.h"
#import "components/supervised_user/core/browser/supervised_user_test_environment.h"
#import "ios/chrome/browser/content_settings/model/host_content_settings_map_factory.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/signin/model/identity_manager_factory.h"
#import "ios/chrome/browser/signin/model/identity_test_environment_browser_state_adaptor.h"
#import "ios/chrome/test/ios_chrome_scoped_testing_local_state.h"
#import "ios/web/public/permissions/permissions.h"
#import "ios/web/public/test/web_task_environment.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"
#import "url/gurl.h"

namespace {

const char kTestURL[] = "https://example.com";

}  // namespace

class PermissionsUtilTest : public PlatformTest {
 protected:
  PermissionsUtilTest() {
    TestProfileIOS::Builder builder;
    builder.AddTestingFactory(
        IdentityManagerFactory::GetInstance(),
        base::BindOnce(&IdentityTestEnvironmentBrowserStateAdaptor::
                           BuildIdentityManagerForTests));
    profile_ = std::move(builder).Build();
    identity_manager_ = IdentityManagerFactory::GetForProfile(profile_.get());
    settings_map_ =
        ios::HostContentSettingsMapFactory::GetForProfile(profile_.get());
  }

  // Signs in an account that is subject to parental controls.
  void SignInSupervisedAccount() {
    supervised_user::SupervisedUserTestEnvironment::EnableSupervisedAccount(
        identity_manager_);
  }

  // Signs in a regular (unsupervised) account.
  void SignInRegularAccount() {
    supervised_user::SupervisedUserTestEnvironment::EnableRegularAccount(
        identity_manager_);
  }

  // Blocks the content setting `type` by default.
  void BlockByDefault(ContentSettingsType type) {
    settings_map_->SetDefaultContentSetting(type, CONTENT_SETTING_BLOCK);
  }

  web::WebTaskEnvironment task_environment_;
  IOSChromeScopedTestingLocalState scoped_testing_local_state_;
  std::unique_ptr<TestProfileIOS> profile_;
  raw_ptr<signin::IdentityManager> identity_manager_;
  scoped_refptr<HostContentSettingsMap> settings_map_;
};

// Tests that camera requests of a supervised user are subject to parental
// controls only when the camera is blocked by default.
TEST_F(PermissionsUtilTest,
       ParentalControlsBlockOnlyCameraWhenCameraBlockedByDefault) {
  SignInSupervisedAccount();
  BlockByDefault(ContentSettingsType::MEDIASTREAM_CAMERA);

  EXPECT_TRUE(IsMicOrCameraAccessSubjectToParentalControls(
      identity_manager_, settings_map_.get(), @[ @(web::PermissionCamera) ]));
  EXPECT_TRUE(IsMicOrCameraAccessSubjectToParentalControls(
      identity_manager_, settings_map_.get(),
      @[ @(web::PermissionCamera), @(web::PermissionMicrophone) ]));
  EXPECT_FALSE(IsMicOrCameraAccessSubjectToParentalControls(
      identity_manager_, settings_map_.get(),
      @[ @(web::PermissionMicrophone) ]));
}

// Tests that microphone requests of a supervised user are subject to parental
// controls only when the microphone is blocked by default.
TEST_F(PermissionsUtilTest,
       ParentalControlsBlockOnlyMicWhenMicBlockedByDefault) {
  SignInSupervisedAccount();
  BlockByDefault(ContentSettingsType::MEDIASTREAM_MIC);

  EXPECT_TRUE(IsMicOrCameraAccessSubjectToParentalControls(
      identity_manager_, settings_map_.get(),
      @[ @(web::PermissionMicrophone) ]));
  EXPECT_TRUE(IsMicOrCameraAccessSubjectToParentalControls(
      identity_manager_, settings_map_.get(),
      @[ @(web::PermissionCamera), @(web::PermissionMicrophone) ]));
  EXPECT_FALSE(IsMicOrCameraAccessSubjectToParentalControls(
      identity_manager_, settings_map_.get(), @[ @(web::PermissionCamera) ]));
}

// Tests that the requests of a supervised user are not subject to parental
// controls when neither the camera nor the microphone is blocked by default.
TEST_F(PermissionsUtilTest,
       ParentalControlsDoNotBlockSupervisedUserWithoutDefaultBlock) {
  SignInSupervisedAccount();

  EXPECT_FALSE(IsMicOrCameraAccessSubjectToParentalControls(
      identity_manager_, settings_map_.get(),
      @[ @(web::PermissionCamera), @(web::PermissionMicrophone) ]));
}

// Tests that the requests of a user who is not supervised are not subject to
// parental controls, even if the camera and the microphone are blocked by
// default.
TEST_F(PermissionsUtilTest,
       ParentalControlsDoNotBlockRegularUserWithDefaultBlock) {
  SignInRegularAccount();
  BlockByDefault(ContentSettingsType::MEDIASTREAM_CAMERA);
  BlockByDefault(ContentSettingsType::MEDIASTREAM_MIC);

  EXPECT_FALSE(IsMicOrCameraAccessSubjectToParentalControls(
      identity_manager_, settings_map_.get(),
      @[ @(web::PermissionCamera), @(web::PermissionMicrophone) ]));
}

// Tests that passing null dependencies to
// `IsMicOrCameraAccessSubjectToParentalControls()` safely returns `false`.
TEST_F(PermissionsUtilTest, NullArgumentsReturnFalse) {
  SignInSupervisedAccount();
  BlockByDefault(ContentSettingsType::MEDIASTREAM_CAMERA);
  BlockByDefault(ContentSettingsType::MEDIASTREAM_MIC);

  EXPECT_FALSE(IsMicOrCameraAccessSubjectToParentalControls(
      /*identity_manager=*/nullptr, settings_map_.get(),
      @[ @(web::PermissionCamera) ]));
  EXPECT_FALSE(IsMicOrCameraAccessSubjectToParentalControls(
      identity_manager_, /*settings_map=*/nullptr,
      @[ @(web::PermissionCamera) ]));
}

// Tests that `DetermineDomainLevelDecision()` returns `std::nullopt` when
// `settings_map` is null or `url` is invalid.
TEST_F(PermissionsUtilTest, NullSettingsMapOrInvalidURLReturnsNullopt) {
  EXPECT_EQ(DetermineDomainLevelDecision(
                /*settings_map=*/nullptr, GURL(kTestURL),
                @[ @(web::PermissionCamera) ]),
            std::nullopt);
  EXPECT_EQ(DetermineDomainLevelDecision(settings_map_.get(), GURL(),
                                         @[ @(web::PermissionCamera) ]),
            std::nullopt);
}

// Tests that an explicit block on any requested permission causes
// `DetermineDomainLevelDecision()` to return `web::PermissionDecisionDeny`.
TEST_F(PermissionsUtilTest, ExplicitBlockReturnsDeny) {
  GURL url(kTestURL);
  settings_map_->SetContentSettingDefaultScope(
      url, url, ContentSettingsType::MEDIASTREAM_CAMERA, CONTENT_SETTING_BLOCK);

  EXPECT_EQ(DetermineDomainLevelDecision(settings_map_.get(), url,
                                         @[ @(web::PermissionCamera) ]),
            web::PermissionDecisionDeny);

  settings_map_->SetContentSettingDefaultScope(
      url, url, ContentSettingsType::MEDIASTREAM_MIC, CONTENT_SETTING_ALLOW);
  EXPECT_EQ(DetermineDomainLevelDecision(
                settings_map_.get(), url,
                @[ @(web::PermissionCamera), @(web::PermissionMicrophone) ]),
            web::PermissionDecisionDeny);
  EXPECT_EQ(DetermineDomainLevelDecision(
                settings_map_.get(), url,
                @[ @(web::PermissionMicrophone), @(web::PermissionCamera) ]),
            web::PermissionDecisionDeny);
}

// Tests that `DetermineDomainLevelDecision()` returns
// `web::PermissionDecisionGrant` when all requested permissions are explicitly
// allowed.
TEST_F(PermissionsUtilTest, ExplicitAllowReturnsGrant) {
  GURL url(kTestURL);
  settings_map_->SetContentSettingDefaultScope(
      url, url, ContentSettingsType::MEDIASTREAM_CAMERA, CONTENT_SETTING_ALLOW);
  EXPECT_EQ(DetermineDomainLevelDecision(settings_map_.get(), url,
                                         @[ @(web::PermissionCamera) ]),
            web::PermissionDecisionGrant);

  settings_map_->SetContentSettingDefaultScope(
      url, url, ContentSettingsType::MEDIASTREAM_MIC, CONTENT_SETTING_ALLOW);
  EXPECT_EQ(DetermineDomainLevelDecision(
                settings_map_.get(), url,
                @[ @(web::PermissionCamera), @(web::PermissionMicrophone) ]),
            web::PermissionDecisionGrant);
}

// Tests that `DetermineDomainLevelDecision()` returns `std::nullopt` when any
// requested permission is unconfigured (`CONTENT_SETTING_ASK` or default).
TEST_F(PermissionsUtilTest, UnconfiguredOrMixedAllowAskReturnsNullopt) {
  GURL url(kTestURL);
  EXPECT_EQ(DetermineDomainLevelDecision(settings_map_.get(), url,
                                         @[ @(web::PermissionCamera) ]),
            std::nullopt);

  settings_map_->SetContentSettingDefaultScope(
      url, url, ContentSettingsType::MEDIASTREAM_CAMERA, CONTENT_SETTING_ALLOW);
  EXPECT_EQ(DetermineDomainLevelDecision(
                settings_map_.get(), url,
                @[ @(web::PermissionCamera), @(web::PermissionMicrophone) ]),
            std::nullopt);

  settings_map_->SetContentSettingDefaultScope(
      url, url, ContentSettingsType::MEDIASTREAM_MIC, CONTENT_SETTING_ASK);
  EXPECT_EQ(DetermineDomainLevelDecision(
                settings_map_.get(), url,
                @[ @(web::PermissionCamera), @(web::PermissionMicrophone) ]),
            std::nullopt);
}
