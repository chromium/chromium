// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/permissions/model/permissions_tab_helper.h"

#import <optional>
#import <set>
#import <utility>
#import <vector>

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
#import "ios/web/public/test/fakes/fake_navigation_context.h"
#import "ios/web/public/test/fakes/fake_navigation_manager.h"
#import "ios/web/public/test/fakes/fake_web_state.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"

namespace {
constexpr base::TimeDelta kTimeoutDelay = base::Milliseconds(251);
const char kTestURL[] = "https://www.example.com";
const char kOtherTestURL[] = "https://www.other.example";

// Observer that counts `DeniedPermissionsDidChange` notifications and detaches
// automatically on destruction.
class FakePermissionsObserver : public PermissionsTabHelper::Observer {
 public:
  explicit FakePermissionsObserver(PermissionsTabHelper* tab_helper) {
    observation_.Observe(tab_helper);
  }
  ~FakePermissionsObserver() override = default;

  void DeniedPermissionsDidChange(PermissionsTabHelper* tab_helper) override {
    ++change_count_;
  }

  void PermissionsTabHelperDestroyed(
      PermissionsTabHelper* tab_helper) override {
    destroyed_ = true;
    observation_.Reset();
  }

  int change_count() const { return change_count_; }
  bool destroyed() const { return destroyed_; }

 private:
  int change_count_ = 0;
  bool destroyed_ = false;
  base::ScopedObservation<PermissionsTabHelper, PermissionsTabHelper::Observer>
      observation_{this};
};

// TODO(crbug.com/598161883): Add `SetIsBeingDestroyed()` to `web::FakeWebState`
// and remove this local subclass.
// `FakeWebState` whose `IsBeingDestroyed()` can be toggled before teardown
// (since `FakeWebState::IsBeingDestroyed()` unconditionally returns false and
// `~FakeWebState()` cannot observe derived virtual overrides).
class DestroyingFakeWebState : public web::FakeWebState {
 public:
  void SetIsBeingDestroyed(bool is_being_destroyed) {
    is_being_destroyed_ = is_being_destroyed;
  }

  bool IsBeingDestroyed() const override { return is_being_destroyed_; }

 private:
  bool is_being_destroyed_ = false;
};

// Feature-flag combination for `BlockedPermissionsBadgeGatingTest`.
struct BlockedBadgeFlagState {
  bool domain_enabled;
  bool badge_enabled;
};
}  // namespace

// Test fixture for PermissionsTabHelper.
class PermissionsTabHelperTest : public PlatformTest {
 public:
  PermissionsTabHelperTest()
      : PermissionsTabHelperTest(base::test::ScopedFeatureList()) {}

  ~PermissionsTabHelperTest() override {
    web_state_.RemoveObserver(PermissionsTabHelper::FromWebState(&web_state_));
  }

 protected:
  // Initializes `feature_list_` before `task_environment_` is constructed.
  explicit PermissionsTabHelperTest(base::test::ScopedFeatureList feature_list)
      : feature_list_(std::move(feature_list)),
        task_environment_(base::test::TaskEnvironment::TimeSource::MOCK_TIME) {
    profile_ = TestProfileIOS::Builder().Build();
    ConfigureWebState(&web_state_);
  }

  // Attaches `profile_`, a fake navigation manager, and the tab helpers needed
  // by `PermissionsTabHelper` to `web_state`.
  void ConfigureWebState(web::FakeWebState* web_state,
                         bool attach_overlay_inserter = true) {
    web_state->SetBrowserState(profile_.get());
    web_state->SetNavigationManager(
        std::make_unique<web::FakeNavigationManager>());
    OverlayRequestQueue::CreateForWebState(web_state);
    InfoBarManagerImpl::CreateForWebState(web_state);
    if (attach_overlay_inserter) {
      InfobarOverlayRequestInserter::CreateForWebState(
          web_state, &DefaultInfobarOverlayRequestFactory);
    }
    PermissionsTabHelper::CreateForWebState(web_state);
  }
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

