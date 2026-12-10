// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/popup_menu/coordinator/popup_menu_coordinator.h"

#import "base/check.h"
#import "base/ios/block_types.h"
#import "base/metrics/histogram_functions.h"
#import "base/metrics/histogram_macros.h"
#import "base/metrics/user_metrics.h"
#import "base/metrics/user_metrics_action.h"
#import "components/feature_engagement/public/event_constants.h"
#import "components/feature_engagement/public/tracker.h"
#import "components/image_fetcher/core/image_fetcher_service.h"
#import "components/send_tab_to_self/features.h"
#import "ios/chrome/browser/assistant/coordinator/assistant_container_commands.h"
#import "ios/chrome/browser/assistant/ui/assistant_container_detent.h"
#import "ios/chrome/browser/bookmarks/model/bookmark_model_factory.h"
#import "ios/chrome/browser/browser_content/ui_bundled/browser_content_mediator.h"
#import "ios/chrome/browser/bubble/model/tab_based_iph_browser_agent.h"
#import "ios/chrome/browser/bubble/ui_bundled/bubble_view_controller_presenter.h"
#import "ios/chrome/browser/default_browser/promo/non_modal/model/non_modal_default_browser_promo_scheduler_scene_agent.h"
#import "ios/chrome/browser/feature_engagement/model/tracker_factory.h"
#import "ios/chrome/browser/home_customization/model/home_background_customization_service_factory.h"
#import "ios/chrome/browser/home_customization/model/user_uploaded_image_manager_factory.h"
#import "ios/chrome/browser/image_fetcher/model/image_fetcher_service_factory.h"
#import "ios/chrome/browser/intelligence/features/features.h"
#import "ios/chrome/browser/lens_overlay/public/lens_overlay_availability.h"
#import "ios/chrome/browser/ntp/model/new_tab_page_util.h"
#import "ios/chrome/browser/overlays/model/public/overlay_presenter.h"
#import "ios/chrome/browser/policy/model/browser_management_service_factory.h"
#import "ios/chrome/browser/popup_menu/coordinator/popup_menu_help_coordinator.h"
#import "ios/chrome/browser/popup_menu/overflow_menu/coordinator/overflow_menu_mediator.h"
#import "ios/chrome/browser/popup_menu/overflow_menu/coordinator/overflow_menu_orderer.h"
#import "ios/chrome/browser/popup_menu/overflow_menu/public/features.h"
#import "ios/chrome/browser/popup_menu/overflow_menu/ui/overflow_menu_metrics.h"
#import "ios/chrome/browser/popup_menu/overflow_menu/ui/ui_swift.h"
#import "ios/chrome/browser/popup_menu/public/popup_menu_constants.h"
#import "ios/chrome/browser/popup_menu/public/popup_menu_metrics_handler.h"
#import "ios/chrome/browser/presenters/ui_bundled/contained_presenter_delegate.h"
#import "ios/chrome/browser/promos_manager/model/promos_manager_factory.h"
#import "ios/chrome/browser/reading_list/model/reading_list_browser_agent.h"
#import "ios/chrome/browser/reading_list/model/reading_list_model_factory.h"
#import "ios/chrome/browser/search_engines/model/template_url_service_factory.h"
#import "ios/chrome/browser/shared/coordinator/layout_guide/layout_guide_util.h"
#import "ios/chrome/browser/shared/coordinator/scene/scene_state.h"
#import "ios/chrome/browser/shared/model/application_context/application_context.h"
#import "ios/chrome/browser/shared/model/browser/browser.h"
#import "ios/chrome/browser/shared/model/browser/browser_provider_interface.h"
#import "ios/chrome/browser/shared/model/profile/profile_ios.h"
#import "ios/chrome/browser/shared/model/utils/web_state_keyboard_util.h"
#import "ios/chrome/browser/shared/model/web_state_list/web_state_list.h"
#import "ios/chrome/browser/shared/public/commands/activity_service_commands.h"
#import "ios/chrome/browser/shared/public/commands/bookmarks_commands.h"
#import "ios/chrome/browser/shared/public/commands/browser_coordinator_commands.h"
#import "ios/chrome/browser/shared/public/commands/cobalt_commands.h"
#import "ios/chrome/browser/shared/public/commands/command_dispatcher.h"
#import "ios/chrome/browser/shared/public/commands/download_list_commands.h"
#import "ios/chrome/browser/shared/public/commands/find_in_page_commands.h"
#import "ios/chrome/browser/shared/public/commands/fullscreen_commands.h"
#import "ios/chrome/browser/shared/public/commands/gemini_commands.h"
#import "ios/chrome/browser/shared/public/commands/help_commands.h"
#import "ios/chrome/browser/shared/public/commands/lens_commands.h"
#import "ios/chrome/browser/shared/public/commands/lens_overlay_commands.h"
#import "ios/chrome/browser/shared/public/commands/level_up_commands.h"
#import "ios/chrome/browser/shared/public/commands/new_tab_page_commands.h"
#import "ios/chrome/browser/shared/public/commands/omnibox_commands.h"
#import "ios/chrome/browser/shared/public/commands/overflow_menu_customization_commands.h"
#import "ios/chrome/browser/shared/public/commands/page_info_commands.h"
#import "ios/chrome/browser/shared/public/commands/picture_in_picture_commands.h"
#import "ios/chrome/browser/shared/public/commands/popup_menu_commands.h"
#import "ios/chrome/browser/shared/public/commands/price_tracked_items_commands.h"
#import "ios/chrome/browser/shared/public/commands/qr_scanner_commands.h"
#import "ios/chrome/browser/shared/public/commands/quick_delete_commands.h"
#import "ios/chrome/browser/shared/public/commands/reader_mode_commands.h"
#import "ios/chrome/browser/shared/public/commands/reminder_notifications_commands.h"
#import "ios/chrome/browser/shared/public/commands/scene_commands.h"
#import "ios/chrome/browser/shared/public/commands/settings_commands.h"
#import "ios/chrome/browser/shared/public/commands/snackbar_commands.h"
#import "ios/chrome/browser/shared/public/commands/text_zoom_commands.h"
#import "ios/chrome/browser/shared/public/commands/whats_new_commands.h"
#import "ios/chrome/browser/shared/public/features/features.h"
#import "ios/chrome/browser/shared/public/features/system_flags.h"
#import "ios/chrome/browser/shared/ui/elements/invisible_arrow_popover_background_view.h"
#import "ios/chrome/browser/shared/ui/util/layout_guide_names.h"
#import "ios/chrome/browser/shared/ui/util/uikit_ui_util.h"
#import "ios/chrome/browser/shared/ui/util/util_swift.h"
#import "ios/chrome/browser/signin/model/authentication_service.h"
#import "ios/chrome/browser/signin/model/authentication_service_factory.h"
#import "ios/chrome/browser/signin/model/identity_manager_factory.h"
#import "ios/chrome/browser/subscription_eligibility/model/subscription_eligibility_service_factory.h"
#import "ios/chrome/browser/supervised_user/model/supervised_user_service_factory.h"
#import "ios/chrome/browser/sync/model/sync_service_factory.h"
#import "ios/chrome/browser/url_loading/model/url_loading_browser_agent.h"
#import "ios/chrome/browser/web/model/web_navigation_browser_agent.h"
#import "ios/chrome/common/material_timing.h"
#import "ios/chrome/common/ui/colors/semantic_color_names.h"
#import "ios/chrome/grit/ios_strings.h"
#import "ios/web/public/web_state.h"
#import "ui/base/l10n/l10n_util.h"

