// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/badges/ui_bundled/badge_mediator.h"

#import <map>
#import <vector>

#import "base/apple/foundation_util.h"
#import "base/containers/flat_map.h"
#import "base/memory/raw_ptr.h"
#import "base/strings/utf_string_conversions.h"
#import "base/test/scoped_feature_list.h"
#import "ios/chrome/browser/badges/ui_bundled/badge_button.h"
#import "ios/chrome/browser/badges/ui_bundled/badge_button_factory.h"
#import "ios/chrome/browser/badges/ui_bundled/badge_constants.h"
#import "ios/chrome/browser/badges/ui_bundled/badge_consumer.h"
#import "ios/chrome/browser/badges/ui_bundled/badge_item.h"
#import "ios/chrome/browser/badges/ui_bundled/badge_tappable_item.h"
#import "ios/chrome/browser/badges/ui_bundled/badge_type.h"
#import "ios/chrome/browser/badges/ui_bundled/badge_type_util.h"
#import "ios/chrome/browser/badges/ui_bundled/badge_view_controller.h"
#import "ios/chrome/browser/badges/ui_bundled/badge_view_visibility_delegate.h"
#import "ios/chrome/browser/infobars/model/badge_state.h"
#import "ios/chrome/browser/infobars/model/infobar_badge_tab_helper.h"
#import "ios/chrome/browser/infobars/model/infobar_badge_tab_helper_delegate.h"
#import "ios/chrome/browser/infobars/model/infobar_ios.h"
#import "ios/chrome/browser/infobars/model/infobar_manager_impl.h"
#import "ios/chrome/browser/infobars/model/infobar_type.h"
#import "ios/chrome/browser/infobars/model/test/fake_infobar_ios.h"
#import "ios/chrome/browser/infobars/ui_bundled/test_infobar_delegate.h"
#import "ios/chrome/browser/intelligence/features/features.h"
#import "ios/chrome/browser/overlays/model/public/common/infobars/infobar_overlay_request_config.h"
#import "ios/chrome/browser/overlays/model/public/overlay_presenter.h"
#import "ios/chrome/browser/overlays/model/public/overlay_request.h"
#import "ios/chrome/browser/overlays/model/public/overlay_request_queue.h"
#import "ios/chrome/browser/overlays/model/test/fake_overlay_presentation_context.h"
#import "ios/chrome/browser/permissions/model/permissions_tab_helper.h"
#import "ios/chrome/browser/shared/model/browser/test/test_browser.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/shared/model/web_state_list/web_state_list.h"
#import "ios/chrome/browser/shared/model/web_state_list/web_state_opener.h"
#import "ios/chrome/browser/shared/public/commands/browser_coordinator_commands.h"
#import "ios/chrome/browser/shared/public/commands/page_info_commands.h"
#import "ios/chrome/browser/shared/public/features/features.h"
#import "ios/chrome/common/ui/colors/semantic_color_names.h"
#import "ios/web/public/test/fakes/fake_navigation_manager.h"
#import "ios/web/public/test/fakes/fake_web_state.h"
#import "ios/web/public/test/web_task_environment.h"
#import "ios/web/public/web_state_user_data.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"

namespace {
// The two infobar types used in tests. Both support badges.
constexpr InfobarType kFirstInfobarType = InfobarType::kInfobarTypePermissions;
constexpr BadgeType kFirstInfobarBadgeType = kBadgeTypePermissionsCamera;
constexpr std::u16string_view kFirstInfobarMessageText =
    u"FakeInfobarDelegate1";
constexpr InfobarType kSecondInfobarType = InfobarType::kInfobarTypeTranslate;
constexpr std::u16string_view kSecondInfobarMessageText =
    u"FakeInfobarDelegate2";
// Parameters used for BadgeMediator test fixtures.
enum class TestParam {
  kNormal,
  kOffTheRecord,
};

// Expected `BadgeType` and accepted flag for `ExpectDisplayedBadges`.
struct ExpectedBadge {
  BadgeType type;
  bool accepted;
};

// Verifies that `actual` matches `expected` in order, type, and accepted state.
void ExpectDisplayedBadges(NSArray<id<BadgeItem>>* actual,
                           const std::vector<ExpectedBadge>& expected) {
  ASSERT_EQ(expected.size(), actual.count);
  for (size_t i = 0; i < expected.size(); ++i) {
    SCOPED_TRACE(testing::Message() << "badge index " << i);
    EXPECT_EQ(expected[i].type, actual[i].badgeType);
    EXPECT_EQ(expected[i].accepted,
              (actual[i].badgeState & BadgeStateAccepted) != 0);
  }
}

// Holds a `ScopedFeatureList` initialized before `WebTaskEnvironment` starts.
struct ScopedFeatureListInit {
  explicit ScopedFeatureListInit(
      const base::flat_map<base::test::FeatureRef, bool>& feature_states) {
    feature_list.InitWithFeatureStates(feature_states);
  }
  base::test::ScopedFeatureList feature_list;
};
}  // namespace

