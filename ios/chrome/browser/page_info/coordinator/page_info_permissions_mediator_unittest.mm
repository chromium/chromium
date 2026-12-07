// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/page_info/coordinator/page_info_permissions_mediator.h"

#import "base/test/metrics/histogram_tester.h"
#import "base/test/scoped_feature_list.h"
#import "components/content_settings/core/browser/host_content_settings_map.h"
#import "components/content_settings/core/common/content_settings.h"
#import "components/content_settings/core/common/content_settings_types.h"
#import "ios/chrome/browser/content_settings/model/host_content_settings_map_factory.h"
#import "ios/chrome/browser/permissions/model/permissions_metrics.h"
#import "ios/chrome/browser/permissions/ui_bundled/permission_info.h"
#import "ios/chrome/browser/permissions/ui_bundled/permissions_consumer.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/shared/public/commands/page_info_commands.h"
#import "ios/chrome/browser/shared/public/features/features.h"
#import "ios/web/public/permissions/permissions.h"
#import "ios/web/public/test/fakes/fake_navigation_context.h"
#import "ios/web/public/test/fakes/fake_web_state.h"
#import "ios/web/public/test/web_task_environment.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"
#import "url/gurl.h"

namespace {
constexpr char kTestUrl[] = "https://example.com/";
constexpr char kSameOriginUrl[] = "https://example.com/other_page";
constexpr char kOtherOriginUrl[] = "https://attacker.test/";
}  // namespace

// Tests for Permissions mediator for the page info.
class PageInfoPermissionsTest : public PlatformTest {
 protected:
  PageInfoPermissionsTest() {}

  ~PageInfoPermissionsTest() override { [mediator_ disconnect]; }

  void SetUp() override {
    PlatformTest::SetUp();
    profile_ = TestProfileIOS::Builder().Build();
    fake_web_state_ = std::make_unique<web::FakeWebState>();
    fake_web_state_->SetCurrentURL(GURL(kTestUrl));
    web::WebState* web_state_ = fake_web_state_.get();

    // Initialize camera state to Allowed but keeps microphone state
    // NotAccessible.
    web_state_->SetStateForPermission(web::PermissionStateAllowed,
                                      web::PermissionCamera);
    web_state_->SetStateForPermission(web::PermissionStateNotAccessible,
                                      web::PermissionMicrophone);

    ReopenMediator();
  }

  // Replaces the mediator with one opened on the currently committed URL, as
  // if Page Info was reopened.
  void ReopenMediator() {
    [mediator_ disconnect];
    mediator_ = [[PageInfoPermissionsMediator alloc]
              initWithWebState:fake_web_state_.get()
        hostContentSettingsMap:settings_map()];
  }

  PageInfoPermissionsMediator* mediator() { return mediator_; }

  web::WebState* web_state() { return fake_web_state_.get(); }

  web::FakeWebState* fake_web_state() { return fake_web_state_.get(); }

  // Returns a `PermissionInfo` for `permission` with `state` and `setting`.
  PermissionInfo* CreatePermissionInfo(
      web::Permission permission,
      web::PermissionState state,
      SitePermissionSetting setting = SitePermissionSetting::kAllowOnce) {
    PermissionInfo* permission_info = [[PermissionInfo alloc] init];
    permission_info.permission = permission;
    permission_info.state = state;
    permission_info.setting = setting;
    return permission_info;
  }

  // Destroys the web state, notifying its observers.
  void DestroyWebState() { fake_web_state_.reset(); }

  // Simulates a navigation finishing in the web state.
  void FinishNavigation(bool has_committed, bool is_same_document) {
    web::FakeNavigationContext context;
    context.SetWebState(fake_web_state_.get());
    context.SetHasCommitted(has_committed);
    context.SetIsSameDocument(is_same_document);
    fake_web_state_->OnNavigationFinished(&context);
  }

  HostContentSettingsMap* settings_map() {
    return ios::HostContentSettingsMapFactory::GetForProfile(profile_.get())
        .get();
  }

