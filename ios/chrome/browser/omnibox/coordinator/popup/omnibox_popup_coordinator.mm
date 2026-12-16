// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/omnibox/coordinator/popup/omnibox_popup_coordinator.h"

#import "base/check_op.h"
#import "base/feature_list.h"
#import "base/memory/raw_ptr.h"
#import "components/favicon/core/large_icon_service.h"
#import "components/feature_engagement/public/tracker.h"
#import "components/history/core/browser/top_sites.h"
#import "components/image_fetcher/core/image_data_fetcher.h"
#import "components/omnibox/common/omnibox_features.h"
#import "components/search_engines/template_url_service.h"
#import "ios/chrome/browser/autocomplete/model/remote_suggestions_service_factory.h"
#import "ios/chrome/browser/favicon/model/ios_chrome_favicon_loader_factory.h"
#import "ios/chrome/browser/favicon/model/ios_chrome_large_icon_cache_factory.h"
#import "ios/chrome/browser/favicon/model/ios_chrome_large_icon_service_factory.h"
#import "ios/chrome/browser/favicon/ui_bundled/favicon_attributes_provider.h"
#import "ios/chrome/browser/feature_engagement/model/tracker_factory.h"
#import "ios/chrome/browser/history/model/top_sites_factory.h"
#import "ios/chrome/browser/menu/ui_bundled/browser_action_factory.h"
#import "ios/chrome/browser/net/model/crurl.h"
#import "ios/chrome/browser/omnibox/coordinator/popup/omnibox_popup_mediator.h"
#import "ios/chrome/browser/omnibox/debugger/omnibox_debugger_mediator.h"
#import "ios/chrome/browser/omnibox/debugger/omnibox_debugger_view_controller.h"
#import "ios/chrome/browser/omnibox/model/omnibox_autocomplete_controller.h"
#import "ios/chrome/browser/omnibox/model/omnibox_image_fetcher.h"
#import "ios/chrome/browser/omnibox/public/omnibox_ui_features.h"
#import "ios/chrome/browser/omnibox/ui/popup/carousel/carousel_item.h"
#import "ios/chrome/browser/omnibox/ui/popup/carousel/carousel_item_menu_provider.h"
#import "ios/chrome/browser/omnibox/ui/popup/omnibox_popup_presenter.h"
#import "ios/chrome/browser/omnibox/ui/popup/omnibox_popup_view_controller.h"
#import "ios/chrome/browser/policy/model/policy_util.h"
#import "ios/chrome/browser/search_engines/model/template_url_service_factory.h"
#import "ios/chrome/browser/shared/coordinator/layout_guide/layout_guide_util.h"
#import "ios/chrome/browser/shared/model/browser/browser.h"
#import "ios/chrome/browser/shared/model/pasteboard/pasteboard_service_factory.h"
#import "ios/chrome/browser/shared/model/profile/profile_ios.h"
#import "ios/chrome/browser/shared/model/web_state_list/web_state_list.h"
#import "ios/chrome/browser/shared/public/commands/browser_coordinator_commands.h"
#import "ios/chrome/browser/shared/public/commands/command_dispatcher.h"
#import "ios/chrome/browser/shared/public/commands/omnibox_commands.h"
#import "ios/chrome/browser/shared/public/commands/quick_delete_commands.h"
#import "ios/chrome/browser/shared/public/commands/scene_commands.h"
#import "ios/chrome/browser/shared/public/commands/settings_commands.h"
#import "ios/chrome/browser/shared/public/commands/snackbar_commands.h"
#import "ios/chrome/browser/shared/public/features/features.h"
#import "ios/chrome/browser/shared/public/features/system_flags.h"
#import "ios/chrome/browser/sharing/ui_bundled/sharing_coordinator.h"
#import "ios/chrome/browser/sharing/ui_bundled/sharing_coordinator_delegate.h"
#import "ios/chrome/browser/sharing/ui_bundled/sharing_params.h"
#import "services/network/public/cpp/shared_url_loader_factory.h"
#import "ui/base/device_form_factor.h"

namespace {

const int64_t kMaxFaviconDownloadBytes = 1024 * 1024 * 5;

}  // namespace

@interface OmniboxPopupCoordinator () <OmniboxPopupMediatorProtocolProvider,
                                       OmniboxPopupMediatorSharingDelegate,
                                       SharingCoordinatorDelegate>

@property(nonatomic, strong) OmniboxPopupViewController* popupViewController;
@property(nonatomic, strong) OmniboxPopupMediator* mediator;
@property(nonatomic, strong) SharingCoordinator* sharingCoordinator;