using base::RecordAction;
using base::UserMetricsAction;

namespace {
// The KVO key for observing the preferredContentSize of the menu.
NSString* const kPreferredContentSizeKey = @"preferredContentSize";
}  // namespace

@interface PopupMenuCoordinator () <MenuCustomizationEventHandler,
                                    OverflowMenuCustomizationCommands,
                                    PopupMenuCommands,
                                    PopupMenuMetricsHandler,
                                    UIPopoverPresentationControllerDelegate,
                                    UISheetPresentationControllerDelegate>
// Mediator for the overflow menu
@property(nonatomic, strong) OverflowMenuMediator* overflowMenuMediator;
// Mediator to that alerts the main `mediator` when the web content area
// is blocked by an overlay.
@property(nonatomic, strong) BrowserContentMediator* contentBlockerMediator;
// Time when the tools menu opened.
@property(nonatomic, assign) NSTimeInterval toolsMenuOpenTime;
// Whether the tools menu was scrolled vertically while it was open.
@property(nonatomic, assign) BOOL toolsMenuWasScrolledVertically;
// Whether the tools menu was scrolled horizontally while it was open.
@property(nonatomic, assign) BOOL toolsMenuWasScrolledHorizontally;
// Whether the user took an action on the tools menu while it was open.
@property(nonatomic, assign) BOOL toolsMenuUserTookAction;
// Whether the user selected an Action on the overflow menu (the vertical list).
@property(nonatomic, assign) BOOL overflowMenuUserSelectedAction;
// Whether the user selected a Destination on the overflow menu (the horizontal
// list).
@property(nonatomic, assign) BOOL overflowMenuUserSelectedDestination;
// Whether the user scrolled to the end of the actions section during their
// interaction.
@property(nonatomic, assign) BOOL overflowMenuUserScrolledToEndOfActions;

@property(nonatomic, strong) PopupMenuHelpCoordinator* popupMenuHelpCoordinator;

@end

@implementation PopupMenuCoordinator {
  OverflowMenuModel* _overflowMenuModel;

  OverflowMenuOrderer* _overflowMenuOrderer;

  // Stores whether certain events occurred during an overflow menu session for
  // logs.
  OverflowMenuVisitedEvent _event;

  // When the user is taking an action (and not a destination), this is storing
  // the type of action taken.
  std::optional<overflow_menu::ActionType> _actionTriggered;

  // The presented menu view controller.
  UIViewController* _menu;
}

@synthesize UIUpdater = _UIUpdater;
@synthesize baseViewController = _baseViewController;

