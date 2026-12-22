// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/browser_view/ui_bundled/browser_view_controller.h"

#import <Foundation/Foundation.h>
#import <PassKit/PassKit.h>

#import <memory>

#import "base/apple/foundation_util.h"
#import "base/memory/raw_ptr.h"
#import "base/scoped_observation.h"
#import "base/test/run_until.h"
#import "base/test/scoped_feature_list.h"
#import "components/commerce/core/mock_shopping_service.h"
#import "components/content_settings/core/browser/host_content_settings_map.h"
#import "components/keyed_service/core/keyed_service.h"
#import "components/open_from_clipboard/fake_clipboard_recent_content.h"
#import "components/search_engines/template_url_service.h"
#import "components/supervised_user/core/common/features.h"
#import "components/sync/test/test_sync_service.h"
#import "ios/chrome/browser/autocomplete/model/autocomplete_browser_agent.h"
#import "ios/chrome/browser/bookmarks/model/bookmark_model_factory.h"
#import "ios/chrome/browser/bookmarks/ui_bundled/home/bookmarks_coordinator.h"
#import "ios/chrome/browser/browser_content/ui_bundled/browser_content_view_controller.h"
#import "ios/chrome/browser/browser_view/model/browser_view_visibility_notifier_browser_agent.h"
#import "ios/chrome/browser/browser_view/public/browser_view_visibility_state.h"
#import "ios/chrome/browser/browser_view/ui_bundled/browser_view_controller+private.h"
#import "ios/chrome/browser/browser_view/ui_bundled/key_commands_provider.h"
#import "ios/chrome/browser/browser_view/ui_bundled/safe_area_provider.h"
#import "ios/chrome/browser/browser_view/ui_bundled/tab_consumer.h"
#import "ios/chrome/browser/browser_view/ui_bundled/tab_events_mediator.h"
#import "ios/chrome/browser/commerce/model/shopping_service_factory.h"
#import "ios/chrome/browser/discover_feed/model/discover_feed_visibility_browser_agent.h"
#import "ios/chrome/browser/favicon/model/favicon_service_factory.h"
#import "ios/chrome/browser/favicon/model/ios_chrome_favicon_loader_factory.h"
#import "ios/chrome/browser/favicon/model/ios_chrome_large_icon_service_factory.h"
#import "ios/chrome/browser/feature_engagement/model/tracker_factory.h"
#import "ios/chrome/browser/fullscreen/model/fullscreen_browser_agent.h"
#import "ios/chrome/browser/fullscreen/model/fullscreen_browser_agent_observer.h"
#import "ios/chrome/browser/fullscreen/ui_bundled/fullscreen_ui_element.h"
#import "ios/chrome/browser/history/model/history_service_factory.h"
#import "ios/chrome/browser/incognito_reauth/ui_bundled/incognito_reauth_commands.h"
#import "ios/chrome/browser/lens/model/lens_browser_agent.h"
#import "ios/chrome/browser/metrics/model/activity_reporter.h"
#import "ios/chrome/browser/metrics/model/tab_usage_recorder_browser_agent.h"
#import "ios/chrome/browser/ntp/coordinator/new_tab_page_component_factory.h"
#import "ios/chrome/browser/ntp/coordinator/new_tab_page_coordinator.h"
#import "ios/chrome/browser/ntp/model/new_tab_page_tab_helper.h"
#import "ios/chrome/browser/ntp/public/logo_animation_controller.h"
#import "ios/chrome/browser/omnibox/model/omnibox_focus/omnibox_focus_browser_agent.h"
#import "ios/chrome/browser/popup_menu/coordinator/popup_menu_coordinator.h"
#import "ios/chrome/browser/saved_tab_groups/model/tab_group_sync_service_factory.h"
#import "ios/chrome/browser/search_engines/model/template_url_service_factory.h"
#import "ios/chrome/browser/segmentation_platform/model/segmentation_platform_service_factory.h"
#import "ios/chrome/browser/sessions/model/ios_chrome_tab_restore_service_factory.h"
#import "ios/chrome/browser/shared/coordinator/layout_guide/layout_guide_scene_agent.h"
#import "ios/chrome/browser/shared/coordinator/layout_guide/layout_guide_util.h"
#import "ios/chrome/browser/shared/coordinator/scene/scene_state.h"
#import "ios/chrome/browser/shared/coordinator/scene/state/browser_layout_state.h"
#import "ios/chrome/browser/shared/coordinator/scene/state/layout_state_test_passkey_factory.h"
#import "ios/chrome/browser/shared/coordinator/scene/state/scene_layout_state.h"
#import "ios/chrome/browser/shared/model/browser/test/test_browser.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_manager_ios.h"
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
#import "ios/chrome/browser/shared/public/commands/level_up_commands.h"
#import "ios/chrome/browser/shared/public/commands/page_action_menu_commands.h"
#import "ios/chrome/browser/shared/public/commands/page_info_commands.h"
#import "ios/chrome/browser/shared/public/commands/qr_scanner_commands.h"
#import "ios/chrome/browser/shared/public/commands/quick_delete_commands.h"
#import "ios/chrome/browser/shared/public/commands/scene_commands.h"
#import "ios/chrome/browser/shared/public/commands/settings_commands.h"
#import "ios/chrome/browser/shared/public/commands/snackbar_commands.h"
#import "ios/chrome/browser/shared/public/commands/tab_picker_commands.h"
#import "ios/chrome/browser/shared/public/commands/text_zoom_commands.h"
#import "ios/chrome/browser/shared/ui/elements/vertical_sidebar_view.h"
#import "ios/chrome/browser/shared/ui/util/layout_constants.h"
#import "ios/chrome/browser/shared/ui/util/layout_guide_names.h"
#import "ios/chrome/browser/shared/ui/util/named_guide.h"
#import "ios/chrome/browser/shared/ui/util/uikit_ui_util.h"
#import "ios/chrome/browser/shared/ui/util/util_swift.h"
#import "ios/chrome/browser/shared/ui/util/vertical_bar_util.h"
#import "ios/chrome/browser/side_swipe/ui_bundled/side_swipe_coordinator.h"
#import "ios/chrome/browser/side_swipe/ui_bundled/swipe_view.h"
#import "ios/chrome/browser/signin/model/authentication_service_factory.h"
#import "ios/chrome/browser/snapshots/model/snapshot_browser_agent.h"
#import "ios/chrome/browser/start_surface/ui_bundled/start_surface_recent_tab_browser_agent.h"
#import "ios/chrome/browser/sync/model/sync_service_factory.h"
#import "ios/chrome/browser/sync/model/test_sync_service_utils.h"
#import "ios/chrome/browser/tabs/model/tab_helper_util.h"
#import "ios/chrome/browser/tabs/ui_bundled/foreground_tab_animation_view.h"
#import "ios/chrome/browser/tabs/ui_bundled/switch_to_tab_animation_view.h"
#import "ios/chrome/browser/tips_manager/model/tips_manager_ios_factory.h"
#import "ios/chrome/browser/toolbar/coordinator/main_toolbar_coordinator.h"
#import "ios/chrome/browser/toolbar/ui/buttons/toolbar_button.h"
#import "ios/chrome/browser/toolbar/ui/toolbar_constants.h"
#import "ios/chrome/browser/url_loading/model/new_tab_animation_tab_helper.h"
#import "ios/chrome/browser/url_loading/model/url_loading_notifier_browser_agent.h"
#import "ios/chrome/browser/voice/model/voice_search_metrics_constants.h"
#import "ios/chrome/browser/web/model/web_navigation_browser_agent.h"
#import "ios/chrome/browser/web/model/web_state_update_browser_agent.h"
#import "ios/chrome/browser/web_state_list/model/web_usage_enabler/web_usage_enabler_browser_agent.h"
#import "ios/chrome/common/ui/util/constraints_ui_util.h"
#import "ios/chrome/test/app/uikit_test_util.h"
#import "ios/chrome/test/block_cleanup_test.h"
#import "ios/chrome/test/ios_chrome_scoped_testing_local_state.h"
#import "ios/public/provider/chrome/browser/voice_search/voice_search_controller.h"
#import "ios/web/public/test/fakes/fake_web_state.h"
#import "ios/web/public/test/web_task_environment.h"
#import "ios/web/public/ui/crw_web_view_proxy.h"
#import "ios/web/public/web_state.h"
#import "ios/web/public/web_state_observer_bridge.h"
#import "testing/gmock/include/gmock/gmock.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/gtest_mac.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"
#import "ui/base/device_form_factor.h"

// Subclass of `SafeAreaProvider` with configurable safe area insets for
// testing.
@interface TestSafeAreaProvider : SafeAreaProvider
@property(nonatomic, assign) UIEdgeInsets fakeSafeArea;
@property(nonatomic, assign) NSDirectionalEdgeInsets fakeDirectionalEdgeInsets;
@end

@implementation TestSafeAreaProvider
- (UIEdgeInsets)safeArea {
  UIEdgeInsets fakeSafeArea = self.fakeSafeArea;
  if (!UIEdgeInsetsEqualToEdgeInsets(fakeSafeArea, UIEdgeInsetsZero)) {
    return fakeSafeArea;
  }
  return [super safeArea];
}

- (NSDirectionalEdgeInsets)directionalEdgeInsetsForLayoutRegion:
    (UIViewLayoutRegion*)layoutRegion API_AVAILABLE(ios(26.0)) {
  NSDirectionalEdgeInsets fakeInsets = self.fakeDirectionalEdgeInsets;
  if (!NSDirectionalEdgeInsetsEqualToDirectionalEdgeInsets(
          fakeInsets, NSDirectionalEdgeInsetsZero)) {
    return fakeInsets;
  }
  return [super directionalEdgeInsetsForLayoutRegion:layoutRegion];
}
@end

// Helper view controller that can become first responder.
@interface TestFirstResponderViewController : UIViewController
@end

@implementation TestFirstResponderViewController

- (BOOL)canBecomeFirstResponder {
  return YES;
}

@end

// Scoped clipboard recent content so its destroyed after the profile. This
// allows the autocomplete keyed service to cleanup before the clipboard
// dependency is destroyed.
class ScopedClipboardRecentContentInstaller {
 public:
  ScopedClipboardRecentContentInstaller(
      std::unique_ptr<ClipboardRecentContent> instance) {
    ClipboardRecentContent::SetInstance(std::move(instance));
  }

  ~ScopedClipboardRecentContentInstaller() {
    ClipboardRecentContent::SetInstance(nullptr);
  }
};