 private:
  web::WebTaskEnvironment task_environment_;
  std::unique_ptr<TestProfileIOS> profile_;
  std::unique_ptr<web::FakeWebState> fake_web_state_;
  PageInfoPermissionsMediator* mediator_;
};

// Test that `updatePermissionInfo:` updates correctly the web state
// permission.
TEST_F(PageInfoPermissionsTest, TestUpdateStateForPermission) {
  PermissionInfo* permissionDescription = [[PermissionInfo alloc] init];
  permissionDescription.permission = web::PermissionCamera;
  permissionDescription.state = web::PermissionStateBlocked;

  [mediator() updatePermissionInfo:permissionDescription];
  ASSERT_EQ(web_state()->GetStateForPermission(web::PermissionCamera),
            web::PermissionStateBlocked);
}

// Test that `updatePermissionInfo:` persists Always Allow, Never Allow,
// and Allow Once to `HostContentSettingsMap`, updates the web state, and
// records metrics when `kDomainLevelSitePermissions` is enabled.
TEST_F(PageInfoPermissionsTest, TestUpdateSettingForPermission) {
  base::test::ScopedFeatureList feature_list(kDomainLevelSitePermissions);
  base::HistogramTester histogram_tester;
  GURL url(kTestUrl);

  // Select Always Allow for Camera.
  PermissionInfo* cameraAlwaysAllow = [[PermissionInfo alloc] init];
  cameraAlwaysAllow.permission = web::PermissionCamera;
  cameraAlwaysAllow.state = web::PermissionStateAllowed;
  cameraAlwaysAllow.setting = SitePermissionSetting::kAlwaysAllow;
  [mediator() updatePermissionInfo:cameraAlwaysAllow];

  EXPECT_EQ(web_state()->GetStateForPermission(web::PermissionCamera),
            web::PermissionStateAllowed);
  EXPECT_EQ(settings_map()->GetContentSetting(
                url, url, ContentSettingsType::MEDIASTREAM_CAMERA),
            CONTENT_SETTING_ALLOW);
  histogram_tester.ExpectBucketCount(
      kPermissionPageInfoSettingChangedCameraHistogram,
      IOSPermissionSetting::kAlwaysAllow, 1);

  // Select Never Allow for Camera.
  PermissionInfo* cameraNeverAllow = [[PermissionInfo alloc] init];
  cameraNeverAllow.permission = web::PermissionCamera;
  cameraNeverAllow.state = web::PermissionStateNotAccessible;
  cameraNeverAllow.setting = SitePermissionSetting::kNeverAllow;
  [mediator() updatePermissionInfo:cameraNeverAllow];

  EXPECT_EQ(web_state()->GetStateForPermission(web::PermissionCamera),
            web::PermissionStateNotAccessible);
  EXPECT_EQ(settings_map()->GetContentSetting(
                url, url, ContentSettingsType::MEDIASTREAM_CAMERA),
            CONTENT_SETTING_BLOCK);
  histogram_tester.ExpectBucketCount(
      kPermissionPageInfoSettingChangedCameraHistogram,
      IOSPermissionSetting::kNeverAllow, 1);

  // Select Allow Once for Camera.
  PermissionInfo* cameraAllowOnce = [[PermissionInfo alloc] init];
  cameraAllowOnce.permission = web::PermissionCamera;
  cameraAllowOnce.state = web::PermissionStateAllowed;
  cameraAllowOnce.setting = SitePermissionSetting::kAllowOnce;
  [mediator() updatePermissionInfo:cameraAllowOnce];

  EXPECT_EQ(web_state()->GetStateForPermission(web::PermissionCamera),
            web::PermissionStateAllowed);
  EXPECT_EQ(settings_map()->GetContentSetting(
                url, url, ContentSettingsType::MEDIASTREAM_CAMERA),
            CONTENT_SETTING_ASK);
  histogram_tester.ExpectBucketCount(
      kPermissionPageInfoSettingChangedCameraHistogram,
      IOSPermissionSetting::kAllowOnce, 1);
  histogram_tester.ExpectTotalCount(
      kPermissionPageInfoSettingChangedCameraHistogram, 3);
  histogram_tester.ExpectTotalCount("IOS.Permission.PageInfo.Events", 3);
}