- (instancetype)initWithBrowser:(Browser*)browser {
  DCHECK(browser);
  return [super initWithBaseViewController:nil browser:browser];
}

#pragma mark - ChromeCoordinator

- (void)start {
  CommandDispatcher* dispatcher = self.browser->GetCommandDispatcher();
  [dispatcher startDispatchingToTarget:self
                           forProtocol:@protocol(PopupMenuCommands)];
  [dispatcher
      startDispatchingToTarget:self
                   forProtocol:@protocol(OverflowMenuCustomizationCommands)];
  NSNotificationCenter* defaultCenter = [NSNotificationCenter defaultCenter];
  [defaultCenter addObserver:self
                    selector:@selector(applicationDidEnterBackground:)
                        name:UIApplicationDidEnterBackgroundNotification
                      object:nil];
}

- (void)stop {
  if (self.isShowingPopupMenu) {
    [self dismissPopupMenuAnimated:NO];
  }
  [self.popupMenuHelpCoordinator stop];
  self.popupMenuHelpCoordinator = nil;
  [self.browser->GetCommandDispatcher() stopDispatchingToTarget:self];
  [self.overflowMenuMediator disconnect];
  self.overflowMenuMediator = nil;
  self.contentBlockerMediator.consumer = nil;
  [self.contentBlockerMediator disconnect];
  self.contentBlockerMediator = nil;
}

#pragma mark - Public

- (BOOL)isShowingPopupMenu {
  return self.overflowMenuMediator != nil;
}

- (void)startPopupMenuHelpCoordinator {
  self.popupMenuHelpCoordinator = [[PopupMenuHelpCoordinator alloc]
      initWithBaseViewController:self.baseViewController
                         browser:self.browser];
  self.popupMenuHelpCoordinator.UIUpdater = self.UIUpdater;
  [self.popupMenuHelpCoordinator start];
}

#pragma mark - PopupMenuCommands

