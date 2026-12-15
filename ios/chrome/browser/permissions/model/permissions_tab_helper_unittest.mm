// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/permissions/model/permissions_tab_helper.h"

#import "base/functional/callback_helpers.h"
#import "base/test/metrics/histogram_tester.h"
#import "base/test/scoped_feature_list.h"
#import "base/test/task_environment.h"
#import "base/test/test_future.h"
#import "base/threading/platform_thread.h"
#import "base/time/time.h"
#import "components/content_settings/core/browser/host_content_settings_map.h"
#import "components/content_settings/core/common/content_settings.h"
#import "components/content_settings/core/common/content_settings_types.h"
#import "components/infobars/core/infobar_manager.h"
#import "ios/chrome/browser/content_settings/model/host_content_settings_map_factory.h"
#import "ios/chrome/browser/infobars/model/infobar_ios.h"
#import "ios/chrome/browser/infobars/model/infobar_manager_impl.h"
#import "ios/chrome/browser/infobars/model/overlays/default_infobar_overlay_request_factory.h"
#import "ios/chrome/browser/infobars/model/overlays/infobar_overlay_request_inserter.h"
#import "ios/chrome/browser/overlays/model/public/overlay_callback_manager.h"
#import "ios/chrome/browser/overlays/model/public/overlay_request.h"
#import "ios/chrome/browser/overlays/model/public/overlay_request_queue.h"
#import "ios/chrome/browser/overlays/model/public/overlay_response.h"
#import "ios/chrome/browser/overlays/model/public/web_content_area/permissions_dialog_overlay.h"
#import "ios/chrome/browser/permissions/model/permissions_infobar_delegate.h"
#import "ios/chrome/browser/permissions/model/permissions_metrics.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/shared/public/features/features.h"
#import "ios/web/public/permissions/permissions.h"
#import "ios/web/public/test/fakes/fake_navigation_manager.h"
#import "ios/web/public/test/fakes/fake_web_state.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"

namespace {
constexpr base::TimeDelta kTimeoutDelay = base::Milliseconds(251);
const char kTestURL[] = "https://www.example.com";
}  // namespace

// Test fixture for PermissionsTabHelper.
class PermissionsTabHelperTest : public PlatformTest {
 public:
  PermissionsTabHelperTest()
      : task_environment_(base::test::TaskEnvironment::TimeSource::MOCK_TIME) {
    profile_ = TestProfileIOS::Builder().Build();
    web_state_.SetBrowserState(profile_.get());
    web_state_.SetNavigationManager(
        std::make_unique<web::FakeNavigationManager>());
    OverlayRequestQueue::CreateForWebState(&web_state_);
    InfoBarManagerImpl::CreateForWebState(&web_state_);
    InfobarOverlayRequestInserter::CreateForWebState(
        &web_state_, &DefaultInfobarOverlayRequestFactory);
    PermissionsTabHelper::CreateForWebState(&web_state_);
  }

  ~PermissionsTabHelperTest() override {
    web_state_.RemoveObserver(PermissionsTabHelper::FromWebState(&web_state_));
  }

 protected:
  // Returns InfoBarManager attached to `web_state()`.
  infobars::InfoBarManager* infobar_manager() {
    return InfoBarManagerImpl::FromWebState(&web_state_);
  }

  // Returns the current infobar, if available.
  InfoBarIOS* infobar() {
    return infobar_manager()->infobars().empty()
               ? nullptr
               : static_cast<InfoBarIOS*>(infobar_manager()->infobars()[0]);
  }

  // Returns recently_accessible_permissions determined by the tab helper.
  NSArray<NSNumber*>* recently_accessible_permissions() {
    if (infobar() == nullptr) {
      return [NSArray array];
    }
    PermissionsInfobarDelegate* delegate =
        static_cast<PermissionsInfobarDelegate*>(infobar()->delegate());
    return delegate->GetMostRecentlyAccessiblePermissions();
  }

  base::test::TaskEnvironment task_environment_;
  std::unique_ptr<TestProfileIOS> profile_;
  web::FakeWebState web_state_;
};

