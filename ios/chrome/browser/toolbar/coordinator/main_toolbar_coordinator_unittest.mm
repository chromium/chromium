// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/toolbar/coordinator/main_toolbar_coordinator.h"

#import <utility>

#import "base/apple/foundation_util.h"
#import "base/memory/raw_ptr.h"
#import "base/notreached.h"
#import "base/test/metrics/user_action_tester.h"
#import "base/test/scoped_feature_list.h"
#import "components/omnibox/browser/omnibox_pref_names.h"
#import "ios/chrome/browser/autocomplete/model/autocomplete_browser_agent.h"
#import "ios/chrome/browser/fullscreen/model/fullscreen_browser_agent.h"
#import "ios/chrome/browser/infobars/model/infobar_badge_tab_helper.h"
#import "ios/chrome/browser/infobars/model/infobar_manager_impl.h"
#import "ios/chrome/browser/ntp/model/new_tab_page_tab_helper.h"
#import "ios/chrome/browser/omnibox/model/omnibox_focus/omnibox_focus_browser_agent.h"
#import "ios/chrome/browser/reading_list/model/reading_list_model_factory.h"
#import "ios/chrome/browser/saved_tab_groups/model/tab_group_sync_service_factory.h"
#import "ios/chrome/browser/search_engines/model/template_url_service_factory.h"
#import "ios/chrome/browser/segmentation_platform/model/segmentation_platform_service_factory.h"
#import "ios/chrome/browser/shared/coordinator/layout_guide/layout_guide_scene_agent.h"
#import "ios/chrome/browser/shared/coordinator/layout_guide/layout_guide_util.h"
#import "ios/chrome/browser/shared/coordinator/scene/scene_state.h"
#import "ios/chrome/browser/shared/coordinator/scene/state/browser_layout_state.h"
#import "ios/chrome/browser/shared/coordinator/scene/state/layout_state_test_passkey_factory.h"
#import "ios/chrome/browser/shared/coordinator/scene/state/scene_layout_state.h"
#import "ios/chrome/browser/shared/coordinator/scene/test/fake_scene_state.h"
#import "ios/chrome/browser/shared/model/application_context/application_context.h"
#import "ios/chrome/browser/shared/model/browser/browser_provider_interface.h"
#import "ios/chrome/browser/shared/model/browser/test/test_browser.h"
#import "ios/chrome/browser/shared/model/prefs/pref_names.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/shared/model/url/chrome_url_constants.h"
#import "ios/chrome/browser/shared/model/web_state_list/web_state_list.h"
#import "ios/chrome/browser/shared/model/web_state_list/web_state_opener.h"
#import "ios/chrome/browser/shared/public/commands/activity_service_commands.h"
#import "ios/chrome/browser/shared/public/commands/actor_overlay_commands.h"
#import "ios/chrome/browser/shared/public/commands/browser_coordinator_commands.h"
#import "ios/chrome/browser/shared/public/commands/command_dispatcher.h"
#import "ios/chrome/browser/shared/public/commands/contextual_panel_entrypoint_iph_commands.h"
#import "ios/chrome/browser/shared/public/commands/contextual_sheet_commands.h"
#import "ios/chrome/browser/shared/public/commands/drive_file_picker_commands.h"
#import "ios/chrome/browser/shared/public/commands/find_in_page_commands.h"
#import "ios/chrome/browser/shared/public/commands/fullscreen_commands.h"
#import "ios/chrome/browser/shared/public/commands/gemini_commands.h"
#import "ios/chrome/browser/shared/public/commands/help_commands.h"
#import "ios/chrome/browser/shared/public/commands/lens_commands.h"
#import "ios/chrome/browser/shared/public/commands/new_tab_page_commands.h"
#import "ios/chrome/browser/shared/public/commands/page_action_menu_commands.h"
#import "ios/chrome/browser/shared/public/commands/page_info_commands.h"
#import "ios/chrome/browser/shared/public/commands/popup_menu_commands.h"
#import "ios/chrome/browser/shared/public/commands/qr_scanner_commands.h"
#import "ios/chrome/browser/shared/public/commands/quick_delete_commands.h"
#import "ios/chrome/browser/shared/public/commands/scene_commands.h"
#import "ios/chrome/browser/shared/public/commands/settings_commands.h"
#import "ios/chrome/browser/shared/public/commands/snackbar_commands.h"
#import "ios/chrome/browser/shared/public/commands/tab_picker_commands.h"
#import "ios/chrome/browser/shared/public/commands/text_zoom_commands.h"
#import "ios/chrome/browser/shared/public/features/features.h"
#import "ios/chrome/browser/shared/ui/util/layout_guide_names.h"
#import "ios/chrome/browser/shared/ui/util/uikit_ui_util.h"
#import "ios/chrome/browser/shared/ui/util/util_swift.h"
#import "ios/chrome/browser/shared/ui/util/vertical_bar_util.h"
#import "ios/chrome/browser/toolbar/coordinator/buttons/toolbar_buttons_mediator.h"
#import "ios/chrome/browser/toolbar/coordinator/toolbar_mediator.h"
#import "ios/chrome/browser/toolbar/legacy/ui_bundled/public/toolbar_type.h"
#import "ios/chrome/browser/toolbar/legacy/ui_bundled/public/toolbar_utils.h"
#import "ios/chrome/browser/toolbar/ui/buttons/toolbar_button.h"
#import "ios/chrome/browser/toolbar/ui/buttons/toolbar_tab_grid_badge_button.h"
#import "ios/chrome/browser/toolbar/ui/toolbar_constants.h"
#import "ios/chrome/browser/toolbar/ui/toolbar_consumer.h"
#import "ios/chrome/browser/toolbar/ui/toolbar_utils.h"
#import "ios/chrome/browser/toolbar/ui/toolbar_view_controller.h"
#import "ios/chrome/browser/toolbar/ui/vertical_sidebar_view_controller.h"
#import "ios/chrome/browser/web/model/web_navigation_browser_agent.h"
#import "ios/chrome/browser/web/model/web_view_proxy/web_view_proxy_tab_helper.h"
#import "ios/chrome/common/ui/colors/semantic_color_names.h"
#import "ios/chrome/grit/ios_strings.h"
#import "ios/chrome/test/app/uikit_test_util.h"
#import "ios/chrome/test/ios_chrome_scoped_testing_local_state.h"
#import "ios/web/public/test/fakes/fake_navigation_manager.h"
#import "ios/web/public/test/fakes/fake_web_state.h"
#import "ios/web/public/test/web_task_environment.h"
#import "ios/web/public/web_state.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"
#import "ui/base/l10n/l10n_util.h"
#import "url/gurl.h"