  // Declared before `task_environment_` so feature overrides are initialized
  // before it starts and outlive its destruction.
  base::test::ScopedFeatureList feature_list_;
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

// Parameterized fixture covering all combinations of
// `kDomainLevelSitePermissions` and `kBlockedPermissionsBadge` in isolation.
class BlockedPermissionsBadgeGatingTest
    : public PermissionsTabHelperTest,
      public testing::WithParamInterface<BlockedBadgeFlagState> {
 public:
  BlockedPermissionsBadgeGatingTest()
      : PermissionsTabHelperTest(CreateFeatureList(GetParam())) {}

 private:
  static base::test::ScopedFeatureList CreateFeatureList(
      BlockedBadgeFlagState state) {
    std::vector<base::test::FeatureRef> enabled;
    std::vector<base::test::FeatureRef> disabled;
    (state.domain_enabled ? enabled : disabled)
        .push_back(kDomainLevelSitePermissions);
    (state.badge_enabled ? enabled : disabled)
        .push_back(kBlockedPermissionsBadge);
    return base::test::ScopedFeatureList(enabled, disabled);
  }
};

// Tests that `RecordExplicitlyBlockedPermissions` records a permission and
// creates a silent infobar only when both flags are enabled.
TEST_P(BlockedPermissionsBadgeGatingTest, RecordsOnlyWhenBothFlagsEnabled) {
  const GURL url(kTestURL);
  web_state_.SetCurrentURL(url);
  scoped_refptr<HostContentSettingsMap> settings_map =
      ios::HostContentSettingsMapFactory::GetForProfile(profile_.get());
  settings_map->SetContentSettingDefaultScope(
      url, url, ContentSettingsType::MEDIASTREAM_MIC, CONTENT_SETTING_BLOCK);
  PermissionsTabHelper* tab_helper =
      PermissionsTabHelper::FromWebState(&web_state_);
  FakePermissionsObserver observer(tab_helper);

  RecordExplicitlyBlockedPermissions(web_state_, settings_map.get(), url,
                                     @[ @(web::PermissionMicrophone) ]);

  if (GetParam().domain_enabled && GetParam().badge_enabled) {
    EXPECT_EQ((std::set<web::Permission>{web::PermissionMicrophone}),
              tab_helper->denied_permissions());
    EXPECT_EQ(1, observer.change_count());
    ASSERT_EQ(1U, infobar_manager()->infobars().size());
    EXPECT_TRUE(infobar()->skip_banner());
    EXPECT_FALSE(infobar()->accepted());
  } else {
    EXPECT_TRUE(tab_helper->denied_permissions().empty());
    EXPECT_EQ(0, observer.change_count());
    EXPECT_TRUE(infobar_manager()->infobars().empty());
  }
}

INSTANTIATE_TEST_SUITE_P(AllFlagCombinations,
                         BlockedPermissionsBadgeGatingTest,
                         testing::Values(BlockedBadgeFlagState{false, false},
                                         BlockedBadgeFlagState{true, false},
                                         BlockedBadgeFlagState{false, true},
                                         BlockedBadgeFlagState{true, true}));

// Fixture with both `kDomainLevelSitePermissions` and
// `kBlockedPermissionsBadge` enabled and shared helpers for denied-permission
// tracking tests.
class BlockedPermissionsBadgeTabHelperTest : public PermissionsTabHelperTest {
 public:
  BlockedPermissionsBadgeTabHelperTest()
      : PermissionsTabHelperTest(base::test::ScopedFeatureList(
            {kDomainLevelSitePermissions, kBlockedPermissionsBadge})) {
    web_state_.SetCurrentURL(GURL(kTestURL));
  }

 protected:
  // Returns the `PermissionsTabHelper` attached to `web_state_`.
  PermissionsTabHelper* tab_helper() {
    return PermissionsTabHelper::FromWebState(&web_state_);
  }

  // Returns the `HostContentSettingsMap` for `profile_`.
  scoped_refptr<HostContentSettingsMap> settings_map() {
    return ios::HostContentSettingsMapFactory::GetForProfile(profile_.get());
  }

  // Dispatches `OnNavigationFinished` on `web_state_` with the given flags.
  void FinishNavigation(bool has_committed, bool is_same_document) {
    web::FakeNavigationContext context;
    context.SetHasCommitted(has_committed);
    context.SetIsSameDocument(is_same_document);
    web_state_.OnNavigationFinished(&context);
  }

