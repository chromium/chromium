// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/test/earl_grey/chrome_coordinator_app_interface.h"

#import <Foundation/Foundation.h>
#import <UIKit/UIKit.h>

#import <utility>

#import "base/check.h"
#import "components/language/ios/browser/ios_language_detection_tab_helper.h"
#import "components/prefs/pref_service.h"
#import "ios/chrome/browser/autocomplete/model/autocomplete_browser_agent.h"
#import "ios/chrome/browser/bookmarks/ui_bundled/home/bookmarks_coordinator.h"
#import "ios/chrome/browser/browser_view/model/browser_view_visibility_notifier_browser_agent.h"
#import "ios/chrome/browser/composebox/eg_tests/inttest/composebox_inttest_coordinator.h"
#import "ios/chrome/browser/discover_feed/model/discover_feed_visibility_browser_agent.h"
#import "ios/chrome/browser/fullscreen/model/fullscreen_browser_agent.h"
#import "ios/chrome/browser/history/ui_bundled/history_coordinator_factory.h"
#import "ios/chrome/browser/history/ui_bundled/stub_history_coordinator_delegate.h"
#import "ios/chrome/browser/main/model/browser_impl.h"
#import "ios/chrome/browser/ntp/coordinator/new_tab_page_component_factory.h"
#import "ios/chrome/browser/ntp/coordinator/new_tab_page_coordinator.h"
#import "ios/chrome/browser/ntp/model/new_tab_page_tab_helper.h"
#import "ios/chrome/browser/omnibox/eg_tests/inttest/omnibox_inttest_coordinator.h"
#import "ios/chrome/browser/overlays/model/public/overlay_request_queue.h"
#import "ios/chrome/browser/passwords/password_suggestion/coordinator/password_suggestion_coordinator.h"
#import "ios/chrome/browser/popup_menu/coordinator/popup_menu_coordinator.h"
#import "ios/chrome/browser/qr_scanner/coordinator/qr_scanner_legacy_coordinator.h"
#import "ios/chrome/browser/reading_list/ui_bundled/reading_list_coordinator.h"
#import "ios/chrome/browser/settings/ui_bundled/privacy/privacy_safe_browsing_coordinator.h"
#import "ios/chrome/browser/settings/ui_bundled/settings_navigation_controller.h"
#import "ios/chrome/browser/shared/coordinator/chrome_coordinator/chrome_coordinator.h"
#import "ios/chrome/browser/shared/coordinator/layout_guide/layout_guide_scene_agent.h"
#import "ios/chrome/browser/shared/coordinator/layout_guide/layout_guide_util.h"
#import "ios/chrome/browser/shared/coordinator/scene/scene_state.h"
#import "ios/chrome/browser/shared/model/browser/browser_provider_interface.h"
#import "ios/chrome/browser/shared/model/browser/test/test_browser.h"
#import "ios/chrome/browser/shared/model/profile/profile_ios.h"
#import "ios/chrome/browser/shared/model/url/chrome_url_constants.h"
#import "ios/chrome/browser/shared/model/web_state_list/web_state_list.h"
#import "ios/chrome/browser/shared/model/web_state_list/web_state_opener.h"
#import "ios/chrome/browser/shared/public/commands/command_dispatcher.h"
#import "ios/chrome/browser/shared/ui/util/layout_guide_names.h"
#import "ios/chrome/browser/shared/ui/util/util_swift.h"
#import "ios/chrome/browser/snackbar/ui_bundled/snackbar_coordinator.h"
#import "ios/chrome/browser/snackbar/ui_bundled/stub_snackbar_coordinator_delegate.h"
#import "ios/chrome/browser/start_surface/ui_bundled/start_surface_recent_tab_browser_agent.h"
#import "ios/chrome/browser/tips_notifications/coordinator/enhanced_safe_browsing_promo_coordinator.h"
#import "ios/chrome/browser/tips_notifications/coordinator/lens_promo_coordinator.h"
#import "ios/chrome/browser/tips_notifications/coordinator/search_what_you_see_promo_coordinator.h"
#import "ios/chrome/browser/toolbar/ui/toolbar_constants.h"
#import "ios/chrome/browser/url_loading/model/fake_url_loading_browser_agent.h"
#import "ios/chrome/browser/url_loading/model/url_loading_browser_agent.h"
#import "ios/chrome/browser/url_loading/model/url_loading_notifier_browser_agent.h"
#import "ios/chrome/browser/url_loading/model/url_loading_params.h"
#import "ios/chrome/common/ui/util/constraints_ui_util.h"
#import "ios/chrome/test/app/chrome_test_util.h"
#import "ios/chrome/test/earl_grey/chrome_earl_grey_app_interface.h"
#import "ios/chrome/test/earl_grey/recording_command_dispatcher.h"
#import "ios/web/public/test/fakes/fake_web_state.h"
#import "ios/web/public/web_state.h"
#import "net/base/apple/url_conversions.h"
#import "third_party/ocmock/OCMock/OCMock.h"