// Exposes `ToolbarButtonsMediatorDelegate` and `ToolbarMediatorDelegate` in
// order to invoke delegate methods in tests.
@interface MainToolbarCoordinator (Testing) <ToolbarButtonsMediatorDelegate,
                                             ToolbarMediatorDelegate>
@end

// Window subclass that returns configurable `safeAreaInsets` for testing.
@interface MainToolbarCoordinatorTestSafeAreaWindow : UIWindow
@property(nonatomic, assign) UIEdgeInsets fakeSafeAreaInsets;
@end

@implementation MainToolbarCoordinatorTestSafeAreaWindow
- (UIEdgeInsets)safeAreaInsets {
  return _fakeSafeAreaInsets;
}
@end

@interface TestBrowserLayoutStateObserver
    : NSObject <BrowserLayoutStateObserver>
@property(nonatomic, assign) ToolbarPosition toolbarPosition;
@property(nonatomic, assign) BOOL positionChangedCalled;
@end

@implementation TestBrowserLayoutStateObserver
- (void)browserLayoutState:(BrowserLayoutState*)layoutState
    didChangeToolbarPosition:(ToolbarPosition)toolbarPosition {
  _toolbarPosition = toolbarPosition;
  _positionChangedCalled = YES;
}
@end

namespace {

// Expects that each view of `views_by_guide` owns its guide in
// `layout_guide_center`.
void ExpectViewsOwnGuides(NSDictionary<GuideName*, UIView*>* views_by_guide,
                          LayoutGuideCenter* layout_guide_center) {
  for (GuideName* guide in views_by_guide) {
    EXPECT_EQ(views_by_guide[guide],
              [layout_guide_center referencedViewUnderName:guide])
        << guide.UTF8String;
  }
}

}  // namespace

// Unittests related to the MainToolbarCoordinator.
class MainToolbarCoordinatorTest : public PlatformTest {
 public:
  MainToolbarCoordinatorTest() {
    TestProfileIOS::Builder test_profile_builder;
    test_profile_builder.AddTestingFactory(
        tab_groups::TabGroupSyncServiceFactory::GetInstance(),
        tab_groups::TabGroupSyncServiceFactory::GetDefaultFactory());
    test_profile_builder.AddTestingFactory(
        segmentation_platform::SegmentationPlatformServiceFactory::
            GetInstance(),
        segmentation_platform::SegmentationPlatformServiceFactory::
            GetDefaultFactory());
    test_profile_builder.AddTestingFactory(
        ios::TemplateURLServiceFactory::GetInstance(),
        ios::TemplateURLServiceFactory::GetDefaultFactory());
    profile_ = std::move(test_profile_builder).Build();
    scene_state_ = [[FakeSceneState alloc] initWithProfile:profile_.get()];
    LayoutGuideSceneAgent* layout_guide_scene_agent =
        [[LayoutGuideSceneAgent alloc] init];
    [scene_state_ addAgent:layout_guide_scene_agent];

    mock_scene_handler_ = SetUpHandlers(browser());
  }