// Tests that an infobar is setup with the correct acceptance state when the
// status of a single permission changes.
TEST_F(PermissionsTabHelperTest, CheckInfobarCountForSinglePermission) {
  // Allowed permission.
  web_state_.SetStateForPermission(web::PermissionStateAllowed,
                                   web::PermissionCamera);
  EXPECT_EQ(0U, infobar_manager()->infobars().size());
  task_environment_.FastForwardBy(kTimeoutDelay);
  EXPECT_EQ(1U, infobar_manager()->infobars().size());
  EXPECT_TRUE(infobar()->accepted());
  EXPECT_EQ(1U, [recently_accessible_permissions() count]);
  EXPECT_EQ(recently_accessible_permissions()[0].unsignedIntegerValue,
            web::PermissionCamera);
  // Blocked permission.
  web_state_.SetStateForPermission(web::PermissionStateBlocked,
                                   web::PermissionCamera);
  EXPECT_EQ(1U, infobar_manager()->infobars().size());
  EXPECT_FALSE(infobar()->accepted());
  // Permission not accessible.
  web_state_.SetStateForPermission(web::PermissionStateNotAccessible,
                                   web::PermissionCamera);
  EXPECT_EQ(0U, infobar_manager()->infobars().size());
  EXPECT_EQ(0U, [recently_accessible_permissions() count]);
}

// Tests that blocking a permission and allowing it again correctly resets
// infobar and acceptance state.
TEST_F(PermissionsTabHelperTest, BlockingAndAllowingSinglePermission) {
  // Allowed permission.
  web_state_.SetStateForPermission(web::PermissionStateAllowed,
                                   web::PermissionMicrophone);
  EXPECT_EQ(0U, infobar_manager()->infobars().size());
  task_environment_.FastForwardBy(kTimeoutDelay);
  EXPECT_EQ(1U, infobar_manager()->infobars().size());
  EXPECT_TRUE(infobar()->accepted());
  EXPECT_EQ(1U, [recently_accessible_permissions() count]);
  EXPECT_EQ(recently_accessible_permissions()[0].unsignedIntegerValue,
            web::PermissionMicrophone);
  // Block this permission.
  web_state_.SetStateForPermission(web::PermissionStateBlocked,
                                   web::PermissionMicrophone);
  EXPECT_EQ(1U, infobar_manager()->infobars().size());
  EXPECT_FALSE(infobar()->accepted());
  EXPECT_EQ(1U, [recently_accessible_permissions() count]);
  EXPECT_EQ(recently_accessible_permissions()[0].unsignedIntegerValue,
            web::PermissionMicrophone);
  // Allow it again.
  web_state_.SetStateForPermission(web::PermissionStateAllowed,
                                   web::PermissionMicrophone);
  // The tab helper should not have to wait for the timeout.
  EXPECT_EQ(1U, infobar_manager()->infobars().size());
  EXPECT_TRUE(infobar()->accepted());
  EXPECT_EQ(1U, [recently_accessible_permissions() count]);
  EXPECT_EQ(recently_accessible_permissions()[0].unsignedIntegerValue,
            web::PermissionMicrophone);
}

// Tests that making a permission inaccessible and allowing it again correctly
// resets infobar and acceptance state.
TEST_F(PermissionsTabHelperTest,
       MakingPermissionNotAccessibleAndAllowingItAgain) {
  // Allowed permission.
  web_state_.SetStateForPermission(web::PermissionStateAllowed,
                                   web::PermissionCamera);
  EXPECT_EQ(0U, infobar_manager()->infobars().size());
  task_environment_.FastForwardBy(kTimeoutDelay);
  EXPECT_EQ(1U, infobar_manager()->infobars().size());
  EXPECT_TRUE(infobar()->accepted());
  EXPECT_EQ(1U, [recently_accessible_permissions() count]);
  EXPECT_EQ(recently_accessible_permissions()[0].unsignedIntegerValue,
            web::PermissionCamera);
  // Make this permission inaccessible.
  web_state_.SetStateForPermission(web::PermissionStateNotAccessible,
                                   web::PermissionCamera);
  EXPECT_EQ(0U, infobar_manager()->infobars().size());
  // Access it again.
  web_state_.SetStateForPermission(web::PermissionStateAllowed,
                                   web::PermissionCamera);
  // The tab helper should wait for the timeout again to create the infobar.
  EXPECT_EQ(0U, infobar_manager()->infobars().size());
  task_environment_.FastForwardBy(kTimeoutDelay);
  EXPECT_EQ(1U, infobar_manager()->infobars().size());
  EXPECT_TRUE(infobar()->accepted());
  EXPECT_EQ(1U, [recently_accessible_permissions() count]);
  EXPECT_EQ(recently_accessible_permissions()[0].unsignedIntegerValue,
            web::PermissionCamera);
}