#pragma mark - IsolatedCoordinatorSceneState

// A `SceneState` subclass for isolated coordinator tests that supplies a
// custom `BrowserProviderInterface` without modifying the active scene.
@interface IsolatedCoordinatorSceneState : SceneState

// Initializes a scene state that returns `browserProviderInterface` from
// `-browserProviderInterface`.
- (instancetype)initWithBrowserProviderInterface:
    (id<BrowserProviderInterface>)browserProviderInterface
    NS_DESIGNATED_INITIALIZER;

- (instancetype)init NS_UNAVAILABLE;

@end

@implementation IsolatedCoordinatorSceneState {
  // Weak reference to the provider interface supplied by this scene state.
  __weak id<BrowserProviderInterface> _browserProviderInterface;
}

- (instancetype)initWithBrowserProviderInterface:
    (id<BrowserProviderInterface>)browserProviderInterface {
  self = [super init];
  if (self) {
    _browserProviderInterface = browserProviderInterface;
  }
  return self;
}

#pragma mark - SceneState

- (id<BrowserProviderInterface>)browserProviderInterface {
  return _browserProviderInterface;
}

@end

#pragma mark - ChromeCoordinatorAppInterfaceHelper

// An object that owns an instance of a ChromeCoordinator, and all the related
// dependencies (Browser, CommandDispatcher, etc).
@interface ChromeCoordinatorAppInterfaceHelper
    : NSObject <BrowserProviderInterface>

@property(class, readonly) ChromeCoordinatorAppInterfaceHelper* sharedInstance;

@property(nonatomic, strong) ChromeCoordinator* coordinator;
@property(nonatomic, readonly) Browser* browser;
@property(nonatomic, readonly) RecordingCommandDispatcher* dispatcher;
@property(nonatomic, readonly) UIViewController* rootViewController;

// Can be used to store a reference to a mock object or delegate that may be
// needed to test some coordinators.
@property(nonatomic, strong) id mockObject;

// Returns the shared instance, which holds references to the root view
// controller, browser, and the coordinator.
+ (instancetype)sharedInstance;

// Instantiates a "real" `BrowserImpl`, rather than a `TestBrowser`.
- (void)useNonTestBrowser;

// Instantiates a TestBrowser.
- (void)useTestBrowser;

// Dismisses the root view controller, stops the coordinator, and clears the
// browser.
- (void)resetWithCompletion:(ProceduralBlock)completion;

@end

@implementation ChromeCoordinatorAppInterfaceHelper {
  // Isolated scene state for `_browser`. Must outlive `_browser` because
  // `Browser` holds its `SceneState` weakly.
  SceneState* _sceneState;
  std::unique_ptr<Browser> _browser;
  UIViewController* _rootViewController;
}

- (instancetype)init {
  self = [super init];
  return self;
}

+ (instancetype)sharedInstance {
  static ChromeCoordinatorAppInterfaceHelper* instance;
  static dispatch_once_t onceToken;
  dispatch_once(&onceToken, ^{
    instance = [[ChromeCoordinatorAppInterfaceHelper alloc] init];
    [instance resetWithCompletion:nil];
  });
  return instance;
}