- (void)showToolsMenuPopup {
  if (self.overflowMenuMediator) {
    [self dismissPopupMenuAnimated:YES];
  }

  id<BrowserCoordinatorCommands> browserCoordinatorHandler = HandlerForProtocol(
      self.browser->GetCommandDispatcher(), BrowserCoordinatorCommands);
  [browserCoordinatorHandler hideComposebox];

  CommandDispatcher* commandDispatcher = self.browser->GetCommandDispatcher();
  if ([commandDispatcher
          dispatchingForProtocol:@protocol(AssistantContainerCommands)]) {
    id<AssistantContainerCommands> assistantContainerHandler =
        HandlerForProtocol(commandDispatcher, AssistantContainerCommands);
    [assistantContainerHandler
        animateAssistantContainerToDetent:AssistantContainerDetent::kMinimized
                                 duration:kMaterialDuration1
                                    curve:UIViewAnimationCurveEaseInOut];
  }

  DismissKeyboardForWebState(
      self.browser->GetWebStateList()->GetActiveWebState());

  // Dismiss all snackbars.
  id<SnackbarCommands> snackbarHandler = HandlerForProtocol(
      self.browser->GetCommandDispatcher(), SnackbarCommands);
  [snackbarHandler dismissAllSnackbars];

  SceneState* sceneState = self.browser->GetSceneState();
  NonModalDefaultBrowserPromoSchedulerSceneAgent* nonModalPromoScheduler =
      [NonModalDefaultBrowserPromoSchedulerSceneAgent
          agentFromScene:sceneState];
  // Allow the non-modal promo scheduler to close the promo.
  [nonModalPromoScheduler logPopupMenuEntered];

  OverlayPresenter* overlayPresenter = OverlayPresenter::FromBrowser(
      self.browser, OverlayModality::kWebContentArea);
  self.contentBlockerMediator = [[BrowserContentMediator alloc]
                initWithWebStateList:self.browser->GetWebStateList()
      webContentAreaOverlayPresenter:overlayPresenter];

  feature_engagement::Tracker* tracker =
      feature_engagement::TrackerFactory::GetForProfile(self.profile);

  // Create the overflow menu mediator first so the popup mediator isn't created
  // if not needed.
  self.toolsMenuOpenTime = [NSDate timeIntervalSinceReferenceDate];
  self.toolsMenuWasScrolledVertically = NO;
  self.toolsMenuWasScrolledHorizontally = NO;
  self.toolsMenuUserTookAction = NO;

  Browser* browser = self.browser;
  ProfileIOS* profile = browser->GetProfile();

  OverflowMenuMediator* mediator = [[OverflowMenuMediator alloc] init];

  CGFloat screenWidth = self.baseViewController.view.frame.size.width;
  UIContentSizeCategory contentSizeCategory =
      self.baseViewController.traitCollection.preferredContentSizeCategory;

  BOOL incognito = profile->IsOffTheRecord();
  mediator.incognito = incognito;
  _overflowMenuOrderer =
      [[OverflowMenuOrderer alloc] initWithIsIncognito:incognito];
  _overflowMenuOrderer.visibleDestinationsCount = [OverflowMenuUIConfiguration
      numDestinationsVisibleWithoutHorizontalScrollingForScreenWidth:screenWidth
                                              forContentSizeCategory:
                                                  contentSizeCategory];
  _overflowMenuOrderer.localStatePrefs =
      GetApplicationContext()->GetLocalState();

  mediator.menuOrderer = _overflowMenuOrderer;

  CommandDispatcher* dispatcher = browser->GetCommandDispatcher();

  mediator.activityServiceHandler =
      HandlerForProtocol(dispatcher, ActivityServiceCommands);
  mediator.sceneHandler = HandlerForProtocol(dispatcher, SceneCommands);
  mediator.settingsHandler = HandlerForProtocol(dispatcher, SettingsCommands);
  mediator.bookmarksHandler = HandlerForProtocol(dispatcher, BookmarksCommands);
  mediator.cobaltHandler = HandlerForProtocol(dispatcher, CobaltCommands);
  mediator.downloadListHandler =
      HandlerForProtocol(dispatcher, DownloadListCommands);
  if (IsLensOverlayAllowedByPolicy(profile->GetPrefs())) {
    mediator.lensOverlayHandler =
        HandlerForProtocol(dispatcher, LensOverlayCommands);
  }
  if (experimental_flags::EnableAIPrototypingMenu()) {
    mediator.sceneHandler = HandlerForProtocol(dispatcher, SceneCommands);
  }

  if (IsPageActionMenuEnabled()) {
    mediator.geminiHandler = HandlerForProtocol(dispatcher, GeminiCommands);
  }

  mediator.browserCoordinatorHandler =
      HandlerForProtocol(dispatcher, BrowserCoordinatorCommands);
  mediator.findInPageHandler =
      HandlerForProtocol(dispatcher, FindInPageCommands);
  if (IsFullscreenRefactoringEnabled()) {
    mediator.fullscreenHandler =
        HandlerForProtocol(dispatcher, FullscreenCommands);
  }
  mediator.readerModeHandler =
      HandlerForProtocol(dispatcher, ReaderModeCommands);
  mediator.helpHandler = HandlerForProtocol(dispatcher, HelpCommands);
  mediator.overflowMenuCustomizationHandler =
      HandlerForProtocol(dispatcher, OverflowMenuCustomizationCommands);
  mediator.pageInfoHandler = HandlerForProtocol(dispatcher, PageInfoCommands);
  mediator.popupMenuHandler = HandlerForProtocol(dispatcher, PopupMenuCommands);
  mediator.priceNotificationHandler =
      HandlerForProtocol(dispatcher, PriceTrackedItemsCommands);
  mediator.reminderNotificationsHandler =
      HandlerForProtocol(dispatcher, ReminderNotificationsCommands);
  mediator.textZoomHandler = HandlerForProtocol(dispatcher, TextZoomCommands);
  mediator.quickDeleteHandler =
      HandlerForProtocol(dispatcher, QuickDeleteCommands);
  mediator.whatsNewHandler = HandlerForProtocol(dispatcher, WhatsNewCommands);
  mediator.levelUpHandler = HandlerForProtocol(dispatcher, LevelUpCommands);
  // Only the main browser may start PiP.
  Browser* mainBrowser =
      browser->GetSceneState().browserProviderInterface.mainBrowser;
  CHECK(mainBrowser);
  mediator.pictureInPictureHandler = HandlerForProtocol(
      mainBrowser->GetCommandDispatcher(), PictureInPictureCommands);
  mediator.webStateList = browser->GetWebStateList();
  mediator.sceneState = sceneState;
  mediator.navigationAgent = WebNavigationBrowserAgent::FromBrowser(browser);
  mediator.baseViewController = self.baseViewController;
  mediator.bookmarkModel = ios::BookmarkModelFactory::GetForProfile(profile);
  mediator.readingListModel = ReadingListModelFactory::GetForProfile(profile);
  mediator.profilePrefs = profile->GetPrefs();
  mediator.engagementTracker = tracker;
  mediator.webContentAreaOverlayPresenter = overlayPresenter;
  mediator.browserPolicyConnector =
      GetApplicationContext()->GetBrowserPolicyConnector();
  mediator.syncService = SyncServiceFactory::GetForProfile(profile);
  if (IsOverflowMenuHomeCustomizationEntrypointEnabled() && !incognito) {
    mediator.NTPCommandHandler =
        HandlerForProtocol(dispatcher, NewTabPageCommands);
    mediator.backgroundCustomizationService =
        HomeBackgroundCustomizationServiceFactory::GetForProfile(profile);
    mediator.userUploadedImageManager =
        UserUploadedImageManagerFactory::GetForProfile(profile);
    image_fetcher::ImageFetcherService* imageFetcherService =
        ImageFetcherServiceFactory::GetForProfile(profile);
    mediator.imageFetcher = imageFetcherService->GetImageFetcher(
        image_fetcher::ImageFetcherConfig::kDiskCacheOnly);
  }
  mediator.templateURLService =
      ios::TemplateURLServiceFactory::GetForProfile(profile);
  mediator.browserManagementService =
      policy::BrowserManagementServiceFactory::GetForProfile(profile);
  mediator.promosManager = PromosManagerFactory::GetForProfile(profile);
  mediator.readingListBrowserAgent =
      ReadingListBrowserAgent::FromBrowser(browser);
  // Set the AuthenticationService with the one from the original
  // ProfileIOS as the incognito one doesn't have that service.
  mediator.authenticationService = AuthenticationServiceFactory::GetForProfile(
      profile->GetOriginalProfile());
  mediator.identityManager =
      IdentityManagerFactory::GetForProfile(profile->GetOriginalProfile());
  mediator.identityAvatarProvider =
      GetApplicationContext()->GetIdentityAvatarProvider();
  mediator.subscriptionEligibilityService =
      SubscriptionEligibilityServiceFactory::GetForProfile(profile);
  mediator.tabBasedIPHBrowserAgent =
      TabBasedIPHBrowserAgent::FromBrowser(browser);
  mediator.hasSettingsBlueDot =
      [self.popupMenuHelpCoordinator hasBlueDotForOverflowMenu];
  self.contentBlockerMediator.consumer = mediator;

  UITraitCollection* traits = self.baseViewController.traitCollection;
  OverflowMenuUIConfiguration* uiConfiguration =
      [[OverflowMenuUIConfiguration alloc]
          initWithPresentingViewControllerHorizontalSizeClass:
              traits.horizontalSizeClass
                    presentingViewControllerVerticalSizeClass:
                        traits.verticalSizeClass];

  self.popupMenuHelpCoordinator.uiConfiguration = uiConfiguration;

  _overflowMenuModel = [[OverflowMenuModel alloc] initWithDestinations:@[]
                                                          actionGroups:@[]];

  _overflowMenuOrderer.model = _overflowMenuModel;
  mediator.model = _overflowMenuModel;
  self.popupMenuHelpCoordinator.actionProvider = mediator;
  [self.popupMenuHelpCoordinator prepareToShowIPHInOverflowMenu];

  self.overflowMenuMediator = mediator;

  UIViewController* menu =
      [OverflowMenuViewProvider makeViewControllerWithModel:_overflowMenuModel
                                            uiConfiguration:uiConfiguration
                                             metricsHandler:self
                                  customizationEventHandler:self];

  LayoutGuideCenter* layoutGuideCenter = LayoutGuideCenterForBrowser(browser);
  mediator.layoutGuideCenter = layoutGuideCenter;
  menu.modalPresentationStyle = UIModalPresentationPopover;

  UIPopoverPresentationController* popoverPresentationController =
      menu.popoverPresentationController;
  popoverPresentationController.popoverBackgroundViewClass =
      [InvisibleArrowPopoverBackgroundView class];
  [self anchorPopoverToToolsMenuButton:popoverPresentationController];
  popoverPresentationController.permittedArrowDirections =
      UIPopoverArrowDirectionUp;
  popoverPresentationController.delegate = self;
  popoverPresentationController.backgroundColor =
      [UIColor colorNamed:kBackgroundColor];

  _menu = menu;
  [_menu addObserver:self
          forKeyPath:kPreferredContentSizeKey
             options:NSKeyValueObservingOptionNew
             context:nil];

  [self setupSheetForMenu:menu isCustomizationScreen:NO animated:NO];

  // Reset event before presenting.
  _event = OverflowMenuVisitedEvent();

  __weak __typeof(self) weakSelf = self;
  [self.baseViewController
      presentViewController:menu
                   animated:YES
                 completion:^{
                   [weakSelf.popupMenuHelpCoordinator
                       showIPHAfterOpenOfOverflowMenu:menu];
                 }];

  // Log to FET overflow menu opened if opened with blue dot.
  if ([self.popupMenuHelpCoordinator hasBlueDotForOverflowMenu] && tracker) {
    tracker->NotifyEvent(
        feature_engagement::events::kBlueDotPromoOverflowMenuOpened);
    [self updateToolsMenuBlueDotVisibility];
  }
}