// Owned by OmniboxAutocompleteController.
@property(nonatomic, assign) AutocompleteController* autocompleteController;

@end

@implementation OmniboxPopupCoordinator {
  /// The omnibox autocomplete controller.
  __weak OmniboxAutocompleteController* _omniboxAutocompleteController;
  /// The omnibox debugger mediator.
  OmniboxDebuggerMediator* _omniboxDebuggerMediator;
  /// The omnibox image fetcher.
  OmniboxImageFetcher* _omniboxImageFetcher;
  /// The context in which the omnibox is presented.
  OmniboxPresentationContext _presentationContext;
  /// Owned by OmniboxAutocompleteController.
  raw_ptr<AutocompleteController> _autocompleteController;
}

#pragma mark - Public

- (instancetype)initWithBaseViewController:(UIViewController*)viewController
                                   browser:(Browser*)browser
                    autocompleteController:
                        (AutocompleteController*)autocompleteController
             omniboxAutocompleteController:
                 (OmniboxAutocompleteController*)omniboxAutocompleteController
                       presentationContext:
                           (OmniboxPresentationContext)presentationContext {
  self = [super initWithBaseViewController:nil browser:browser];
  if (self) {
    DCHECK(autocompleteController);
    _autocompleteController = autocompleteController;
    _popupViewController = [[OmniboxPopupViewController alloc]
        initWithPresentationContext:presentationContext];
    _KeyboardDelegate = _popupViewController;
    _omniboxAutocompleteController = omniboxAutocompleteController;
    _presentationContext = presentationContext;
  }
  return self;
}

- (void)start {
  ProfileIOS* profile = self.profile;
  std::unique_ptr<image_fetcher::ImageDataFetcher> imageFetcher =
      std::make_unique<image_fetcher::ImageDataFetcher>(
          profile->GetSharedURLLoaderFactory());
  imageFetcher->SetImageDownloadLimit(kMaxFaviconDownloadBytes);

  _omniboxImageFetcher = [[OmniboxImageFetcher alloc]
      initWithFaviconLoader:IOSChromeFaviconLoaderFactory::GetForProfile(
                                profile)
               imageFetcher:std::move(imageFetcher)];

  BOOL isIncognito = profile->IsOffTheRecord();

  self.mediator = [[OmniboxPopupMediator alloc]
          initWithTracker:feature_engagement::TrackerFactory::GetForProfile(
                              profile)
      omniboxImageFetcher:_omniboxImageFetcher
        pasteboardService:PasteboardServiceFactory::GetForProfile(profile)];

  TemplateURLService* templateURLService =
      ios::TemplateURLServiceFactory::GetForProfile(profile);
  self.mediator.defaultSearchEngineIsGoogle =
      templateURLService && templateURLService->GetDefaultSearchProvider() &&
      templateURLService->GetDefaultSearchProvider()->GetEngineType(
          templateURLService->search_terms_data()) == SEARCH_ENGINE_GOOGLE;
  self.mediator.templateURLService = templateURLService;
  self.mediator.protocolProvider = self;
  self.mediator.sharingDelegate = self;
  BrowserActionFactory* actionFactory = [[BrowserActionFactory alloc]
      initWithBrowser:self.browser
             scenario:kMenuScenarioHistogramOmniboxMostVisitedEntry];
  self.mediator.mostVisitedActionFactory = actionFactory;
  self.mediator.omniboxAutocompleteController = _omniboxAutocompleteController;
  self.popupViewController.imageRetriever = self.mediator;
  self.popupViewController.faviconRetriever = self.mediator;
  self.popupViewController.mutator = self.mediator;
  self.popupViewController.incognito = isIncognito;
  favicon::LargeIconService* largeIconService =
      IOSChromeLargeIconServiceFactory::GetForProfile(profile);
  LargeIconCache* cache =
      IOSChromeLargeIconCacheFactory::GetForProfile(profile);
  self.popupViewController.largeIconService = largeIconService;
  self.popupViewController.largeIconCache = cache;
  self.popupViewController.carouselMenuProvider = self.mediator;
  self.popupViewController.layoutGuideCenter =
      LayoutGuideCenterForBrowser(self.browser);

  self.mediator.consumer = self.popupViewController;
  self.mediator.carouselItemConsumer = self.popupViewController;
  self.mediator.allowIncognitoActions =
      !IsIncognitoModeDisabled(profile->GetPrefs());

  _omniboxAutocompleteController.delegate = self.mediator;

  self.mediator.sceneHandler =
      HandlerForProtocol(self.browser->GetCommandDispatcher(), SceneCommands);
  self.mediator.browserCoordinatorCommandsHandler = HandlerForProtocol(
      self.browser->GetCommandDispatcher(), BrowserCoordinatorCommands);
  self.mediator.incognito = isIncognito;
  self.mediator.sceneState = self.browser->GetSceneState();
  self.mediator.presenter = [[OmniboxPopupPresenter alloc]
      initWithPopupPresenterDelegate:self.presenterDelegate
                 popupViewController:self.popupViewController
                   layoutGuideCenter:LayoutGuideCenterForBrowser(self.browser)
                           incognito:isIncognito
                 presentationContext:_presentationContext];

  if (experimental_flags::IsOmniboxDebuggingEnabled()) {
    [self setupDebug];
  }
}