// Fake of BadgeViewVisibilityDelegate recording visibility and pill state.
@interface FakeBadgeViewVisibilityDelegate
    : NSObject <BadgeViewVisibilityDelegate>
@property(nonatomic, assign, getter=isHidden) BOOL hidden;
@property(nonatomic, assign) BOOL requiresHighlightedPill;
@property(nonatomic, assign) int pillUpdateCount;
@property(nonatomic, weak) id<BadgePillBackgroundObserving>
    pillBackgroundObserver;
@end

@implementation FakeBadgeViewVisibilityDelegate
- (void)setBadgeViewHidden:(BOOL)hidden {
  self.hidden = hidden;
}
- (void)setBadgeViewHidden:(BOOL)hidden
    requiresHighlightedPill:(BOOL)requiresHighlightedPill {
  self.hidden = hidden;
  self.requiresHighlightedPill = requiresHighlightedPill;
  self.pillUpdateCount++;
}
@end

// Fake of BadgeConsumer.
@interface FakeBadgeConsumer : NSObject <BadgeConsumer>
@property(nonatomic, strong) id<BadgeItem> displayedBadge;
@property(nonatomic, copy) NSArray<id<BadgeItem>>* displayedBadges;
@property(nonatomic, assign) BOOL hasUnreadBadge;
@end

@implementation FakeBadgeConsumer
@synthesize forceDisabled = _forceDisabled;

- (void)setupWithDisplayedBadge:(id<BadgeItem>)displayedBadgeItem {
  self.displayedBadge = displayedBadgeItem;
  self.displayedBadges = displayedBadgeItem ? @[ displayedBadgeItem ] : @[];
}
- (void)updateDisplayedBadge:(id<BadgeItem>)displayedBadgeItem
                     infoBar:(InfoBarIOS*)infoBar {
  self.displayedBadge = displayedBadgeItem;
  self.displayedBadges = displayedBadgeItem ? @[ displayedBadgeItem ] : @[];
}
- (void)markDisplayedBadgeAsRead:(BOOL)read {
  self.hasUnreadBadge = !read;
}
- (void)updateDisplayedBadges:(NSArray<id<BadgeItem>>*)badgesToDisplay {
  self.displayedBadge = [badgesToDisplay firstObject];
  self.displayedBadges = badgesToDisplay;
}
@end

class BadgeMediatorTest : public testing::TestWithParam<TestParam> {
 protected:
  BadgeMediatorTest()
      : BadgeMediatorTest(
            {{kGeminiKillSwitch, true}, {kPageActionMenu, false}}) {}

  // Initializes `feature_list_init_` before `environment_` is constructed.
  explicit BadgeMediatorTest(
      const base::flat_map<base::test::FeatureRef, bool>& feature_states)
      : feature_list_init_(feature_states),
        badge_consumer_([[FakeBadgeConsumer alloc] init]),
        profile_(TestProfileIOS::Builder().Build()),
        browser_(std::make_unique<TestBrowser>(profile())) {
    overlay_presenter_ = OverlayPresenter::FromBrowser(
        browser(), OverlayModality::kInfobarBanner);
    overlay_presenter_->SetPresentationContext(&overlay_presentation_context_);
    badge_mediator_ =
        [[BadgeMediator alloc] initWithWebStateList:web_state_list()
                                   overlayPresenter:overlay_presenter_];
    badge_mediator_.consumer = badge_consumer_;
    badge_mediator_.active = YES;
  }

  ~BadgeMediatorTest() override {
    overlay_presenter_->SetPresentationContext(nullptr);
    [badge_mediator_ disconnect];
  }

  // Appends a new WebState to the WebStateList and activates it.
  void AppendActivatedWebState() {
    auto web_state = std::make_unique<web::FakeWebState>();
    web_state->SetNavigationManager(
        std::make_unique<web::FakeNavigationManager>());
    web_state->SetBrowserState(profile());
    InfoBarManagerImpl::CreateForWebState(web_state.get());
    InfobarBadgeTabHelper::CreateForWebState(web_state.get());
    OverlayRequestQueue::CreateForWebState(web_state.get());
    PermissionsTabHelper::CreateForWebState(web_state.get());
    web_state_list()->InsertWebState(
        std::move(web_state),
        WebStateList::InsertionParams::Automatic().Activate());
  }