class BrowserViewControllerTest : public BlockCleanupTest {
 public:
 protected:
  void SetUp() override {
    BlockCleanupTest::SetUp();

    scene_state_ = [[SceneState alloc] init];
    LayoutGuideSceneAgent* layout_guide_scene_agent =
        [[LayoutGuideSceneAgent alloc] init];
    [scene_state_ addAgent:layout_guide_scene_agent];

    // Set up a TestProfileIOS instance.
    TestProfileIOS::Builder test_profile_builder;
    test_profile_builder.AddTestingFactory(
        commerce::ShoppingServiceFactory::GetInstance(),
        base::BindOnce(&commerce::MockShoppingService::Build));
    test_profile_builder.AddTestingFactory(
        IOSChromeTabRestoreServiceFactory::GetInstance(),
        IOSChromeTabRestoreServiceFactory::GetDefaultFactory());
    test_profile_builder.AddTestingFactory(
        ios::TemplateURLServiceFactory::GetInstance(),
        ios::TemplateURLServiceFactory::GetDefaultFactory());
    test_profile_builder.AddTestingFactory(
        IOSChromeLargeIconServiceFactory::GetInstance(),
        IOSChromeLargeIconServiceFactory::GetDefaultFactory());
    test_profile_builder.AddTestingFactory(
        IOSChromeFaviconLoaderFactory::GetInstance(),
        IOSChromeFaviconLoaderFactory::GetDefaultFactory());
    test_profile_builder.AddTestingFactory(
        ios::FaviconServiceFactory::GetInstance(),
        ios::FaviconServiceFactory::GetDefaultFactory());
    test_profile_builder.AddTestingFactory(
        ios::HistoryServiceFactory::GetInstance(),
        ios::HistoryServiceFactory::GetDefaultFactory());
    test_profile_builder.AddTestingFactory(
        ios::BookmarkModelFactory::GetInstance(),
        ios::BookmarkModelFactory::GetDefaultFactory());
    test_profile_builder.AddTestingFactory(
        AuthenticationServiceFactory::GetInstance(),
        AuthenticationServiceFactory::GetDefaultFactory());
    test_profile_builder.AddTestingFactory(
        SyncServiceFactory::GetInstance(),
        base::BindOnce(&CreateTestSyncService));
    test_profile_builder.AddTestingFactory(
        segmentation_platform::SegmentationPlatformServiceFactory::
            GetInstance(),
        segmentation_platform::SegmentationPlatformServiceFactory::
            GetDefaultFactory());
    test_profile_builder.AddTestingFactory(
        TipsManagerIOSFactory::GetInstance(),
        TipsManagerIOSFactory::GetDefaultFactory());
    test_profile_builder.AddTestingFactory(
        feature_engagement::TrackerFactory::GetInstance(),
        feature_engagement::TrackerFactory::GetDefaultFactory());
    test_profile_builder.AddTestingFactory(
        tab_groups::TabGroupSyncServiceFactory::GetInstance(),
        tab_groups::TabGroupSyncServiceFactory::GetDefaultFactory());

    profile_ =
        profile_manager_.AddProfileWithBuilder(std::move(test_profile_builder));

    browser_ = std::make_unique<TestBrowser>(GetProfile(), scene_state_);
    WebUsageEnablerBrowserAgent::CreateForBrowser(browser_.get());
    UrlLoadingNotifierBrowserAgent::CreateForBrowser(browser_.get());
    LensBrowserAgent::CreateForBrowser(browser_.get());
    WebNavigationBrowserAgent::CreateForBrowser(browser_.get());
    TabUsageRecorderBrowserAgent::CreateForBrowser(browser_.get());
    StartSurfaceRecentTabBrowserAgent::CreateForBrowser(browser_.get());
    OmniboxFocusBrowserAgent::CreateForBrowser(browser_.get());
    AutocompleteBrowserAgent::CreateForBrowser(browser_.get());
    BrowserViewVisibilityNotifierBrowserAgent::CreateForBrowser(browser_.get());
    FullscreenBrowserAgent::CreateForBrowser(browser_.get());
    SnapshotBrowserAgent::CreateForBrowser(browser_.get());
    DiscoverFeedVisibilityBrowserAgent::CreateForBrowser(browser_.get());
    BrowserViewVisibilityNotifierBrowserAgent::CreateForBrowser(browser_.get());

    WebUsageEnablerBrowserAgent::FromBrowser(browser_.get())
        ->SetWebUsageEnabled(true);

    WebStateUpdateBrowserAgent::CreateForBrowser(browser_.get());

    CommandDispatcher* dispatcher = browser_->GetCommandDispatcher();

    id mock_activity_service_handler =
        OCMProtocolMock(@protocol(ActivityServiceCommands));
    [dispatcher startDispatchingToTarget:mock_activity_service_handler
                             forProtocol:@protocol(ActivityServiceCommands)];
    id mock_find_in_page_handler =
        OCMProtocolMock(@protocol(FindInPageCommands));
    [dispatcher startDispatchingToTarget:mock_find_in_page_handler
                             forProtocol:@protocol(FindInPageCommands)];

    id tab_picker_commands_handler =
        OCMProtocolMock(@protocol(TabPickerCommands));
    [dispatcher startDispatchingToTarget:tab_picker_commands_handler
                             forProtocol:@protocol(TabPickerCommands)];
    id<DriveFilePickerCommands> mock_drive_file_picker_handler =
        OCMProtocolMock(@protocol(DriveFilePickerCommands));
    [dispatcher startDispatchingToTarget:mock_drive_file_picker_handler
                             forProtocol:@protocol(DriveFilePickerCommands)];
    id mock_fullscreen_commands_handler =
        OCMProtocolMock(@protocol(FullscreenCommands));
    [dispatcher startDispatchingToTarget:mock_fullscreen_commands_handler
                             forProtocol:@protocol(FullscreenCommands)];
    id mock_lens_handler = OCMProtocolMock(@protocol(LensCommands));
    [dispatcher startDispatchingToTarget:mock_lens_handler
                             forProtocol:@protocol(LensCommands)];
    id mock_text_zoom_handler = OCMProtocolMock(@protocol(TextZoomCommands));
    [dispatcher startDispatchingToTarget:mock_text_zoom_handler
                             forProtocol:@protocol(TextZoomCommands)];
    id mock_page_info_handler = OCMProtocolMock(@protocol(PageInfoCommands));
    [dispatcher startDispatchingToTarget:mock_page_info_handler
                             forProtocol:@protocol(PageInfoCommands)];
    id mock_qr_scanner_handler = OCMProtocolMock(@protocol(QRScannerCommands));
    [dispatcher startDispatchingToTarget:mock_qr_scanner_handler
                             forProtocol:@protocol(QRScannerCommands)];
    id mock_snackbar_handler = OCMProtocolMock(@protocol(SnackbarCommands));
    [dispatcher startDispatchingToTarget:mock_snackbar_handler
                             forProtocol:@protocol(SnackbarCommands)];
    id mock_contextual_sheet_handler =
        OCMProtocolMock(@protocol(ContextualSheetCommands));
    [dispatcher startDispatchingToTarget:mock_contextual_sheet_handler
                             forProtocol:@protocol(ContextualSheetCommands)];
    id mock_contextual_panel_entrypoint_iph_handler =
        OCMProtocolMock(@protocol(ContextualPanelEntrypointIPHCommands));
    [dispatcher
        startDispatchingToTarget:mock_contextual_panel_entrypoint_iph_handler
                     forProtocol:@protocol(
                                     ContextualPanelEntrypointIPHCommands)];
    id mock_browser_coordinator_handler =
        OCMProtocolMock(@protocol(BrowserCoordinatorCommands));
    [dispatcher startDispatchingToTarget:mock_browser_coordinator_handler
                             forProtocol:@protocol(BrowserCoordinatorCommands)];

    id mock_help_handler = OCMProtocolMock(@protocol(HelpCommands));
    [dispatcher startDispatchingToTarget:mock_help_handler
                             forProtocol:@protocol(HelpCommands)];

    id page_action_menu_handler =
        OCMProtocolMock(@protocol(PageActionMenuCommands));
    [dispatcher startDispatchingToTarget:page_action_menu_handler
                             forProtocol:@protocol(PageActionMenuCommands)];

    id gemini_handler = OCMProtocolMock(@protocol(GeminiCommands));
    [dispatcher startDispatchingToTarget:gemini_handler
                             forProtocol:@protocol(GeminiCommands)];

    // Set up Applicationhander and SettingsHandler mocks.
    mock_application_handler_ = OCMProtocolMock(@protocol(SceneCommands));
    id mock_settings_handler = OCMProtocolMock(@protocol(SettingsCommands));
    [dispatcher startDispatchingToTarget:mock_application_handler_
                             forProtocol:@protocol(SceneCommands)];
    [dispatcher startDispatchingToTarget:mock_settings_handler
                             forProtocol:@protocol(SettingsCommands)];

    id mock_quick_delete_handler =
        OCMProtocolMock(@protocol(QuickDeleteCommands));
    [dispatcher startDispatchingToTarget:mock_quick_delete_handler
                             forProtocol:@protocol(QuickDeleteCommands)];

    id mock_level_up_handler = OCMProtocolMock(@protocol(LevelUpCommands));
    [dispatcher startDispatchingToTarget:mock_level_up_handler
                             forProtocol:@protocol(LevelUpCommands)];

    id mock_actor_overlay_handler =
        OCMProtocolMock(@protocol(ActorOverlayCommands));
    [dispatcher startDispatchingToTarget:mock_actor_overlay_handler
                             forProtocol:@protocol(ActorOverlayCommands)];

    // Create three web states.
    for (int i = 0; i < 3; i++) {
      web::WebState::CreateParams params(GetProfile());
      std::unique_ptr<web::WebState> webState = web::WebState::Create(params);
      AttachTabHelpers(webState.get());
      browser_->GetWebStateList()->InsertWebState(std::move(webState));
      browser_->GetWebStateList()->ActivateWebStateAt(0);
    }

    shopping_service_ = static_cast<commerce::MockShoppingService*>(
        commerce::ShoppingServiceFactory::GetForProfile(GetProfile()));
    shopping_service_->SetIsShoppingListEligible(true);

    // Load TemplateURLService.
    TemplateURLService* template_url_service =
        ios::TemplateURLServiceFactory::GetForProfile(GetProfile());
    template_url_service->Load();

    clipboard_installer_ =
        std::make_unique<ScopedClipboardRecentContentInstaller>(
            std::make_unique<FakeClipboardRecentContent>());

    container_ = [[BrowserContentViewController alloc] init];
    key_commands_provider_ =
        [[KeyCommandsProvider alloc] initWithBrowser:browser_.get()];
    safe_area_provider_ =
        [[TestSafeAreaProvider alloc] initWithBrowser:browser_.get()];

    popup_menu_coordinator_ =
        [[PopupMenuCoordinator alloc] initWithBrowser:browser_.get()];
    [popup_menu_coordinator_ start];

    toolbar_coordinator_ =
        [[MainToolbarCoordinator alloc] initWithBrowser:browser_.get()];
    [toolbar_coordinator_ start];

    side_swipe_coordinator_ = [[SideSwipeCoordinator alloc]
        initWithBaseViewController:nil
                           browser:browser_.get()];

    bookmarks_coordinator_ =
        [[BookmarksCoordinator alloc] initWithBrowser:browser_.get()];

    tab_usage_recorder_browser_agent_ =
        TabUsageRecorderBrowserAgent::FromBrowser(browser_.get());
    NTPCoordinator_ = [[NewTabPageCoordinator alloc]
         initWithBrowser:browser_.get()
        componentFactory:[[NewTabPageComponentFactory alloc] init]];
    NTPCoordinator_.toolbarDelegate =
        OCMProtocolMock(@protocol(NewTabPageControllerDelegate));

    BrowserViewControllerDependencies dependencies;
    dependencies.popupMenuCoordinator = popup_menu_coordinator_;
    dependencies.toolbarCoordinator = toolbar_coordinator_;
    dependencies.sideSwipeCoordinator = side_swipe_coordinator_;
    dependencies.bookmarksCoordinator = bookmarks_coordinator_;
    dependencies.fullscreenBrowserAgent =
        FullscreenBrowserAgent::FromBrowser(browser_.get());
    dependencies.snapshotBrowserAgent =
        SnapshotBrowserAgent::FromBrowser(browser_.get());
    dependencies.tabUsageRecorderBrowserAgent =
        tab_usage_recorder_browser_agent_;
    dependencies.layoutGuideCenter =
        LayoutGuideCenterForBrowser(browser_.get());
    dependencies.webStateList = browser_->GetWebStateList()->AsWeakPtr();
    dependencies.safeAreaProvider = safe_area_provider_;
    dependencies.browserLayoutState = browser_->GetBrowserLayoutState();
    dependencies.sceneHandler = mock_application_handler_;
    dependencies.ntpCoordinator = NTPCoordinator_;
    dependencies.isOffTheRecord = browser_->GetProfile()->IsOffTheRecord();
    voice_search_controller_ =
        OCMProtocolMock(@protocol(VoiceSearchController));
    dependencies.voiceSearchController = voice_search_controller_;

    bvc_ = [[BrowserViewController alloc]
        initWithBrowserContentViewController:container_
                         keyCommandsProvider:key_commands_provider_
                                dependencies:dependencies];
    bvc_.layoutState = scene_state_.layoutState;
    bvc_.webUsageEnabled = YES;
    bvc_.browserViewVisibilityStateChangedCallback =
        BrowserViewVisibilityNotifierBrowserAgent::FromBrowser(browser_.get())
            ->GetNotificationCallback();

    id mockReauthHandler = OCMProtocolMock(@protocol(IncognitoReauthCommands));
    bvc_.reauthHandler = mockReauthHandler;

    UrlLoadingNotifierBrowserAgent* url_loading_notifier =
        UrlLoadingNotifierBrowserAgent::FromBrowser(browser_.get());
    tab_events_mediator_ = [[TabEventsMediator alloc]
        initWithWebStateList:browser_.get()->GetWebStateList()
              ntpCoordinator:NTPCoordinator_
                     tracker:feature_engagement::TrackerFactory::GetForProfile(
                                 GetProfile())
                   incognito:NO
             loadingNotifier:url_loading_notifier];
    tab_events_mediator_.consumer = bvc_;

    // Force the view to load.
    UIWindow* window = [[UIWindow alloc]
        initWithWindowScene:chrome_test_util::GetAnyWindowScene()];
    UIView* app_bar_view = [[UIView alloc] init];
    [window addSubview:app_bar_view];
    [LayoutGuideCenterForBrowser(browser_.get()) referenceView:app_bar_view
                                                     underName:kAppBarGuide];
    window_.frame = CGRectZero;
    window.rootViewController = bvc_;
    [window makeKeyAndVisible];
    window_ = window;

    UIView.animationsEnabled = YES;
  }