- (void)resetWithCompletion:(ProceduralBlock)completion {
  [_rootViewController.presentingViewController
      dismissViewControllerAnimated:NO
                         completion:^{
                           if (completion) {
                             completion();
                           }
                         }];
  _rootViewController = nil;
  _mockObject = nil;
  // Reset `_browser` before clearing `_sceneState` (weak `SceneState` ref).
  _browser.reset();
  _sceneState = nil;
  _dispatcher = [[RecordingCommandDispatcher alloc] init];
}

- (Browser*)browser {
  if (!_browser) {
    // Use a `TestBrowser` by default.
    [self useTestBrowser];
  }
  return _browser.get();
}

- (UIViewController*)rootViewController {
  if (_rootViewController) {
    return _rootViewController;
  }
  [[ChromeEarlGreyAppInterface keyWindow]
      setOverrideUserInterfaceStyle:UIUserInterfaceStyleUnspecified];
  _rootViewController = [[UIViewController alloc] init];
  _rootViewController.modalPresentationStyle = UIModalPresentationFullScreen;
  _rootViewController.view.backgroundColor = [UIColor whiteColor];
  [[ChromeEarlGreyAppInterface keyWindow].rootViewController
      presentViewController:_rootViewController
                   animated:NO
                 completion:nil];
  return _rootViewController;
}

- (void)useNonTestBrowser {
  [self resetBrowserAndCreateSceneState];
  _browser = std::make_unique<BrowserImpl>(
      chrome_test_util::GetOriginalProfile(), _sceneState, _dispatcher,
      /*active_browser=*/nullptr,
      BrowserImpl::InsertionPolicy::kAttachTabHelpers,
      BrowserImpl::ActivationPolicy::kForceRealization,
      BrowserImpl::Type::kRegular);
  UrlLoadingBrowserAgent::RemoveFromBrowser(_browser.get());
  FakeUrlLoadingBrowserAgent::InjectForBrowser(_browser.get());

  [self insertInitialWebstate];
  chrome_test_util::SetMainBrowserOverride(self.browser);
}

- (void)useTestBrowser {
  [self resetBrowserAndCreateSceneState];

  std::unique_ptr<TestBrowser> testBrowser = std::make_unique<TestBrowser>(
      chrome_test_util::GetOriginalProfile(), _sceneState);
  testBrowser->SetCommandDispatcher(_dispatcher);
  _browser = std::move(testBrowser);
  UrlLoadingNotifierBrowserAgent::CreateForBrowser(_browser.get());
  FakeUrlLoadingBrowserAgent::InjectForBrowser(_browser.get());

  [self insertInitialWebstate];
  chrome_test_util::SetMainBrowserOverride(self.browser);
}

- (void)setCoordinator:(ChromeCoordinator*)coordinator {
  // Don't allow setting a coordinator if one is already set. Do allow setting
  // it to nil though.
  CHECK(!_coordinator || !coordinator);
  _coordinator = coordinator;
}

#pragma mark - ChromeCoordinatorAppInterfaceHelper private methods

// Resets any prior browser and creates an isolated `SceneState` from a
// one-time snapshot of the active scene (later transitions do not propagate).
- (void)resetBrowserAndCreateSceneState {
  // Clear the override and destroy `_browser` before replacing `_sceneState`.
  chrome_test_util::SetMainBrowserOverride(nullptr);
  _browser.reset();
  SceneState* activeScene = chrome_test_util::GetForegroundActiveScene();
  IsolatedCoordinatorSceneState* sceneState =
      [[IsolatedCoordinatorSceneState alloc]
          initWithBrowserProviderInterface:self];
  sceneState.window = activeScene.window;
  sceneState.scene = activeScene.scene;
  sceneState.controller = activeScene.controller;
  sceneState.profileState = activeScene.profileState;
  sceneState.activationLevel = activeScene.activationLevel;
  sceneState.multipleScenesAvailable = activeScene.multipleScenesAvailable;
  sceneState.UIEnabled = activeScene.UIEnabled;
  [sceneState addAgent:[[LayoutGuideSceneAgent alloc] init]];
  _sceneState = sceneState;
}