  // Presents a microphone permission dialog at `kTestURL`, updates the
  // committed URL to `committed_url_after`, and resolves it with `decision`.
  void CompletePermissionDialog(PermissionDialogDecision decision,
                                const GURL& committed_url_after) {
    web_state_.SetCurrentURL(GURL(kTestURL));
    base::test::TestFuture<web::PermissionDecision> future;
    tab_helper()->PresentPermissionsDecisionDialogWithCompletionHandler(
        @[ @(web::PermissionMicrophone) ],
        base::CallbackToBlock(future.GetCallback()));
    OverlayRequestQueue* queue = OverlayRequestQueue::FromWebState(
        &web_state_, OverlayModality::kWebContentArea);
    ASSERT_EQ(1U, queue->size());
    web_state_.SetCurrentURL(committed_url_after);
    queue->front_request()->GetCallbackManager()->SetCompletionResponse(
        OverlayResponse::CreateWithInfo<PermissionsDialogResponse>(decision));
    queue->CancelAllRequests();
    ASSERT_TRUE(future.Wait());
  }

  FakePermissionsObserver observer_{tab_helper()};
};

// Tests adding, deduplicating, and clearing denied permissions via content
// setting updates (including reverting to a wildcard global-default block).
TEST_F(BlockedPermissionsBadgeTabHelperTest,
       DeduplicatesAndClearsOnContentSettingUpdate) {
  const GURL url(kTestURL);
  settings_map()->SetContentSettingDefaultScope(
      url, url, ContentSettingsType::MEDIASTREAM_MIC, CONTENT_SETTING_BLOCK);
  settings_map()->SetContentSettingDefaultScope(
      url, url, ContentSettingsType::MEDIASTREAM_CAMERA, CONTENT_SETTING_BLOCK);

  tab_helper()->RecordDeniedPermissions({web::PermissionMicrophone});
  tab_helper()->RecordDeniedPermissions({web::PermissionMicrophone});
  EXPECT_EQ((std::set<web::Permission>{web::PermissionMicrophone}),
            tab_helper()->denied_permissions());
  EXPECT_EQ(1, observer_.change_count());
  ASSERT_EQ(1U, infobar_manager()->infobars().size());
  EXPECT_TRUE(infobar()->skip_banner());
  EXPECT_FALSE(infobar()->accepted());

  tab_helper()->RecordDeniedPermissions({web::PermissionCamera});
  EXPECT_EQ((std::set<web::Permission>{web::PermissionCamera,
                                       web::PermissionMicrophone}),
            tab_helper()->denied_permissions());
  EXPECT_EQ(2, observer_.change_count());
  EXPECT_EQ(1U, infobar_manager()->infobars().size());

  // Allowing microphone clears only microphone and keeps the infobar for
  // camera.
  settings_map()->SetContentSettingDefaultScope(
      url, url, ContentSettingsType::MEDIASTREAM_MIC, CONTENT_SETTING_ALLOW);
  EXPECT_EQ((std::set<web::Permission>{web::PermissionCamera}),
            tab_helper()->denied_permissions());
  EXPECT_EQ(3, observer_.change_count());
  EXPECT_EQ(1U, infobar_manager()->infobars().size());

  // Deleting the explicit camera exception when the global default is BLOCK
  // leaves no per-site exception, so camera is cleared and the infobar removed.
  settings_map()->SetDefaultContentSetting(
      ContentSettingsType::MEDIASTREAM_CAMERA, CONTENT_SETTING_BLOCK);
  EXPECT_EQ((std::set<web::Permission>{web::PermissionCamera}),
            tab_helper()->denied_permissions());
  settings_map()->SetContentSettingDefaultScope(
      url, url, ContentSettingsType::MEDIASTREAM_CAMERA,
      CONTENT_SETTING_DEFAULT);
  EXPECT_TRUE(tab_helper()->denied_permissions().empty());
  EXPECT_EQ(4, observer_.change_count());
  EXPECT_TRUE(infobar_manager()->infobars().empty());
}

// Tests that denied permissions survive uncommitted and same-document
// navigations, and are cleared on committed cross-document navigations.
TEST_F(BlockedPermissionsBadgeTabHelperTest, ClearedOnNavigation) {
  tab_helper()->RecordDeniedPermissions({web::PermissionMicrophone});
  ASSERT_EQ(1U, infobar_manager()->infobars().size());

  FinishNavigation(/*has_committed=*/false, /*is_same_document=*/false);
  EXPECT_FALSE(tab_helper()->denied_permissions().empty());
  EXPECT_EQ(1U, infobar_manager()->infobars().size());

  FinishNavigation(/*has_committed=*/true, /*is_same_document=*/true);
  EXPECT_FALSE(tab_helper()->denied_permissions().empty());
  EXPECT_EQ(1U, infobar_manager()->infobars().size());

  FinishNavigation(/*has_committed=*/true, /*is_same_document=*/false);
  EXPECT_TRUE(tab_helper()->denied_permissions().empty());
  EXPECT_TRUE(infobar_manager()->infobars().empty());
  EXPECT_EQ(2, observer_.change_count());
}

// Tests coexistence between a denied permission and an allowed permission on
// the same document, including recording a denial while `WebState` still
// reports `Allowed` (modeling async `WKWebView` capture revocation).
TEST_F(BlockedPermissionsBadgeTabHelperTest, CoexistsWithAllowedPermission) {
  tab_helper()->RecordDeniedPermissions({web::PermissionMicrophone});
  ASSERT_EQ(1U, infobar_manager()->infobars().size());
  EXPECT_FALSE(infobar()->accepted());

  // Granting camera replaces the silent infobar with an accepted one and queues
  // a banner for camera while keeping microphone denied.
  web_state_.SetStateForPermission(web::PermissionStateAllowed,
                                   web::PermissionCamera);
  task_environment_.FastForwardBy(kTimeoutDelay);
  ASSERT_EQ(1U, infobar_manager()->infobars().size());
  EXPECT_TRUE(infobar()->accepted());
  EXPECT_FALSE(infobar()->skip_banner());
  ASSERT_EQ(1U, [recently_accessible_permissions() count]);
  EXPECT_EQ(recently_accessible_permissions()[0].unsignedIntegerValue,
            web::PermissionCamera);
  EXPECT_EQ(1U, OverlayRequestQueue::FromWebState(
                    &web_state_, OverlayModality::kInfobarBanner)
                    ->size());
  EXPECT_EQ((std::set<web::Permission>{web::PermissionMicrophone}),
            tab_helper()->denied_permissions());

  // Recording camera as denied while `WebState` still reports `Allowed` must
  // retain it once the async transition to `NotAccessible` completes.
  tab_helper()->RecordDeniedPermissions({web::PermissionCamera});
  EXPECT_EQ((std::set<web::Permission>{web::PermissionCamera,
                                       web::PermissionMicrophone}),
            tab_helper()->denied_permissions());
  web_state_.SetStateForPermission(web::PermissionStateNotAccessible,
                                   web::PermissionCamera);
  ASSERT_EQ(1U, infobar_manager()->infobars().size());
  EXPECT_FALSE(infobar()->accepted());
  EXPECT_EQ((std::set<web::Permission>{web::PermissionCamera,
                                       web::PermissionMicrophone}),
            tab_helper()->denied_permissions());

  // Becoming allowed removes microphone from `denied_permissions()`.
  web_state_.SetStateForPermission(web::PermissionStateAllowed,
                                   web::PermissionMicrophone);
  EXPECT_EQ((std::set<web::Permission>{web::PermissionCamera}),
            tab_helper()->denied_permissions());
  EXPECT_EQ(3, observer_.change_count());
  EXPECT_TRUE(infobar()->accepted());
}

// Tests that tapping `kDontAllow` in the permissions dialog records the denied
// permission when on the same origin, while dismissal and cross-origin
// responses do not.
TEST_F(BlockedPermissionsBadgeTabHelperTest,
       PresentDialogDontAllowRecordsDeniedPermission) {
  ASSERT_NO_FATAL_FAILURE(CompletePermissionDialog(
      PermissionDialogDecision::kDismissed, GURL(kTestURL)));
  EXPECT_TRUE(tab_helper()->denied_permissions().empty());

  ASSERT_NO_FATAL_FAILURE(CompletePermissionDialog(
      PermissionDialogDecision::kDontAllow, GURL(kOtherTestURL)));
  EXPECT_TRUE(tab_helper()->denied_permissions().empty());

  ASSERT_NO_FATAL_FAILURE(CompletePermissionDialog(
      PermissionDialogDecision::kDontAllow, GURL(kTestURL)));
  EXPECT_EQ((std::set<web::Permission>{web::PermissionMicrophone}),
            tab_helper()->denied_permissions());
  ASSERT_EQ(1U, infobar_manager()->infobars().size());
  EXPECT_TRUE(infobar()->skip_banner());
}

// Tests that externally removing the infobar clears `denied_permissions()` and
// notifies observers, and that tearing down the tab helper notifies
// `PermissionsTabHelperDestroyed` without firing a change event while
// `IsBeingDestroyed()` is true.
TEST_F(BlockedPermissionsBadgeTabHelperTest,
       ClearsOnInfoBarRemovalAndNotifiesOnDestruction) {
  tab_helper()->RecordDeniedPermissions({web::PermissionMicrophone});
  ASSERT_EQ(1U, infobar_manager()->infobars().size());
  infobar_manager()->RemoveInfoBar(infobar());
  EXPECT_TRUE(tab_helper()->denied_permissions().empty());
  EXPECT_EQ(2, observer_.change_count());

  std::optional<DestroyingFakeWebState> local_web_state;
  local_web_state.emplace();
  ConfigureWebState(&local_web_state.value());
  local_web_state->SetCurrentURL(GURL(kTestURL));
  PermissionsTabHelper* local_tab_helper =
      PermissionsTabHelper::FromWebState(&local_web_state.value());
  FakePermissionsObserver local_observer(local_tab_helper);
  local_tab_helper->RecordDeniedPermissions({web::PermissionMicrophone});
  EXPECT_EQ(1, local_observer.change_count());

  // Mirror `WebStateImpl` teardown: `IsBeingDestroyed()` becomes true before
  // `InfoBarManagerImpl` removes infobars and before `PermissionsTabHelper` is
  // destroyed.
  local_web_state->SetIsBeingDestroyed(true);
  InfoBarManagerImpl::FromWebState(&local_web_state.value())
      ->RemoveAllInfoBars(/*animate=*/false);
  EXPECT_EQ(1, local_observer.change_count());
  local_web_state.reset();
  EXPECT_TRUE(local_observer.destroyed());
  EXPECT_EQ(1, local_observer.change_count());
}

// Tests that granting a permission after recording a denial replaces the
// infobar without crashing when `InfobarOverlayRequestInserter` is absent (as
// on non-standard-navigation `WebState`s).
TEST_F(BlockedPermissionsBadgeTabHelperTest,
       GrantAfterDenialWithoutOverlayInserterDoesNotCrash) {
  web::FakeWebState local_web_state;
  ConfigureWebState(&local_web_state, /*attach_overlay_inserter=*/false);
  local_web_state.SetCurrentURL(GURL(kTestURL));
  PermissionsTabHelper* local_tab_helper =
      PermissionsTabHelper::FromWebState(&local_web_state);
  infobars::InfoBarManager* local_infobar_manager =
      InfoBarManagerImpl::FromWebState(&local_web_state);

  local_tab_helper->RecordDeniedPermissions({web::PermissionMicrophone});
  ASSERT_EQ(1U, local_infobar_manager->infobars().size());
  EXPECT_FALSE(static_cast<InfoBarIOS*>(local_infobar_manager->infobars()[0])
                   ->accepted());

  local_web_state.SetStateForPermission(web::PermissionStateAllowed,
                                        web::PermissionCamera);
  task_environment_.FastForwardBy(kTimeoutDelay);
  ASSERT_EQ(1U, local_infobar_manager->infobars().size());
  EXPECT_TRUE(static_cast<InfoBarIOS*>(local_infobar_manager->infobars()[0])
                  ->accepted());
  EXPECT_EQ(0U, OverlayRequestQueue::FromWebState(
                    &local_web_state, OverlayModality::kInfobarBanner)
                    ->size());
}