  // Adds an Infobar of `type` to the InfoBarManager and returns the infobar.
  // Pass in different `message_text` to avoid replacing existing infobar.
  InfoBarIOS* AddInfobar(InfobarType type, std::u16string_view message_text) {
    std::unique_ptr<InfoBarIOS> added_infobar =
        std::make_unique<FakeInfobarIOS>(type, std::u16string(message_text));
    InfoBarIOS* infobar = added_infobar.get();
    infobar_manager()->AddInfoBar(std::move(added_infobar));
    return infobar;
  }

  // Removes `infobar` from its manager.
  void RemoveInfobar(InfoBarIOS* infobar) {
    infobar_manager()->RemoveInfoBar(infobar);
  }

  // Returns whether the test fixture is for an incognito BrowserState.
  bool is_off_the_record() const {
    return GetParam() == TestParam::kOffTheRecord;
  }
  // Returns the BrowserState to use for the test fixture.
  ProfileIOS* profile() {
    return is_off_the_record() ? profile_->GetOffTheRecordProfile()
                               : profile_.get();
  }
  // Returns the Browser to use for the test fixture.
  Browser* browser() { return browser_.get(); }
  // Returns the Browser's WebStateList.
  WebStateList* web_state_list() { return browser()->GetWebStateList(); }
  // Returns the active WebState.
  web::WebState* web_state() { return web_state_list()->GetActiveWebState(); }
  // Returns the active WebState's InfoBarManagerImpl.
  InfoBarManagerImpl* infobar_manager() {
    return InfoBarManagerImpl::FromWebState(web_state());
  }
  // Returns the active WebState's InfobarBadgeTabHelper.
  InfobarBadgeTabHelper* tab_helper() {
    return InfobarBadgeTabHelper::FromWebState(web_state());
  }
  // Returns the active WebState's PermissionsTabHelper.
  PermissionsTabHelper* permissions_tab_helper() {
    return PermissionsTabHelper::FromWebState(web_state());
  }

  // Declared before `environment_` so feature overrides outlive it.
  ScopedFeatureListInit feature_list_init_;
  web::WebTaskEnvironment environment_;
  FakeBadgeConsumer* badge_consumer_;
  std::unique_ptr<ProfileIOS> profile_;
  std::unique_ptr<Browser> browser_;
  FakeOverlayPresentationContext overlay_presentation_context_;
  BadgeMediator* badge_mediator_ = nil;
  raw_ptr<OverlayPresenter> overlay_presenter_ = nullptr;
};

// Test that the BadgeMediator responds with no displayed and fullscreen badge
// when there are no Infobars added and the BrowserState is not OffTheRecord.
TEST_P(BadgeMediatorTest, BadgeMediatorTestNoInfobar) {
  AppendActivatedWebState();
  EXPECT_FALSE(badge_consumer_.displayedBadge);
}

// Test that the BadgeMediator responds with one new badge when an infobar is
// added
TEST_P(BadgeMediatorTest, BadgeMediatorTestAddInfobar) {
  AppendActivatedWebState();
  AddInfobar(kFirstInfobarType, kFirstInfobarMessageText);
  ASSERT_TRUE(badge_consumer_.displayedBadge);
  EXPECT_EQ(badge_consumer_.displayedBadge.badgeType, kFirstInfobarBadgeType);
}

// Test that the BadgeMediator handled the removal of the correct badge when two
// infobars are added and then one is removed.
TEST_P(BadgeMediatorTest, BadgeMediatorTestRemoveInfobar) {
  AppendActivatedWebState();
  AddInfobar(kFirstInfobarType, kFirstInfobarMessageText);
  InfoBarIOS* second_infobar =
      AddInfobar(kSecondInfobarType, kSecondInfobarMessageText);
  EXPECT_EQ(badge_consumer_.displayedBadge.badgeType, kBadgeTypeOverflow);
  RemoveInfobar(second_infobar);
  ASSERT_TRUE(badge_consumer_.displayedBadge);
  EXPECT_EQ(badge_consumer_.displayedBadge.badgeType, kFirstInfobarBadgeType);
}

TEST_P(BadgeMediatorTest, BadgeMediatorTestMarkAsRead) {
  AppendActivatedWebState();
  AddInfobar(kFirstInfobarType, kFirstInfobarMessageText);
  // Since there is only one badge, it should be marked as read.
  EXPECT_FALSE(badge_consumer_.hasUnreadBadge);
  AddInfobar(kSecondInfobarType, kSecondInfobarMessageText);
  ASSERT_EQ(kBadgeTypeOverflow, badge_consumer_.displayedBadge.badgeType);
  // Second badge should be unread since the overflow badge is being shown as
  // the displayed badge.
  EXPECT_TRUE(badge_consumer_.hasUnreadBadge);
  tab_helper()->UpdateBadgeForInfobarAccepted(kSecondInfobarType);
  // Second badge should be read since its infobar is accepted.
  EXPECT_FALSE(badge_consumer_.hasUnreadBadge);
}