- (void)dismissPopupMenuAnimated:(BOOL)animated {
  [self dismissPopupMenuAnimated:animated completion:nil];
}

- (void)dismissPopupMenuAnimated:(BOOL)animated
                      completion:(ProceduralBlock)completion {
  if (self.toolsMenuOpenTime != 0) {
    OverflowMenuVisitedEvent event;
    base::TimeDelta elapsed = base::Seconds(
        [NSDate timeIntervalSinceReferenceDate] - self.toolsMenuOpenTime);
    DEPRECATED_UMA_HISTOGRAM_MEDIUM_TIMES("IOS.OverflowMenu.TimeOpen", elapsed);
    if (self.toolsMenuUserTookAction && self.overflowMenuUserSelectedAction) {
      DEPRECATED_UMA_HISTOGRAM_MEDIUM_TIMES(
          "IOS.OverflowMenu.TimeOpen.ActionChosen", elapsed);
    } else if (self.toolsMenuUserTookAction &&
               self.overflowMenuUserSelectedDestination) {
      DEPRECATED_UMA_HISTOGRAM_MEDIUM_TIMES(
          "IOS.OverflowMenu.TimeOpen.DestinationChosen", elapsed);
    }

    event.PutOrRemove(OverflowMenuVisitedEventFields::kUserSelectedDestination,
                      self.overflowMenuUserSelectedDestination);
    event.PutOrRemove(OverflowMenuVisitedEventFields::kUserSelectedAction,
                      self.overflowMenuUserSelectedAction);

    // Reset the start time to ensure that whatever happens, we only record
    // this once.
    self.toolsMenuOpenTime = 0;

    IOSOverflowMenuActionType actionType;
    if (self.toolsMenuWasScrolledVertically) {
      if (self.toolsMenuUserTookAction) {
        actionType = IOSOverflowMenuActionType::kScrollAction;
      } else {
        actionType = IOSOverflowMenuActionType::kScrollNoAction;
      }
    } else {
      if (self.toolsMenuUserTookAction) {
        actionType = IOSOverflowMenuActionType::kNoScrollAction;
      } else {
        actionType = IOSOverflowMenuActionType::kNoScrollNoAction;
      }
    }
    base::UmaHistogramEnumeration("IOS.OverflowMenu.ActionType", actionType);

    if (!self.toolsMenuWasScrolledHorizontally &&
        !self.toolsMenuUserTookAction) {
      [self trackToolsMenuNoHorizontalScrollOrAction];
    }

    RecordOverflowMenuVisitedEvent(_event);

    if (self.overflowMenuUserScrolledToEndOfActions) {
      base::UmaHistogramBoolean(
          "IOS.OverflowMenu.UserScrolledToEndAndStartedCustomization",
          _event.Has(
              OverflowMenuVisitedEventFields::kUserStartedCustomization));
    }

    _event = OverflowMenuVisitedEvent();

    self.toolsMenuWasScrolledVertically = NO;
    self.toolsMenuWasScrolledHorizontally = NO;
    self.toolsMenuUserTookAction = NO;
    self.overflowMenuUserSelectedAction = NO;
    self.overflowMenuUserSelectedDestination = NO;
    self.overflowMenuUserScrolledToEndOfActions = NO;
  }

  if (_actionTriggered) {
    IOSOverflowMenuAction UMAAction =
        HistogramActionFromActionType(_actionTriggered.value());
    base::UmaHistogramEnumeration("IOS.OverflowMenu.ActionTriggered",
                                  UMAAction);
    if (IsVisibleURLNewTabPage(
            self.browser->GetWebStateList()->GetActiveWebState())) {
      base::UmaHistogramEnumeration("IOS.OverflowMenu.ActionTriggeredOnNTP",
                                    UMAAction);
    }
    _actionTriggered.reset();
  }

  if (self.overflowMenuMediator) {
    if (_menu) {
      [_menu removeObserver:self forKeyPath:kPreferredContentSizeKey];
      _menu = nil;
    }
    [self.baseViewController dismissViewControllerAnimated:animated
                                                completion:completion];
    _overflowMenuModel = nil;
    [_overflowMenuOrderer updateForMenuDisappearance];
    [_overflowMenuOrderer disconnect];
    _overflowMenuOrderer = nil;
    [self.overflowMenuMediator disconnect];
    self.overflowMenuMediator = nil;
    self.contentBlockerMediator.consumer = nil;
    [self.contentBlockerMediator disconnect];
    self.contentBlockerMediator = nil;
  } else if (completion) {
    completion();
  }
}