  void TearDown() override {
    [tab_events_mediator_ disconnect];
    window_.rootViewController = nil;
    [[bvc_ view] removeFromSuperview];
    [bvc_ shutdown];
    [voice_search_controller_ stopMocking];
    [bookmarks_coordinator_ stop];
    [toolbar_coordinator_ stop];
    [popup_menu_coordinator_ stop];
    [NTPCoordinator_ stop];
    [side_swipe_coordinator_ stop];

    BlockCleanupTest::TearDown();
  }

  TestProfileIOS* GetProfile() { return profile_.get(); }

  web::WebState* ActiveWebState() {
    return browser_->GetWebStateList()->GetActiveWebState();
  }

  void InsertWebState(std::unique_ptr<web::WebState> web_state) {
    WebStateList* web_state_list = browser_->GetWebStateList();
    web_state_list->InsertWebState(
        std::move(web_state),
        WebStateList::InsertionParams::Automatic().Activate());
  }

  // Creates, configures, loads, and inserts an active NTP `WebState`.
  void InsertNTPWebState() {
    auto ntp_web_state = CreateWebState();
    NewTabPageTabHelper::FromWebState(ntp_web_state.get())
        ->SetDelegate(tab_events_mediator_);
    LoadNTP(ntp_web_state.get());
    InsertWebState(std::move(ntp_web_state));
  }

  std::unique_ptr<web::WebState> CreateWebState() {
    web::WebState::CreateParams params(GetProfile());
    auto web_state = web::WebState::Create(params);
    AttachTabHelpers(web_state.get());
    return web_state;
  }

  std::unique_ptr<web::WebState> CreateOffTheRecordWebState() {
    web::WebState::CreateParams params(
        GetProfile()->CreateOffTheRecordProfileWithTestingFactories(
            {TestProfileIOS::TestingFactory{
                TipsManagerIOSFactory::GetInstance(),
                TipsManagerIOSFactory::GetDefaultFactory()}}));
    auto web_state = web::WebState::Create(params);
    AttachTabHelpers(web_state.get());
    return web_state;
  }

  // Fakes loading the NTP for a given `web_state`.
  void LoadNTP(web::WebState* web_state) {
    web::FakeWebState fake_web_state;
    fake_web_state.SetVisibleURL(GURL("chrome://newtab/"));
    // Use the fake_web_state to fake the NTPHelper into believing that the NTP
    // has been loaded.
    NewTabPageTabHelper::FromWebState(web_state)->PageLoaded(
        &fake_web_state, web::PageLoadCompletionStatus::SUCCESS);
  }

  void ExpectNewTabInsertionAnimation(bool animated, ProceduralBlock block) {
    id mock_animation_view_class =
        OCMClassMock([ForegroundTabAnimationView class]);

    if (animated) {
      OCMExpect([mock_animation_view_class alloc]).andReturn(nil);
    } else {
      [[mock_animation_view_class reject] alloc];
    }

    block();

    EXPECT_OCMOCK_VERIFY(mock_animation_view_class);
    [mock_animation_view_class stopMocking];
  }

  // Used as an OCMArg to check that the argument's `contentView` matches the
  // return value of the given `expected_view` block.
  id OCMArgWithContentView(UIView* (^expected_view)()) {
    return [OCMArg checkWithBlock:^(UIView* view) {
      UIView* content_view =
          base::apple::ObjCCast<ForegroundTabAnimationView>(view).contentView;
      return content_view == expected_view();
    }];
  }

  MOCK_METHOD0(OnCompletionCalled, void());

  web::WebTaskEnvironment task_environment_;
  IOSChromeScopedTestingLocalState scoped_testing_local_state_;
  std::unique_ptr<ScopedClipboardRecentContentInstaller> clipboard_installer_;
  TestProfileManagerIOS profile_manager_;
  raw_ptr<TestProfileIOS> profile_;
  std::unique_ptr<Browser> browser_;
  KeyCommandsProvider* key_commands_provider_;
  BrowserContentViewController* container_;
  BrowserViewController* bvc_;
  UIWindow* window_;
  SceneState* scene_state_;
  raw_ptr<commerce::MockShoppingService> shopping_service_;
  PopupMenuCoordinator* popup_menu_coordinator_;
  MainToolbarCoordinator* toolbar_coordinator_;
  SideSwipeCoordinator* side_swipe_coordinator_;
  BookmarksCoordinator* bookmarks_coordinator_;
  TabEventsMediator* tab_events_mediator_;
  NewTabPageCoordinator* NTPCoordinator_;
  // Returns the height constraint managed by `BrowserViewController` on the
  // secondary toolbar view.
  NSLayoutConstraint* SecondaryToolbarHeightConstraint() {
    UIView* secondary_toolbar_view =
        toolbar_coordinator_.secondaryToolbarViewController.view;
    for (NSLayoutConstraint* constraint in secondary_toolbar_view.constraints) {
      if (constraint.firstItem == secondary_toolbar_view &&
          constraint.firstAttribute == NSLayoutAttributeHeight &&
          constraint.secondItem == nil &&
          constraint.priority == UILayoutPriorityRequired - 1) {
        return constraint;
      }
    }
    return nil;
  }

  raw_ptr<TabUsageRecorderBrowserAgent> tab_usage_recorder_browser_agent_;
  TestSafeAreaProvider* safe_area_provider_;
  id mock_application_handler_;
  id voice_search_controller_;
};

TEST_F(BrowserViewControllerTest, TestWebStateSelected) {
  [bvc_ webStateSelected];
  EXPECT_EQ(ActiveWebState()->GetView().superview, container_.view);
  EXPECT_TRUE(ActiveWebState()->IsVisible());
}

TEST_F(BrowserViewControllerTest, TestClearPresentedState) {
  EXPECT_CALL(*this, OnCompletionCalled());
  [bvc_
      clearPresentedStateWithCompletion:^{
        this->OnCompletionCalled();
      }
                         dismissOmnibox:YES
         dismissPresentedViewController:YES];
}

// Tests that WebState::WasShown() and WebState::WasHidden() is properly called
// for WebState activations in the BrowserViewController's WebStateList.
TEST_F(BrowserViewControllerTest, UpdateWebStateVisibility) {
  WebStateList* web_state_list = browser_->GetWebStateList();
  ASSERT_EQ(3, web_state_list->count());

  // Activate each WebState in the list and check the visibility.
  web_state_list->ActivateWebStateAt(0);
  EXPECT_EQ(web_state_list->GetWebStateAt(0)->IsVisible(), true);
  EXPECT_EQ(web_state_list->GetWebStateAt(1)->IsVisible(), false);
  EXPECT_EQ(web_state_list->GetWebStateAt(2)->IsVisible(), false);
  web_state_list->ActivateWebStateAt(1);
  EXPECT_EQ(web_state_list->GetWebStateAt(0)->IsVisible(), false);
  EXPECT_EQ(web_state_list->GetWebStateAt(1)->IsVisible(), true);
  EXPECT_EQ(web_state_list->GetWebStateAt(2)->IsVisible(), false);
  web_state_list->ActivateWebStateAt(2);
  EXPECT_EQ(web_state_list->GetWebStateAt(0)->IsVisible(), false);
  EXPECT_EQ(web_state_list->GetWebStateAt(1)->IsVisible(), false);
  EXPECT_EQ(web_state_list->GetWebStateAt(2)->IsVisible(), true);
}

TEST_F(BrowserViewControllerTest, didInsertWebStateWithAnimation) {
  // Animation is only expected on iPhone, not iPad.
  bool animation_expected =
      ui::GetDeviceFormFactor() == ui::DEVICE_FORM_FACTOR_PHONE;
  ExpectNewTabInsertionAnimation(animation_expected, ^{
    auto web_state = CreateWebState();
    InsertWebState(std::move(web_state));
  });
}

TEST_F(BrowserViewControllerTest, didInsertWebStateWithoutAnimation) {
  ExpectNewTabInsertionAnimation(false, ^{
    auto web_state = CreateWebState();
    NewTabAnimationTabHelper::CreateForWebState(web_state.get());
    NewTabAnimationTabHelper::FromWebState(web_state.get())
        ->DisableNewTabAnimation();
    InsertWebState(std::move(web_state));
  });
}