// Test that the BadgeMediator updates the current badges to none when switching
// to a second WebState after an infobar is added to the first WebState.
TEST_P(BadgeMediatorTest, BadgeMediatorTestSwitchWebState) {
  AppendActivatedWebState();
  AddInfobar(kFirstInfobarType, kFirstInfobarMessageText);
  ASSERT_TRUE(badge_consumer_.displayedBadge);
  EXPECT_EQ(badge_consumer_.displayedBadge.badgeType, kFirstInfobarBadgeType);
  AppendActivatedWebState();
  EXPECT_FALSE(badge_consumer_.displayedBadge);
}

// Test that the BadgeMediator does not inform its consumer of a new infobar if
// the added infobar came from an inactive WebState.
TEST_P(BadgeMediatorTest,
       BadgeMediatorTestSwitchWebStateAndAddInfobarToInactiveWebState) {
  AppendActivatedWebState();
  AddInfobar(kFirstInfobarType, kFirstInfobarMessageText);
  ASSERT_TRUE(badge_consumer_.displayedBadge);
  EXPECT_EQ(badge_consumer_.displayedBadge.badgeType, kFirstInfobarBadgeType);
  AppendActivatedWebState();
  std::unique_ptr<InfoBarIOS> added_infobar = std::make_unique<FakeInfobarIOS>(
      kSecondInfobarType, std::u16string(kSecondInfobarMessageText));
  InfoBarManagerImpl::FromWebState(web_state_list()->GetWebStateAt(0))
      ->AddInfoBar(std::move(added_infobar));
  EXPECT_FALSE(badge_consumer_.displayedBadge);
}

// Test that the BadgeMediator does not inform its consumer of a new infobar it
// has already been disconnected.
TEST_P(BadgeMediatorTest, BadgeMediatorTestDoNotAddInfobarIfWebStateListGone) {
  AppendActivatedWebState();
  ASSERT_FALSE(badge_consumer_.displayedBadge);
  [badge_mediator_ disconnect];
  std::unique_ptr<InfoBarIOS> added_infobar = std::make_unique<FakeInfobarIOS>(
      kSecondInfobarType, std::u16string(kSecondInfobarMessageText));
  InfoBarManagerImpl::FromWebState(web_state_list()->GetActiveWebState())
      ->AddInfoBar(std::move(added_infobar));
  EXPECT_FALSE(badge_consumer_.displayedBadge);
}

// Test that the BadgeMediator updates the badge when it is accepted.
TEST_P(BadgeMediatorTest, BadgeMediatorTestAcceptedBadge) {
  AppendActivatedWebState();
  AddInfobar(kFirstInfobarType, kFirstInfobarMessageText);
  ASSERT_TRUE(badge_consumer_.displayedBadge);
  EXPECT_FALSE(badge_consumer_.displayedBadge.badgeState &= BadgeStateAccepted);

  tab_helper()->UpdateBadgeForInfobarAccepted(kFirstInfobarType);
  EXPECT_TRUE(badge_consumer_.displayedBadge.badgeState &= BadgeStateAccepted);
}

// Test that the BadgeMediator updates the current badges when the starting
// active WebState already has a badge. This simulates an app launch after an
// update when the WebStateList is preserved but the LocationBar (and therefore
// the BadgeMediator) is restarted from scratch.
TEST_P(BadgeMediatorTest, BadgeMediatorTestRestartWithInfobar) {
  AppendActivatedWebState();
  AddInfobar(kFirstInfobarType, kFirstInfobarMessageText);

  // Simulate reload of app, but preservation of WebStateList.
  [badge_mediator_ disconnect];
  badge_mediator_ = nil;
  badge_consumer_ = nil;

  badge_consumer_ = [[FakeBadgeConsumer alloc] init];
  badge_mediator_ =
      [[BadgeMediator alloc] initWithWebStateList:web_state_list()
                                 overlayPresenter:overlay_presenter_];
  badge_mediator_.consumer = badge_consumer_;
  ASSERT_TRUE(badge_consumer_.displayedBadge);
  EXPECT_EQ(badge_consumer_.displayedBadge.badgeType, kFirstInfobarBadgeType);
}

// Test that the BadgeMediator clears its badges when the last WebState is
// detached and a new WebState is added. This test also makes sure that closing
// the last WebState doesn't break anything.
TEST_P(BadgeMediatorTest, BadgeMediatorTestCloseLastTab) {
  AppendActivatedWebState();
  AddInfobar(kFirstInfobarType, kFirstInfobarMessageText);
  ASSERT_TRUE(badge_consumer_.displayedBadge);
  EXPECT_EQ(badge_consumer_.displayedBadge.badgeType, kFirstInfobarBadgeType);
  web_state_list()->DetachWebStateAt(0);
  AppendActivatedWebState();
  ASSERT_FALSE(badge_consumer_.displayedBadge);
}