// Tests that an infobar is setup with the correct acceptance state when the
// status of both permission are allowed simultaneously.
TEST_F(PermissionsTabHelperTest,
       CheckInfobarCountForSimultaneouslyAllowedPermissions) {
  // Allow both permissions.
  web_state_.SetStateForPermission(web::PermissionStateAllowed,
                                   web::PermissionCamera);
  web_state_.SetStateForPermission(web::PermissionStateAllowed,
                                   web::PermissionMicrophone);
  EXPECT_EQ(0U, infobar_manager()->infobars().size());
  task_environment_.FastForwardBy(kTimeoutDelay);
  EXPECT_EQ(1U, infobar_manager()->infobars().size());
  EXPECT_TRUE(infobar()->accepted());
  EXPECT_EQ(2U, [recently_accessible_permissions() count]);
  EXPECT_EQ(recently_accessible_permissions()[0].unsignedIntegerValue,
            web::PermissionCamera);
  EXPECT_EQ(recently_accessible_permissions()[1].unsignedIntegerValue,
            web::PermissionMicrophone);
  // Blocked one of the permissions.
  web_state_.SetStateForPermission(web::PermissionStateBlocked,
                                   web::PermissionCamera);
  EXPECT_EQ(1U, infobar_manager()->infobars().size());
  EXPECT_TRUE(infobar()->accepted());
  // Now block the other.
  web_state_.SetStateForPermission(web::PermissionStateBlocked,
                                   web::PermissionMicrophone);
  EXPECT_EQ(1U, infobar_manager()->infobars().size());
  EXPECT_FALSE(infobar()->accepted());
  // Make one of the permissions not accessible. Infobar should still exist.
  web_state_.SetStateForPermission(web::PermissionStateNotAccessible,
                                   web::PermissionMicrophone);
  EXPECT_EQ(1U, infobar_manager()->infobars().size());
  EXPECT_FALSE(infobar()->accepted());
  // Make the other not accessible too. Infobar should be removed.
  web_state_.SetStateForPermission(web::PermissionStateNotAccessible,
                                   web::PermissionCamera);
  EXPECT_EQ(0U, infobar_manager()->infobars().size());
}