// Test that setting a consumer when `kDomainLevelSitePermissions` is enabled
// dispatches the resolved `SitePermissionSetting` for accessible permissions.
TEST_F(PageInfoPermissionsTest, TestDispatchInitialPermissionSettings) {
  base::test::ScopedFeatureList feature_list(kDomainLevelSitePermissions);
  GURL url(kTestUrl);
  settings_map()->SetContentSettingDefaultScope(
      url, url, ContentSettingsType::MEDIASTREAM_CAMERA, CONTENT_SETTING_ALLOW);

  id consumer = OCMProtocolMock(@protocol(PermissionsConsumer));
  OCMExpect([consumer
      setPermissionsInfo:[OCMArg checkWithBlock:^BOOL(
                                     NSArray<PermissionInfo*>* infos) {
        if (infos.count != 1) {
          return NO;
        }
        PermissionInfo* info = infos.firstObject;
        return info.permission == web::PermissionCamera &&
               info.state == web::PermissionStateAllowed &&
               info.setting == SitePermissionSetting::kAlwaysAllow;
      }]]);

  mediator().consumer = consumer;
  EXPECT_OCMOCK_VERIFY(consumer);
}

// Test that when web state permission is blocked, the domain setting resolves
// to `kNeverAllow` even if HostContentSettingsMap has `CONTENT_SETTING_ALLOW`.
TEST_F(PageInfoPermissionsTest, TestBlockedWebStateWithAllowContentSetting) {
  base::test::ScopedFeatureList feature_list(kDomainLevelSitePermissions);
  GURL url(kTestUrl);
  settings_map()->SetContentSettingDefaultScope(
      url, url, ContentSettingsType::MEDIASTREAM_CAMERA, CONTENT_SETTING_ALLOW);
  web_state()->SetStateForPermission(web::PermissionStateBlocked,
                                     web::PermissionCamera);

  id consumer = OCMProtocolMock(@protocol(PermissionsConsumer));
  OCMExpect([consumer
      setPermissionsInfo:[OCMArg checkWithBlock:^BOOL(
                                     NSArray<PermissionInfo*>* infos) {
        if (infos.count != 1) {
          return NO;
        }
        PermissionInfo* info = infos.firstObject;
        return info.permission == web::PermissionCamera &&
               info.state == web::PermissionStateBlocked &&
               info.setting == SitePermissionSetting::kNeverAllow;
      }]]);

  mediator().consumer = consumer;
  EXPECT_OCMOCK_VERIFY(consumer);
}

// Test that when web state permission is blocked and HostContentSettingsMap
// is default/ask, the domain setting resolves to `kNeverAllow`.
TEST_F(PageInfoPermissionsTest, TestBlockedWebStateWithAskContentSetting) {
  base::test::ScopedFeatureList feature_list(kDomainLevelSitePermissions);
  GURL url(kTestUrl);
  settings_map()->SetContentSettingDefaultScope(
      url, url, ContentSettingsType::MEDIASTREAM_CAMERA, CONTENT_SETTING_ASK);
  web_state()->SetStateForPermission(web::PermissionStateBlocked,
                                     web::PermissionCamera);

  id consumer = OCMProtocolMock(@protocol(PermissionsConsumer));
  OCMExpect([consumer
      setPermissionsInfo:[OCMArg checkWithBlock:^BOOL(
                                     NSArray<PermissionInfo*>* infos) {
        if (infos.count != 1) {
          return NO;
        }
        PermissionInfo* info = infos.firstObject;
        return info.permission == web::PermissionCamera &&
               info.state == web::PermissionStateBlocked &&
               info.setting == SitePermissionSetting::kNeverAllow;
      }]]);

  mediator().consumer = consumer;
  EXPECT_OCMOCK_VERIFY(consumer);
}