- (void)adjustPopupSize {
  if (self.overflowMenuMediator) {
    UIViewController* menu = self.baseViewController.presentedViewController;
    UIPopoverPresentationController* popoverPresentationController =
        menu.popoverPresentationController;

    // Re-anchor the popover if necessary, when the parent view's size changes.
    [self anchorPopoverToToolsMenuButton:popoverPresentationController];
  }
}

- (void)updateToolsMenuBlueDotVisibility {
  [self.popupMenuHelpCoordinator updateBlueDotVisibility];
}

- (void)notifyIPHBubblePresenting {
  [self.popupMenuHelpCoordinator notifyIPHBubblePresenting];
}

- (BOOL)hasBlueDotForOverflowMenu {
  return [self.popupMenuHelpCoordinator hasBlueDotForOverflowMenu];
}

- (void)displayPopupMenuTabRemindersIPH {
  CHECK(send_tab_to_self::AreIOSTabRemindersEnabled());

  [self.popupMenuHelpCoordinator displayPopupMenuTabRemindersIPH];
}

- (void)showLevelUpPasswordCheckupWalkthroughIPH {
  [self.popupMenuHelpCoordinator showLevelUpPasswordCheckupWalkthroughIPH];
}

- (void)showLevelUpPaymentMethodsWalkthroughIPH {
  [self.popupMenuHelpCoordinator showLevelUpPaymentMethodsWalkthroughIPH];
}

- (void)showLevelUpQuickDeleteWalkthroughIPH {
  [self.popupMenuHelpCoordinator showLevelUpQuickDeleteWalkthroughIPH];
}

#pragma mark - OverflowMenuCustomizationCommands