  // Sets up the command handlers and browser agents that the coordinator needs
  // for `browser`, and returns its mock `SceneCommands` handler.
  id SetUpHandlers(Browser* browser) {
    id mock_find_in_page_handler =
        OCMProtocolMock(@protocol(FindInPageCommands));
    [browser->GetCommandDispatcher()
        startDispatchingToTarget:mock_find_in_page_handler
                     forProtocol:@protocol(FindInPageCommands)];

    id mock_text_zoom_handler = OCMProtocolMock(@protocol(TextZoomCommands));
    [browser->GetCommandDispatcher()
        startDispatchingToTarget:mock_text_zoom_handler
                     forProtocol:@protocol(TextZoomCommands)];

    id mock_help_handler = OCMProtocolMock(@protocol(HelpCommands));
    [browser->GetCommandDispatcher()
        startDispatchingToTarget:mock_help_handler
                     forProtocol:@protocol(HelpCommands)];

    id mock_lens_handler = OCMProtocolMock(@protocol(LensCommands));
    [browser->GetCommandDispatcher()
        startDispatchingToTarget:mock_lens_handler
                     forProtocol:@protocol(LensCommands)];

    id mock_scene_handler = OCMProtocolMock(@protocol(SceneCommands));
    [browser->GetCommandDispatcher()
        startDispatchingToTarget:mock_scene_handler
                     forProtocol:@protocol(SceneCommands)];

    id mock_QR_scanner_handler = OCMProtocolMock(@protocol(QRScannerCommands));
    [browser->GetCommandDispatcher()
        startDispatchingToTarget:mock_QR_scanner_handler
                     forProtocol:@protocol(QRScannerCommands)];

    id mock_settings_handler = OCMProtocolMock(@protocol(SettingsCommands));
    [browser->GetCommandDispatcher()
        startDispatchingToTarget:mock_settings_handler
                     forProtocol:@protocol(SettingsCommands)];

    id mock_quick_delete_handler =
        OCMProtocolMock(@protocol(QuickDeleteCommands));
    [browser->GetCommandDispatcher()
        startDispatchingToTarget:mock_quick_delete_handler
                     forProtocol:@protocol(QuickDeleteCommands)];

    id mock_page_action_menu_commands =
        OCMProtocolMock(@protocol(PageActionMenuCommands));
    [browser->GetCommandDispatcher()
        startDispatchingToTarget:mock_page_action_menu_commands
                     forProtocol:@protocol(PageActionMenuCommands)];

    id mock_page_info_commands = OCMProtocolMock(@protocol(PageInfoCommands));
    [browser->GetCommandDispatcher()
        startDispatchingToTarget:mock_page_info_commands
                     forProtocol:@protocol(PageInfoCommands)];

    id mock_gemini_commands = OCMProtocolMock(@protocol(GeminiCommands));
    [browser->GetCommandDispatcher()
        startDispatchingToTarget:mock_gemini_commands
                     forProtocol:@protocol(GeminiCommands)];

    id mock_popup_menu_handler = OCMProtocolMock(@protocol(PopupMenuCommands));
    [browser->GetCommandDispatcher()
        startDispatchingToTarget:mock_popup_menu_handler
                     forProtocol:@protocol(PopupMenuCommands)];

    id mock_ntp_handler = OCMProtocolMock(@protocol(NewTabPageCommands));
    [browser->GetCommandDispatcher()
        startDispatchingToTarget:mock_ntp_handler
                     forProtocol:@protocol(NewTabPageCommands)];

    id mock_activity_service_handler =
        OCMProtocolMock(@protocol(ActivityServiceCommands));
    [browser->GetCommandDispatcher()
        startDispatchingToTarget:mock_activity_service_handler
                     forProtocol:@protocol(ActivityServiceCommands)];

    id mock_contextual_sheet_handler =
        OCMProtocolMock(@protocol(ContextualSheetCommands));
    [browser->GetCommandDispatcher()
        startDispatchingToTarget:mock_contextual_sheet_handler
                     forProtocol:@protocol(ContextualSheetCommands)];

    id mock_contextual_panel_entrypoint_IPH_handler =
        OCMProtocolMock(@protocol(ContextualPanelEntrypointIPHCommands));
    [browser->GetCommandDispatcher()
        startDispatchingToTarget:mock_contextual_panel_entrypoint_IPH_handler
                     forProtocol:@protocol(
                                     ContextualPanelEntrypointIPHCommands)];

    id mock_browser_coordinator_commands =
        OCMProtocolMock(@protocol(BrowserCoordinatorCommands));
    [browser->GetCommandDispatcher()
        startDispatchingToTarget:mock_browser_coordinator_commands
                     forProtocol:@protocol(BrowserCoordinatorCommands)];

    id mock_fullscreen_commands =
        OCMProtocolMock(@protocol(FullscreenCommands));
    [browser->GetCommandDispatcher()
        startDispatchingToTarget:mock_fullscreen_commands
                     forProtocol:@protocol(FullscreenCommands)];

    id tab_picker_commands_handler =
        OCMProtocolMock(@protocol(TabPickerCommands));
    [browser->GetCommandDispatcher()
        startDispatchingToTarget:tab_picker_commands_handler
                     forProtocol:@protocol(TabPickerCommands)];

    id<DriveFilePickerCommands> mock_drive_file_picker_handler =
        OCMProtocolMock(@protocol(DriveFilePickerCommands));
    [browser->GetCommandDispatcher()
        startDispatchingToTarget:mock_drive_file_picker_handler
                     forProtocol:@protocol(DriveFilePickerCommands)];

    id mock_actor_overlay_handler =
        OCMProtocolMock(@protocol(ActorOverlayCommands));
    [browser->GetCommandDispatcher()
        startDispatchingToTarget:mock_actor_overlay_handler
                     forProtocol:@protocol(ActorOverlayCommands)];

    OmniboxFocusBrowserAgent::CreateForBrowser(browser);
    AutocompleteBrowserAgent::CreateForBrowser(browser);
    WebNavigationBrowserAgent::CreateForBrowser(browser);
    FullscreenBrowserAgent::CreateForBrowser(browser);
    return mock_scene_handler;
  }

  ~MainToolbarCoordinatorTest() override {}

  void TearDown() override {
    [coordinator_ stop];
    [scene_state_ shutdown];
  }

  // Starts `coordinator_`, applies the requested size classes to the primary
  // toolbar, and returns it.
  UIViewController* StartCoordinatorWithSizeClasses(
      UIUserInterfaceSizeClass horizontal_size_class,
      UIUserInterfaceSizeClass vertical_size_class) {
    coordinator_ = [[MainToolbarCoordinator alloc] initWithBrowser:browser()];
    [coordinator_ start];

    UIViewController* primary_toolbar =
        [coordinator_ primaryToolbarViewController];
    id<UITraitOverrides> trait_overrides = primary_toolbar.traitOverrides;
    trait_overrides.horizontalSizeClass = horizontal_size_class;
    trait_overrides.verticalSizeClass = vertical_size_class;
    [primary_toolbar updateTraitsIfNeeded];
    return primary_toolbar;
  }

  // Returns a `FakeWebState` with `url` and the tab helpers that the toolbars
  // need, associated with `profile` (or `profile_` when null).
  std::unique_ptr<web::FakeWebState> CreateWebState(
      const GURL& url,
      ProfileIOS* profile = nullptr) {
    auto web_state = std::make_unique<web::FakeWebState>();
    web_state->SetBrowserState(profile ? profile : profile_.get());
    web_state->SetNavigationManager(
        std::make_unique<web::FakeNavigationManager>());
    web_state->SetCurrentURL(url);
    WebViewProxyTabHelper::CreateForWebState(web_state.get());
    InfoBarManagerImpl::CreateForWebState(web_state.get());
    InfobarBadgeTabHelper::CreateForWebState(web_state.get());
    return web_state;
  }

  // Inserts a web page's `FakeWebState`, activating it if `activate`.
  void InsertWebState(bool activate) {
    browser()->GetWebStateList()->InsertWebState(
        CreateWebState(GURL("https://chromium.org")),
        WebStateList::InsertionParams::Automatic().Activate(activate));
  }

  // Inserts and activates a `FakeWebState` at index 0 configured with `url`,
  // `is_loading`, and required tab helpers, returning the inserted `WebState`.
  web::FakeWebState* InsertActiveWebState(const GURL& url, bool is_loading) {
    std::unique_ptr<web::FakeWebState> test_web_state = CreateWebState(url);
    test_web_state->SetLoading(is_loading);
    NewTabPageTabHelper::CreateForWebState(test_web_state.get());

    web::FakeWebState* web_state = test_web_state.get();
    browser()->GetWebStateList()->InsertWebState(
        std::move(test_web_state),
        WebStateList::InsertionParams::AtIndex(0).Activate());
    return web_state;
  }