// Tests that the badge mediator successfully updates the InfobarBadgeTabHelper
// for the active WebState for infobar banner presentation and dismissal.
TEST_P(BadgeMediatorTest, InfobarBannerOverlayObserving) {
  // Add an active WebState at index 0 and add an InfoBar with `type` to the
  // WebState's InfoBarManager, checking that the badge item has been created
  // with the default BadgeState.
  AppendActivatedWebState();
  InfobarType type = kFirstInfobarType;
  InfobarBadgeTabHelper* tab_helper =
      InfobarBadgeTabHelper::FromWebState(web_state());
  InfoBarIOS* infobar = AddInfobar(kFirstInfobarType, kFirstInfobarMessageText);

  std::map<InfobarType, BadgeState> badge_states =
      tab_helper->GetInfobarBadgeStates();
  ASSERT_EQ(1U, badge_states.size());
  ASSERT_TRUE(badge_states.contains(type));
  BadgeState state = badge_states[type];
  ASSERT_FALSE(state & BadgeStatePresented);

  // Simulate the presentation of the infobar banner via OverlayPresenter in the
  // fake presentation context, verifying that the badge state is updated
  // accordingly.
  OverlayRequestQueue* queue = OverlayRequestQueue::FromWebState(
      web_state(), OverlayModality::kInfobarBanner);
  queue->AddRequest(
      OverlayRequest::CreateWithConfig<InfobarOverlayRequestConfig>(
          infobar, InfobarOverlayType::kBanner, infobar->high_priority()));
  badge_states = tab_helper->GetInfobarBadgeStates();
  EXPECT_TRUE(badge_states[type] & BadgeStatePresented);

  // Simulate dismissal of the banner and verify that the badge state is no
  // longer presented.
  queue->CancelAllRequests();
  badge_states = tab_helper->GetInfobarBadgeStates();
  EXPECT_FALSE(badge_states[type] & BadgeStatePresented);
}

// Test that no badge is shown when an autofill or password infobar is added.
TEST_P(BadgeMediatorTest, BadgeMediatorTestNoBadge) {
  AppendActivatedWebState();

  AddInfobar(InfobarType::kInfobarTypePasswordSave, u"FakeInfobar1");
  EXPECT_FALSE(badge_consumer_.displayedBadge);

  AddInfobar(InfobarType::kInfobarTypePasswordUpdate, u"FakeInfobar2");
  EXPECT_FALSE(badge_consumer_.displayedBadge);

  AddInfobar(InfobarType::kInfobarTypeSaveAutofillAddressProfile,
             u"FakeInfobar3");
  EXPECT_FALSE(badge_consumer_.displayedBadge);

  AddInfobar(InfobarType::kInfobarTypeSaveCard, u"FakeInfobar4");
  EXPECT_FALSE(badge_consumer_.displayedBadge);
}

// Tests that tapping the permissions badge dispatches `showPageInfo` when
// `kDomainLevelSitePermissions` is enabled.
TEST_P(BadgeMediatorTest, PermissionsBadgeButtonTappedShowsPageInfo) {
  base::test::ScopedFeatureList feature_list{kDomainLevelSitePermissions};

  AppendActivatedWebState();

  id mock_page_info_handler =
      OCMStrictProtocolMock(@protocol(PageInfoCommands));
  badge_mediator_.pageInfoHandler = mock_page_info_handler;

  OCMExpect([mock_page_info_handler showPageInfo]);

  BadgeButton* button =
      [BadgeButton badgeButtonWithType:kBadgeTypePermissionsCamera];
  [badge_mediator_ permissionsBadgeButtonTapped:button];

  EXPECT_OCMOCK_VERIFY(mock_page_info_handler);
}

INSTANTIATE_TEST_SUITE_P(/* No InstantiationName */,
                         BadgeMediatorTest,
                         testing::Values(TestParam::kNormal,
                                         TestParam::kOffTheRecord));

// Fixture with `kDomainLevelSitePermissions` and `kBlockedPermissionsBadge`
// enabled and `kPageActionMenu` disabled (single-badge mode).
class BadgeMediatorBlockedPermissionsSingleTest : public BadgeMediatorTest {
 protected:
  BadgeMediatorBlockedPermissionsSingleTest()
      : BadgeMediatorTest({{kGeminiKillSwitch, true},
                           {kPageActionMenu, false},
                           {kDomainLevelSitePermissions, true},
                           {kBlockedPermissionsBadge, true}}) {}
};