- (void)showMenuCustomization {
  _event.Put(OverflowMenuVisitedEventFields::kUserStartedCustomization);
  [self logFeatureEngagementCustomizationStarted];
  [_overflowMenuModel
      startCustomizationWithActions:_overflowMenuOrderer
                                        .actionCustomizationModel
                       destinations:_overflowMenuOrderer
                                        .destinationCustomizationModel];

  [self setupSheetForMenu:self.baseViewController.presentedViewController
      isCustomizationScreen:YES
                   animated:YES];
}

- (void)showMenuCustomizationFromActionType:
    (overflow_menu::ActionType)actionType {
  for (OverflowMenuAction* action in _overflowMenuOrderer
           .actionCustomizationModel.actionsGroup.actions) {
    if (action.actionType == static_cast<NSInteger>(actionType)) {
      action.highlighted = YES;
    }
  }

  [self showMenuCustomization];
}

- (void)hideMenuCustomization {
  [self setupSheetForMenu:self.baseViewController.presentedViewController
      isCustomizationScreen:NO
                   animated:YES];

  [_overflowMenuModel endCustomization];
}

#pragma mark - MenuCustomizationEventHandler

- (void)doneWasTapped {
  if (_overflowMenuOrderer.destinationCustomizationModel.hasChanged) {
    _event.Put(OverflowMenuVisitedEventFields::kUserCustomizedDestinations);
  }
  if (_overflowMenuOrderer.actionCustomizationModel.hasChanged) {
    _event.Put(OverflowMenuVisitedEventFields::kUserCustomizedActions);
  }

  [_overflowMenuOrderer commitActionsUpdate];
  [_overflowMenuOrderer commitDestinationsUpdate];

  [self hideMenuCustomization];
}

- (void)cancelWasTapped {
  [_overflowMenuOrderer cancelActionsUpdate];
  [_overflowMenuOrderer cancelDestinationsUpdate];

  _event.Put(OverflowMenuVisitedEventFields::kUserCancelledCustomization);

  [self hideMenuCustomization];
}

#pragma mark - UIAdaptivePresentationControllerDelegate

- (void)presentationControllerDidDismiss:
    (UIPresentationController*)presentationController {
  [self dismissPopupMenuAnimated:NO];
}

- (BOOL)presentationControllerShouldDismiss:
    (UIPresentationController*)presentationController {
  return _overflowMenuModel.isCustomizationActive ? NO : YES;
}

#pragma mark - UISheetPresentationControllerDelegate

- (void)sheetPresentationControllerDidChangeSelectedDetentIdentifier:
    (UISheetPresentationController*)sheetPresentationController {
  [self popupMenuScrolledVertically];
}

#pragma mark - PopupMenuMetricsHandler

- (void)popupMenuScrolledVertically {
  self.toolsMenuWasScrolledVertically = YES;
  _event.Put(OverflowMenuVisitedEventFields::kUserScrolledVertically);
}

- (void)popupMenuScrolledHorizontally {
  self.toolsMenuWasScrolledHorizontally = YES;
  _event.Put(OverflowMenuVisitedEventFields::kUserScrolledHorizontally);
}

- (void)popupMenuTriggerElement {
  self.toolsMenuUserTookAction = YES;
}

- (void)popupMenuDidTriggerAction:(NSInteger)actionType {
  _actionTriggered = static_cast<overflow_menu::ActionType>(actionType);
}

- (void)popupMenuUserSelectedAction {
  self.overflowMenuUserSelectedAction = YES;
  _event.Put(OverflowMenuVisitedEventFields::kUserSelectedAction);
}

- (void)popupMenuUserSelectedDestination {
  self.overflowMenuUserSelectedDestination = YES;
  _event.Put(OverflowMenuVisitedEventFields::kUserSelectedDestination);
}

- (void)popupMenuUserScrolledToEndOfActions {
  self.overflowMenuUserScrolledToEndOfActions = YES;
}

#pragma mark - Notification callback

- (void)applicationDidEnterBackground:(NSNotification*)note {
  [self dismissPopupMenuAnimated:NO];
}

#pragma mark - Private

// Anchors `popover` to the tools menu button so UIKit tracks the button as it
// moves (e.g. during rotation), falling back to the top-leading corner of the
// base view when no button is referenced in the base view's window (e.g. while
// the toolbar is hidden).
- (void)anchorPopoverToToolsMenuButton:
    (UIPopoverPresentationController*)popover {
  UIView* toolsMenuButton = [LayoutGuideCenterForBrowser(self.browser)
      referencedViewUnderName:kToolsMenuGuide];
  if (toolsMenuButton.window &&
      toolsMenuButton.window == self.baseViewController.view.window) {
    if (popover.sourceItem != toolsMenuButton) {
      popover.sourceItem = toolsMenuButton;
    }
    return;
  }
  popover.sourceItem = nil;
  popover.sourceView = self.baseViewController.view;
  popover.sourceRect = CGRectZero;
}