// Inserts a webstate into the browser since many coordinators do not expect
// an empty WebStateList.
- (void)insertInitialWebstate {
  web::WebState::CreateParams params(_browser->GetProfile());
  std::unique_ptr<web::WebState> webState = web::WebState::Create(params);
  _browser->GetWebStateList()->InsertWebState(
      std::move(webState),
      WebStateList::InsertionParams::Automatic().Activate());
}

#pragma mark - BrowserProviderInterface

- (Browser*)currentBrowser {
  return _browser.get();
}

- (Browser*)mainBrowser {
  return _browser.get();
}

- (Browser*)incognitoBrowser {
  return nullptr;
}

- (BOOL)hasIncognitoBrowser {
  return NO;
}

@end

#pragma mark - ChromeCoordinatorAppInterface

@interface ChromeCoordinatorAppInterface ()
@property(class, readonly) ChromeCoordinatorAppInterfaceHelper* helper;
@end

@implementation ChromeCoordinatorAppInterface

+ (BOOL)selectorWasDispatched:(NSString*)selectorString {
  return [self.helper.dispatcher.dispatches containsObject:selectorString];
}

+ (void)dispatchSelector:(NSString*)selectorString {
  SEL selector = NSSelectorFromString(selectorString);
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Warc-performSelector-leaks"
  [self.helper.dispatcher performSelector:selector];
#pragma clang diagnostic pop
}

+ (void)setAction:(ProceduralBlock)block forSelector:(NSString*)selectorString {
  SEL selector = NSSelectorFromString(selectorString);
  [self.helper.dispatcher setAction:block forSelector:selector];
}

+ (void)stopCoordinator {
  [self.helper.coordinator stop];
  self.helper.coordinator = nil;
}

+ (void)resetWithCompletion:(ProceduralBlock)completion {
  chrome_test_util::SetMainBrowserOverride(nullptr);
  [self stopCoordinator];
  [self.helper resetWithCompletion:completion];
}

+ (void)reset {
  [ChromeCoordinatorAppInterface resetWithCompletion:nil];
}

#pragma mark - Properties

+ (CommandDispatcher*)dispatcher {
  return self.helper.dispatcher;
}

+ (ChromeCoordinator*)coordinator {
  return self.helper.coordinator;
}

+ (NSURL*)lastURLLoaded {
  FakeUrlLoadingBrowserAgent* URLLoader =
      FakeUrlLoadingBrowserAgent::FromUrlLoadingBrowserAgent(
          UrlLoadingBrowserAgent::FromBrowser(self.helper.browser));
  return net::NSURLWithGURL(URLLoader->last_params.web_params.url);
}

+ (BOOL)lastURLLoadedInIncognito {
  FakeUrlLoadingBrowserAgent* URLLoader =
      FakeUrlLoadingBrowserAgent::FromUrlLoadingBrowserAgent(
          UrlLoadingBrowserAgent::FromBrowser(self.helper.browser));
  return URLLoader->last_params.in_incognito;
}

+ (void)startBrowser {
  // The browser is lazily initialized. Access the browser to ensure it has
  // been created.
  [self.helper browser];
}

#pragma mark - Methods to start coordinators

+ (void)startBookmarksCoordinator {
  BookmarksCoordinator* coordinator =
      [[BookmarksCoordinator alloc] initWithBrowser:self.helper.browser];
  coordinator.baseViewController = [self rootViewController];
  self.helper.coordinator = coordinator;
  [self.helper.coordinator start];
  [coordinator presentBookmarks];
}

+ (void)startComposeboxCoordinator {
  ComposeboxInttestCoordinator* coordinator =
      [[ComposeboxInttestCoordinator alloc]
          initWithBaseViewController:[self rootViewController]
                             browser:self.helper.browser];
  self.helper.coordinator = coordinator;
  [self.helper.coordinator start];
}

+ (void)startEnhancedSafeBrowsingPromoCoordinator {
  self.helper.coordinator = [[EnhancedSafeBrowsingPromoCoordinator alloc]
      initWithBaseViewController:[self rootViewController]
                         browser:self.helper.browser];
  [self.helper.coordinator start];
}