// Tests that an infobar is setup and replaced with the correct acceptance
// state when the status of both permission are allowed one by one.
TEST_F(PermissionsTabHelperTest,
       CheckInfobarCountForSeparatelyAllowedPermissions) {
  // Allow one permission.
  web_state_.SetStateForPermission(web::PermissionStateAllowed,
                                   web::PermissionCamera);
  task_environment_.FastForwardBy(kTimeoutDelay);
  EXPECT_EQ(1U, infobar_manager()->infobars().size());
  EXPECT_EQ(1U, [recently_accessible_permissions() count]);
  EXPECT_EQ(recently_accessible_permissions()[0].unsignedIntegerValue,
            web::PermissionCamera);
  InfoBarIOS* first_infobar = infobar();
  // Now allow the other.
  web_state_.SetStateForPermission(web::PermissionStateAllowed,
                                   web::PermissionMicrophone);
  task_environment_.FastForwardBy(kTimeoutDelay);
  // Check that infobar is properly replaced.
  EXPECT_EQ(1U, infobar_manager()->infobars().size());
  EXPECT_NE(infobar(), first_infobar);
  EXPECT_TRUE(infobar()->accepted());
  EXPECT_EQ(1U, [recently_accessible_permissions() count]);
  EXPECT_EQ(recently_accessible_permissions()[0].unsignedIntegerValue,
            web::PermissionMicrophone);
  // Blocked one of the permissions.
  web_state_.SetStateForPermission(web::PermissionStateBlocked,
                                   web::PermissionMicrophone);
  EXPECT_EQ(1U, infobar_manager()->infobars().size());
  EXPECT_TRUE(infobar()->accepted());
  // Now block the other.
  web_state_.SetStateForPermission(web::PermissionStateBlocked,
                                   web::PermissionCamera);
  EXPECT_EQ(1U, infobar_manager()->infobars().size());
  EXPECT_FALSE(infobar()->accepted());
  // Make one of the permissions not accessible. Infobar should still exist.
  web_state_.SetStateForPermission(web::PermissionStateNotAccessible,
                                   web::PermissionMicrophone);
  EXPECT_EQ(1U, infobar_manager()->infobars().size());
  EXPECT_FALSE(infobar()->accepted());
  // Make the other not accessible too. Infobar should be removed.
  web_state_.SetStateForPermission(web::PermissionStateNotAccessible,
                                   web::PermissionCamera);
  EXPECT_EQ(0U, infobar_manager()->infobars().size());
}

// Tests that infobar and acceptance state would be handled correctly when one
// permission is blocked while the other permission changes states.
TEST_F(PermissionsTabHelperTest,
       CheckInfobarAndAcceptanceStateWhenOnePermissionIsBlocked) {
  // Allow one permission.
  web_state_.SetStateForPermission(web::PermissionStateAllowed,
                                   web::PermissionCamera);
  web_state_.SetStateForPermission(web::PermissionStateAllowed,
                                   web::PermissionMicrophone);
  task_environment_.FastForwardBy(kTimeoutDelay);
  ASSERT_EQ(2U, [recently_accessible_permissions() count]);
  EXPECT_EQ(recently_accessible_permissions()[0].unsignedIntegerValue,
            web::PermissionCamera);
  EXPECT_EQ(recently_accessible_permissions()[1].unsignedIntegerValue,
            web::PermissionMicrophone);
  // Now block one. The other one is still allowed, so infobar should still be
  // accepted.
  web_state_.SetStateForPermission(web::PermissionStateBlocked,
                                   web::PermissionMicrophone);
  EXPECT_EQ(1U, infobar_manager()->infobars().size());
  EXPECT_TRUE(infobar()->accepted());
  // Now make the other one inaccessible. Infobar should still exist, but its
  // acceptance state should be false.
  web_state_.SetStateForPermission(web::PermissionStateNotAccessible,
                                   web::PermissionCamera);
  EXPECT_EQ(1U, infobar_manager()->infobars().size());
  EXPECT_FALSE(infobar()->accepted());
  // Now make the other one "allowed" again. The acceptance state would be
  // changed immediately, but the infobar would not be replaced until timeout
  // is reached.
  InfoBarIOS* first_infobar = infobar();
  web_state_.SetStateForPermission(web::PermissionStateAllowed,
                                   web::PermissionCamera);
  ASSERT_EQ(1U, infobar_manager()->infobars().size());
  EXPECT_EQ(first_infobar, infobar());
  EXPECT_TRUE(infobar()->accepted());
  // But after the timeout, the infobar should be replaced and have the right
  // acceptance state.
  task_environment_.FastForwardBy(kTimeoutDelay);
  EXPECT_EQ(1U, infobar_manager()->infobars().size());
  EXPECT_NE(first_infobar, infobar());
  EXPECT_TRUE(infobar()->accepted());
  EXPECT_EQ(1U, [recently_accessible_permissions() count]);
  EXPECT_EQ(recently_accessible_permissions()[0].unsignedIntegerValue,
            web::PermissionCamera);
}