- (void)trackToolsMenuNoHorizontalScrollOrAction {
  if (!self.profile) {
    return;
  }
  feature_engagement::Tracker* tracker =
      feature_engagement::TrackerFactory::GetForProfile(self.profile);
  if (!tracker) {
    return;
  }

  tracker->NotifyEvent(
      feature_engagement::events::kOverflowMenuNoHorizontalScrollOrAction);
}

- (void)logFeatureEngagementCustomizationStarted {
  if (!self.profile) {
    return;
  }

  feature_engagement::Tracker* tracker =
      feature_engagement::TrackerFactory::GetForProfile(self.profile);
  if (!tracker) {
    return;
  }

  tracker->NotifyEvent(
      feature_engagement::events::kIOSOverflowMenuCustomizationUsed);
}

- (void)setupSheetForMenu:(UIViewController*)menu
    isCustomizationScreen:(BOOL)isCustomizationScreen
                 animated:(BOOL)animated {
  // The adaptive controller adjusts styles based on window size: sheet
  // for slim windows on iPhone and iPad, popover for larger windows on
  // iPad.
  UISheetPresentationController* sheetPresentationController =
      menu.popoverPresentationController.adaptiveSheetPresentationController;
  if (!sheetPresentationController) {
    return;
  }

  sheetPresentationController.delegate = self;

  void (^changes)(void) = ^{
    sheetPresentationController.prefersEdgeAttachedInCompactHeight = YES;
    sheetPresentationController
        .widthFollowsPreferredContentSizeWhenEdgeAttached = YES;

    [self configureDetentsForSheetPresentationController:
              sheetPresentationController
                                                    menu:menu
                                   isCustomizationScreen:isCustomizationScreen];
  };

  if (animated) {
    [sheetPresentationController animateChanges:changes];
  } else {
    changes();
  }
}

- (void)observeValueForKeyPath:(NSString*)keyPath
                      ofObject:(id)object
                        change:(NSDictionary<NSKeyValueChangeKey, id>*)change
                       context:(void*)context {
  if ([keyPath isEqualToString:kPreferredContentSizeKey] && object == _menu) {
    // Invalidate the sheet detents so the sheet resizes to match the new
    // preferred size.
    [_menu.popoverPresentationController
            .adaptiveSheetPresentationController invalidateDetents];
    return;
  }

  // Any unhandled KVO keys must be forwarded to the superclass.
  [super observeValueForKeyPath:keyPath
                       ofObject:object
                         change:change
                        context:context];
}

#pragma mark - Private

// Resolves the height for the custom sheet detent based on the menu's preferred
// content size.
- (CGFloat)resolveCustomDetentHeightWithContext:
               (id<UISheetPresentationControllerDetentResolutionContext>)context
                                           menu:(UIViewController*)menu {
  CGFloat preferredHeight = menu.preferredContentSize.height;
  if (preferredHeight == 0) {
    return context.maximumDetentValue;
  }
  return MIN(preferredHeight, context.maximumDetentValue);
}

// Configures the detents for the sheet presentation controller based on the NTP
// refactor flag and accessibility font settings.
- (void)configureDetentsForSheetPresentationController:
            (UISheetPresentationController*)sheetPresentationController
                                                  menu:(UIViewController*)menu
                                 isCustomizationScreen:
                                     (BOOL)isCustomizationScreen {
  if (isCustomizationScreen) {
    sheetPresentationController.prefersGrabberVisible = NO;
    sheetPresentationController.detents =
        @[ [UISheetPresentationControllerDetent largeDetent] ];
    return;
  }

  sheetPresentationController.prefersGrabberVisible = YES;

  BOOL isNTPRefactorEnabled =
      IsOverflowMenuNTPRefactorEnabled() &&
      IsVisibleURLNewTabPage(
          self.browser->GetWebStateList()->GetActiveWebState());

  NSArray<UISheetPresentationControllerDetent*>* regularDetents;
  if (isNTPRefactorEnabled) {
    __weak UIViewController* weakMenu = menu;
    __weak __typeof(self) weakSelf = self;
    UISheetPresentationControllerDetent* customLargeDetent =
        [UISheetPresentationControllerDetent
            customDetentWithIdentifier:kOverflowMenuNTPPreferredHeightDetentId
                              resolver:^CGFloat(
                                  id<UISheetPresentationControllerDetentResolutionContext>
                                      context) {
                                return [weakSelf
                                    resolveCustomDetentHeightWithContext:context
                                                                    menu:
                                                                        weakMenu];
                              }];
    regularDetents = @[
      [UISheetPresentationControllerDetent mediumDetent], customLargeDetent
    ];
  } else {
    regularDetents = @[
      [UISheetPresentationControllerDetent mediumDetent],
      [UISheetPresentationControllerDetent largeDetent]
    ];
  }

  NSArray<UISheetPresentationControllerDetent*>* largeTextDetents =
      @[ [UISheetPresentationControllerDetent largeDetent] ];

  BOOL hasLargeText = UIContentSizeCategoryIsAccessibilityCategory(
      menu.traitCollection.preferredContentSizeCategory);
  sheetPresentationController.detents =
      hasLargeText ? largeTextDetents : regularDetents;
}

@end