// Tests that a Voice Search started during the new tab animation starts, with
// its entry point, once the animation finishes.
TEST_F(BrowserViewControllerTest, VoiceSearchStartsAfterNewTabAnimation) {
  // The new tab animation only runs on the phone form factor.
  if (ui::GetDeviceFormFactor() == ui::DEVICE_FORM_FACTOR_TABLET) {
    GTEST_SKIP() << "New tab animation only runs on phone form factor.";
  }
  __block int start_count = 0;
  OCMStub([voice_search_controller_
              startRecognitionOnViewController:bvc_
                                      webState:static_cast<web::WebState*>(
                                                   [OCMArg anyPointer])
                                    entryPoint:VoiceSearchEntryPoint::kWidget])
      .andDo(^(NSInvocation*) {
        ++start_count;
      });

  InsertWebState(CreateWebState());
  [bvc_ startVoiceSearchFromEntryPoint:VoiceSearchEntryPoint::kWidget];
  EXPECT_EQ(0, start_count);

  EXPECT_TRUE(base::test::RunUntil(^{
    return start_count == 1;
  }));
}

// Tests that presenting incognito authentication dismisses presented state and
// Gemini.
TEST_F(BrowserViewControllerTest,
       presentIncognitoReauthDismissesPresentedState) {
  // Add a presented VC so dismiss modal dialogs is dispatched.
  [bvc_ presentViewController:[[UIViewController alloc] init]
                     animated:NO
                   completion:nil];

  OCMExpect([mock_application_handler_
      dismissModalDialogsWithCompletion:nil
                         dismissOmnibox:YES
                       dismissSnackbars:YES
                geminiDismissalBehavior:GeminiDismissalBehavior::kDismiss]);

  // Present incognito authentication must dismiss presented state.
  [bvc_ setItemsRequireAuthentication:YES];

  // Verify that the command was dispatched.
  EXPECT_OCMOCK_VERIFY(mock_application_handler_);
}

// Tests that an off-the-record web state can be created and inserted in the
// browser view controller.
TEST_F(BrowserViewControllerTest, didInsertOffTheRecordWebState) {
  // The animation being tested only runs on the phone form factor.
  if (ui::GetDeviceFormFactor() == ui::DEVICE_FORM_FACTOR_TABLET) {
    return;
  }
  id container_view_mock = OCMPartialMock(container_.view);

  // Add an off-the-record web state with supported tab helpers.
  std::unique_ptr<web::WebState> web_state = CreateOffTheRecordWebState();
  UIView* web_state_view = web_state->GetView();

  // Insert in browser web state list.
  [[container_view_mock expect] addSubview:OCMArgWithContentView(^{
                                  return web_state_view;
                                })];
  InsertWebState(std::move(web_state));
  EXPECT_OCMOCK_VERIFY(container_view_mock);
  [container_view_mock stopMocking];
}

// Tests that when a webstate is inserted, the correct view is used during
// the animation.
TEST_F(BrowserViewControllerTest, ViewOnInsert) {
  // The animation being tested only runs on the phone form factor.
  if (ui::GetDeviceFormFactor() == ui::DEVICE_FORM_FACTOR_TABLET) {
    return;
  }

  id container_view_mock = OCMPartialMock(container_.view);

  // When inserting a non-ntp WebState, the WebState's view should be animated.
  std::unique_ptr<web::WebState> web_state = CreateWebState();
  UIView* web_state_view = web_state->GetView();
  [[container_view_mock expect] addSubview:OCMArgWithContentView(^{
                                  return web_state_view;
                                })];
  InsertWebState(std::move(web_state));
  EXPECT_OCMOCK_VERIFY(container_view_mock);

  // When inserting an NTP WebState, the NTP's view should be animated.
  std::unique_ptr<web::WebState> ntp_web_state = CreateWebState();
  LoadNTP(ntp_web_state.get());
  [[container_view_mock expect] addSubview:OCMArgWithContentView(^{
                                  return NTPCoordinator_.viewController.view;
                                })];
  InsertWebState(std::move(ntp_web_state));
  EXPECT_OCMOCK_VERIFY(container_view_mock);

  // When inserting a second NTP WebState, the NTP's view should be animated.
  // In this case the NTP is already started, so we want to ensure that the
  // correct view is used in this case too.
  std::unique_ptr<web::WebState> ntp_web_state2 = CreateWebState();
  LoadNTP(ntp_web_state2.get());
  [[container_view_mock expect] addSubview:OCMArgWithContentView(^{
                                  return NTPCoordinator_.viewController.view;
                                })];
  InsertWebState(std::move(ntp_web_state2));
  EXPECT_OCMOCK_VERIFY(container_view_mock);
  [container_view_mock stopMocking];
}

// BrowserViewController needs to conform to
// `<LogoAnimationControllerOwnerOwner>` to support VoiceOver. Related to
// crbug.com/442767141.
TEST_F(BrowserViewControllerTest, LogoAnimationControllerOwnerOwner) {
  EXPECT_TRUE(
      [bvc_ conformsToProtocol:@protocol(LogoAnimationControllerOwnerOwner)]);
}

TEST_F(BrowserViewControllerTest, ActivityReporting) {
  id mockInstance = OCMClassMock([ActivityReporterWithIncognito class]);
  [bvc_ setValue:mockInstance forKey:@"activityReporter"];

  // Initial state is active, non-incognito standard web state.
  OCMExpect([mockInstance reportActiveWithIncognito:NO]);
  [bvc_ setActive:YES];
  EXPECT_OCMOCK_VERIFY(mockInstance);

  // Making BVC inactive -> reports inactive.
  OCMExpect([mockInstance reportInactive]);
  [bvc_ setActive:NO];
  EXPECT_OCMOCK_VERIFY(mockInstance);

  // Making BVC active again -> reports active.
  OCMExpect([mockInstance reportActiveWithIncognito:NO]);
  [bvc_ setActive:YES];
  EXPECT_OCMOCK_VERIFY(mockInstance);

  // Simulating navigating to NTP -> reports inactive.
  OCMExpect([mockInstance reportInactive]);
  InsertNTPWebState();
  EXPECT_OCMOCK_VERIFY(mockInstance);

  [bvc_ setActive:NO];
  [mockInstance stopMocking];
}

namespace {

// Width of the vertical bar column in portrait.
constexpr CGFloat kColumnWidth = 84;

// Frames of the vertical bar column on the right and on the left edge of a
// folded iPhone Duo in portrait, and on the left edge in landscape.
constexpr CGRect kRightVerticalBarColumnFrame = {{382, 0}, {84, 678}};
constexpr CGRect kLeftVerticalBarColumnFrame = {{0, 0}, {84, 678}};
constexpr CGRect kLandscapeLeftVerticalBarColumnFrame = {{0, 0}, {84, 466}};

// Number of buttons in the vertical sidebar: back, forward, new tab and tab
// grid. It also has the assistant button while Gemini is available, which it
// isn't in these tests. The tools menu stays in the toolbar.
constexpr NSUInteger kVerticalSidebarButtonCount = 4;

// Bottom safe area inset of an iPhone in portrait.
constexpr CGFloat kSafeAreaBottom = 34.0;

// Top safe area inset of an iPhone in portrait.
constexpr CGFloat kSafeAreaTop = 59.0;

// Height of the expanded bottom toolbar.
constexpr CGFloat kExpandedToolbarHeight = 64.0;

// Returns the views of `views` that aren't hidden, in order.
NSArray<UIView*>* VisibleViews(NSArray<UIView*>* views) {
  return [views filteredArrayUsingPredicate:[NSPredicate predicateWithBlock:^(
                                                             UIView* view,
                                                             NSDictionary*) {
                  return !view.hidden;
                }]];
}

}  // namespace

// Tests that `BrowserViewController` updates the NTP's additional top safe area
// inset for corner adaptation (e.g. iPad window controls) when the scene is in
// windowed mode.
TEST_F(BrowserViewControllerTest, UpdateNTPSafeAreaInsetsInWindowedMode) {
  if (!@available(iOS 26, *)) {
    GTEST_SKIP() << "Requires iOS 26.";
  }

  static constexpr CGFloat kCornerAdaptedTopInset = 120.0;
  safe_area_provider_.fakeDirectionalEdgeInsets =
      NSDirectionalEdgeInsetsMake(kCornerAdaptedTopInset, 0.0, 0.0, 0.0);

  bvc_.traitOverrides.horizontalSizeClass = UIUserInterfaceSizeClassCompact;
  bvc_.traitOverrides.verticalSizeClass = UIUserInterfaceSizeClassRegular;
  [bvc_.view layoutIfNeeded];
  ASSERT_FALSE(scene_state_.layoutState.windowedMode);

  InsertNTPWebState();
  [bvc_.view setNeedsLayout];
  [bvc_.view layoutIfNeeded];

  UIViewController* ntp_view_controller = NTPCoordinator_.viewController;
  ASSERT_TRUE(ntp_view_controller.viewLoaded);
  ASSERT_EQ(ntp_view_controller.additionalSafeAreaInsets.top, 0.0);

  [scene_state_.layoutState
      setWindowedMode:YES
              passKey:layout_state::LayoutStateTestPassKeyFactory::
                          CreateSceneKey()];
  [bvc_.view setNeedsLayout];
  [bvc_.view layoutIfNeeded];

  CGFloat expected_additional_top_inset =
      kCornerAdaptedTopInset - bvc_.view.safeAreaInsets.top;
  ASSERT_GT(expected_additional_top_inset, 0.0);
  EXPECT_EQ(ntp_view_controller.additionalSafeAreaInsets.top,
            expected_additional_top_inset);
}

// Test fixture for the vertical sidebar, with the iPhone Duo layout supported
// on any device and the vertical bar column's frame set by the tests. The
// support is set before `SetUp()` creates the toolbar coordinator, which only
// creates the sidebar on iPhone Duo.
class BrowserViewControllerVerticalSidebarTest
    : public BrowserViewControllerTest {
 protected:
  void SetUp() override {
    BrowserViewControllerTest::SetUp();
    // The BVC's view uses Auto Layout, and in the app, its container sizes it.
    // Pins it to the test window the same way, so that it has the window's
    // size, which the column frames depend on.
    if (!bvc_.view.translatesAutoresizingMaskIntoConstraints) {
      AddSameConstraints(window_, bvc_.view);
    }
  }

  // Sets the frame of the vertical bar column, `CGRectNull` when it isn't
  // active, and lays out the BVC's view for it.
  void SetVerticalBarColumnFrame(CGRect frame) {
    column_frame_.SetFrame(frame);
    [bvc_.view setNeedsLayout];
    [bvc_.view layoutIfNeeded];
  }

  // Unfolds the layout: the width becomes regular and the column goes away.
  void Unfold() {
    bvc_.traitOverrides.horizontalSizeClass = UIUserInterfaceSizeClassRegular;
    [bvc_ updateTraitsIfNeeded];
    SetVerticalBarColumnFrame(CGRectNull);
  }

 private:
  ScopedDuoVerticalBarSupportedForTesting duo_supported_;
  ScopedVerticalBarColumnFrameForTesting column_frame_;
};