  // Expects that the vertical sidebar replaces both toolbars' back, forward and
  // tab grid buttons, owns their named layout guides, leaves the tools menu in
  // the toolbar, stays current when the omnibox moves between the top and
  // bottom toolbars, and matches `expect_page_color` (clear column, hidden
  // separator, `kPillsOnly` touches, and `overrideUserInterfaceStyle` following
  // the page's brightness when true; opaque default bar otherwise). The caller
  // sets the features up.
  void ExpectVerticalSidebarFollowsOmniboxMoves(bool expect_page_color) {
    coordinator_ = [[MainToolbarCoordinator alloc] initWithBrowser:browser()];
    [coordinator_ start];
    // Only the first web state is activated: on activation changes,
    // `ContextualPanelEntrypointMediator` expects tab helpers that these fake
    // web states don't have.
    InsertWebState(/*activate=*/true);

    LayoutGuideCenter* layout_guide_center =
        LayoutGuideCenterForBrowser(browser());
    UIView* toolbar_tools_menu_button = chrome_test_util::FindViewById(
        coordinator_.primaryToolbarViewController.view,
        kToolbarToolsMenuButtonIdentifier);
    ASSERT_EQ(toolbar_tools_menu_button,
              [layout_guide_center referencedViewUnderName:kToolsMenuGuide]);

    [coordinator_ setVerticalSidebarActive:YES];
    VerticalSidebarViewController* sidebar =
        base::apple::ObjCCastStrict<VerticalSidebarViewController>(
            coordinator_.verticalSidebarViewController);
    ASSERT_TRUE(sidebar.active);
    ToolbarTabGridBadgeButton* tab_grid_button =
        chrome_test_util::FindViewById<ToolbarTabGridBadgeButton>(
            sidebar.view, kToolbarTabGridButtonIdentifier);
    UIView* back_button = chrome_test_util::FindViewById(
        sidebar.view, kToolbarBackButtonIdentifier);
    UIView* forward_button = chrome_test_util::FindViewById(
        sidebar.view, kToolbarForwardButtonIdentifier);
    ASSERT_TRUE(tab_grid_button);
    ASSERT_TRUE(back_button);
    ASSERT_TRUE(forward_button);
    EXPECT_EQ(1u, tab_grid_button.tabCount);
    NSDictionary<GuideName*, UIView*>* sidebar_buttons_by_guide = @{
      kBackButtonGuide : back_button,
      kForwardButtonGuide : forward_button,
      kTabSwitcherGuide : tab_grid_button,
    };
    ExpectViewsOwnGuides(sidebar_buttons_by_guide, layout_guide_center);
    // The tools menu stays in the toolbar, which keeps its guide.
    EXPECT_FALSE(chrome_test_util::FindViewById(
        sidebar.view, kToolbarToolsMenuButtonIdentifier));
    EXPECT_FALSE(toolbar_tools_menu_button.hidden);
    EXPECT_EQ(toolbar_tools_menu_button,
              [layout_guide_center referencedViewUnderName:kToolsMenuGuide]);

    // The sidebar keeps getting updates whichever toolbar has the omnibox,
    // while `kToolsMenuGuide` follows the toolbar with the omnibox.
    UIView* secondary_tools_menu_button = chrome_test_util::FindViewById(
        coordinator_.secondaryToolbarViewController.view,
        kToolbarToolsMenuButtonIdentifier);
    ASSERT_TRUE(secondary_tools_menu_button);
    for (bool bottom_omnibox : {true, false}) {
      GetApplicationContext()->GetLocalState()->SetBoolean(
          omnibox::kIsOmniboxInBottomPosition, bottom_omnibox);
      ASSERT_EQ(
          bottom_omnibox ? ToolbarPosition::kBottom : ToolbarPosition::kTop,
          browser()->GetBrowserLayoutState().toolbarPosition);
      InsertWebState(/*activate=*/false);
      EXPECT_EQ(static_cast<NSUInteger>(browser()->GetWebStateList()->count()),
                tab_grid_button.tabCount);
      ExpectViewsOwnGuides(sidebar_buttons_by_guide, layout_guide_center);
      EXPECT_EQ(bottom_omnibox ? secondary_tools_menu_button
                               : toolbar_tools_menu_button,
                [layout_guide_center referencedViewUnderName:kToolsMenuGuide]);
    }

    // With `kDuoVerticalSidebarPageColor`, the sidebar is clear, hides its
    // separator, only takes touches on its pills, and follows the active page's
    // background color with its style. Otherwise, it keeps its opaque default
    // bar.
    web::FakeWebState* active_web_state = static_cast<web::FakeWebState*>(
        browser()->GetWebStateList()->GetActiveWebState());
    ASSERT_NE(active_web_state, nullptr);
    active_web_state->SetUnderPageBackgroundColor(UIColor.blackColor);
    VerticalSidebarView* sidebar_view = sidebar.view;
    if (expect_page_color) {
      EXPECT_NSEQ(UIColor.clearColor, sidebar_view.backgroundColor);
      EXPECT_TRUE(sidebar_view.separatorHidden);
      EXPECT_EQ(VerticalSidebarTouchMode::kPillsOnly, sidebar_view.touchMode);
      EXPECT_EQ(UIUserInterfaceStyleDark, sidebar.overrideUserInterfaceStyle);
      active_web_state->SetUnderPageBackgroundColor(UIColor.whiteColor);
      EXPECT_EQ(UIUserInterfaceStyleLight, sidebar.overrideUserInterfaceStyle);
    } else {
      EXPECT_NSEQ([UIColor colorNamed:kBackgroundColor],
                  sidebar_view.backgroundColor);
      EXPECT_FALSE(sidebar_view.separatorHidden);
      EXPECT_EQ(VerticalSidebarTouchMode::kAllButOuterEdge,
                sidebar_view.touchMode);
      EXPECT_EQ(UIUserInterfaceStyleUnspecified,
                sidebar.overrideUserInterfaceStyle);
    }

    [coordinator_ setVerticalSidebarActive:NO];
    EXPECT_FALSE(sidebar.active);
    // The sidebar releases its guides when deactivated.
    for (GuideName* guide in sidebar_buttons_by_guide) {
      EXPECT_NE(sidebar_buttons_by_guide[guide],
                [layout_guide_center referencedViewUnderName:guide])
          << guide.UTF8String;
    }
    // An inactive sidebar gets no updates.
    const NSUInteger tab_count = tab_grid_button.tabCount;
    InsertWebState(/*activate=*/false);
    EXPECT_EQ(tab_count, tab_grid_button.tabCount);
  }