// Tests that when kDomainLevelSitePermissions is enabled, selecting
// kAlwaysAllow commits CONTENT_SETTING_ALLOW to HostContentSettingsMap.
TEST_F(PermissionsTabHelperTest,
       TestPresentDialogAlwaysAllowCommitsContentSetting) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(kDomainLevelSitePermissions);
  base::HistogramTester histogram_tester;

  web_state_.SetCurrentURL(GURL(kTestURL));
  PermissionsTabHelper* tab_helper =
      PermissionsTabHelper::FromWebState(&web_state_);

  base::test::TestFuture<web::PermissionDecision> decision_future;
  tab_helper->PresentPermissionsDecisionDialogWithCompletionHandler(
      @[ @(web::PermissionCamera) ],
      base::CallbackToBlock(decision_future.GetCallback()));

  histogram_tester.ExpectUniqueSample(
      kPermissionsPromptShownHistogram,
      PermissionRequestTypeForUma::kPermissionMediaStreamCamera, 1);

  OverlayRequestQueue* queue = OverlayRequestQueue::FromWebState(
      &web_state_, OverlayModality::kWebContentArea);
  ASSERT_EQ(1U, queue->size());

  queue->front_request()->GetCallbackManager()->SetCompletionResponse(
      OverlayResponse::CreateWithInfo<PermissionsDialogResponse>(
          PermissionDialogDecision::kAlwaysAllow));
  queue->CancelAllRequests();

  EXPECT_EQ(web::PermissionDecisionGrant, decision_future.Get());
  histogram_tester.ExpectUniqueSample(
      kPermissionsPromptVideoCaptureModalDialogActionHistogram,
      PermissionPromptAction::kGranted, 1);

  scoped_refptr<HostContentSettingsMap> settings_map =
      ios::HostContentSettingsMapFactory::GetForProfile(profile_.get());
  EXPECT_EQ(
      CONTENT_SETTING_ALLOW,
      settings_map->GetContentSetting(GURL(kTestURL), GURL(kTestURL),
                                      ContentSettingsType::MEDIASTREAM_CAMERA));
}

// Tests that when kDomainLevelSitePermissions is enabled, selecting
// kDontAllow commits CONTENT_SETTING_BLOCK to HostContentSettingsMap.
TEST_F(PermissionsTabHelperTest,
       TestPresentDialogDontAllowCommitsContentSetting) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(kDomainLevelSitePermissions);
  base::HistogramTester histogram_tester;

  web_state_.SetCurrentURL(GURL(kTestURL));
  PermissionsTabHelper* tab_helper =
      PermissionsTabHelper::FromWebState(&web_state_);

  base::test::TestFuture<web::PermissionDecision> decision_future;
  tab_helper->PresentPermissionsDecisionDialogWithCompletionHandler(
      @[ @(web::PermissionMicrophone) ],
      base::CallbackToBlock(decision_future.GetCallback()));

  histogram_tester.ExpectUniqueSample(
      kPermissionsPromptShownHistogram,
      PermissionRequestTypeForUma::kPermissionMediaStreamMic, 1);

  OverlayRequestQueue* queue = OverlayRequestQueue::FromWebState(
      &web_state_, OverlayModality::kWebContentArea);
  ASSERT_EQ(1U, queue->size());

  queue->front_request()->GetCallbackManager()->SetCompletionResponse(
      OverlayResponse::CreateWithInfo<PermissionsDialogResponse>(
          PermissionDialogDecision::kDontAllow));
  queue->CancelAllRequests();

  EXPECT_EQ(web::PermissionDecisionDeny, decision_future.Get());
  histogram_tester.ExpectUniqueSample(
      kPermissionsPromptAudioCaptureModalDialogActionHistogram,
      PermissionPromptAction::kDenied, 1);

  scoped_refptr<HostContentSettingsMap> settings_map =
      ios::HostContentSettingsMapFactory::GetForProfile(profile_.get());
  EXPECT_EQ(CONTENT_SETTING_BLOCK, settings_map->GetContentSetting(
                                       GURL(kTestURL), GURL(kTestURL),
                                       ContentSettingsType::MEDIASTREAM_MIC));
}