- (void)stop {
  [_omniboxDebuggerMediator disconnect];
  _omniboxDebuggerMediator = nil;

  [self stopSharingCoordinator];

  [self.popupViewController disconnect];
  self.popupViewController = nil;
  [self.mediator disconnect];
  self.mediator = nil;
  self.autocompleteController = nullptr;
  _omniboxImageFetcher = nil;
}

- (BOOL)isOpen {
  return _omniboxAutocompleteController.hasSuggestions;
}

- (id<ToolbarOmniboxConsumer>)toolbarOmniboxConsumer {
  return self.mediator.presenter;
}

- (void)toggleOmniboxDebuggerView {
  CHECK(experimental_flags::IsOmniboxDebuggingEnabled());
  [self.popupViewController toggleOmniboxDebuggerView];
}

#pragma mark - Property accessor

- (AutocompleteController*)autocompleteController {
  return _autocompleteController.get();
}

- (void)setAutocompleteController:
    (AutocompleteController*)autocompleteController {
  _autocompleteController = autocompleteController;
}

- (BOOL)hasResults {
  return _omniboxAutocompleteController.hasSuggestions;
}

#pragma mark - OmniboxPopupMediatorProtocolProvider

- (scoped_refptr<history::TopSites>)topSites {
  return ios::TopSitesFactory::GetForProfile(self.profile);
}

- (id<SnackbarCommands>)snackbarCommandsHandler {
  return HandlerForProtocol(self.browser->GetCommandDispatcher(),
                            SnackbarCommands);
}

#pragma mark - OmniboxPopupMediatorSharingDelegate

/// Triggers the URL sharing flow for the given `URL` and `title`, with the
/// origin `view` representing the UI component for that URL.
- (void)popupMediator:(OmniboxPopupMediator*)mediator
             shareURL:(GURL)URL
                title:(NSString*)title
           originView:(UIView*)originView {
  SharingParams* params = [[SharingParams alloc]
      initWithURL:URL
            title:title
         scenario:SharingScenario::OmniboxMostVisitedEntry];
  [self stopSharingCoordinator];
  SharingCoordinator* coordinator = [[SharingCoordinator alloc]
      initWithBaseViewController:self.popupViewController
                         browser:self.browser
                          params:params
                      sourceItem:originView];
  coordinator.delegate = self;
  self.sharingCoordinator = coordinator;
  [coordinator start];
}

#pragma mark - SharingCoordinatorDelegate

- (void)sharingCoordinatorShouldStop:(SharingCoordinator*)coordinator {
  CHECK_EQ(self.sharingCoordinator, coordinator);
  [self stopSharingCoordinator];
}

#pragma mark - private

// Stops and releases `self.sharingCoordinator`.
- (void)stopSharingCoordinator {
  SharingCoordinator* coordinator = self.sharingCoordinator;
  coordinator.delegate = nil;
  [coordinator stop];
  self.sharingCoordinator = nil;
}

- (void)setupDebug {
  DCHECK(experimental_flags::IsOmniboxDebuggingEnabled());

  RemoteSuggestionsService* remoteSuggestionsService =
      RemoteSuggestionsServiceFactory::GetForProfile(self.profile);

  _omniboxDebuggerMediator = [[OmniboxDebuggerMediator alloc]
      initWithAutocompleteController:_autocompleteController.get()
            remoteSuggestionsService:remoteSuggestionsService];

  PopupDebugInfoViewController* viewController =
      [[PopupDebugInfoViewController alloc] init];
  _omniboxDebuggerMediator.consumer = viewController;
  viewController.mutator = _omniboxDebuggerMediator;

  UINavigationController* navController = [[UINavigationController alloc]
      initWithRootViewController:viewController];
  self.popupViewController.debugInfoViewController = navController;
}

@end