  // Starts an incognito `MainToolbarCoordinator` with an active web page whose
  // initial under-page background is `initial_color`, activates its vertical
  // sidebar, and returns the sidebar and active `FakeWebState`.
  std::pair<VerticalSidebarViewController*, web::FakeWebState*>
  ActivateIncognitoVerticalSidebar(UIColor* initial_color) {
    Browser* incognito_browser =
        scene_state_.browserProviderInterface.incognitoBrowser;
    SetUpHandlers(incognito_browser);
    coordinator_ =
        [[MainToolbarCoordinator alloc] initWithBrowser:incognito_browser];
    [coordinator_ start];
    auto web_state = CreateWebState(GURL("https://chromium.org"),
                                    profile_->GetOffTheRecordProfile());
    web_state->SetUnderPageBackgroundColor(initial_color);
    web::FakeWebState* active_web_state = web_state.get();
    incognito_browser->GetWebStateList()->InsertWebState(
        std::move(web_state),
        WebStateList::InsertionParams::Automatic().Activate());
    [coordinator_ setVerticalSidebarActive:YES];
    VerticalSidebarViewController* sidebar =
        base::apple::ObjCCastStrict<VerticalSidebarViewController>(
            coordinator_.verticalSidebarViewController);
    return {sidebar, active_web_state};
  }

  Browser* browser() {
    return scene_state_.browserProviderInterface.currentBrowser;
  }

  base::test::ScopedFeatureList feature_list_;
  web::WebTaskEnvironment task_environment_;
  IOSChromeScopedTestingLocalState scoped_testing_local_state_;
  std::unique_ptr<TestProfileIOS> profile_;
  MainToolbarCoordinator* coordinator_;
  FakeSceneState* scene_state_;
  id mock_scene_handler_ = nil;
};

// Tests that the BrowserLayoutState can be observed to tell when the bottom
// omnibox position changes.
TEST_F(MainToolbarCoordinatorTest, TestLayoutStateToolbarPositionObservation) {
  // Bottom omnibox is not supported on all devices (e.g. iPad).
  if (!IsBottomOmniboxAvailable()) {
    return;
  }
  TestBrowserLayoutStateObserver* observer =
      [[TestBrowserLayoutStateObserver alloc] init];
  BrowserLayoutState* browserLayoutState = browser()->GetBrowserLayoutState();
  [browserLayoutState addObserver:observer];

  coordinator_ = [[MainToolbarCoordinator alloc] initWithBrowser:browser()];
  [coordinator_ start];
  EXPECT_FALSE(observer.positionChangedCalled);
  EXPECT_EQ(browserLayoutState.toolbarPosition, ToolbarPosition::kTop);

  // Change bottom omnibox pref.
  GetApplicationContext()->GetLocalState()->SetBoolean(
      omnibox::kIsOmniboxInBottomPosition, true);

  EXPECT_TRUE(observer.positionChangedCalled);
  EXPECT_EQ(observer.toolbarPosition, ToolbarPosition::kBottom);

  [browserLayoutState removeObserver:observer];
}

// Tests that taking a side swipe snapshot of a toolbar that is not in the
// view hierarchy does not crash and returns nil.
TEST_F(MainToolbarCoordinatorTest, SideSwipeSnapshotForToolbarNotInHierarchy) {
  coordinator_ = [[MainToolbarCoordinator alloc] initWithBrowser:browser()];
  [coordinator_ start];
  web::WebState* web_state = InsertActiveWebState(GURL(), /*is_loading=*/false);

  // Add the coordinator's view to a window to ensure it has a window property.
  UIWindow* window = [[UIWindow alloc]
      initWithWindowScene:chrome_test_util::GetAnyWindowScene()];
  [window addSubview:coordinator_.baseViewController.view];

  // Remove the primary toolbar from the view hierarchy to simulate the race
  // condition.
  [coordinator_.primaryToolbarViewController.view removeFromSuperview];

  // Attempt to take a snapshot. This should not crash.
  UIImage* snapshot =
      [coordinator_ toolbarSideSwipeSnapshotForWebState:web_state
                                        withToolbarType:ToolbarType::kPrimary];

  // The snapshot should be nil because the view is not in the hierarchy.
  EXPECT_EQ(snapshot, nil);
}

// Tests that tapping the assistant button in incognito displays the
// incognito snackbar and switches to regular mode when tapped.
TEST_F(MainToolbarCoordinatorTest, TestAssistantButtonTappedInIncognito) {
  coordinator_ = [[MainToolbarCoordinator alloc] initWithBrowser:browser()];
  [coordinator_ start];

  id mock_snackbar_handler = OCMProtocolMock(@protocol(SnackbarCommands));
  [browser()->GetCommandDispatcher()
      startDispatchingToTarget:mock_snackbar_handler
                   forProtocol:@protocol(SnackbarCommands)];

  base::UserActionTester user_action_tester;
  __block void (^snackbar_action)(void) = nil;
  OCMExpect([mock_snackbar_handler
      showSnackbarWithMessage:
          l10n_util::GetNSString(IDS_IOS_APP_BAR_GEMINI_NOT_AVAILABLE_INCOGNITO)
                   buttonText:l10n_util::GetNSString(
                                  IDS_IOS_APP_BAR_SWITCH_MODES)
                messageAction:[OCMArg checkWithBlock:^BOOL(id value) {
                  snackbar_action = [value copy];
                  return YES;
                }]
             completionAction:[OCMArg any]]);

  [coordinator_ toolbarButtonsMediatorDidTapAssistantInIncognito:nil];

  EXPECT_EQ(user_action_tester.GetActionCount(
                "MobileToolbarAssistantIncognitoTapped"),
            1);
  EXPECT_OCMOCK_VERIFY(mock_snackbar_handler);

  ASSERT_NE(snackbar_action, nil);
  OCMExpect(
      [mock_scene_handler_ displayTabGridInMode:TabGridOpeningMode::kRegular]);
  snackbar_action();
  EXPECT_EQ(user_action_tester.GetActionCount(
                "MobileToolbarAssistantIncognitoSwitchModesTapped"),
            1);
  EXPECT_OCMOCK_VERIFY(mock_scene_handler_);
}