// Tests that single-badge mode prioritizes blocked over allowed (clearing
// `BadgeStateAccepted`), picks camera over microphone on ties, opens Page Info
// on tap, and survives `PermissionsTabHelper` destruction while observing.
TEST_P(BadgeMediatorBlockedPermissionsSingleTest,
       ShowsBlockedBadgeWithPrecedenceAndOpensPageInfo) {
  AppendActivatedWebState();
  auto* fake_web_state = static_cast<web::FakeWebState*>(web_state());

  permissions_tab_helper()->RecordDeniedPermissions(
      {web::PermissionMicrophone});
  ASSERT_NO_FATAL_FAILURE(
      ExpectDisplayedBadges(badge_consumer_.displayedBadges,
                            {{kBadgeTypePermissionsMicrophoneBlocked, false}}));

  // Allowing camera keeps the blocked microphone badge non-accepted.
  fake_web_state->SetStateForPermission(web::PermissionStateAllowed,
                                        web::PermissionCamera);
  ASSERT_NO_FATAL_FAILURE(
      ExpectDisplayedBadges(badge_consumer_.displayedBadges,
                            {{kBadgeTypePermissionsMicrophoneBlocked, false}}));

  // Blocking camera as well switches to blocked camera (camera wins ties).
  permissions_tab_helper()->RecordDeniedPermissions({web::PermissionCamera});
  ASSERT_NO_FATAL_FAILURE(
      ExpectDisplayedBadges(badge_consumer_.displayedBadges,
                            {{kBadgeTypePermissionsCameraBlocked, false}}));

  // Tapping the blocked badge opens Page Info.
  id mock_page_info_handler =
      OCMStrictProtocolMock(@protocol(PageInfoCommands));
  badge_mediator_.pageInfoHandler = mock_page_info_handler;
  OCMExpect([mock_page_info_handler showPageInfo]);
  BadgeButton* button =
      [BadgeButton badgeButtonWithType:kBadgeTypePermissionsCameraBlocked];
  [badge_mediator_ permissionsBadgeButtonTapped:button];
  EXPECT_OCMOCK_VERIFY(mock_page_info_handler);

  // Removing the infobar clears the badge, and destroying
  // `PermissionsTabHelper` before `BadgeMediator` detaches cleanly via
  // `permissionsTabHelperDestroyed:`. Notify `WebStateDestroyed` first because
  // `PermissionsTabHelper` removes itself from `WebStateObserver` there rather
  // than in its destructor.
  infobar_manager()->RemoveAllInfoBars(/*animate=*/false);
  EXPECT_FALSE(badge_consumer_.displayedBadge);
  permissions_tab_helper()->WebStateDestroyed(web_state());
  web_state()->RemoveUserData(PermissionsTabHelper::UserDataKey());
}

INSTANTIATE_TEST_SUITE_P(/* No InstantiationName */,
                         BadgeMediatorBlockedPermissionsSingleTest,
                         testing::Values(TestParam::kNormal,
                                         TestParam::kOffTheRecord));

// Fixture with `kPageActionMenu`, `kDomainLevelSitePermissions`, and
// `kBlockedPermissionsBadge` enabled (multi-badge mode).
class BadgeMediatorBlockedPermissionsMultiTest : public BadgeMediatorTest {
 protected:
  BadgeMediatorBlockedPermissionsMultiTest()
      : BadgeMediatorTest({{kGeminiKillSwitch, false},
                           {kPageActionMenu, true},
                           {kDomainLevelSitePermissions, true},
                           {kBlockedPermissionsBadge, true}}) {}
};

// Tests that multi-badge mode shows blocked badges alongside allowed ones,
// keeps both blocked badges on tab switch (without collapsing to overflow), and
// avoids emitting duplicate active+blocked badges while a revocation is
// pending.
TEST_P(BadgeMediatorBlockedPermissionsMultiTest,
       ShowsBlockedBadgesAndPreservesOnTabSwitch) {
  AppendActivatedWebState();
  auto* fake_web_state = static_cast<web::FakeWebState*>(web_state());

  // Camera allowed + microphone blocked.
  permissions_tab_helper()->RecordDeniedPermissions(
      {web::PermissionMicrophone});
  fake_web_state->SetStateForPermission(web::PermissionStateAllowed,
                                        web::PermissionCamera);
  ASSERT_NO_FATAL_FAILURE(
      ExpectDisplayedBadges(badge_consumer_.displayedBadges,
                            {{kBadgeTypePermissionsCamera, true},
                             {kBadgeTypePermissionsMicrophoneBlocked, false}}));

  // Marking camera denied while `WebState` still reports `Allowed` emits only
  // the blocked camera badge (plus blocked microphone).
  permissions_tab_helper()->RecordDeniedPermissions({web::PermissionCamera});
  ASSERT_NO_FATAL_FAILURE(
      ExpectDisplayedBadges(badge_consumer_.displayedBadges,
                            {{kBadgeTypePermissionsCameraBlocked, false},
                             {kBadgeTypePermissionsMicrophoneBlocked, false}}));

  // Switching to another tab and back preserves both blocked badges.
  AppendActivatedWebState();
  EXPECT_EQ(0U, badge_consumer_.displayedBadges.count);
  web_state_list()->ActivateWebStateAt(0);
  ASSERT_NO_FATAL_FAILURE(
      ExpectDisplayedBadges(badge_consumer_.displayedBadges,
                            {{kBadgeTypePermissionsCameraBlocked, false},
                             {kBadgeTypePermissionsMicrophoneBlocked, false}}));
}