// Tests that when kDomainLevelSitePermissions is enabled, selecting
// kAllowThisTime grants permission without committing persistent changes to
// HostContentSettingsMap.
TEST_F(PermissionsTabHelperTest,
       TestPresentDialogAllowThisTimeDoesNotCommitContentSetting) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(kDomainLevelSitePermissions);
  base::HistogramTester histogram_tester;

  web_state_.SetCurrentURL(GURL(kTestURL));
  PermissionsTabHelper* tab_helper =
      PermissionsTabHelper::FromWebState(&web_state_);

  base::test::TestFuture<web::PermissionDecision> decision_future;
  tab_helper->PresentPermissionsDecisionDialogWithCompletionHandler(
      @[ @(web::PermissionCamera) ],
      base::CallbackToBlock(decision_future.GetCallback()));

  OverlayRequestQueue* queue = OverlayRequestQueue::FromWebState(
      &web_state_, OverlayModality::kWebContentArea);
  ASSERT_EQ(1U, queue->size());

  queue->front_request()->GetCallbackManager()->SetCompletionResponse(
      OverlayResponse::CreateWithInfo<PermissionsDialogResponse>(
          PermissionDialogDecision::kAllowThisTime));
  queue->CancelAllRequests();

  EXPECT_EQ(web::PermissionDecisionGrant, decision_future.Get());
  histogram_tester.ExpectUniqueSample(
      kPermissionsPromptVideoCaptureModalDialogActionHistogram,
      PermissionPromptAction::kGrantedOnce, 1);

  scoped_refptr<HostContentSettingsMap> settings_map =
      ios::HostContentSettingsMapFactory::GetForProfile(profile_.get());
  EXPECT_EQ(CONTENT_SETTING_ASK, settings_map->GetContentSetting(
                                     GURL(kTestURL), GURL(kTestURL),
                                     ContentSettingsType::MEDIASTREAM_CAMERA));
}

// Tests that when `kDomainLevelSitePermissions` is enabled, dismissing the
// dialog denies the request without committing persistent changes to
// `HostContentSettingsMap` and records `kDismissed`.
TEST_F(PermissionsTabHelperTest,
       TestPresentDialogDismissedDoesNotCommitContentSetting) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(kDomainLevelSitePermissions);
  base::HistogramTester histogram_tester;

  web_state_.SetCurrentURL(GURL(kTestURL));
  PermissionsTabHelper* tab_helper =
      PermissionsTabHelper::FromWebState(&web_state_);

  base::test::TestFuture<web::PermissionDecision> decision_future;
  tab_helper->PresentPermissionsDecisionDialogWithCompletionHandler(
      @[ @(web::PermissionMicrophone) ],
      base::CallbackToBlock(decision_future.GetCallback()));

  OverlayRequestQueue* queue = OverlayRequestQueue::FromWebState(
      &web_state_, OverlayModality::kWebContentArea);
  ASSERT_EQ(1U, queue->size());

  queue->front_request()->GetCallbackManager()->SetCompletionResponse(
      OverlayResponse::CreateWithInfo<PermissionsDialogResponse>(
          PermissionDialogDecision::kDismissed));
  queue->CancelAllRequests();

  EXPECT_EQ(web::PermissionDecisionDeny, decision_future.Get());
  histogram_tester.ExpectUniqueSample(
      kPermissionsPromptAudioCaptureModalDialogActionHistogram,
      PermissionPromptAction::kDismissed, 1);

  scoped_refptr<HostContentSettingsMap> settings_map =
      ios::HostContentSettingsMapFactory::GetForProfile(profile_.get());
  EXPECT_EQ(CONTENT_SETTING_ASK, settings_map->GetContentSetting(
                                     GURL(kTestURL), GURL(kTestURL),
                                     ContentSettingsType::MEDIASTREAM_MIC));
}