// Test that an invalid URL safely defaults to `kAllowOnce` and does not crash
// or modify `HostContentSettingsMap`.
TEST_F(PageInfoPermissionsTest, TestInvalidUrlHandling) {
  base::test::ScopedFeatureList feature_list(kDomainLevelSitePermissions);
  fake_web_state()->SetCurrentURL(GURL());
  ReopenMediator();

  id consumer = OCMProtocolMock(@protocol(PermissionsConsumer));
  OCMExpect([consumer
      setPermissionsInfo:[OCMArg checkWithBlock:^BOOL(
                                     NSArray<PermissionInfo*>* infos) {
        if (infos.count != 1) {
          return NO;
        }
        PermissionInfo* info = infos.firstObject;
        return info.permission == web::PermissionCamera &&
               info.setting == SitePermissionSetting::kAllowOnce;
      }]]);

  mediator().consumer = consumer;
  EXPECT_OCMOCK_VERIFY(consumer);

  PermissionInfo* cameraAlwaysAllow = [[PermissionInfo alloc] init];
  cameraAlwaysAllow.permission = web::PermissionCamera;
  cameraAlwaysAllow.setting = SitePermissionSetting::kAlwaysAllow;
  // Should not crash when persisting with an invalid URL.
  [mediator() updatePermissionInfo:cameraAlwaysAllow];
}

// Test that a permission with `PermissionStateNotAccessible` is still
// dispatched when a site-specific content setting exists.
TEST_F(PageInfoPermissionsTest,
       TestNotAccessibleWebStateWithSiteExceptionDispatchesPermissionInfo) {
  base::test::ScopedFeatureList feature_list(kDomainLevelSitePermissions);
  GURL url(kTestUrl);
  web_state()->SetStateForPermission(web::PermissionStateNotAccessible,
                                     web::PermissionCamera);
  settings_map()->SetContentSettingDefaultScope(
      url, url, ContentSettingsType::MEDIASTREAM_CAMERA, CONTENT_SETTING_BLOCK);

  id consumer = OCMProtocolMock(@protocol(PermissionsConsumer));
  OCMExpect([consumer
      setPermissionsInfo:[OCMArg checkWithBlock:^BOOL(
                                     NSArray<PermissionInfo*>* infos) {
        if (infos.count != 1) {
          return NO;
        }
        PermissionInfo* info = infos.firstObject;
        return info.permission == web::PermissionCamera &&
               info.state == web::PermissionStateNotAccessible &&
               info.setting == SitePermissionSetting::kNeverAllow;
      }]]);

  mediator().consumer = consumer;
  EXPECT_OCMOCK_VERIFY(consumer);
}

// Tests that a permission change made after the page navigated to another
// origin is dropped: nothing is persisted for either origin, the web state is
// not updated and no metric is recorded.
TEST_F(PageInfoPermissionsTest,
       TestCrossOriginNavigationBlocksPermissionChange) {
  base::test::ScopedFeatureList feature_list(kDomainLevelSitePermissions);
  base::HistogramTester histogram_tester;
  const GURL initial_url(kTestUrl);
  const GURL other_url(kOtherOriginUrl);
  fake_web_state()->SetCurrentURL(other_url);

  [mediator() updatePermissionInfo:CreatePermissionInfo(
                                       web::PermissionCamera,
                                       web::PermissionStateAllowed,
                                       SitePermissionSetting::kAlwaysAllow)];

  EXPECT_EQ(settings_map()->GetContentSetting(
                other_url, other_url, ContentSettingsType::MEDIASTREAM_CAMERA),
            CONTENT_SETTING_ASK);
  EXPECT_EQ(
      settings_map()->GetContentSetting(
          initial_url, initial_url, ContentSettingsType::MEDIASTREAM_CAMERA),
      CONTENT_SETTING_ASK);
  histogram_tester.ExpectTotalCount(
      kPermissionPageInfoSettingChangedCameraHistogram, 0);

  // A blocking change must not reach the web state of the other origin either.
  [mediator() updatePermissionInfo:CreatePermissionInfo(
                                       web::PermissionCamera,
                                       web::PermissionStateBlocked,
                                       SitePermissionSetting::kNeverAllow)];
  EXPECT_EQ(web_state()->GetStateForPermission(web::PermissionCamera),
            web::PermissionStateAllowed);
}