// Tests that while the vertical bar column is active (iPhone Duo folded), the
// BVC shows the vertical sidebar over it, with toolbar buttons and the column's
// outer edge, while the toolbar keeps its tools menu and the tools menu guide.
TEST_F(BrowserViewControllerVerticalSidebarTest, VerticalSidebarFollowsColumn) {
  UIView* view = bvc_.view;
  LayoutGuideCenter* layout_guide_center =
      LayoutGuideCenterForBrowser(browser_.get());
  SetVerticalBarColumnFrame(kRightVerticalBarColumnFrame);

  VerticalSidebarView* sidebar =
      chrome_test_util::FindViewById<VerticalSidebarView>(
          view, kVerticalSidebarIdentifier);
  ASSERT_NE(sidebar, nil);
  EXPECT_EQ(view, sidebar.superview);
  EXPECT_FALSE(sidebar.hidden);
  EXPECT_TRUE(CGRectEqualToRect(kRightVerticalBarColumnFrame, sidebar.frame));
  EXPECT_EQ(UIRectEdgeRight, sidebar.outerEdge);
  EXPECT_EQ(kVerticalSidebarButtonCount,
            chrome_test_util::FindViewsByClass<ToolbarButton>(sidebar).count);
  UIView* toolbar_tools_menu_button = chrome_test_util::FindViewById(
      toolbar_coordinator_.primaryToolbarViewController.view,
      kToolbarToolsMenuButtonIdentifier);
  ASSERT_NE(toolbar_tools_menu_button, nil);
  EXPECT_FALSE(toolbar_tools_menu_button.hidden);
  EXPECT_EQ(toolbar_tools_menu_button,
            [layout_guide_center referencedViewUnderName:kToolsMenuGuide]);

  // The column moves to the left edge (e.g. the device is rotated).
  SetVerticalBarColumnFrame(kLeftVerticalBarColumnFrame);
  EXPECT_TRUE(CGRectEqualToRect(kLeftVerticalBarColumnFrame, sidebar.frame));
  EXPECT_EQ(UIRectEdgeLeft, sidebar.outerEdge);

  Unfold();
  EXPECT_TRUE(sidebar.hidden);
  EXPECT_FALSE(toolbar_tools_menu_button.hidden);
}

// Tests that the vertical sidebar stays while the layout stays folded and the
// column goes away for a moment, e.g. while UIKit lays out the BVC's view in
// another window to take a snapshot of it, without handing the named layout
// guides back to the toolbar.
TEST_F(BrowserViewControllerVerticalSidebarTest,
       VerticalSidebarStaysWhileFoldedWithoutColumn) {
  bvc_.traitOverrides.horizontalSizeClass = UIUserInterfaceSizeClassCompact;
  SetVerticalBarColumnFrame(kRightVerticalBarColumnFrame);
  VerticalSidebarView* sidebar =
      chrome_test_util::FindViewById<VerticalSidebarView>(
          bvc_.view, kVerticalSidebarIdentifier);
  ASSERT_NE(sidebar, nil);
  ASSERT_FALSE(sidebar.hidden);
  LayoutGuideCenter* layout_guide_center =
      LayoutGuideCenterForBrowser(browser_.get());
  UIView* tab_grid_button =
      [layout_guide_center referencedViewUnderName:kTabSwitcherGuide];
  ASSERT_TRUE([tab_grid_button isDescendantOfView:sidebar]);

  SetVerticalBarColumnFrame(CGRectNull);
  EXPECT_FALSE(sidebar.hidden);
  EXPECT_EQ(tab_grid_button,
            [layout_guide_center referencedViewUnderName:kTabSwitcherGuide]);

  SetVerticalBarColumnFrame(kRightVerticalBarColumnFrame);
  EXPECT_FALSE(sidebar.hidden);
  EXPECT_TRUE(CGRectEqualToRect(kRightVerticalBarColumnFrame, sidebar.frame));
}

// Tests that the vertical sidebar hides once the width becomes regular, when
// the column goes away before the size class changes (e.g. while unfolding
// outside of a size transition).
TEST_F(BrowserViewControllerVerticalSidebarTest,
       VerticalSidebarHidesOnceRegularAfterColumnGoesAway) {
  bvc_.traitOverrides.horizontalSizeClass = UIUserInterfaceSizeClassCompact;
  SetVerticalBarColumnFrame(kRightVerticalBarColumnFrame);
  VerticalSidebarView* sidebar =
      chrome_test_util::FindViewById<VerticalSidebarView>(
          bvc_.view, kVerticalSidebarIdentifier);
  ASSERT_NE(sidebar, nil);
  SetVerticalBarColumnFrame(CGRectNull);
  ASSERT_FALSE(sidebar.hidden);

  bvc_.traitOverrides.horizontalSizeClass = UIUserInterfaceSizeClassRegular;
  [bvc_ updateTraitsIfNeeded];
  [bvc_.view setNeedsLayout];
  [bvc_.view layoutIfNeeded];
  EXPECT_TRUE(sidebar.hidden);
}

// Tests that while the vertical bar column is active, on either edge, the
// content area spans it, under the vertical sidebar, while its layout guide and
// the toolbars stay out of it, and the BVC reports it to fullscreen as an
// obscured inset that doesn't collapse. Nothing is reported once the layout
// unfolds.
TEST_F(BrowserViewControllerVerticalSidebarTest, ColumnIsObscuredInset) {
  // Lays the view out at the window's size, so that `bounds` is final.
  SetVerticalBarColumnFrame(CGRectNull);
  UIView* view = bvc_.view;
  const CGRect bounds = view.bounds;
  const CGRect right_column =
      CGRectMake(CGRectGetMaxX(bounds) - kColumnWidth, CGRectGetMinY(bounds),
                 kColumnWidth, CGRectGetHeight(bounds));
  const CGRect left_column =
      CGRectMake(CGRectGetMinX(bounds), CGRectGetMinY(bounds), kColumnWidth,
                 CGRectGetHeight(bounds));
  UIView* primary_toolbar =
      [toolbar_coordinator_ primaryToolbarViewController].view;
  UILayoutGuide* content_area_guide =
      [NamedGuide guideWithName:kContentAreaGuide view:view];
  UIView* content_area = [bvc_ containerView];
  FullscreenBrowserAgent* fullscreen_agent =
      FullscreenBrowserAgent::FromBrowser(browser_.get());
  ASSERT_TRUE(fullscreen_agent);

  SetVerticalBarColumnFrame(right_column);
  EXPECT_TRUE(CGRectEqualToRect(bounds, content_area.frame));
  EXPECT_EQ(CGRectGetMinX(right_column),
            CGRectGetMaxX(content_area_guide.layoutFrame));
  EXPECT_EQ(CGRectGetMinX(right_column), CGRectGetMaxX(primary_toolbar.frame));
  EXPECT_EQ(kColumnWidth, fullscreen_agent->min_insets().right);
  EXPECT_EQ(kColumnWidth, fullscreen_agent->max_insets().right);
  EXPECT_EQ(0, fullscreen_agent->max_insets().left);
  EXPECT_TRUE(UIEdgeInsetsEqualToEdgeInsets(
      UIEdgeInsetsMake(0, 0, 0, kColumnWidth), bvc_.verticalSidebarInsets));

  SetVerticalBarColumnFrame(left_column);
  EXPECT_TRUE(CGRectEqualToRect(bounds, content_area.frame));
  EXPECT_EQ(CGRectGetMaxX(left_column),
            CGRectGetMinX(content_area_guide.layoutFrame));
  EXPECT_EQ(CGRectGetMaxX(left_column), CGRectGetMinX(primary_toolbar.frame));
  EXPECT_EQ(kColumnWidth, fullscreen_agent->min_insets().left);
  EXPECT_EQ(kColumnWidth, fullscreen_agent->max_insets().left);
  EXPECT_EQ(0, fullscreen_agent->max_insets().right);
  EXPECT_TRUE(UIEdgeInsetsEqualToEdgeInsets(
      UIEdgeInsetsMake(0, kColumnWidth, 0, 0), bvc_.verticalSidebarInsets));

  Unfold();
  EXPECT_TRUE(CGRectEqualToRect(bounds, content_area.frame));
  EXPECT_EQ(CGRectGetMinX(bounds), CGRectGetMinX(primary_toolbar.frame));
  EXPECT_EQ(CGRectGetMaxX(bounds), CGRectGetMaxX(primary_toolbar.frame));
  EXPECT_EQ(0, fullscreen_agent->max_insets().left);
  EXPECT_EQ(0, fullscreen_agent->max_insets().right);
  EXPECT_TRUE(UIEdgeInsetsEqualToEdgeInsets(UIEdgeInsetsZero,
                                            bvc_.verticalSidebarInsets));
}

// Tests that the insets follow the vertical sidebar, which waits for size
// transitions (e.g. folding) to end, rather than the column, whose safe area
// goes through transient values during them.
TEST_F(BrowserViewControllerVerticalSidebarTest, InsetsWaitForSizeTransitions) {
  using Completion = void (^)(id<UIViewControllerTransitionCoordinatorContext>);
  SetVerticalBarColumnFrame(CGRectNull);
  // All the completions of the transition, which end it once they've all run.
  NSMutableArray<Completion>* completions = [NSMutableArray array];
  id<UIViewControllerTransitionCoordinator> transition_coordinator =
      OCMProtocolMock(@protocol(UIViewControllerTransitionCoordinator));
  OCMStub([transition_coordinator
              animateAlongsideTransition:[OCMArg any]
                              completion:[OCMArg checkWithBlock:^BOOL(
                                                     Completion completion) {
                                if (completion) {
                                  [completions addObject:[completion copy]];
                                }
                                return YES;
                              }]])
      .andReturn(YES);
  [bvc_ viewWillTransitionToSize:bvc_.view.bounds.size
       withTransitionCoordinator:transition_coordinator];
  ASSERT_GT(completions.count, 0u);

  SetVerticalBarColumnFrame(kRightVerticalBarColumnFrame);
  EXPECT_TRUE(UIEdgeInsetsEqualToEdgeInsets(UIEdgeInsetsZero,
                                            bvc_.verticalSidebarInsets));

  for (Completion completion in completions) {
    completion(nil);
  }
  EXPECT_TRUE(UIEdgeInsetsEqualToEdgeInsets(
      UIEdgeInsetsMake(0, 0, 0, CGRectGetWidth(kRightVerticalBarColumnFrame)),
      bvc_.verticalSidebarInsets));
}