INSTANTIATE_TEST_SUITE_P(/* No InstantiationName */,
                         BadgeMediatorBlockedPermissionsMultiTest,
                         testing::Values(TestParam::kNormal,
                                         TestParam::kOffTheRecord));

using BadgeButtonFactoryBlockedPermissionsTest = PlatformTest;

// Tests that `BadgeButtonFactory` creates blocked permission buttons with their
// expected accessibility identifiers and `badge_type_util` classifies and maps
// them to `kInfobarTypePermissions`.
TEST_F(BadgeButtonFactoryBlockedPermissionsTest,
       CreatesBlockedButtonsAndMapsTypes) {
  BadgeButtonFactory* factory = [[BadgeButtonFactory alloc] init];
  BadgeButton* camera_button =
      [factory badgeButtonForBadgeType:kBadgeTypePermissionsCameraBlocked
                          usingInfoBar:nullptr];
  EXPECT_EQ(kBadgeTypePermissionsCameraBlocked, camera_button.badgeType);
  EXPECT_NSEQ(kBadgeButtonPermissionsCameraBlockedAccessibilityIdentifier,
              camera_button.accessibilityIdentifier);
  EXPECT_TRUE(
      IsBlockedPermissionsBadgeType(kBadgeTypePermissionsCameraBlocked));
  EXPECT_EQ(InfobarType::kInfobarTypePermissions,
            InfobarTypeForBadgeType(kBadgeTypePermissionsCameraBlocked));

  BadgeButton* mic_button =
      [factory badgeButtonForBadgeType:kBadgeTypePermissionsMicrophoneBlocked
                          usingInfoBar:nullptr];
  EXPECT_EQ(kBadgeTypePermissionsMicrophoneBlocked, mic_button.badgeType);
  EXPECT_NSEQ(kBadgeButtonPermissionsMicrophoneBlockedAccessibilityIdentifier,
              mic_button.accessibilityIdentifier);
  EXPECT_TRUE(
      IsBlockedPermissionsBadgeType(kBadgeTypePermissionsMicrophoneBlocked));
  EXPECT_EQ(InfobarType::kInfobarTypePermissions,
            InfobarTypeForBadgeType(kBadgeTypePermissionsMicrophoneBlocked));
  EXPECT_FALSE(IsBlockedPermissionsBadgeType(kBadgeTypePermissionsCamera));
  EXPECT_FALSE(IsBlockedPermissionsBadgeType(kBadgeTypePermissionsMicrophone));
}

using BadgeViewControllerBlockedPermissionsTest = PlatformTest;