// Tests that during page navigation or transitions where the primary toolbar
// view is temporarily hidden, expanded heights remain non-zero and collapsed
// heights never exceed expanded heights.
TEST_F(MainToolbarCoordinatorTest,
       TestPrimaryToolbarHeightsWhenViewHiddenDuringNavigation) {
  coordinator_ = [[MainToolbarCoordinator alloc] initWithBrowser:browser()];
  [coordinator_ start];

  InsertActiveWebState(GURL("https://chromium.org"), /*is_loading=*/true);

  // Simulate the primary toolbar view being hidden during transition.
  coordinator_.primaryToolbarViewController.view.hidden = YES;

  // Verify the expanded height is non-zero even while the view is hidden.
  EXPECT_GT([coordinator_ expandedPrimaryToolbarHeight], 0.0);
  EXPECT_LE([coordinator_ collapsedPrimaryToolbarHeight],
            [coordinator_ expandedPrimaryToolbarHeight]);
  EXPECT_LE([coordinator_ collapsedSecondaryToolbarHeight],
            [coordinator_ expandedSecondaryToolbarHeight]);
}

// Tests that during page navigation or transitions where the secondary toolbar
// view is temporarily hidden, expanded heights remain non-zero and collapsed
// heights never exceed expanded heights when bottom omnibox is available.
TEST_F(MainToolbarCoordinatorTest,
       TestSecondaryToolbarHeightsWhenViewHiddenDuringNavigation) {
  // Bottom omnibox is not supported on all devices (e.g. iPad).
  if (!IsBottomOmniboxAvailable()) {
    return;
  }

  coordinator_ = [[MainToolbarCoordinator alloc] initWithBrowser:browser()];
  [coordinator_ start];

  InsertActiveWebState(GURL("https://chromium.org"), /*is_loading=*/true);

  // Set omnibox to bottom position and simulate secondary view hidden.
  GetApplicationContext()->GetLocalState()->SetBoolean(
      omnibox::kIsOmniboxInBottomPosition, true);
  coordinator_.secondaryToolbarViewController.view.hidden = YES;

  EXPECT_GT([coordinator_ expandedSecondaryToolbarHeight], 0.0);
  EXPECT_LE([coordinator_ collapsedSecondaryToolbarHeight],
            [coordinator_ expandedSecondaryToolbarHeight]);
}

// Tests that `collapsedSecondaryToolbarHeight` excludes the bottom safe area
// inset in portrait, ensuring collapsed height never exceeds expanded height
// even at the largest accessibility Dynamic Type size.
TEST_F(MainToolbarCoordinatorTest,
       TestSecondaryToolbarHeightsExcludeSafeAreaInPortrait) {
  if (!IsBottomOmniboxAvailable()) {
    return;
  }

  static constexpr CGFloat kSafeAreaTop = 59.0;
  static constexpr CGFloat kSafeAreaBottom = 34.0;

  [scene_state_.layoutState
      setAppBarPosition:AppBarPosition::kBottom
                passKey:layout_state::LayoutStateTestPassKeyFactory::
                            CreateSceneKey()];

  coordinator_ = [[MainToolbarCoordinator alloc] initWithBrowser:browser()];
  [coordinator_ start];

  InsertActiveWebState(GURL("https://chromium.org"), /*is_loading=*/true);

  GetApplicationContext()->GetLocalState()->SetBoolean(
      omnibox::kIsOmniboxInBottomPosition, true);

  MainToolbarCoordinatorTestSafeAreaWindow* window =
      [[MainToolbarCoordinatorTestSafeAreaWindow alloc]
          initWithWindowScene:chrome_test_util::GetAnyWindowScene()];
  window.fakeSafeAreaInsets =
      UIEdgeInsetsMake(kSafeAreaTop, 0.0, kSafeAreaBottom, 0.0);
  window.traitOverrides.preferredContentSizeCategory =
      UIContentSizeCategoryAccessibilityExtraExtraExtraLarge;
  [window addSubview:coordinator_.primaryToolbarViewController.view];
  [window addSubview:coordinator_.secondaryToolbarViewController.view];

  EXPECT_EQ([coordinator_ collapsedSecondaryToolbarHeight],
            ToolbarCollapsedHeight(
                UIContentSizeCategoryAccessibilityExtraExtraExtraLarge));
  EXPECT_EQ([coordinator_ expandedSecondaryToolbarHeight], kToolbarHeight);
  EXPECT_LE([coordinator_ collapsedSecondaryToolbarHeight],
            [coordinator_ expandedSecondaryToolbarHeight]);

  FullscreenBrowserAgent* fullscreen_agent =
      FullscreenBrowserAgent::FromBrowser(browser());
  ASSERT_TRUE(fullscreen_agent);
  fullscreen_agent->InvalidateInsetRange();
  EXPECT_LE(fullscreen_agent->min_insets().bottom,
            fullscreen_agent->max_insets().bottom);
}