// Tests that while the vertical bar column is active, on either edge, the NTP
// spans it, under the vertical sidebar, and lays its content out beside it
// through its safe area: with additional safe area insets while the system
// doesn't report the column (e.g. in a snapshot window, or here, where the
// column is faked), and without them while it does.
TEST_F(BrowserViewControllerVerticalSidebarTest, NTPSpansColumn) {
  SetVerticalBarColumnFrame(CGRectNull);
  UIView* view = bvc_.view;
  const CGRect bounds = view.bounds;
  const CGRect right_column =
      CGRectMake(CGRectGetMaxX(bounds) - kColumnWidth, CGRectGetMinY(bounds),
                 kColumnWidth, CGRectGetHeight(bounds));
  const CGRect left_column =
      CGRectMake(CGRectGetMinX(bounds), CGRectGetMinY(bounds), kColumnWidth,
                 CGRectGetHeight(bounds));
  // Disable UIKit animations so the NTP attaches directly to the content view
  // controller instead of staying detached inside `ForegroundTabAnimationView`
  // on phones without a tab strip.
  [UIView performWithoutAnimation:^{
    InsertNTPWebState();
  }];
  UIViewController* ntp_view_controller = NTPCoordinator_.viewController;
  ASSERT_NE(nil, ntp_view_controller.parentViewController);
  ASSERT_TRUE(ntp_view_controller.viewLoaded);
  UIView* ntp_view = ntp_view_controller.view;

  SetVerticalBarColumnFrame(right_column);
  CGRect ntp_frame = [ntp_view convertRect:ntp_view.bounds toView:view];
  EXPECT_EQ(CGRectGetMinX(bounds), CGRectGetMinX(ntp_frame));
  EXPECT_EQ(CGRectGetMaxX(bounds), CGRectGetMaxX(ntp_frame));
  // A folded iPhone Duo simulator may report its own column.
  EXPECT_EQ(std::max<CGFloat>(0, kColumnWidth - view.safeAreaInsets.right),
            ntp_view_controller.additionalSafeAreaInsets.right);
  EXPECT_EQ(0, ntp_view_controller.additionalSafeAreaInsets.left);
  EXPECT_EQ(std::max(kColumnWidth, view.safeAreaInsets.right),
            ntp_view.safeAreaInsets.right);

  // The system reports the column as a safe area inset, which the NTP
  // inherits.
  bvc_.additionalSafeAreaInsets = UIEdgeInsetsMake(0, 0, 0, kColumnWidth);
  [view layoutIfNeeded];
  EXPECT_EQ(0, ntp_view_controller.additionalSafeAreaInsets.right);
  EXPECT_GE(ntp_view.safeAreaInsets.right, kColumnWidth);
  bvc_.additionalSafeAreaInsets = UIEdgeInsetsZero;

  SetVerticalBarColumnFrame(left_column);
  ntp_frame = [ntp_view convertRect:ntp_view.bounds toView:view];
  EXPECT_EQ(CGRectGetMinX(bounds), CGRectGetMinX(ntp_frame));
  EXPECT_EQ(CGRectGetMaxX(bounds), CGRectGetMaxX(ntp_frame));
  EXPECT_EQ(std::max<CGFloat>(0, kColumnWidth - view.safeAreaInsets.left),
            ntp_view_controller.additionalSafeAreaInsets.left);
  EXPECT_EQ(0, ntp_view_controller.additionalSafeAreaInsets.right);
  EXPECT_EQ(std::max(kColumnWidth, view.safeAreaInsets.left),
            ntp_view.safeAreaInsets.left);

  Unfold();
  ntp_frame = [ntp_view convertRect:ntp_view.bounds toView:view];
  EXPECT_EQ(CGRectGetMinX(bounds), CGRectGetMinX(ntp_frame));
  EXPECT_EQ(CGRectGetMaxX(bounds), CGRectGetMaxX(ntp_frame));
  EXPECT_EQ(0, ntp_view_controller.additionalSafeAreaInsets.left);
  EXPECT_EQ(0, ntp_view_controller.additionalSafeAreaInsets.right);
}

// Test fixture for a vertical bar column on devices without the vertical
// sidebar (other than iPhone Duo).
class BrowserViewControllerColumnWithoutSidebarTest
    : public BrowserViewControllerTest {};

// Tests that a vertical bar column without the vertical sidebar gets no insets,
// as nothing draws over it.
TEST_F(BrowserViewControllerColumnWithoutSidebarTest, NoInsets) {
  if (IsDuoVerticalBarSupported()) {
    GTEST_SKIP() << "Requires a non-Duo simulator.";
  }
  ScopedVerticalBarColumnFrameForTesting column_frame(
      kRightVerticalBarColumnFrame);
  ASSERT_FALSE(toolbar_coordinator_.verticalSidebarViewController);
  [bvc_.view setNeedsLayout];
  [bvc_.view layoutIfNeeded];
  EXPECT_TRUE(UIEdgeInsetsEqualToEdgeInsets(UIEdgeInsetsZero,
                                            bvc_.verticalSidebarInsets));
  FullscreenBrowserAgent* fullscreen_agent =
      FullscreenBrowserAgent::FromBrowser(browser_.get());
  ASSERT_TRUE(fullscreen_agent);
  EXPECT_EQ(0, fullscreen_agent->max_insets().left);
  EXPECT_EQ(0, fullscreen_agent->max_insets().right);
}

// Tests that the vertical sidebar also shows when the toolbar isn't split
// (iPhone Duo folded in landscape, compact height): the sidebar's buttons are
// visible and own their named layout guides, while the primary toolbar hides
// its other control buttons but keeps its tools menu. The same buttons come
// back once the layout unfolds.
TEST_F(BrowserViewControllerVerticalSidebarTest,
       VerticalSidebarShowsInCompactHeight) {
  bvc_.traitOverrides.horizontalSizeClass = UIUserInterfaceSizeClassCompact;
  bvc_.traitOverrides.verticalSizeClass = UIUserInterfaceSizeClassCompact;
  SetVerticalBarColumnFrame(CGRectNull);
  UIView* primary_toolbar =
      toolbar_coordinator_.primaryToolbarViewController.view;
  ASSERT_EQ(UIUserInterfaceSizeClassCompact,
            primary_toolbar.traitCollection.verticalSizeClass);
  LayoutGuideCenter* layout_guide_center =
      LayoutGuideCenterForBrowser(browser_.get());
  ASSERT_TRUE([[layout_guide_center referencedViewUnderName:kToolsMenuGuide]
      isDescendantOfView:primary_toolbar]);
  NSArray<UIView*>* primary_buttons =
      chrome_test_util::FindViewsByClass<ToolbarButton>(primary_toolbar);
  NSArray<UIView*>* visible_primary_buttons = VisibleViews(primary_buttons);

  SetVerticalBarColumnFrame(kLandscapeLeftVerticalBarColumnFrame);
  VerticalSidebarView* sidebar =
      chrome_test_util::FindViewById<VerticalSidebarView>(
          bvc_.view, kVerticalSidebarIdentifier);
  ASSERT_NE(sidebar, nil);
  EXPECT_EQ(bvc_.view, sidebar.superview);
  EXPECT_FALSE(sidebar.hidden);
  NSArray<UIView*>* sidebar_buttons =
      chrome_test_util::FindViewsByClass<ToolbarButton>(sidebar);
  EXPECT_EQ(kVerticalSidebarButtonCount, VisibleViews(sidebar_buttons).count);
  // The trailing share button and the tools menu stay visible in compact
  // height, and keep their guides.
  EXPECT_EQ(2u, VisibleViews(primary_buttons).count);
  EXPECT_TRUE([[layout_guide_center referencedViewUnderName:kToolsMenuGuide]
      isDescendantOfView:primary_toolbar]);
  EXPECT_TRUE([[layout_guide_center referencedViewUnderName:kTabSwitcherGuide]
      isDescendantOfView:sidebar]);
  EXPECT_TRUE([[layout_guide_center referencedViewUnderName:kShareButtonGuide]
      isDescendantOfView:primary_toolbar]);

  // Unfolding from landscape briefly reports regular width and compact height,
  // where the toolbar has the same buttons as in compact height.
  Unfold();
  EXPECT_TRUE(sidebar.hidden);
  EXPECT_NSEQ(visible_primary_buttons, VisibleViews(primary_buttons));
  EXPECT_TRUE([[layout_guide_center referencedViewUnderName:kToolsMenuGuide]
      isDescendantOfView:primary_toolbar]);
}

// Tests that the vertical sidebar, when first shown while the omnibox popup is
// open (e.g. the device folds with the omnibox focused), is hidden from
// accessibility like the toolbars until the popup closes.
TEST_F(BrowserViewControllerVerticalSidebarTest,
       VerticalSidebarHiddenFromAccessibilityUnderOmniboxPopup) {
  SetVerticalBarColumnFrame(CGRectNull);
  bvc_.visibilityState = BrowserViewVisibilityState::kCoveredByOmniboxPopup;

  SetVerticalBarColumnFrame(kRightVerticalBarColumnFrame);
  UIView* sidebar =
      chrome_test_util::FindViewById(bvc_.view, kVerticalSidebarIdentifier);
  ASSERT_NE(sidebar, nil);
  EXPECT_TRUE(sidebar.accessibilityElementsHidden);

  bvc_.visibilityState = BrowserViewVisibilityState::kVisible;
  EXPECT_FALSE(sidebar.accessibilityElementsHidden);
}

// Tests that the vertical sidebar is hidden from accessibility whenever the
// browser view is covered, e.g. by the composebox without the omnibox popup, or
// by voice search.
TEST_F(BrowserViewControllerVerticalSidebarTest,
       VerticalSidebarHiddenFromAccessibilityWhileCovered) {
  SetVerticalBarColumnFrame(kRightVerticalBarColumnFrame);
  UIView* sidebar =
      chrome_test_util::FindViewById(bvc_.view, kVerticalSidebarIdentifier);
  ASSERT_NE(sidebar, nil);
  EXPECT_FALSE(sidebar.accessibilityElementsHidden);

  bvc_.visibilityState = BrowserViewVisibilityState::kCoveredByOmniboxPopup;
  EXPECT_TRUE(sidebar.accessibilityElementsHidden);

  bvc_.visibilityState = BrowserViewVisibilityState::kVisible;
  EXPECT_FALSE(sidebar.accessibilityElementsHidden);

  bvc_.visibilityState = BrowserViewVisibilityState::kCoveredByVoiceSearch;
  EXPECT_TRUE(sidebar.accessibilityElementsHidden);
}

// Tests that with no App Bar (e.g. on iPhone Duo), a shown bottom toolbar caps
// its bottom safe area inset to `kHomeIndicatorBottomInset` for both obscured
// insets and its height constraint, across size classes, and does not exceed a
// smaller (e.g. zero) safe area inset.
TEST_F(BrowserViewControllerTest,
       BottomToolbarAtScreenBottomCapsBottomSafeArea) {
  static constexpr CGFloat kCollapsedToolbarHeight = 40.0;
  id toolbar_coordinator_mock = OCMPartialMock(toolbar_coordinator_);
  OCMStub([toolbar_coordinator_mock expandedSecondaryToolbarHeight])
      .andReturn(kExpandedToolbarHeight);
  OCMStub([toolbar_coordinator_mock collapsedSecondaryToolbarHeight])
      .andReturn(kCollapsedToolbarHeight);
  [scene_state_.layoutState
      setAppBarPosition:AppBarPosition::kNone
                passKey:layout_state::LayoutStateTestPassKeyFactory::
                            CreateSceneKey()];
  NSLayoutConstraint* height_constraint = SecondaryToolbarHeightConstraint();
  ASSERT_TRUE(height_constraint);
  id<FullscreenUIElement> fullscreen_element =
      static_cast<id<FullscreenUIElement>>(bvc_);
  FullscreenBrowserAgent* fullscreen_agent =
      FullscreenBrowserAgent::FromBrowser(browser_.get());
  ASSERT_TRUE(fullscreen_agent);

  const struct {
    CGFloat safe_area_bottom;
    CGFloat expected_inset;
  } kCases[] = {
      {kSafeAreaBottom, kHomeIndicatorBottomInset},
      // Non-zero top inset keeps the BVC on `fakeSafeArea` rather than falling
      // back to `self.view.safeAreaInsets`.
      {0.0, 0.0},
  };

  for (const auto& test_case : kCases) {
    safe_area_provider_.fakeSafeArea =
        UIEdgeInsetsMake(kSafeAreaTop, 0.0, test_case.safe_area_bottom, 0.0);
    for (UIUserInterfaceSizeClass size_class :
         {UIUserInterfaceSizeClassRegular, UIUserInterfaceSizeClassCompact}) {
      SCOPED_TRACE(testing::Message()
                   << "safe_area_bottom=" << test_case.safe_area_bottom
                   << " size_class=" << size_class);
      bvc_.traitOverrides.horizontalSizeClass = size_class;
      [bvc_ updateTraitsIfNeeded];
      fullscreen_agent->InvalidateInsetRange();

      const CGFloat expected_expanded =
          kExpandedToolbarHeight + test_case.expected_inset;
      const CGFloat expected_collapsed =
          kCollapsedToolbarHeight + test_case.expected_inset;
      EXPECT_EQ(fullscreen_agent->max_insets().bottom, expected_expanded);
      EXPECT_EQ(fullscreen_agent->min_insets().bottom, expected_collapsed);

      [fullscreen_element updateForFullscreenProgress:1.0];
      EXPECT_EQ(height_constraint.constant, expected_expanded);
      [fullscreen_element updateForFullscreenProgress:0.0];
      EXPECT_EQ(height_constraint.constant, expected_collapsed);
    }
  }

  [toolbar_coordinator_mock stopMocking];
}