// Tests that cancelling a combined camera and microphone dialog without a
// response records kIgnored.
TEST_F(PermissionsTabHelperTest,
       TestPresentDialogCancelledRecordsIgnoredForCombinedPermissions) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(kDomainLevelSitePermissions);
  base::HistogramTester histogram_tester;

  web_state_.SetCurrentURL(GURL(kTestURL));
  PermissionsTabHelper* tab_helper =
      PermissionsTabHelper::FromWebState(&web_state_);

  base::test::TestFuture<web::PermissionDecision> decision_future;
  tab_helper->PresentPermissionsDecisionDialogWithCompletionHandler(
      @[ @(web::PermissionCamera), @(web::PermissionMicrophone) ],
      base::CallbackToBlock(decision_future.GetCallback()));

  histogram_tester.ExpectUniqueSample(
      kPermissionsPromptShownHistogram,
      PermissionRequestTypeForUma::kMultipleAudioAndVideoCapture, 1);

  OverlayRequestQueue* queue = OverlayRequestQueue::FromWebState(
      &web_state_, OverlayModality::kWebContentArea);
  ASSERT_EQ(1U, queue->size());

  queue->CancelAllRequests();

  EXPECT_EQ(web::PermissionDecisionDeny, decision_future.Get());
  histogram_tester.ExpectUniqueSample(
      kPermissionsPromptAudioAndVideoCaptureModalDialogActionHistogram,
      PermissionPromptAction::kIgnored, 1);
}

// Tests that when kDomainLevelSitePermissions is disabled, legacy dialog grants
// do not commit changes to HostContentSettingsMap.
TEST_F(PermissionsTabHelperTest,
       TestPresentDialogFeatureDisabledDoesNotCommitContentSetting) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(kDomainLevelSitePermissions);
  base::HistogramTester histogram_tester;

  web_state_.SetCurrentURL(GURL(kTestURL));
  PermissionsTabHelper* tab_helper =
      PermissionsTabHelper::FromWebState(&web_state_);

  base::test::TestFuture<web::PermissionDecision> decision_future;
  tab_helper->PresentPermissionsDecisionDialogWithCompletionHandler(
      @[ @(web::PermissionCamera) ],
      base::CallbackToBlock(decision_future.GetCallback()));

  OverlayRequestQueue* queue = OverlayRequestQueue::FromWebState(
      &web_state_, OverlayModality::kWebContentArea);
  ASSERT_EQ(1U, queue->size());

  queue->front_request()->GetCallbackManager()->SetCompletionResponse(
      OverlayResponse::CreateWithInfo<PermissionsDialogResponse>(
          /*capture_allow=*/true));
  queue->CancelAllRequests();

  EXPECT_EQ(web::PermissionDecisionGrant, decision_future.Get());
  histogram_tester.ExpectUniqueSample(
      kPermissionsPromptVideoCaptureModalDialogActionHistogram,
      PermissionPromptAction::kGrantedOnce, 1);

  scoped_refptr<HostContentSettingsMap> settings_map =
      ios::HostContentSettingsMapFactory::GetForProfile(profile_.get());
  EXPECT_EQ(CONTENT_SETTING_ASK, settings_map->GetContentSetting(
                                     GURL(kTestURL), GURL(kTestURL),
                                     ContentSettingsType::MEDIASTREAM_CAMERA));
}