// Tests that a permission change is still applied after a navigation that
// stays on the same origin (e.g. a same-document URL change).
TEST_F(PageInfoPermissionsTest,
       TestSameOriginNavigationAllowsPermissionChange) {
  base::test::ScopedFeatureList feature_list(kDomainLevelSitePermissions);
  const GURL same_origin_url(kSameOriginUrl);
  fake_web_state()->SetCurrentURL(same_origin_url);

  [mediator() updatePermissionInfo:CreatePermissionInfo(
                                       web::PermissionCamera,
                                       web::PermissionStateAllowed,
                                       SitePermissionSetting::kAlwaysAllow)];

  EXPECT_EQ(settings_map()->GetContentSetting(
                same_origin_url, same_origin_url,
                ContentSettingsType::MEDIASTREAM_CAMERA),
            CONTENT_SETTING_ALLOW);
}

// Tests that permission state changes are not forwarded to the consumer once
// another origin committed, as Page Info still describes the initial one.
TEST_F(PageInfoPermissionsTest, TestCrossOriginPermissionStateNotForwarded) {
  id consumer = OCMProtocolMock(@protocol(PermissionsConsumer));
  mediator().consumer = consumer;
  fake_web_state()->SetCurrentURL(GURL(kOtherOriginUrl));
  OCMReject([consumer permissionStateChanged:[OCMArg any]]);

  web_state()->SetStateForPermission(web::PermissionStateBlocked,
                                     web::PermissionCamera);

  EXPECT_OCMOCK_VERIFY(consumer);
}

// Tests that permission changes still apply on a page with an opaque origin
// (e.g. `about:blank`) as long as the committed URL did not change.
TEST_F(PageInfoPermissionsTest, TestOpaqueOriginAllowsPermissionChange) {
  fake_web_state()->SetCurrentURL(GURL("about:blank"));
  ReopenMediator();

  [mediator()
      updatePermissionInfo:CreatePermissionInfo(web::PermissionCamera,
                                                web::PermissionStateBlocked)];

  EXPECT_EQ(web_state()->GetStateForPermission(web::PermissionCamera),
            web::PermissionStateBlocked);
}

// Tests that a committed cross-document navigation closes Page Info.
TEST_F(PageInfoPermissionsTest, TestCrossDocumentNavigationHidesPageInfo) {
  id handler = OCMStrictProtocolMock(@protocol(PageInfoCommands));
  mediator().pageInfoHandler = handler;
  OCMExpect([handler hidePageInfo]);

  FinishNavigation(/*has_committed=*/true, /*is_same_document=*/false);

  EXPECT_OCMOCK_VERIFY(handler);
}

// Tests that same-document and uncommitted navigations keep Page Info open.
TEST_F(PageInfoPermissionsTest, TestNonCommittingNavigationKeepsPageInfo) {
  id handler = OCMStrictProtocolMock(@protocol(PageInfoCommands));
  mediator().pageInfoHandler = handler;

  FinishNavigation(/*has_committed=*/true, /*is_same_document=*/true);
  FinishNavigation(/*has_committed=*/false, /*is_same_document=*/false);

  EXPECT_OCMOCK_VERIFY(handler);
}

// Tests that hiding the web state keeps Page Info open: it also happens when a
// full-screen flow is presented over Page Info, and permission changes stay
// bound to the original web state anyway.
TEST_F(PageInfoPermissionsTest, TestWebStateHiddenKeepsPageInfo) {
  id handler = OCMStrictProtocolMock(@protocol(PageInfoCommands));
  mediator().pageInfoHandler = handler;

  web_state()->WasHidden();

  EXPECT_OCMOCK_VERIFY(handler);
}

// Tests that destroying the web state closes Page Info.
TEST_F(PageInfoPermissionsTest, TestWebStateDestroyedHidesPageInfo) {
  id handler = OCMStrictProtocolMock(@protocol(PageInfoCommands));
  mediator().pageInfoHandler = handler;
  OCMExpect([handler hidePageInfo]);

  DestroyWebState();

  EXPECT_OCMOCK_VERIFY(handler);
}