// Tests that `BadgeViewController` reports pill requirements (including keeping
// `kBadgeTypeOverflow` on a highlighted pill under the Page Action Menu) and
// toggles blocked-permission icon tint when the pill highlight changes.
TEST_F(BadgeViewControllerBlockedPermissionsTest, UpdatesTintForPillHighlight) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatureStates(
      {{kGeminiKillSwitch, false}, {kPageActionMenu, true}});

  BadgeButtonFactory* factory = [[BadgeButtonFactory alloc] init];
  BadgeViewController* view_controller =
      [[BadgeViewController alloc] initWithButtonFactory:factory];
  FakeBadgeViewVisibilityDelegate* delegate =
      [[FakeBadgeViewVisibilityDelegate alloc] init];
  view_controller.visibilityDelegate = delegate;
  delegate.pillBackgroundObserver = view_controller;
  [view_controller loadViewIfNeeded];

  BadgeTappableItem* blocked_mic = [[BadgeTappableItem alloc]
      initWithBadgeType:kBadgeTypePermissionsMicrophoneBlocked];
  blocked_mic.badgeState = BadgeStateNone;
  [view_controller updateDisplayedBadges:@[ blocked_mic ]];
  EXPECT_FALSE(delegate.hidden);
  EXPECT_FALSE(delegate.requiresHighlightedPill);
  ASSERT_EQ(1U, view_controller.view.subviews.count);
  UIStackView* stack_view = base::apple::ObjCCastStrict<UIStackView>(
      view_controller.view.subviews[0]);
  ASSERT_EQ(1U, stack_view.arrangedSubviews.count);
  BadgeButton* displayed_mic =
      base::apple::ObjCCastStrict<BadgeButton>(stack_view.arrangedSubviews[0]);
  // Defaults to white to match the highlighted-by-default pill background.
  EXPECT_NSEQ(UIColor.whiteColor, displayed_mic.tintColor);

  // When the container switches between neutral and highlighted pill
  // backgrounds, the blocked icon toggles between `kGrey700Color` and white,
  // and stays order-independent with `-setAccepted:animated:`.
  [delegate.pillBackgroundObserver badgePillBackgroundDidChangeHighlighted:NO];
  EXPECT_NSEQ([UIColor colorNamed:kGrey700Color], displayed_mic.tintColor);
  [delegate.pillBackgroundObserver badgePillBackgroundDidChangeHighlighted:YES];
  EXPECT_NSEQ(UIColor.whiteColor, displayed_mic.tintColor);
  [displayed_mic setAccepted:NO animated:NO];
  EXPECT_NSEQ(UIColor.whiteColor, displayed_mic.tintColor);

  BadgeTappableItem* allowed_camera =
      [[BadgeTappableItem alloc] initWithBadgeType:kBadgeTypePermissionsCamera];
  allowed_camera.badgeState = BadgeStateAccepted;
  [view_controller updateDisplayedBadges:@[ allowed_camera, blocked_mic ]];
  EXPECT_FALSE(delegate.hidden);
  EXPECT_TRUE(delegate.requiresHighlightedPill);

  // Non-blocked non-accepted badges keep `requiresHighlightedPill = YES` and
  // `kToolbarButtonColor`.
  BadgeTappableItem* translate =
      [[BadgeTappableItem alloc] initWithBadgeType:kBadgeTypeTranslate];
  translate.badgeState = BadgeStateNone;
  [view_controller updateDisplayedBadges:@[ translate ]];
  EXPECT_FALSE(delegate.hidden);
  EXPECT_TRUE(delegate.requiresHighlightedPill);
  ASSERT_EQ(1U, stack_view.arrangedSubviews.count);
  BadgeButton* displayed_translate =
      base::apple::ObjCCastStrict<BadgeButton>(stack_view.arrangedSubviews[0]);
  EXPECT_NSEQ([UIColor colorNamed:kToolbarButtonColor],
              displayed_translate.tintColor);

  // Under the Page Action Menu, `kBadgeTypeOverflow` renders an always-original
  // white glyph, so it requires a highlighted pill even with `BadgeStateNone`.
  BadgeTappableItem* overflow =
      [[BadgeTappableItem alloc] initWithBadgeType:kBadgeTypeOverflow];
  overflow.badgeState = BadgeStateNone;
  [view_controller setupWithDisplayedBadge:overflow];
  EXPECT_FALSE(delegate.hidden);
  EXPECT_TRUE(delegate.requiresHighlightedPill);
  [view_controller updateDisplayedBadges:@[ blocked_mic, overflow ]];
  EXPECT_FALSE(delegate.hidden);
  EXPECT_TRUE(delegate.requiresHighlightedPill);
}

// Tests that `BadgeViewController` does not re-tint a blocked permission button
// to white when `kPageActionMenu` is disabled, even if the pill observer
// callback fires.
TEST_F(BadgeViewControllerBlockedPermissionsTest,
       IgnoresPillHighlightWhenPageActionMenuDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(kPageActionMenu);

  BadgeButtonFactory* factory = [[BadgeButtonFactory alloc] init];
  BadgeViewController* view_controller =
      [[BadgeViewController alloc] initWithButtonFactory:factory];
  FakeBadgeViewVisibilityDelegate* delegate =
      [[FakeBadgeViewVisibilityDelegate alloc] init];
  view_controller.visibilityDelegate = delegate;
  delegate.pillBackgroundObserver = view_controller;
  [view_controller loadViewIfNeeded];

  BadgeTappableItem* blocked_mic = [[BadgeTappableItem alloc]
      initWithBadgeType:kBadgeTypePermissionsMicrophoneBlocked];
  blocked_mic.badgeState = BadgeStateNone;
  [view_controller setupWithDisplayedBadge:blocked_mic];
  EXPECT_FALSE(delegate.hidden);
  EXPECT_EQ(0, delegate.pillUpdateCount);
  UIStackView* stack_view = base::apple::ObjCCastStrict<UIStackView>(
      view_controller.view.subviews[0]);
  BadgeButton* displayed_mic =
      base::apple::ObjCCastStrict<BadgeButton>(stack_view.arrangedSubviews[0]);
  UIColor* initial_tint = displayed_mic.tintColor;
  EXPECT_NSNE(UIColor.whiteColor, initial_tint);

  [delegate.pillBackgroundObserver badgePillBackgroundDidChangeHighlighted:NO];
  [delegate.pillBackgroundObserver badgePillBackgroundDidChangeHighlighted:YES];
  EXPECT_NSEQ(initial_tint, displayed_mic.tintColor);
}