// Test that setting a site exception to CONTENT_SETTING_BLOCK in
// HostContentSettingsMap revokes an allowed permission on the WebState, and
// continues observing even after a stream returns to
// PermissionStateNotAccessible.
TEST_F(PermissionsTabHelperTest,
       TestContentSettingBlockRevokesAllowedPermission) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(kDomainLevelSitePermissions);

  GURL url(kTestURL);
  web_state_.SetCurrentURL(url);
  web_state_.SetStateForPermission(web::PermissionStateAllowed,
                                   web::PermissionCamera);

  scoped_refptr<HostContentSettingsMap> settings_map =
      ios::HostContentSettingsMapFactory::GetForProfile(profile_.get());
  settings_map->SetContentSettingDefaultScope(
      url, url, ContentSettingsType::MEDIASTREAM_CAMERA, CONTENT_SETTING_BLOCK);
  EXPECT_EQ(web::PermissionStateNotAccessible,
            web_state_.GetStateForPermission(web::PermissionCamera));

  // Even after transitioning to PermissionStateNotAccessible, observation
  // remains active if the permission becomes active again and is subsequently
  // blocked.
  settings_map->SetContentSettingDefaultScope(
      url, url, ContentSettingsType::MEDIASTREAM_CAMERA, CONTENT_SETTING_ALLOW);
  web_state_.SetStateForPermission(web::PermissionStateAllowed,
                                   web::PermissionCamera);
  settings_map->SetContentSettingDefaultScope(
      url, url, ContentSettingsType::MEDIASTREAM_CAMERA, CONTENT_SETTING_BLOCK);
  EXPECT_EQ(web::PermissionStateNotAccessible,
            web_state_.GetStateForPermission(web::PermissionCamera));
}

// Test that changing the default content setting to CONTENT_SETTING_BLOCK
// revokes a one-time allowed permission on the WebState.
TEST_F(PermissionsTabHelperTest,
       TestDefaultContentSettingBlockRevokesOneTimeAllowedPermission) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(kDomainLevelSitePermissions);

  GURL url(kTestURL);
  web_state_.SetCurrentURL(url);
  web_state_.SetStateForPermission(web::PermissionStateAllowed,
                                   web::PermissionMicrophone);

  scoped_refptr<HostContentSettingsMap> settings_map =
      ios::HostContentSettingsMapFactory::GetForProfile(profile_.get());
  settings_map->SetDefaultContentSetting(ContentSettingsType::MEDIASTREAM_MIC,
                                         CONTENT_SETTING_BLOCK);
  EXPECT_EQ(web::PermissionStateNotAccessible,
            web_state_.GetStateForPermission(web::PermissionMicrophone));
}

// Tests that deleting an allowed site exception (resetting to
// `CONTENT_SETTING_DEFAULT`) revokes an allowed permission on the `WebState`,
// and deleting a blocked site exception does not re-enable a revoked
// permission.
TEST_F(PermissionsTabHelperTest,
       TestDeletingSiteExceptionsRevokesAllowedPermissionState) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(kDomainLevelSitePermissions);

  GURL url(kTestURL);
  web_state_.SetCurrentURL(url);
  scoped_refptr<HostContentSettingsMap> settings_map =
      ios::HostContentSettingsMapFactory::GetForProfile(profile_.get());

  settings_map->SetContentSettingDefaultScope(
      url, url, ContentSettingsType::MEDIASTREAM_CAMERA, CONTENT_SETTING_ALLOW);
  web_state_.SetStateForPermission(web::PermissionStateAllowed,
                                   web::PermissionCamera);

  // Deleting the `CONTENT_SETTING_ALLOW` site exception resets to
  // `CONTENT_SETTING_ASK` and revokes the session permission.
  settings_map->SetContentSettingDefaultScope(
      url, url, ContentSettingsType::MEDIASTREAM_CAMERA,
      CONTENT_SETTING_DEFAULT);
  EXPECT_EQ(web::PermissionStateNotAccessible,
            web_state_.GetStateForPermission(web::PermissionCamera));

  // Blocking the site keeps the session permission revoked.
  settings_map->SetContentSettingDefaultScope(
      url, url, ContentSettingsType::MEDIASTREAM_CAMERA, CONTENT_SETTING_BLOCK);
  EXPECT_EQ(web::PermissionStateNotAccessible,
            web_state_.GetStateForPermission(web::PermissionCamera));

  // Deleting the `CONTENT_SETTING_BLOCK` site exception resets to
  // `CONTENT_SETTING_ASK` and keeps the session permission revoked.
  settings_map->SetContentSettingDefaultScope(
      url, url, ContentSettingsType::MEDIASTREAM_CAMERA,
      CONTENT_SETTING_DEFAULT);
  EXPECT_EQ(web::PermissionStateNotAccessible,
            web_state_.GetStateForPermission(web::PermissionCamera));
}