// Tests that primary and secondary toolbar heights are zero when an active NTP
// is still loading.
TEST_F(MainToolbarCoordinatorTest, TestToolbarHeightsOnLoadingNTP) {
  // Toolbar hiding on the NTP and bottom omnibox only apply on iPhone.
  if (!IsBottomOmniboxAvailable()) {
    return;
  }

  coordinator_ = [[MainToolbarCoordinator alloc] initWithBrowser:browser()];
  [coordinator_ start];

  InsertActiveWebState(GURL(kChromeUINewTabURL), /*is_loading=*/true);

  EXPECT_EQ([coordinator_ collapsedPrimaryToolbarHeight], 0.0);
  EXPECT_EQ([coordinator_ expandedPrimaryToolbarHeight], 0.0);

  GetApplicationContext()->GetLocalState()->SetBoolean(
      omnibox::kIsOmniboxInBottomPosition, true);

  EXPECT_EQ([coordinator_ collapsedSecondaryToolbarHeight], 0.0);
  EXPECT_EQ([coordinator_ expandedSecondaryToolbarHeight], 0.0);
}

// Tests that there's no vertical sidebar on devices without the iPhone Duo
// layout.
TEST_F(MainToolbarCoordinatorTest, NoVerticalSidebarWithoutDuoSupport) {
  if (IsDuoVerticalBarSupported()) {
    GTEST_SKIP() << "Requires a non-Duo simulator.";
  }
  coordinator_ = [[MainToolbarCoordinator alloc] initWithBrowser:browser()];
  [coordinator_ start];
  EXPECT_FALSE(coordinator_.verticalSidebarViewController);
}

// Tests that on iPhone Duo, the vertical sidebar exists as soon as the
// coordinator starts, and that the tools menu blue dot and IPH highlight stay
// on the toolbar's tools menu, as the sidebar has none.
TEST_F(MainToolbarCoordinatorTest, VerticalSidebarCreatedOnDuo) {
  ScopedDuoVerticalBarSupportedForTesting duo_supported;
  coordinator_ = [[MainToolbarCoordinator alloc] initWithBrowser:browser()];
  [coordinator_ start];
  VerticalSidebarViewController* sidebar =
      base::apple::ObjCCastStrict<VerticalSidebarViewController>(
          coordinator_.verticalSidebarViewController);
  ASSERT_TRUE(sidebar);
  // The browser view loads the toolbars before the sidebar shows.
  [coordinator_.primaryToolbarViewController loadViewIfNeeded];
  [coordinator_.secondaryToolbarViewController loadViewIfNeeded];

  [coordinator_ setOverflowMenuBlueDot:YES];
  [coordinator_ updateUIForOverflowMenuIPHDisplayed];
  [coordinator_ setVerticalSidebarActive:YES];
  EXPECT_FALSE(chrome_test_util::FindViewById(
      sidebar.view, kToolbarToolsMenuButtonIdentifier));
  ToolbarButton* tools_menu_button =
      chrome_test_util::FindViewById<ToolbarButton>(
          coordinator_.primaryToolbarViewController.view,
          kToolbarToolsMenuButtonIdentifier);
  ASSERT_TRUE(tools_menu_button);
  EXPECT_TRUE(tools_menu_button.hasBlueDot);
  EXPECT_TRUE(tools_menu_button.iphHighlighted);

  // The browser view tells which screen edge the column is on.
  [coordinator_ setVerticalSidebarOuterEdge:UIRectEdgeLeft];
  EXPECT_EQ(UIRectEdgeLeft, sidebar.view.outerEdge);
  [coordinator_ setVerticalSidebarActive:NO];
}

// Tests that, on iPhone Duo with `kDuoVerticalSidebarPageColor`, the vertical
// sidebar replaces both toolbars' control buttons, owns their named layout
// guides, stays current when the omnibox moves between the top and bottom
// toolbars, is clear with a hidden separator and `kPillsOnly` touch handling,
// and adapts `overrideUserInterfaceStyle` to the page's brightness.
TEST_F(MainToolbarCoordinatorTest, VerticalSidebarFollowsOmniboxMoves) {
  if (!IsBottomOmniboxAvailable()) {
    return;
  }
  ScopedDuoVerticalBarSupportedForTesting duo_supported;
  feature_list_.InitAndEnableFeature(kDuoVerticalSidebarPageColor);
  ExpectVerticalSidebarFollowsOmniboxMoves(/*expect_page_color=*/true);
}

// Tests the same as `VerticalSidebarFollowsOmniboxMoves` without
// `kDuoVerticalSidebarPageColor`, where the sidebar keeps its opaque default
// bar.
TEST_F(MainToolbarCoordinatorTest,
       VerticalSidebarFollowsOmniboxMovesWithoutPageColor) {
  if (!IsBottomOmniboxAvailable()) {
    return;
  }
  ScopedDuoVerticalBarSupportedForTesting duo_supported;
  feature_list_.InitAndDisableFeature(kDuoVerticalSidebarPageColor);
  ExpectVerticalSidebarFollowsOmniboxMoves(/*expect_page_color=*/false);
}

// Tests that in incognito with `kDuoVerticalSidebarPageColor`, the vertical
// sidebar is clear and follows the page's brightness, falling back to the
// inherited dark style when the content has no color (e.g. incognito NTP).
TEST_F(MainToolbarCoordinatorTest,
       IncognitoVerticalSidebarFollowsContentColor) {
  ScopedDuoVerticalBarSupportedForTesting duo_supported;
  feature_list_.InitAndEnableFeature(kDuoVerticalSidebarPageColor);
  auto [sidebar, active_web_state] =
      ActivateIncognitoVerticalSidebar(UIColor.whiteColor);
  ASSERT_TRUE(sidebar.active);
  VerticalSidebarView* sidebar_view = sidebar.view;
  EXPECT_NSEQ(UIColor.clearColor, sidebar_view.backgroundColor);
  EXPECT_TRUE(sidebar_view.separatorHidden);
  EXPECT_EQ(VerticalSidebarTouchMode::kPillsOnly, sidebar_view.touchMode);
  EXPECT_EQ(UIUserInterfaceStyleLight, sidebar.overrideUserInterfaceStyle);

  active_web_state->SetUnderPageBackgroundColor(UIColor.blackColor);
  EXPECT_EQ(UIUserInterfaceStyleDark, sidebar.overrideUserInterfaceStyle);

  // Without a page color (e.g. the incognito NTP), the fallback color adapts
  // to the style, so the sidebar inherits the incognito dark style.
  active_web_state->SetUnderPageBackgroundColor(nil);
  EXPECT_EQ(UIUserInterfaceStyleUnspecified,
            sidebar.overrideUserInterfaceStyle);
}