+ (void)startHistoryCoordinator {
  HistoryCoordinator* coordinator =
      CreateHistoryCoordinator([self rootViewController], self.helper.browser);
  self.helper.mockObject = [[StubHistoryCoordinatorDelegate alloc] init];
  coordinator.delegate = self.helper.mockObject;

  self.helper.coordinator = coordinator;
  [self.helper.coordinator start];
}

+ (void)startLensPromoCoordinator {
  self.helper.coordinator = [[LensPromoCoordinator alloc]
      initWithBaseViewController:[self rootViewController]
                         browser:self.helper.browser];
  [self.helper.coordinator start];
}

+ (void)startNewTabPageCoordinator {
  Browser* browser = self.helper.browser;
  StartSurfaceRecentTabBrowserAgent::CreateForBrowser(browser);
  BrowserViewVisibilityNotifierBrowserAgent::CreateForBrowser(browser);
  DiscoverFeedVisibilityBrowserAgent::CreateForBrowser(browser);
  FullscreenBrowserAgent::CreateForBrowser(browser);

  // Create a dummy view for top omnibox to satisfy LayoutGuideCenter checks
  // in minimal UI tests.
  UIView* dummyOmnibox =
      [[UIView alloc] initWithFrame:CGRectMake(0, 0, 320, 56)];
  [self.helper.rootViewController.view addSubview:dummyOmnibox];
  LayoutGuideCenter* layoutGuideCenter = LayoutGuideCenterForBrowser(browser);
  [layoutGuideCenter referenceView:dummyOmnibox underName:kTopOmniboxGuide];

  // Insert a New Tab Page.
  std::unique_ptr<web::FakeWebState> webState =
      std::make_unique<web::FakeWebState>();
  webState->SetBrowserState((web::BrowserState*)(browser->GetProfile()));
  webState->SetVisibleURL(GURL("chrome://newtab"));
  NewTabPageTabHelper::CreateForWebState(webState.get());
  browser->GetWebStateList()->InsertWebState(
      std::move(webState),
      WebStateList::InsertionParams::Automatic().Activate());

  NewTabPageCoordinator* coordinator = [[NewTabPageCoordinator alloc]
       initWithBrowser:browser
      componentFactory:[[NewTabPageComponentFactory alloc] init]];
  coordinator.baseViewController = self.helper.rootViewController;
  self.helper.coordinator = coordinator;
  [self.helper.coordinator start];

  coordinator.viewController.modalPresentationStyle =
      UIModalPresentationFullScreen;
  [self.helper.rootViewController
      presentViewController:coordinator.viewController
                   animated:NO
                 completion:nil];
}

+ (void)startOmniboxCoordinator {
  AutocompleteBrowserAgent::CreateForBrowser(self.helper.browser);
  OmniboxInttestCoordinator* coordinator = [[OmniboxInttestCoordinator alloc]
      initWithBaseViewController:[self rootViewController]
                         browser:self.helper.browser];
  self.helper.coordinator = coordinator;
  [self.helper.coordinator start];
}

+ (void)startPasswordSuggestionCoordinator {
  NSString* testPasswordSuggestion = @"TestSuggestion123!";
  base::WeakPtr<web::WebFrame> nullWebFrame;
  void (^testDecisionHandler)(BOOL) = ^(BOOL accept) {
  };
  BOOL isProactive = YES;

  PasswordSuggestionCoordinator* coordinator =
      [[PasswordSuggestionCoordinator alloc]
          initWithBaseViewController:[self rootViewController]
                             browser:self.helper.browser
                  passwordSuggestion:testPasswordSuggestion
                               frame:nullWebFrame
                     decisionHandler:testDecisionHandler
                           proactive:isProactive];

  self.helper.coordinator = coordinator;
  [self.helper.coordinator start];
}