// Tests that `BrowserViewController` reports the bottom safe area inset to
// `FullscreenBrowserAgent` and includes it in the collapsed secondary toolbar
// height constraint in portrait (`AppBarPosition::kBottom`), collapses both to
// `0.0` when `collapsedSecondaryToolbarHeight` is `0.0`, and omits the bottom
// safe area inset in landscape (`AppBarPosition::kLeft`).
TEST_F(BrowserViewControllerTest, TestGetSafeAreaInsetsInPortrait) {
  static constexpr CGFloat kCollapsedToolbarHeight = 25.0;

  safe_area_provider_.fakeSafeArea =
      UIEdgeInsetsMake(kSafeAreaTop, 0.0, kSafeAreaBottom, 0.0);

  id toolbar_coordinator_mock = OCMPartialMock(toolbar_coordinator_);
  OCMStub([toolbar_coordinator_mock expandedSecondaryToolbarHeight])
      .andReturn(kExpandedToolbarHeight);
  __block CGFloat stubbed_collapsed_height = kCollapsedToolbarHeight;
  OCMStub([toolbar_coordinator_mock collapsedSecondaryToolbarHeight])
      .andDo(^(NSInvocation* invocation) {
        [invocation setReturnValue:&stubbed_collapsed_height];
      });

  NSLayoutConstraint* height_constraint = SecondaryToolbarHeightConstraint();
  ASSERT_TRUE(height_constraint);

  id<FullscreenUIElement> fullscreen_element =
      static_cast<id<FullscreenUIElement>>(bvc_);

  FullscreenBrowserAgent* fullscreen_agent =
      FullscreenBrowserAgent::FromBrowser(browser_.get());
  ASSERT_TRUE(fullscreen_agent);

  // Portrait (`AppBarPosition::kBottom`) with non-zero collapsed toolbar height
  // reports `kSafeAreaBottom` from `BrowserViewController` plus the toolbar's
  // own height range from `MainToolbarCoordinator`, and includes
  // `kSafeAreaBottom` in the collapsed secondary toolbar height constraint.
  [scene_state_.layoutState
      setAppBarPosition:AppBarPosition::kBottom
                passKey:layout_state::LayoutStateTestPassKeyFactory::
                            CreateSceneKey()];
  fullscreen_agent->InvalidateInsetRange();
  EXPECT_EQ(fullscreen_agent->min_insets().bottom,
            kSafeAreaBottom + kCollapsedToolbarHeight);
  EXPECT_EQ(fullscreen_agent->max_insets().bottom,
            kSafeAreaBottom + kExpandedToolbarHeight);
  [fullscreen_element updateForFullscreenProgress:0.0];
  EXPECT_EQ(height_constraint.constant,
            kSafeAreaBottom + kCollapsedToolbarHeight);

  // Portrait (`AppBarPosition::kBottom`) with a toolbar that collapses to `0.0`
  // collapses `min` and the height constraint to `0.0` while keeping `max` at
  // `kSafeAreaBottom + kExpandedToolbarHeight`.
  stubbed_collapsed_height = 0.0;
  fullscreen_agent->InvalidateInsetRange();
  EXPECT_EQ(fullscreen_agent->min_insets().bottom, 0.0);
  EXPECT_EQ(fullscreen_agent->max_insets().bottom,
            kSafeAreaBottom + kExpandedToolbarHeight);
  [fullscreen_element updateForFullscreenProgress:0.0];
  EXPECT_EQ(height_constraint.constant, 0.0);

  // Landscape (`AppBarPosition::kLeft`) omits `BrowserViewController`'s bottom
  // safe area inset from both `FullscreenBrowserAgent` and the secondary
  // toolbar height constraint.
  stubbed_collapsed_height = kCollapsedToolbarHeight;
  [scene_state_.layoutState
      setAppBarPosition:AppBarPosition::kLeft
                passKey:layout_state::LayoutStateTestPassKeyFactory::
                            CreateSceneKey()];
  fullscreen_agent->InvalidateInsetRange();
  EXPECT_EQ(fullscreen_agent->min_insets().bottom, kCollapsedToolbarHeight);
  EXPECT_EQ(fullscreen_agent->max_insets().bottom, kExpandedToolbarHeight);
  [fullscreen_element updateForFullscreenProgress:0.0];
  EXPECT_EQ(height_constraint.constant, kCollapsedToolbarHeight);

  [toolbar_coordinator_mock stopMocking];
}

// Tests that changing `appBarPosition` on `SceneLayoutState` invalidates
// `FullscreenBrowserAgent` insets without requiring a separate invalidation
// call.
TEST_F(BrowserViewControllerTest,
       AppBarPositionChangeInvalidatesFullscreenInsets) {
  safe_area_provider_.fakeSafeArea =
      UIEdgeInsetsMake(kSafeAreaTop, 0.0, kSafeAreaBottom, 0.0);

  FullscreenBrowserAgent* fullscreen_agent =
      FullscreenBrowserAgent::FromBrowser(browser_.get());
  ASSERT_TRUE(fullscreen_agent);

  SceneLayoutState* layout_state = scene_state_.layoutState;
  [layout_state setAppBarPosition:AppBarPosition::kBottom
                          passKey:layout_state::LayoutStateTestPassKeyFactory::
                                      CreateSceneKey()];
  EXPECT_EQ(fullscreen_agent->max_insets().bottom, kSafeAreaBottom);
  EXPECT_EQ(fullscreen_agent->insets().bottom, kSafeAreaBottom);

  [layout_state setAppBarPosition:AppBarPosition::kRight
                          passKey:layout_state::LayoutStateTestPassKeyFactory::
                                      CreateSceneKey()];
  EXPECT_EQ(fullscreen_agent->max_insets().bottom, 0.0);
  EXPECT_EQ(fullscreen_agent->insets().bottom, 0.0);

  [layout_state setAppBarPosition:AppBarPosition::kBottom
                          passKey:layout_state::LayoutStateTestPassKeyFactory::
                                      CreateSceneKey()];
  EXPECT_EQ(fullscreen_agent->max_insets().bottom, kSafeAreaBottom);
  EXPECT_EQ(fullscreen_agent->insets().bottom, kSafeAreaBottom);
}

// Tests that detaching the secondary toolbar from the keyboard restores the
// collapsed or expanded height for the current fullscreen progress.
TEST_F(BrowserViewControllerTest,
       KeyboardDetachRestoresHeightForFullscreenProgress) {
  if (ui::GetDeviceFormFactor() == ui::DEVICE_FORM_FACTOR_TABLET) {
    GTEST_SKIP() << "Keyboard toolbar avoidance is not supported on iPad.";
  }

  static constexpr CGFloat kCollapsedToolbarHeight = 25.0;
  static constexpr CGFloat kKeyboardHeight = 300.0;

  safe_area_provider_.fakeSafeArea =
      UIEdgeInsetsMake(0.0, 0.0, kSafeAreaBottom, 0.0);

  // The BVC lays out the bottom toolbar against the App Bar, which the scene
  // owns, so a stand-in view takes its guide.
  UIView* app_bar = [[UIView alloc] init];
  [bvc_.view addSubview:app_bar];
  [LayoutGuideCenterForBrowser(browser_.get()) referenceView:app_bar
                                                   underName:kAppBarGuide];

  id toolbar_coordinator_mock = OCMPartialMock(toolbar_coordinator_);
  OCMStub([toolbar_coordinator_mock expandedSecondaryToolbarHeight])
      .andReturn(kExpandedToolbarHeight);
  OCMStub([toolbar_coordinator_mock collapsedSecondaryToolbarHeight])
      .andReturn(kCollapsedToolbarHeight);

  [scene_state_.layoutState
      setAppBarPosition:AppBarPosition::kBottom
                passKey:layout_state::LayoutStateTestPassKeyFactory::
                            CreateSceneKey()];
  // Lays the view out before the cases. Otherwise the first layout pass runs
  // inside `-adjustSecondaryToolbarForKeyboardHeight:`, and on iPhone Duo
  // folded, the vertical sidebar's insets invalidate the fullscreen insets
  // there, which resets the footer progress set by the case.
  [bvc_.view layoutIfNeeded];
  NSLayoutConstraint* height_constraint = SecondaryToolbarHeightConstraint();
  ASSERT_TRUE(height_constraint);

  id<FullscreenUIElement> fullscreen_element =
      static_cast<id<FullscreenUIElement>>(bvc_);
  const struct {
    CGFloat progress;
    CGFloat expected_height;
  } kCases[] = {
      {0.0, kSafeAreaBottom + kCollapsedToolbarHeight},
      // Expanded above the bottom App Bar, the App Bar owns `kSafeAreaBottom`.
      {1.0, kExpandedToolbarHeight},
  };

  for (const auto& test_case : kCases) {
    SCOPED_TRACE(testing::Message() << "progress=" << test_case.progress);
    [fullscreen_element updateForFullscreenProgress:test_case.progress];

    [bvc_ adjustSecondaryToolbarForKeyboardHeight:kKeyboardHeight
                                      isCollapsed:YES
                                         duration:0.0
                                            curve:UIViewAnimationCurveLinear];
    EXPECT_EQ(height_constraint.constant, kKeyboardHeight);

    [bvc_ adjustSecondaryToolbarForKeyboardHeight:0.0
                                      isCollapsed:NO
                                         duration:0.0
                                            curve:UIViewAnimationCurveLinear];
    EXPECT_EQ(height_constraint.constant, test_case.expected_height);
  }

  [toolbar_coordinator_mock stopMocking];
}

// Tests that while the tab strip shares the status band (iPhone Duo unfolded),
// the BVC doesn't report the top safe area inset to fullscreen, as its
// container reports the measured band instead.
TEST_F(BrowserViewControllerTest, StatusBandSkipsTopSafeAreaInset) {
  // Top safe area inset of the iPhone Duo inner display, the bottom of the
  // status band.
  static constexpr CGFloat kStatusBandSafeAreaTop = 82.0;
  safe_area_provider_.fakeSafeArea =
      UIEdgeInsetsMake(kStatusBandSafeAreaTop, 0, 0, 0);
  FullscreenBrowserAgent* fullscreen_agent =
      FullscreenBrowserAgent::FromBrowser(browser_.get());
  ASSERT_TRUE(fullscreen_agent);
  fullscreen_agent->InvalidateInsetRange();
  const CGFloat max_top = fullscreen_agent->max_insets().top;
  ASSERT_GE(max_top, kStatusBandSafeAreaTop);

  // The browser layout updates the inset range after changing
  // `statusBandActive`.
  BrowserLayoutState* browser_layout_state = browser_->GetBrowserLayoutState();
  [browser_layout_state
      setStatusBandActive:YES
                  passKey:layout_state::LayoutStateTestPassKeyFactory::
                              CreateBrowserKey()];
  fullscreen_agent->InvalidateInsetRange();
  EXPECT_EQ(fullscreen_agent->max_insets().top,
            max_top - kStatusBandSafeAreaTop);

  [browser_layout_state
      setStatusBandActive:NO
                  passKey:layout_state::LayoutStateTestPassKeyFactory::
                              CreateBrowserKey()];
  fullscreen_agent->InvalidateInsetRange();
  EXPECT_EQ(fullscreen_agent->max_insets().top, max_top);
}