// Tests that in incognito without `kDuoVerticalSidebarPageColor`, the vertical
// sidebar stays opaque with `UIUserInterfaceStyleDark` and ignores page
// background color changes.
TEST_F(MainToolbarCoordinatorTest, IncognitoVerticalSidebarWithoutPageColor) {
  ScopedDuoVerticalBarSupportedForTesting duo_supported;
  feature_list_.InitAndDisableFeature(kDuoVerticalSidebarPageColor);
  auto [sidebar, active_web_state] =
      ActivateIncognitoVerticalSidebar(UIColor.blackColor);
  ASSERT_TRUE(sidebar.active);
  VerticalSidebarView* sidebar_view = sidebar.view;
  EXPECT_NSEQ([UIColor colorNamed:kBackgroundColor],
              sidebar_view.backgroundColor);
  EXPECT_FALSE(sidebar_view.separatorHidden);
  EXPECT_EQ(VerticalSidebarTouchMode::kAllButOuterEdge, sidebar_view.touchMode);
  EXPECT_EQ(UIUserInterfaceStyleDark, sidebar.overrideUserInterfaceStyle);

  active_web_state->SetUnderPageBackgroundColor(UIColor.whiteColor);
  EXPECT_EQ(UIUserInterfaceStyleDark, sidebar.overrideUserInterfaceStyle);
}

// Tests that when the tab strip is shown, the collapsed primary toolbar uses
// `kToolbarHeightFullscreen` while the tab strip shares the status band (iPhone
// Duo unfolded), which then collapses to the top of the screen, so that the
// collapsed location bar isn't clipped, and `kTopToolbarIPadHeightFullscreen`
// otherwise.
TEST_F(MainToolbarCoordinatorTest, CollapsedPrimaryToolbarHeightInStatusBand) {
  UIViewController* primary_toolbar = StartCoordinatorWithSizeClasses(
      UIUserInterfaceSizeClassRegular, UIUserInterfaceSizeClassRegular);
  ASSERT_TRUE(CanShowTabStrip(primary_toolbar));
  EXPECT_EQ(kTopToolbarIPadHeightFullscreen,
            [coordinator_ collapsedPrimaryToolbarHeight]);

  BrowserLayoutState* browser_layout_state = browser()->GetBrowserLayoutState();
  [browser_layout_state
      setStatusBandActive:YES
                  passKey:layout_state::LayoutStateTestPassKeyFactory::
                              CreateBrowserKey()];
  EXPECT_EQ(kToolbarHeightFullscreen,
            [coordinator_ collapsedPrimaryToolbarHeight]);

  [browser_layout_state
      setStatusBandActive:NO
                  passKey:layout_state::LayoutStateTestPassKeyFactory::
                              CreateBrowserKey()];
  EXPECT_EQ(kTopToolbarIPadHeightFullscreen,
            [coordinator_ collapsedPrimaryToolbarHeight]);
}

// Tests that in portrait (split toolbar mode), the primary toolbar uses the
// shorter portrait heights on devices without the iPhone Duo folded layout.
TEST_F(MainToolbarCoordinatorTest,
       PrimaryToolbarHeightInPortraitWithoutDuoSupport) {
  if (IsDuoVerticalBarSupported()) {
    GTEST_SKIP() << "Requires a non-Duo simulator.";
  }
  UIViewController* primary_toolbar = StartCoordinatorWithSizeClasses(
      UIUserInterfaceSizeClassCompact, UIUserInterfaceSizeClassRegular);
  ASSERT_TRUE(IsSplitToolbarMode(primary_toolbar));
  ASSERT_FALSE(CanShowTabStrip(primary_toolbar));

  EXPECT_EQ(kTopToolbarIPhonePortraitHeight,
            [coordinator_ expandedPrimaryToolbarHeight]);
  EXPECT_EQ(kTopToolbarIPhonePortraitHeightFullscreen,
            [coordinator_ collapsedPrimaryToolbarHeight]);
}

// Tests that in portrait (split toolbar mode), the primary toolbar switches to
// full heights on folded iPhone Duo while keeping the portrait location bar
// height (non-compact), avoids extra banner promo spacing, and restores the
// tab-strip collapsed height when unfolded.
TEST_F(MainToolbarCoordinatorTest, PrimaryToolbarHeightInDuoFoldedPortrait) {
  ScopedDuoVerticalBarSupportedForTesting duo_supported;
  UIViewController* primary_toolbar = StartCoordinatorWithSizeClasses(
      UIUserInterfaceSizeClassCompact, UIUserInterfaceSizeClassRegular);
  ASSERT_TRUE(IsSplitToolbarMode(primary_toolbar));
  ASSERT_FALSE(CanShowTabStrip(primary_toolbar));

  EXPECT_EQ(kToolbarHeight, [coordinator_ expandedPrimaryToolbarHeight]);
  EXPECT_EQ(kToolbarHeightFullscreen,
            [coordinator_ collapsedPrimaryToolbarHeight]);
  EXPECT_FALSE(ShouldHaveCompactLocationBar(primary_toolbar.traitCollection));

  // Showing the banner promo does not add extra vertical spacing because the
  // full-height toolbar already includes top padding.
  [primary_toolbar loadViewIfNeeded];
  ToolbarViewController* top_toolbar =
      base::apple::ObjCCastStrict<ToolbarViewController>(primary_toolbar);
  [top_toolbar showBannerPromo];
  EXPECT_EQ(kToolbarHeight + top_toolbar.bannerPromoHeight,
            [coordinator_ expandedPrimaryToolbarHeight]);

  // Unfolding to Regular x Regular restores the tab-strip collapsed height
  // when the status band isn't active.
  primary_toolbar.traitOverrides.horizontalSizeClass =
      UIUserInterfaceSizeClassRegular;
  [primary_toolbar updateTraitsIfNeeded];
  ASSERT_TRUE(CanShowTabStrip(primary_toolbar));
  EXPECT_EQ(kTopToolbarIPadHeightFullscreen,
            [coordinator_ collapsedPrimaryToolbarHeight]);
}