+ (void)startPopupMenuCoordinator {
  ChromeCoordinatorAppInterfaceHelper* helper = self.helper;
  Browser* browser = helper.browser;
  web::WebState* webState = browser->GetWebStateList()->GetActiveWebState();
  CHECK(webState);
  // `PopupMenuCoordinator` and its mediators expect these `WebState` helpers.
  PrefService* prefs = browser->GetProfile()->GetPrefs();
  language::IOSLanguageDetectionTabHelper::CreateForWebState(
      webState, /*url_language_histogram=*/nullptr,
      /*language_detection_model=*/nullptr, prefs);
  OverlayRequestQueue::CreateForWebState(webState);

  UIViewController* rootViewController = helper.rootViewController;
  LayoutGuideCenter* layoutGuideCenter = LayoutGuideCenterForBrowser(browser);
  if (![layoutGuideCenter referencedViewUnderName:kToolsMenuGuide]) {
    // Create a dummy tools menu button at the top-trailing corner to anchor
    // the iPad popover and provide a dismissal target outside popover bounds.
    UIView* rootView = rootViewController.view;
    constexpr CGFloat kButtonSize = 44.0;
    constexpr CGFloat kButtonInset = 16.0;
    UIView* dummyToolsMenuButton = [[UIView alloc] init];
    dummyToolsMenuButton.translatesAutoresizingMaskIntoConstraints = NO;
    dummyToolsMenuButton.accessibilityIdentifier =
        kToolbarToolsMenuButtonIdentifier;
    [rootView addSubview:dummyToolsMenuButton];
    AddSameConstraintsToSidesWithInsets(
        dummyToolsMenuButton, rootView.safeAreaLayoutGuide,
        LayoutSides::kTop | LayoutSides::kTrailing,
        NSDirectionalEdgeInsetsMake(kButtonInset, 0, 0, kButtonInset));
    AddSquareConstraints(dummyToolsMenuButton, kButtonSize);
    [rootView layoutIfNeeded];
    [layoutGuideCenter referenceView:dummyToolsMenuButton
                           underName:kToolsMenuGuide];
  }

  PopupMenuCoordinator* coordinator =
      [[PopupMenuCoordinator alloc] initWithBrowser:browser];
  coordinator.baseViewController = rootViewController;
  helper.coordinator = coordinator;
  [coordinator start];
}

+ (void)startPrivacySafeBrowsingCoordinator {
  // Setup & display the `SettingsNavigationController`.
  Browser* browser = self.helper.browser;
  DiscoverFeedVisibilityBrowserAgent::CreateForBrowser(browser);
  SettingsNavigationController* navigationController =
      [SettingsNavigationController mainSettingsControllerForBrowser:browser
                                                            delegate:nil
                                            hasDefaultBrowserBlueDot:false];
  [[self rootViewController] presentViewController:navigationController
                                          animated:false
                                        completion:nil];

  PrivacySafeBrowsingCoordinator* coordinator =
      [[PrivacySafeBrowsingCoordinator alloc]
          initWithBaseNavigationController:navigationController
                                   browser:browser];
  self.helper.coordinator = coordinator;
  [self.helper.coordinator start];
}

+ (void)startQRScannerLegacyCoordinator {
  QRScannerLegacyCoordinator* coordinator =
      [[QRScannerLegacyCoordinator alloc] initWithBrowser:self.helper.browser];
  coordinator.baseViewController = [self rootViewController];
  self.helper.coordinator = coordinator;
  [self.helper.coordinator start];
}

+ (void)startReadingListCoordinator {
  self.helper.coordinator = [[ReadingListCoordinator alloc]
      initWithBaseViewController:[self rootViewController]
                         browser:self.helper.browser];
  [self.helper.coordinator start];
}

+ (void)startSearchWhatYouSeePromoCoordinator {
  self.helper.coordinator = [[SearchWhatYouSeePromoCoordinator alloc]
      initWithBaseViewController:[self rootViewController]
                         browser:self.helper.browser];
  [self.helper.coordinator start];
}

+ (void)startSnackbarCoordinator {
  self.helper.mockObject = [[StubSnackbarCoordinatorDelegate alloc] init];
  self.helper.coordinator = [[SnackbarCoordinator alloc]
      initWithBaseViewController:[self rootViewController]
                         browser:self.helper.browser
                        delegate:self.helper.mockObject];
  [self.helper.coordinator start];
}

#pragma mark - Private

+ (ChromeCoordinatorAppInterfaceHelper*)helper {
  return ChromeCoordinatorAppInterfaceHelper.sharedInstance;
}

+ (UIViewController*)rootViewController {
  return self.helper.rootViewController;
}

@end