// Tests that on iPhone Duo, a change of the top safe area inset after the
// layout settled (the status bar showing again after folding in fullscreen)
// updates the fullscreen insets.
TEST_F(BrowserViewControllerTest,
       TopSafeAreaChangeUpdatesFullscreenInsetsOnDuo) {
  ScopedDuoVerticalBarSupportedForTesting duo_supported;
  FullscreenBrowserAgent* fullscreen_agent =
      FullscreenBrowserAgent::FromBrowser(browser_.get());
  ASSERT_TRUE(fullscreen_agent);
  // A non-zero bottom inset keeps the BVC on the fake safe area.
  safe_area_provider_.fakeSafeArea = UIEdgeInsetsMake(0, 0, kSafeAreaBottom, 0);
  fullscreen_agent->InvalidateInsetRange();
  const CGFloat max_top = fullscreen_agent->max_insets().top;

  safe_area_provider_.fakeSafeArea =
      UIEdgeInsetsMake(kSafeAreaTop, 0, kSafeAreaBottom, 0);
  [bvc_ viewSafeAreaInsetsDidChange];
  EXPECT_EQ(fullscreen_agent->max_insets().top, max_top + kSafeAreaTop);
}

// Tests that requiring Incognito authentication resigns first responder, blocks
// `BrowserViewController` and the active WebView from becoming first responder
// or exposing key commands while locked, and restores first responder upon
// unlock.
TEST_F(BrowserViewControllerTest,
       IncognitoReauthBlocksAndRestoresFirstResponder) {
  ASSERT_TRUE([bvc_ becomeFirstResponder]);
  ASSERT_TRUE(bvc_.isFirstResponder);

  id mock_web_view_proxy = OCMPartialMock(ActiveWebState()->GetWebViewProxy());

  // Locking resigns `BVC` first responder and blocks WebView/`BVC` first
  // responder and key commands.
  [bvc_ setItemsRequireAuthentication:YES];
  EXPECT_FALSE(bvc_.isFirstResponder);
  EXPECT_FALSE(bvc_.canBecomeFirstResponder);
  EXPECT_EQ(GetFirstResponderInWindowScene(window_.windowScene), nil);

  // Locking also resigns a child view first responder in the same window.
  UITextField* text_field = [[UITextField alloc] init];
  [bvc_.view addSubview:text_field];
  ASSERT_TRUE([text_field becomeFirstResponder]);
  ASSERT_EQ(GetFirstResponderInWindowScene(window_.windowScene), text_field);
  [bvc_ setItemsRequireAuthentication:YES];
  EXPECT_FALSE(text_field.isFirstResponder);
  EXPECT_EQ(GetFirstResponderInWindowScene(window_.windowScene), nil);
  [text_field removeFromSuperview];

  // Locking also resigns a child view controller first responder under `BVC`.
  TestFirstResponderViewController* child_vc =
      [[TestFirstResponderViewController alloc] init];
  [bvc_ addChildViewController:child_vc];
  [bvc_.view addSubview:child_vc.view];
  [child_vc didMoveToParentViewController:bvc_];
  ASSERT_TRUE([child_vc becomeFirstResponder]);
  ASSERT_TRUE(child_vc.isFirstResponder);
  [bvc_ setItemsRequireAuthentication:YES];
  EXPECT_FALSE(child_vc.isFirstResponder);
  [child_vc willMoveToParentViewController:nil];
  [child_vc.view removeFromSuperview];
  [child_vc removeFromParentViewController];

  // Check that the WebView isn't asked to become first responder when the view
  // appears or when a page finishes loading while locked.
  OCMReject([mock_web_view_proxy becomeFirstResponder]);
  [bvc_ viewDidAppear:NO];
  EXPECT_NE(bvc_.nextResponder, key_commands_provider_);
  [static_cast<id<CRWWebStateObserver>>(tab_events_mediator_)
                    webState:ActiveWebState()
      didLoadPageWithSuccess:YES];
  EXPECT_OCMOCK_VERIFY(mock_web_view_proxy);
  [mock_web_view_proxy stopMocking];

  // Unlocking while visible with a non-NTP active tab restores WebView first
  // responder.
  ASSERT_EQ(GetFirstResponderInWindowScene(window_.windowScene), nil);
  id mock_web_view_proxy_for_unlock =
      OCMPartialMock(ActiveWebState()->GetWebViewProxy());
  OCMExpect([mock_web_view_proxy_for_unlock becomeFirstResponder])
      .andReturn(YES);
  [bvc_ setItemsRequireAuthentication:NO];
  EXPECT_TRUE(bvc_.canBecomeFirstResponder);
  EXPECT_EQ(bvc_.nextResponder, key_commands_provider_);
  EXPECT_OCMOCK_VERIFY(mock_web_view_proxy_for_unlock);
  [mock_web_view_proxy_for_unlock stopMocking];

  // Once unlocked, the WebView is asked to become first responder again when a
  // page finishes loading.
  ASSERT_EQ(GetFirstResponderInWindowScene(window_.windowScene), nil);
  id mock_web_view_proxy_for_page_load =
      OCMPartialMock(ActiveWebState()->GetWebViewProxy());
  OCMExpect([mock_web_view_proxy_for_page_load becomeFirstResponder])
      .andReturn(YES);
  [static_cast<id<CRWWebStateObserver>>(tab_events_mediator_)
                    webState:ActiveWebState()
      didLoadPageWithSuccess:YES];
  EXPECT_OCMOCK_VERIFY(mock_web_view_proxy_for_page_load);
  [mock_web_view_proxy_for_page_load stopMocking];

  // If the non-NTP WebView declines first responder on unlock, `BVC` becomes
  // first responder as a fallback.
  [bvc_ setItemsRequireAuthentication:YES];
  ASSERT_FALSE(bvc_.isFirstResponder);
  ASSERT_EQ(GetFirstResponderInWindowScene(window_.windowScene), nil);
  id mock_declining_web_view_proxy =
      OCMPartialMock(ActiveWebState()->GetWebViewProxy());
  OCMExpect([mock_declining_web_view_proxy becomeFirstResponder]).andReturn(NO);
  [bvc_ setItemsRequireAuthentication:NO];
  EXPECT_TRUE(bvc_.isFirstResponder);
  EXPECT_OCMOCK_VERIFY(mock_declining_web_view_proxy);
  [mock_declining_web_view_proxy stopMocking];

  // Repeated `NO -> NO` calls do not steal first responder.
  [bvc_ resignFirstResponder];
  ASSERT_FALSE(bvc_.isFirstResponder);
  [bvc_ setItemsRequireAuthentication:NO];
  EXPECT_FALSE(bvc_.isFirstResponder);

  // Unlocking while visible on an NTP falls back to making `BVC` first
  // responder.
  LoadNTP(ActiveWebState());
  [bvc_ setItemsRequireAuthentication:YES];
  EXPECT_FALSE(bvc_.canBecomeFirstResponder);
  ASSERT_FALSE(bvc_.isFirstResponder);
  ASSERT_EQ(GetFirstResponderInWindowScene(window_.windowScene), nil);
  [bvc_ setItemsRequireAuthentication:NO];
  EXPECT_TRUE(bvc_.canBecomeFirstResponder);
  EXPECT_TRUE(bvc_.isFirstResponder);
  EXPECT_EQ(bvc_.nextResponder, key_commands_provider_);
}

namespace {

// Observer that injects fixed obscured insets into `FullscreenBrowserAgent`
// during inset invalidation.
class FixedInsetsFullscreenObserver : public FullscreenBrowserAgentObserver {
 public:
  FixedInsetsFullscreenObserver(CGFloat top, CGFloat bottom)
      : top_(top), bottom_(bottom) {}

  void WillUpdateObscuredInsetRange(FullscreenBrowserAgent* agent) override {
    agent->AddObscuredInsetRange(UIRectEdgeTop, 0.0, top_);
    agent->AddObscuredInsetRange(UIRectEdgeBottom, 0.0, bottom_);
  }

  void WillUpdateState(FullscreenBrowserAgent* agent) override {
    agent->AddObscuredInset(UIRectEdgeTop, top_);
    agent->AddObscuredInset(UIRectEdgeBottom, bottom_);
  }

 private:
  CGFloat top_;
  CGFloat bottom_;
};

}  // namespace

// Verifies that switching tabs on compact screens sizes `SwipeView` margins
// from `FullscreenBrowserAgent::insets()` for web pages and the safe-area top
// inset for regular NTPs, rather than passing 0.
TEST_F(BrowserViewControllerTest, SwitchToTabUsesFullscreenInsetsForSwipeView) {
  if (CanShowTabStrip(bvc_)) {
    return;
  }

  constexpr CGFloat kTopInset = 88.0;
  constexpr CGFloat kBottomInset = 54.0;
  constexpr CGFloat kTestSafeAreaTop = 47.0;

  FullscreenBrowserAgent* fullscreen_agent =
      FullscreenBrowserAgent::FromBrowser(browser_.get());
  FixedInsetsFullscreenObserver observer(kTopInset, kBottomInset);
  base::ScopedObservation<FullscreenBrowserAgent,
                          FullscreenBrowserAgentObserver>
      scoped_observation(&observer);
  scoped_observation.Observe(fullscreen_agent);
  fullscreen_agent->InvalidateInsetRange();

  UIView* root_view = bvc_.view;
  web::WebState* web_state = ActiveWebState();
  [bvc_ switchToTabWithWebState:web_state
              animationPosition:SwitchToTabAnimationPositionAfter
                topToolbarImage:nil
             bottomToolbarImage:nil];

  SwipeView* swipe_view =
      chrome_test_util::FindViewByClass<SwipeView>(root_view);
  ASSERT_TRUE(swipe_view);
  EXPECT_EQ(swipe_view.topMargin, fullscreen_agent->insets().top);
  EXPECT_EQ(swipe_view.bottomMargin, fullscreen_agent->insets().bottom);

  // Clean up the animation view before testing the NTP case.
  UIView* animation_view =
      chrome_test_util::FindViewByClass<SwitchToTabAnimationView>(root_view);
  [animation_view removeFromSuperview];

  safe_area_provider_.fakeSafeArea =
      UIEdgeInsetsMake(kTestSafeAreaTop, 0, 0, 0);
  LoadNTP(web_state);
  [bvc_ switchToTabWithWebState:web_state
              animationPosition:SwitchToTabAnimationPositionAfter
                topToolbarImage:nil
             bottomToolbarImage:nil];

  SwipeView* ntp_swipe_view =
      chrome_test_util::FindViewByClass<SwipeView>(root_view);
  ASSERT_TRUE(ntp_swipe_view);
  EXPECT_EQ(ntp_swipe_view.topMargin, kTestSafeAreaTop);
  EXPECT_EQ(ntp_swipe_view.bottomMargin, 0.0);
}
