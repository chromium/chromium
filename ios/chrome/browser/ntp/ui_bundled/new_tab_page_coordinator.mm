// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/ntp/ui_bundled/new_tab_page_coordinator.h"

#import "base/callback_list.h"
#import "base/feature_list.h"
#import "base/metrics/field_trial_params.h"
#import "base/metrics/histogram_functions.h"
#import "base/metrics/histogram_macros.h"
#import "base/metrics/user_metrics.h"
#import "base/metrics/user_metrics_action.h"
#import "base/time/time.h"
#import "components/contextual_search/contextual_search_service.h"
#import "components/contextual_search/contextual_search_session_handle.h"
#import "components/contextual_search/footprints/public/drive_disclaimer_controller.h"
#import "components/feature_engagement/public/event_constants.h"
#import "components/feature_engagement/public/feature_constants.h"
#import "components/feature_engagement/public/tracker.h"
#import "components/feed/core/v2/public/common_enums.h"
#import "components/feed/core/v2/public/ios/pref_names.h"
#import "components/feed/feed_feature_list.h"
#import "components/image_fetcher/ios/ios_image_data_fetcher_wrapper.h"
#import "components/ntp_tiles/most_visited_sites.h"
#import "components/ntp_tiles/pref_names.h"
#import "components/omnibox/browser/aim_eligibility_service.h"
#import "components/omnibox/common/omnibox_features.h"
#import "components/policy/policy_constants.h"
#import "components/pref_registry/pref_registry_syncable.h"
#import "components/prefs/pref_service.h"
#import "components/safety_check/safety_check_pref_names.h"
#import "components/search/search.h"
#import "components/search_engines/template_url_service.h"
#import "components/segmentation_platform/embedder/home_modules/tips_manager/signal_constants.h"
#import "components/signin/public/base/consent_level.h"
#import "components/signin/public/base/signin_metrics.h"
#import "components/signin/public/identity_manager/identity_manager.h"
#import "components/signin/public/identity_manager/objc/identity_manager_observer_bridge.h"
#import "components/signin/public/identity_manager/tribool.h"
#import "components/sync/service/sync_service.h"
#import "ios/chrome/app/app_startup_parameters.h"
#import "ios/chrome/app/profile/profile_init_stage.h"
#import "ios/chrome/app/profile/profile_state.h"
#import "ios/chrome/app/profile/profile_state_observer.h"
#import "ios/chrome/browser/aim/model/ai_mode_button_service_ios.h"
#import "ios/chrome/browser/aim/model/ai_mode_button_service_ios_factory.h"
#import "ios/chrome/browser/aim/model/ios_chrome_aim_eligibility_service_factory.h"
#import "ios/chrome/browser/authentication/account_menu/coordinator/account_menu_coordinator.h"
#import "ios/chrome/browser/authentication/account_menu/coordinator/account_menu_coordinator_delegate.h"
#import "ios/chrome/browser/authentication/account_menu/public/account_menu_constants.h"
#import "ios/chrome/browser/authentication/ui_bundled/continuation.h"
#import "ios/chrome/browser/authentication/ui_bundled/enterprise/enterprise_utils.h"
#import "ios/chrome/browser/authentication/ui_bundled/signin/signin_coordinator.h"
#import "ios/chrome/browser/authentication/ui_bundled/signin/signin_utils.h"
#import "ios/chrome/browser/browser_view/model/browser_view_visibility_notifier_browser_agent.h"
#import "ios/chrome/browser/browser_view/public/browser_view_visibility_state.h"
#import "ios/chrome/browser/bubble/ui_bundled/bubble_view_controller_presenter.h"
#import "ios/chrome/browser/composebox/coordinator/composebox_availability.h"
#import "ios/chrome/browser/composebox/coordinator/composebox_input_state_manager.h"
#import "ios/chrome/browser/composebox/menu/coordinator/composebox_menu_coordinator.h"
#import "ios/chrome/browser/composebox/model/ios_contextual_search_service_factory.h"
#import "ios/chrome/browser/composebox/public/composebox_attachment_selection.h"
#import "ios/chrome/browser/composebox/public/composebox_entrypoint.h"
#import "ios/chrome/browser/composebox/public/composebox_focus_params.h"
#import "ios/chrome/browser/composebox/public/features.h"
#import "ios/chrome/browser/composebox/shared/coordinator/composebox_picker_image_result.h"
#import "ios/chrome/browser/composebox/shared/coordinator/composebox_picker_presenter.h"
#import "ios/chrome/browser/content_suggestions/coordinator/content_suggestions_coordinator.h"
#import "ios/chrome/browser/content_suggestions/coordinator/content_suggestions_delegate.h"
#import "ios/chrome/browser/content_suggestions/coordinator/content_suggestions_mediator.h"
#import "ios/chrome/browser/content_suggestions/magic_stack/ui/magic_stack_collection_view.h"
#import "ios/chrome/browser/content_suggestions/most_visited_tiles/coordinator/most_visited_tiles_mediator.h"
#import "ios/chrome/browser/content_suggestions/tips/model/tips_metrics.h"
#import "ios/chrome/browser/content_suggestions/ui/content_suggestions_collection_utils.h"
#import "ios/chrome/browser/content_suggestions/ui/content_suggestions_commands.h"
#import "ios/chrome/browser/content_suggestions/ui/content_suggestions_consumer.h"
#import "ios/chrome/browser/content_suggestions/ui/content_suggestions_view_controller.h"
#import "ios/chrome/browser/context_menu/ui_bundled/link_preview/link_preview_coordinator.h"
#import "ios/chrome/browser/discover_feed/model/discover_feed_observer_bridge.h"
#import "ios/chrome/browser/discover_feed/model/discover_feed_service.h"
#import "ios/chrome/browser/discover_feed/model/discover_feed_service_factory.h"
#import "ios/chrome/browser/discover_feed/model/discover_feed_visibility_browser_agent.h"
#import "ios/chrome/browser/discover_feed/model/discover_feed_visibility_observer.h"
#import "ios/chrome/browser/discover_feed/model/feed_constants.h"
#import "ios/chrome/browser/favicon/model/ios_chrome_large_icon_cache_factory.h"
#import "ios/chrome/browser/favicon/model/ios_chrome_large_icon_service_factory.h"
#import "ios/chrome/browser/feature_engagement/model/tracker_factory.h"
#import "ios/chrome/browser/google/model/google_logo_service_factory.h"
#import "ios/chrome/browser/history/model/history_service_factory.h"
#import "ios/chrome/browser/home_customization/coordinator/home_customization_coordinator.h"
#import "ios/chrome/browser/home_customization/coordinator/home_customization_delegate.h"
#import "ios/chrome/browser/home_customization/model/home_background_customization_service.h"
#import "ios/chrome/browser/home_customization/model/home_background_customization_service_factory.h"
#import "ios/chrome/browser/home_customization/utils/home_customization_constants.h"
#import "ios/chrome/browser/lens/ui_bundled/lens_entrypoint.h"
#import "ios/chrome/browser/menu/public/menu_histograms.h"
#import "ios/chrome/browser/menu/ui_bundled/browser_action_factory.h"
#import "ios/chrome/browser/metrics/model/activity_reporter.h"
#import "ios/chrome/browser/ntp/model/new_tab_page_tab_helper.h"
#import "ios/chrome/browser/ntp/model/new_tab_page_util.h"
#import "ios/chrome/browser/ntp/search_engine_logo/mediator/search_engine_logo_mediator.h"
#import "ios/chrome/browser/ntp/shared/metrics/feed_metrics_constants.h"
#import "ios/chrome/browser/ntp/shared/metrics/feed_metrics_recorder.h"
#import "ios/chrome/browser/ntp/shared/metrics/home_metrics.h"
#import "ios/chrome/browser/ntp/shared/metrics/new_tab_page_metrics_constants.h"
#import "ios/chrome/browser/ntp/shared/metrics/new_tab_page_metrics_recorder.h"
#import "ios/chrome/browser/ntp/ui_bundled/discover_feed_constants.h"
#import "ios/chrome/browser/ntp/ui_bundled/discover_feed_preview_delegate.h"
#import "ios/chrome/browser/ntp/ui_bundled/feed_control_delegate.h"
#import "ios/chrome/browser/ntp/ui_bundled/feed_header_view_controller.h"
#import "ios/chrome/browser/ntp/ui_bundled/feed_sign_in_promo_delegate.h"
#import "ios/chrome/browser/ntp/ui_bundled/feed_top_section/feed_top_section_coordinator.h"
#import "ios/chrome/browser/ntp/ui_bundled/feed_wrapper_view_controller.h"
#import "ios/chrome/browser/ntp/ui_bundled/home_start_data_source.h"
#import "ios/chrome/browser/ntp/ui_bundled/incognito/incognito_view_controller.h"
#import "ios/chrome/browser/ntp/ui_bundled/new_tab_page_actions_delegate.h"
#import "ios/chrome/browser/ntp/ui_bundled/new_tab_page_component_factory_protocol.h"
#import "ios/chrome/browser/ntp/ui_bundled/new_tab_page_constants.h"
#import "ios/chrome/browser/ntp/ui_bundled/new_tab_page_consumer.h"
#import "ios/chrome/browser/ntp/ui_bundled/new_tab_page_content_delegate.h"
#import "ios/chrome/browser/ntp/ui_bundled/new_tab_page_controller_delegate.h"
#import "ios/chrome/browser/ntp/ui_bundled/new_tab_page_coordinator+Testing.h"
#import "ios/chrome/browser/ntp/ui_bundled/new_tab_page_delegate.h"
#import "ios/chrome/browser/ntp/ui_bundled/new_tab_page_feature.h"
#import "ios/chrome/browser/ntp/ui_bundled/new_tab_page_header_commands.h"
#import "ios/chrome/browser/ntp/ui_bundled/new_tab_page_header_view.h"
#import "ios/chrome/browser/ntp/ui_bundled/new_tab_page_mediator.h"
#import "ios/chrome/browser/ntp/ui_bundled/new_tab_page_redesign_view_controller.h"
#import "ios/chrome/browser/ntp/ui_bundled/new_tab_page_shortcuts_handler.h"
#import "ios/chrome/browser/ntp/ui_bundled/new_tab_page_url_loader_delegate.h"
#import "ios/chrome/browser/ntp/ui_bundled/new_tab_page_utils.h"
#import "ios/chrome/browser/ntp/ui_bundled/new_tab_page_view_controller.h"
#import "ios/chrome/browser/ntp_tiles/model/ios_most_visited_sites_factory.h"
#import "ios/chrome/browser/omnibox/model/omnibox_focus/omnibox_focus_browser_agent.h"
#import "ios/chrome/browser/omnibox/model/placeholder_service/placeholder_service.h"
#import "ios/chrome/browser/omnibox/model/placeholder_service/placeholder_service_factory.h"
#import "ios/chrome/browser/overscroll_actions/ui_bundled/overscroll_actions_controller.h"
#import "ios/chrome/browser/policy/model/policy_util.h"
#import "ios/chrome/browser/popup_menu/overflow_menu/public/features.h"
#import "ios/chrome/browser/safari_data_import/coordinator/safari_data_import_child_coordinator_delegate.h"
#import "ios/chrome/browser/safari_data_import/coordinator/safari_data_import_export_coordinator.h"
#import "ios/chrome/browser/search_engines/model/template_url_service_factory.h"
#import "ios/chrome/browser/shared/coordinator/layout_guide/layout_guide_util.h"
#import "ios/chrome/browser/shared/coordinator/scene/scene_controller.h"
#import "ios/chrome/browser/shared/coordinator/scene/scene_state.h"
#import "ios/chrome/browser/shared/coordinator/scene/state/tab_grid_state.h"
#import "ios/chrome/browser/shared/model/application_context/application_context.h"
#import "ios/chrome/browser/shared/model/browser/browser.h"
#import "ios/chrome/browser/shared/model/prefs/pref_names.h"
#import "ios/chrome/browser/shared/model/profile/profile_ios.h"
#import "ios/chrome/browser/shared/model/web_state_list/web_state_list.h"
#import "ios/chrome/browser/shared/public/commands/browser_coordinator_commands.h"
#import "ios/chrome/browser/shared/public/commands/command_dispatcher.h"
#import "ios/chrome/browser/shared/public/commands/contextual_default_browser_promo_commands.h"
#import "ios/chrome/browser/shared/public/commands/help_commands.h"
#import "ios/chrome/browser/shared/public/commands/lens_commands.h"
#import "ios/chrome/browser/shared/public/commands/omnibox_commands.h"
#import "ios/chrome/browser/shared/public/commands/open_lens_input_selection_command.h"
#import "ios/chrome/browser/shared/public/commands/open_new_tab_command.h"
#import "ios/chrome/browser/shared/public/commands/popup_menu_commands.h"
#import "ios/chrome/browser/shared/public/commands/scene_commands.h"
#import "ios/chrome/browser/shared/public/commands/settings_commands.h"
#import "ios/chrome/browser/shared/public/commands/show_signin_command.h"
#import "ios/chrome/browser/shared/public/commands/snackbar_commands.h"
#import "ios/chrome/browser/shared/public/commands/voice_search_commands.h"
#import "ios/chrome/browser/shared/public/features/features.h"
#import "ios/chrome/browser/shared/public/snackbar/snackbar_message.h"
#import "ios/chrome/browser/shared/public/snackbar/snackbar_message_action.h"
#import "ios/chrome/browser/shared/ui/util/layout_guide_names.h"
#import "ios/chrome/browser/shared/ui/util/uikit_ui_util.h"
#import "ios/chrome/browser/shared/ui/util/util_swift.h"
#import "ios/chrome/browser/sharing/ui_bundled/sharing_coordinator.h"
#import "ios/chrome/browser/sharing/ui_bundled/sharing_params.h"
#import "ios/chrome/browser/signin/model/authentication_service.h"
#import "ios/chrome/browser/signin/model/authentication_service_factory.h"
#import "ios/chrome/browser/signin/model/authentication_service_observer_bridge.h"
#import "ios/chrome/browser/signin/model/capabilities_types.h"
#import "ios/chrome/browser/signin/model/chrome_account_manager_service.h"
#import "ios/chrome/browser/signin/model/chrome_account_manager_service_factory.h"
#import "ios/chrome/browser/signin/model/identity_manager_factory.h"
#import "ios/chrome/browser/signin/model/system_identity_manager.h"
#import "ios/chrome/browser/supervised_user/model/family_link_user_capabilities_observer_bridge.h"
#import "ios/chrome/browser/sync/model/sync_service_factory.h"
#import "ios/chrome/browser/tips_manager/model/tips_manager_ios.h"
#import "ios/chrome/browser/tips_manager/model/tips_manager_ios_factory.h"
#import "ios/chrome/browser/toolbar/legacy/ui_bundled/public/fakebox_focuser.h"
#import "ios/chrome/browser/toolbar/tab_group/coordinator/tab_group_indicator_coordinator.h"
#import "ios/chrome/browser/url_loading/model/url_loading_browser_agent.h"
#import "ios/chrome/browser/url_loading/model/url_loading_params.h"
#import "ios/chrome/browser/web/model/web_navigation_util.h"
#import "ios/chrome/common/NSString+Chromium.h"
#import "ios/chrome/common/material_timing.h"
#import "ios/chrome/common/ui/util/constraints_ui_util.h"
#import "ios/chrome/grit/ios_branded_strings.h"
#import "ios/chrome/grit/ios_strings.h"
#import "ios/web/public/navigation/navigation_context.h"
#import "ios/web/public/navigation/navigation_item.h"
#import "ios/web/public/navigation/navigation_manager.h"
#import "ios/web/public/web_state_observer_bridge.h"
#import "services/network/public/cpp/shared_url_loader_factory.h"
#import "third_party/omnibox_proto/tool_mode.pb.h"
#import "ui/base/l10n/l10n_util_mac.h"

@interface NewTabPageCoordinator () <AccountMenuCoordinatorDelegate,
                                     AuthenticationServiceObserving,
                                     ComposeboxPickerPresenterDelegate,
                                     ContentSuggestionsDelegate,
                                     DiscoverFeedObserverBridgeDelegate,
                                     DiscoverFeedPreviewDelegate,
                                     DiscoverFeedVisibilityObserver,
                                     FamilyLinkUserCapabilitiesObserving,
                                     FeedControlDelegate,
                                     FeedSignInPromoDelegate,
                                     FeedWrapperViewControllerDelegate,
                                     HomeCustomizationDelegate,
                                     HomeStartDataSource,
                                     IdentityManagerObserving,
                                     NewTabPageActionsDelegate,
                                     NewTabPageContentDelegate,
                                     NewTabPageDelegate,
                                     NewTabPageHeaderCommands,
                                     NewTabPageShortcutsHandler,
                                     NewTabPageURLLoaderDelegate,
                                     OverscrollActionsControllerDelegate,
                                     ProfileStateObserver,
                                     SafariDataImportChildCoordinatorDelegate,
                                     SceneStateObserver,
                                     TabGridStateObserving> {
  // Observes changes in the IdentityManager.
  std::unique_ptr<signin::IdentityManagerObserverBridge>
      _identityObserverBridge;

  // Observes changes in the DiscoverFeed.
  std::unique_ptr<DiscoverFeedObserverBridge> _discoverFeedObserverBridge;

  // Observer for auth service status changes.
  std::unique_ptr<AuthenticationServiceObserverBridge>
      _authServiceObserverBridge;

  // Observer to track changes to supervision-related capabilities.
  std::unique_ptr<supervised_user::FamilyLinkUserCapabilitiesObserverBridge>
      _familyLinkUserCapabilitiesObserverBridge;

  BubbleViewControllerPresenter* _fakeboxLensIconBubblePresenter;
  BubbleViewControllerPresenter* _aimBubblePresenter;
  BubbleViewControllerPresenter* _customizationButtonBubblePresenter;

  // Whether to present the customization button IPH bubble when the
  // customization menu is dismissed.
  BOOL _presentCustomizationButtonBubbleOnDismiss;
}

// Coordinator for the ContentSuggestions.
@property(nonatomic, strong)
    ContentSuggestionsCoordinator* contentSuggestionsCoordinator;

// View controller for the regular NTP.
@property(nonatomic, strong) NewTabPageViewController* NTPViewController;

// View controller for the redesigned NTP.
@property(nonatomic, strong)
    NewTabPageRedesignViewController* NTPRedesignViewController;

// Mediator owned by this coordinator.
@property(nonatomic, strong) NewTabPageMediator* NTPMediator;

// View controller wrapping the feed.
@property(nonatomic, strong)
    FeedWrapperViewController* feedWrapperViewController;

// View controller for the incognito NTP.
@property(nonatomic, strong) IncognitoViewController* incognitoViewController;

// The timetick of the last time the NTP was displayed.
@property(nonatomic, assign) base::TimeTicks didAppearTime;

// Tracks the visibility of the NTP to report NTP usage metrics.
// True if the NTP view is currently displayed to the user.
// Redefined to readwrite.
@property(nonatomic, assign, readwrite) BOOL visible;

// The ViewController displayed by this Coordinator. This is the returned
// ViewController and will contain the `containedViewController` (Which can
// change depending on Feed visibility).
@property(nonatomic, strong) UIViewController* containerViewController;

// The coordinator contained ViewController.
@property(nonatomic, strong) UIViewController* containedViewController;

// PrefService used by this Coordinator.
@property(nonatomic, assign) PrefService* prefService;

// The view controller representing the feed.
@property(nonatomic, weak) UIViewController* feedViewController;

// The Coordinator to display previews for Discover feed websites. It also
// handles the actions related to them.
@property(nonatomic, strong) LinkPreviewCoordinator* linkPreviewCoordinator;

// The view controller representing the NTP feed header.
@property(nonatomic, strong) FeedHeaderViewController* feedHeaderViewController;

// Authentication Service for the user's signed-in state.
@property(nonatomic, assign) AuthenticationService* authService;

// TemplateURL used to get the search engine.
@property(nonatomic, assign) TemplateURLService* templateURLService;

// DiscoverFeed Service to display the Feed.
@property(nonatomic, assign) DiscoverFeedService* discoverFeedService;

// Metrics recorder for actions relating to the feed.
@property(nonatomic, weak) FeedMetricsRecorder* feedMetricsRecorder;

// The header view containing the fake omnibox and logo.
@property(nonatomic, strong) NewTabPageHeaderView* headerView;

// Coordinator for Feed top section.
@property(nonatomic, strong)
    FeedTopSectionCoordinator* feedTopSectionCoordinator;

// The Webstate associated with this coordinator.
@property(nonatomic, assign) web::WebState* webState;

// Returns `YES` if the coordinator is started.
@property(nonatomic, assign) BOOL started;

// Contains a factory which can generate NTP components which are initialized
// on `start`.
@property(nonatomic, strong) id<NewTabPageComponentFactoryProtocol>
    componentFactory;

// Recorder for new tab page metrics.
@property(nonatomic, strong) NewTabPageMetricsRecorder* NTPMetricsRecorder;

@end

@implementation NewTabPageCoordinator {
  // IdentityManager for the primary account info.
  raw_ptr<signin::IdentityManager> _identityManager;
  // Mediator for the Most Visited Tiles.
  MostVisitedTilesMediator* _mostVisitedTilesMediator;
  // Coordinator in charge of handling sharing use cases.
  SharingCoordinator* _sharingCoordinator;
  // Coordinator for presenting the Home customization menu.
  HomeCustomizationCoordinator* _customizationCoordinator;
  // Coordinator for the tab group indicator.
  TabGroupIndicatorCoordinator* _tabGroupIndicatorCoordinator;
  // Indicates whether the fakebox was tapped as part of an omnibox focus event.
  BOOL _fakeboxTapped;
  // The account menu coordinator.
  AccountMenuCoordinator* _accountMenuCoordinator;
  // Service to check for AI mode eligibility.
  raw_ptr<AimEligibilityService> _aimEligibilityService;
  // The sign in coordinator displayed on top of the NTP.
  SigninCoordinator* _signinCoordinator;
  // Logo mediator to display the doodle on the NTP.
  SearchEngineLogoMediator* _searchEngineLogoMediator;
  // The Safari data import used by the content suggestions.
  SafariDataImportExportCoordinator* _safariDataImportExportCoordinator;
  ActivityReporterWithIncognito* _activityReporter;
  // The coordinator showing the multimodal composebox menu.
  ComposeboxMenuCoordinator* _composeboxMenuCoordinator;
  // Presenter for composebox pickers (e.g. photo library gallery).
  ComposeboxPickerPresenter* _composeboxPickerPresenter;
  // Session handle for contextual search.
  std::unique_ptr<contextual_search::ContextualSearchSessionHandle>
      _contextualSearchSession;
  // Manages state for composebox inputs and limits.
  ComposeboxInputStateManager* _composeboxInputStateManager;
  // Shared URL loader factory for network requests.
  scoped_refptr<network::SharedURLLoaderFactory> _sharedURLLoaderFactory;
  // Subscription for browser view visibility state changes.
  base::CallbackListSubscription _browserViewVisibilityStateChangedSubscription;
  // Whether the browser view is currently obscured by an overlay (such as the
  // omnibox popup, voice search, or a modal).
  BOOL _isBrowserViewObscured;
}

@synthesize baseViewController = _baseViewController;

#pragma mark - ChromeCoordinator

- (instancetype)initWithBrowser:(Browser*)browser
               componentFactory:
                   (id<NewTabPageComponentFactoryProtocol>)componentFactory {
  DCHECK(browser);
  self = [super initWithBaseViewController:nil browser:browser];
  if (self) {
    _componentFactory = componentFactory;
    _containerViewController = [[UIViewController alloc] init];
    _canfocusAccessibilityOmniboxWhenViewAppears = YES;
    _activityReporter = [[ActivityReporterWithIncognito alloc]
        initWithDomain:ActivityReportDomainNtp];
  }
  return self;
}

- (void)dealloc {
  CHECK(!self.started);
  CHECK(!_authServiceObserverBridge);
}

- (void)start {
  if (self.started) {
    return;
  }

  DCHECK(self.browser);
  DCHECK(!self.contentSuggestionsCoordinator);

  self.webState = self.browser->GetWebStateList()->GetActiveWebState();
  DCHECK(self.webState);
  DCHECK(IsVisibleURLNewTabPage(self.webState));

  // Start observing SceneState changes.
  SceneState* sceneState = self.browser->GetSceneState();
  [sceneState addObserver:self];
  [sceneState.tabGridState addObserver:self];

  // Configures incognito NTP if user is in incognito mode.
  if (self.isOffTheRecord) {
    DCHECK(!self.incognitoViewController);
    self.incognitoViewController = [[IncognitoViewController alloc] init];
    self.incognitoViewController.URLLoaderDelegate = self;
    self.started = YES;
    return;
  }

  // NOTE: anything that executes below WILL NOT execute for OffTheRecord
  // browsers!

  [self initializeServices];
  [self initializeNTPComponents];

  [self configureNTPMediator];
  [self configureHeaderView];
  if ([self.NTPMediator isFeedHeaderVisible]) {
    [self configureFeedAndHeader];
  }
  [self configureContentSuggestionsCoordinator];
  self.feedMetricsRecorder.NTPActionsDelegate = self;
  [self configureNTPViewController];

  id<PopupMenuCommands> popupMenuHandler = HandlerForProtocol(
      self.browser->GetCommandDispatcher(), PopupMenuCommands);
  [self setBlueDotVisible:[popupMenuHandler hasBlueDotForOverflowMenu]];

  [self configureTabGroupIndicator];

  [self startObservers];

  ProfileState* profileState = sceneState.profileState;
  [profileState addObserver:self];

  // Do not focus on omnibox for voice over if there are other screens to
  // show or if the caller requested for this focus to not happen.
  BOOL appInitializing = profileState.initStage < ProfileInitStage::kFinal;
  if (appInitializing || !self.canfocusAccessibilityOmniboxWhenViewAppears) {
    if (IsNTPRedesignEnabled()) {
      self.NTPRedesignViewController.focusAccessibilityOmniboxWhenViewAppears =
          NO;
    } else {
      self.NTPViewController.focusAccessibilityOmniboxWhenViewAppears = NO;
    }
  }

  // Update the feed if the account is subject to parental controls.
  signin::Tribool capability =
      supervised_user::IsPrimaryAccountSubjectToParentalControls(
          _identityManager);
  [self updateFeedWithIsSupervisedUser:(capability == signin::Tribool::kTrue)];

  // Ensure the initial background is applied after all components have been
  // set up.
  [self.NTPMediator updateBackground];

  self.started = YES;
}

- (void)stop {
  self.willFocusOmniboxAfterNewTabAnimation = NO;
  _isBrowserViewObscured = NO;
  _browserViewVisibilityStateChangedSubscription = {};
  if (IsNTPRedesignEnabled()) {
    [_mostVisitedTilesMediator disconnect];
    _mostVisitedTilesMediator = nil;
  }

  if (!self.started) {
    return;
  }

  [_activityReporter reportInactive];

  _webState = nullptr;

  SceneState* sceneState = self.browser->GetSceneState();
  [sceneState removeObserver:self];
  [sceneState.tabGridState removeObserver:self];

  if (self.isOffTheRecord) {
    self.incognitoViewController = nil;
    self.started = NO;
    return;
  }

  // NOTE: anything that executes below WILL NOT execute for OffTheRecord
  // browsers!

  [sceneState.profileState removeObserver:self];

  [_searchEngineLogoMediator disconnect];
  _searchEngineLogoMediator = nil;

  [_tabGroupIndicatorCoordinator stop];
  _tabGroupIndicatorCoordinator = nil;

  [self stopMenuCoordinator];

  [self.contentSuggestionsCoordinator stop];
  self.contentSuggestionsCoordinator = nil;
  self.headerView = nil;
  // Remove before nil to ensure View Hierarchy doesn't hold last strong
  // reference.
  [self.containedViewController willMoveToParentViewController:nil];
  [self.containedViewController.view removeFromSuperview];
  [self.containedViewController removeFromParentViewController];
  self.containedViewController = nil;
  [self.NTPViewController invalidate];
  self.NTPViewController = nil;
  [self.NTPRedesignViewController invalidate];
  self.NTPRedesignViewController = nil;
  self.feedHeaderViewController.NTPDelegate = nil;
  self.feedHeaderViewController = nil;
  [_feedTopSectionCoordinator stop];
  _feedTopSectionCoordinator = nil;
  [self stopAccountMenuCoordinator];
  [self stopSigninCoordinator];

  self.NTPMetricsRecorder = nil;

  [self.linkPreviewCoordinator stop];
  self.linkPreviewCoordinator = nil;

  self.authService = nil;
  self.templateURLService = nil;
  self.prefService = nil;
  _aimEligibilityService = nullptr;

  [self.NTPMediator shutdown];
  self.NTPMediator = nil;

  if (self.feedViewController) {
    self.discoverFeedService->RemoveFeedViewController(self.feedViewController);
  }
  self.feedWrapperViewController = nil;
  self.feedViewController = nil;
  self.feedMetricsRecorder.NTPActionsDelegate = nil;
  self.feedMetricsRecorder = nil;

  _familyLinkUserCapabilitiesObserverBridge.reset();
  _discoverFeedObserverBridge.reset();
  _identityObserverBridge.reset();
  _authServiceObserverBridge.reset();
  [self clearPresentedState];

  [_customizationCoordinator stop];
  _customizationCoordinator = nil;

  [_safariDataImportExportCoordinator stop];
  _safariDataImportExportCoordinator = nil;

  [_fakeboxLensIconBubblePresenter dismissAnimated:NO];
  _fakeboxLensIconBubblePresenter = nil;

  [_aimBubblePresenter dismissAnimated:NO];
  _aimBubblePresenter = nil;

  [_customizationButtonBubblePresenter dismissAnimated:NO];
  _customizationButtonBubblePresenter = nil;

  _identityManager = nullptr;
  _sharedURLLoaderFactory = nullptr;

  switch (GetAimButtonRefactorArm()) {
    case AimButtonRefactorArm::kFocusComposeboxAimQuickAction:
    case AimButtonRefactorArm::kImageGenerationQuickAction:
    case AimButtonRefactorArm::kAttachImageQuickAction:
    case AimButtonRefactorArm::kGenerateAndAttachQuickActions:
      [_composeboxInputStateManager disconnect];
      _composeboxInputStateManager = nil;
      _contextualSearchSession.reset();
      break;
    case AimButtonRefactorArm::kAimAsModule:
    case AimButtonRefactorArm::kAimAsMvt:
    case AimButtonRefactorArm::kNoChips:
    case AimButtonRefactorArm::kDisabled:
      break;
  }

  self.started = NO;
}

#pragma mark - Public

- (void)stopIfNeeded {
  WebStateList* webStateList = self.browser->GetWebStateList();
  for (int i = 0; i < webStateList->count(); i++) {
    if (IsVisibleURLNewTabPage(webStateList->GetWebStateAt(i))) {
      return;
    }
  }
  // No active NTPs were found.
  [self stop];
}

- (BOOL)isNTPActiveForCurrentWebState {
  return IsVisibleURLNewTabPage(self.webState);
}

- (BOOL)isScrolledToTop {
  if (IsNTPRedesignEnabled()) {
    return [self.NTPRedesignViewController isScrolledToTop];
  }
  if (!self.webState) {
    return YES;
  }
  NewTabPageTabHelper* NTPHelper =
      NewTabPageTabHelper::FromWebState(self.webState);
  return NTPHelper && NTPHelper->IsScrolledToTop();
}

- (void)scrollToTop {
  if (IsNTPRedesignEnabled()) {
    [self.NTPRedesignViewController scrollToTopAnimated:YES];
    return;
  }
  [self.NTPViewController setContentOffsetToTop];
}

- (void)willUpdateSnapshot {
  if (self.contentSuggestionsCoordinator.started) {
    if (!IsNTPRedesignEnabled()) {
      [self.NTPViewController willUpdateSnapshot];
    }
  }
}

- (void)reload {
  if (self.isOffTheRecord) {
    return;
  }
  [self.contentSuggestionsCoordinator refresh];
  // Call this before RefreshFeed() to ensure some NTP state configs are reset
  // before callbacks in repsonse to a feed refresh are called, ensuring the NTP
  // returns to a state at the top of the surface upon refresh.
  if (!IsNTPRedesignEnabled()) {
    [self.NTPViewController resetStateUponReload];
  }
  self.discoverFeedService->RefreshFeed(
      FeedRefreshTrigger::kForegroundUserTriggered);
}

- (void)locationBarDidBecomeFirstResponder {
  if (!IsNTPRedesignEnabled()) {
    [self.NTPViewController omniboxDidBecomeFirstResponder];
  }
}

- (void)locationBarWillResignFirstResponder {
  if (!IsNTPRedesignEnabled()) {
    [self.NTPViewController omniboxWillResignFirstResponder];
  }
}

- (void)locationBarDidResignFirstResponder {
  if (!IsNTPRedesignEnabled()) {
    [self.NTPViewController omniboxDidEndEditing];
  }
  if (self.isNTPActiveForCurrentWebState) {
    [self.contentSuggestionsCoordinator
            logDeferredEphemeralCardVisibilityIfNeeded];
  }
}

- (void)handleFeedModelDidEndUpdates:(FeedLayoutUpdateType)updateType {
  if (!self.feedViewController) {
    return;
  }
  if (!IsNTPRedesignEnabled()) {
    [self.NTPViewController feedLayoutDidEndUpdatesWithType:updateType];
  }
}

- (void)didNavigateToNTPInWebState:(web::WebState*)webState {
  CHECK(self.started);
  self.webState = webState;
  [self restoreNTPScrollPosition];
  [self updateNTPIsVisible:YES];
  [self updateStartForVisibilityChange:YES];
  [self maybeShowContextualDefaultBrowserPromo];
}

- (void)didNavigateAwayFromNTP {
  [self cancelOmniboxEdit];
  [self dismissCustomizationMenu];
  [self.NTPMediator saveNTPScrollPositionForWebState:self.webState];
  [self updateNTPIsVisible:NO];
  [self updateStartForVisibilityChange:NO];
  self.webState = nullptr;
}

- (BOOL)isFakeboxPinned {
  if (self.isOffTheRecord) {
    return YES;
  }
  if (IsNTPRedesignEnabled()) {
    return NO;
  }
  return self.NTPViewController.isFakeboxPinned;
}

- (void)presentLensIconBubble {
  if (!self.isScrolledToTop) {
    __weak __typeof(self) weakSelf = self;
    [UIView animateWithDuration:kMaterialDuration1
        animations:^{
          [weakSelf setContentOffsetToTop];
        }
        completion:^(BOOL finished) {
          [weakSelf presentLensIconBubbleNow];
        }];
    return;
  }

  [self presentLensIconBubbleNow];
}

- (void)presentAIModeBubble {
  if (!IsLevelUpEnabled()) {
    return;
  }

  if (!self.isScrolledToTop) {
    __weak __typeof(self) weakSelf = self;
    [UIView animateWithDuration:kMaterialDuration1
        animations:^{
          [weakSelf setContentOffsetToTop];
        }
        completion:^(BOOL finished) {
          [weakSelf presentAIModeBubbleNow];
        }];
    return;
  }

  [self presentAIModeBubbleNow];
}

- (BOOL)isFeedVisible {
  return [self.NTPMediator isFeedHeaderVisible] && self.feedViewController;
}

- (void)clearPresentedState {
  [self.contentSuggestionsCoordinator clearPresentedState];
  [self stopSharingCoordinator];
  [self stopAccountMenuCoordinator];
  [self stopSigninCoordinator];
  [self dismissCustomizationMenu];
  [self dismissMultimodalActionsMenu];

  if (AreAimMerchandisingQuickActionsEnabled()) {
    [self dismissComposeboxPicker];
  }
}

- (void)dismissComposeboxPicker {
  CHECK(AreAimMerchandisingQuickActionsEnabled());
  [_composeboxPickerPresenter dismissPicker];
  _composeboxPickerPresenter.delegate = nil;
  _composeboxPickerPresenter = nil;
}

- (void)setBlueDotVisible:(BOOL)visible {
  [self.headerView setOverflowMenuBlueDot:visible];
}

#pragma mark - Initializers

// Gets all NTP services from the profile.
- (void)initializeServices {
  ProfileIOS* profile = self.profile;
  _identityManager = IdentityManagerFactory::GetForProfile(profile);
  self.authService = AuthenticationServiceFactory::GetForProfile(profile);
  self.templateURLService =
      ios::TemplateURLServiceFactory::GetForProfile(profile);
  self.discoverFeedService = DiscoverFeedServiceFactory::GetForProfile(profile);
  self.prefService = profile->GetPrefs();
  _aimEligibilityService =
      IOSChromeAimEligibilityServiceFactory::GetForProfile(self.profile);
}

// Starts all NTP observers.
- (void)startObservers {
  DCHECK(self.prefService);
  DCHECK(self.headerView);

  // Start observing IdentityManager.
  _identityObserverBridge =
      std::make_unique<signin::IdentityManagerObserverBridge>(_identityManager,
                                                              self);

  // Start observing Family Link user capabilities.
  _familyLinkUserCapabilitiesObserverBridge = std::make_unique<
      supervised_user::FamilyLinkUserCapabilitiesObserverBridge>(
      _identityManager, self);

  // Start observing DiscoverFeedService.
  _discoverFeedObserverBridge = std::make_unique<DiscoverFeedObserverBridge>(
      self, self.discoverFeedService);

  // Start observing Authentication service.
  _authServiceObserverBridge =
      std::make_unique<AuthenticationServiceObserverBridge>(self.authService,
                                                            self);

  BrowserViewVisibilityNotifierBrowserAgent* visibilityNotifier =
      BrowserViewVisibilityNotifierBrowserAgent::FromBrowser(self.browser);
  if (visibilityNotifier) {
    __weak __typeof(self) weakSelf = self;
    _browserViewVisibilityStateChangedSubscription =
        visibilityNotifier->RegisterBrowserVisibilityStateChangedCallback(
            base::BindRepeating(^(BrowserViewVisibilityState currentState,
                                  BrowserViewVisibilityState previousState) {
              [weakSelf browserViewDidChangeToVisibilityState:currentState
                                                    fromState:previousState];
            }));
  }
}

// Creates all the NTP components.
- (void)initializeNTPComponents {
  Browser* browser = self.browser;
  ProfileIOS* profile = browser->GetProfile();
  web::WebState* webState = browser->GetWebStateList()->GetActiveWebState();
  TemplateURLService* templateURLService =
      ios::TemplateURLServiceFactory::GetForProfile(profile);
  GoogleLogoService* logoService =
      GoogleLogoServiceFactory::GetForProfile(profile);
  UrlLoadingBrowserAgent* URLLoadingBrowserAgent =
      UrlLoadingBrowserAgent::FromBrowser(browser);
  _sharedURLLoaderFactory = profile->GetSharedURLLoaderFactory();
  BOOL offTheRecord = profile->IsOffTheRecord();
  _searchEngineLogoMediator =
      [[SearchEngineLogoMediator alloc] initWithWebState:webState
                                      templateURLService:templateURLService
                                             logoService:logoService
                                  URLLoadingBrowserAgent:URLLoadingBrowserAgent
                                  sharedURLLoaderFactory:_sharedURLLoaderFactory
                                            offTheRecord:offTheRecord];
  id<NewTabPageComponentFactoryProtocol> componentFactory =
      self.componentFactory;
  if (IsNTPRedesignEnabled()) {
    self.NTPRedesignViewController =
        [[NewTabPageRedesignViewController alloc] init];
  } else {
    self.NTPViewController = [componentFactory NTPViewController];
  }
  self.headerView = [componentFactory headerViewForProfile:self.profile];
  self.NTPMediator = [componentFactory NTPMediatorForBrowser:browser
                                    identityDiscImageUpdater:nil];
  self.contentSuggestionsCoordinator =
      [componentFactory contentSuggestionsCoordinatorForBrowser:browser];
  self.feedMetricsRecorder =
      [componentFactory feedMetricsRecorderForBrowser:browser];
  self.NTPMetricsRecorder = [[NewTabPageMetricsRecorder alloc] init];

  if (IsNTPRedesignEnabled()) {
    self.NTPRedesignViewController.mutator = self.NTPMediator;
  } else {
    self.NTPViewController.headerView = self.headerView;
    self.NTPViewController.mutator = self.NTPMediator;
  }

  if (IsPlusButtonInFakeboxEnabled()) {
    [self createMenuCoordinator];
  }

  switch (GetAimButtonRefactorArm()) {
    case AimButtonRefactorArm::kFocusComposeboxAimQuickAction:
    case AimButtonRefactorArm::kImageGenerationQuickAction:
    case AimButtonRefactorArm::kAttachImageQuickAction:
    case AimButtonRefactorArm::kGenerateAndAttachQuickActions:
      [self createComposeboxInputStateManager];
      break;
    case AimButtonRefactorArm::kAimAsModule:
    case AimButtonRefactorArm::kAimAsMvt:
    case AimButtonRefactorArm::kNoChips:
    case AimButtonRefactorArm::kDisabled:
      break;
  }
}

// Create instance of composeboxInputStateManager for AIM quick actions.
- (void)createComposeboxInputStateManager {
  CHECK(AreAimMerchandisingQuickActionsEnabled() ||
        GetAimButtonRefactorArm() ==
            AimButtonRefactorArm::kFocusComposeboxAimQuickAction);

  ProfileIOS* profile = self.browser->GetProfile();

  contextual_search::ContextualSearchService* service =
      ContextualSearchServiceFactory::GetForProfile(profile);
  if (service) {
    auto configParams = std::make_unique<
        contextual_search::ContextualSearchContextController::ConfigParams>();
    _contextualSearchSession = service->CreateSession(
        std::move(configParams),
        contextual_search::ContextualSearchSource::kNewTabPage,
        lens::LensOverlayInvocationSource::kNtpContextualQuery);
  }

  _composeboxInputStateManager = [[ComposeboxInputStateManager alloc]
       initWithWebStateList:self.browser->GetWebStateList()
                prefService:self.prefService
      aimEligibilityService:_aimEligibilityService
            identityManager:_identityManager
         templateURLService:self.templateURLService
              sessionHandle:_contextualSearchSession.get()
                 entrypoint:ComposeboxEntrypoint::kOther
                isIncognito:profile->IsOffTheRecord()];
}

#pragma mark - Configurators

// Creates and configures the feed and feed header based on user prefs.
- (void)configureFeedAndHeader {
  CHECK([self.NTPMediator isFeedHeaderVisible]);
  CHECK([self activeViewController]);

  if (!self.feedHeaderViewController) {
    self.feedHeaderViewController =
        [self.componentFactory feedHeaderViewController];
  }

  self.feedHeaderViewController.feedControlDelegate = self;
  self.feedHeaderViewController.NTPDelegate = self;
  self.feedHeaderViewController.feedMetricsRecorder = self.feedMetricsRecorder;

  // Requests feeds here if the correct flags and prefs are enabled.
  if ([self.NTPMediator isFeedHeaderVisible]) {
    self.feedViewController = [self.componentFactory
             discoverFeedForBrowser:self.browser
        viewControllerConfiguration:[self feedViewControllerConfiguration]];
  }
}

// Configures `self.headerView`.
- (void)configureHeaderView {
  NewTabPageHeaderView* headerView = self.headerView;
  DCHECK(headerView);
  DCHECK(self.NTPMediator);
  DCHECK(self.NTPMetricsRecorder);

  headerView.isGoogleDefaultSearchEngine = [self isGoogleDefaultSearchEngine];

  CommandDispatcher* dispatcher = self.browser->GetCommandDispatcher();
  headerView.fakeboxFocuserHandler =
      HandlerForProtocol(dispatcher, FakeboxFocuser);
  headerView.helpHandler = HandlerForProtocol(dispatcher, HelpCommands);

  headerView.NTPShortcutsHandler = self;

  headerView.commandHandler = self;
  headerView.delegate =
      (id<NewTabPageHeaderViewDelegate>)[self activeViewController];
  headerView.layoutGuideCenter = LayoutGuideCenterForBrowser(self.browser);
  headerView.scribbleForwardingTarget =
      [self.toolbarDelegate fakeboxScribbleForwardingTarget];
  headerView.mutator = self.NTPMediator;
  [headerView setupSubviews];
  if (IsNTPRedesignEnabled()) {
    self.NTPRedesignViewController.searchEngineLogoView =
        _searchEngineLogoMediator.view;
    _searchEngineLogoMediator.consumer = self.NTPRedesignViewController;
  } else {
    _searchEngineLogoMediator.consumer = headerView;
    headerView.searchEngineLogoView = _searchEngineLogoMediator.view;
  }

  if (!IsComposeboxPlusButtonBottomSheet() &&
      IsPlusButtonMenuInFakeboxEnabled()) {
    UIMenu* menu = [_composeboxMenuCoordinator createMenu];
    [headerView setPlusButtonMenu:menu];
  }
}

// Configures `self.contentSuggestionsCoordinator`.
- (void)configureContentSuggestionsCoordinator {
  self.contentSuggestionsCoordinator.webState = self.webState;
  self.contentSuggestionsCoordinator.delegate = self;
  self.contentSuggestionsCoordinator.NTPActionsDelegate = self;
  self.contentSuggestionsCoordinator.homeStartDataSource = self;
  self.contentSuggestionsCoordinator.customizationDelegate = self;
  if (IsNTPRedesignEnabled()) {
    ProfileIOS* profile = self.profile;
    favicon::LargeIconService* largeIconService =
        IOSChromeLargeIconServiceFactory::GetForProfile(profile);
    LargeIconCache* cache =
        IOSChromeLargeIconCacheFactory::GetForProfile(profile);
    std::unique_ptr<ntp_tiles::MostVisitedSites> mostVisitedFactory =
        IOSMostVisitedSitesFactory::NewForBrowserState(profile);
    history::HistoryService* historyService =
        ios::HistoryServiceFactory::GetForProfile(profile);
    feature_engagement::Tracker* engagementTracker =
        feature_engagement::TrackerFactory::GetForProfile(profile);
    ChromeAccountManagerService* accountManagerService =
        ChromeAccountManagerServiceFactory::GetForProfile(profile);

    AIModeButtonServiceIOS* aimButtonService =
        GetAimButtonRefactorArm() == AimButtonRefactorArm::kAimAsMvt
            ? AIModeButtonServiceIOSFactory::GetForProfile(profile)
            : nil;
    _mostVisitedTilesMediator = [[MostVisitedTilesMediator alloc]
        initWithMostVisitedSite:std::move(mostVisitedFactory)
                 historyService:historyService
                    prefService:profile->GetPrefs()
               largeIconService:largeIconService
                 largeIconCache:cache
         URLLoadingBrowserAgent:UrlLoadingBrowserAgent::FromBrowser(
                                    self.browser)
          accountManagerService:accountManagerService
              engagementTracker:engagementTracker
              layoutGuideCenter:LayoutGuideCenterForBrowser(self.browser)
            aiModeButtonService:aimButtonService];
    _mostVisitedTilesMediator.contentSuggestionsDelegate =
        self.contentSuggestionsCoordinator.delegate;
    _mostVisitedTilesMediator.actionFactory = [[BrowserActionFactory alloc]
        initWithBrowser:self.browser
               scenario:kMenuScenarioHistogramMostVisitedEntry];
    _mostVisitedTilesMediator.snackbarHandler = HandlerForProtocol(
        self.browser->GetCommandDispatcher(), SnackbarCommands);
    _mostVisitedTilesMediator.helpHandler =
        HandlerForProtocol(self.browser->GetCommandDispatcher(), HelpCommands);
    _mostVisitedTilesMediator.NTPActionsDelegate = self;
    _mostVisitedTilesMediator.consumer = self.NTPRedesignViewController;
  }

  [self.contentSuggestionsCoordinator start];
}

// Configures `self.NTPMediator`.
- (void)configureNTPMediator {
  NewTabPageMediator* NTPMediator = self.NTPMediator;
  DCHECK(NTPMediator);
  NTPMediator.webState = self.webState;
  NTPMediator.feedVisibilityObserver = self;
  NTPMediator.feedControlDelegate = self;
  NTPMediator.NTPContentDelegate = self;
  if (IsNTPRedesignEnabled()) {
    NTPMediator.headerConsumer = self.NTPRedesignViewController;
    NTPMediator.consumer = self.NTPRedesignViewController;
  } else {
    NTPMediator.headerConsumer = self.headerView;
    NTPMediator.consumer = self.NTPViewController;
    NTPMediator.scrollConsumer = self.NTPViewController;
  }
  PlaceholderService* placeholderService =
      ios::PlaceholderServiceFactory::GetForProfile(self.profile);
  NTPMediator.placeholderService = placeholderService;
  if (IsNTPRedesignEnabled()) {
    NTPMediator.imageUpdater = self.NTPRedesignViewController;
  } else {
    NTPMediator.imageUpdater = self.headerView;
  }
  NTPMediator.logoMediator = _searchEngineLogoMediator;
  if (AreAimMerchandisingQuickActionsEnabled()) {
    NTPMediator.composeboxInputStateManager = _composeboxInputStateManager;
  }

  [NTPMediator setUp];
}

// Binds properties to the New Tab Page view controller.
- (void)configureViewControllerProperties:
    (NewTabPageViewController*)NTPViewController {
  NTPViewController.layoutGuideCenter =
      LayoutGuideCenterForBrowser(self.browser);
  NTPViewController.mutator = self.NTPMediator;
  NTPViewController.feedHeaderViewController = self.feedHeaderViewController;
  NTPViewController.headerView = self.headerView;
  NTPViewController.magicStackCollectionView =
      self.contentSuggestionsCoordinator.magicStackCollectionView;
  NTPViewController.contentSuggestionsViewController =
      self.contentSuggestionsCoordinator.viewController;
  NTPViewController.NTPShortcutsHandler = self;
  NTPViewController.feedVisible = [self isFeedVisible];
  NTPViewController.feedTopSectionVisible =
      self.feedTopSectionCoordinator.feedTopSectionVisible;
  NTPViewController.feedTopSectionViewController =
      self.feedTopSectionCoordinator.viewController;
  NTPViewController.feedWrapperViewController = self.feedWrapperViewController;
  NTPViewController.overscrollDelegate = self;
  NTPViewController.NTPContentDelegate = self;
  NTPViewController.feedMetricsRecorder = self.feedMetricsRecorder;
  NTPViewController.helpHandler =
      HandlerForProtocol(self.browser->GetCommandDispatcher(), HelpCommands);
}

// Configures `self.NTPViewController` and sets it up as the main ViewController
// managed by this Coordinator.
- (void)configureNTPViewController {
  if (IsNTPRedesignEnabled()) {
    self.NTPRedesignViewController.NTPContentDelegate = self;
    self.NTPRedesignViewController.headerCommandsHandler = self;
    self.NTPRedesignViewController.feedViewController = self.feedViewController;
    self.NTPRedesignViewController.feedTopSectionVisible =
        self.feedTopSectionCoordinator.feedTopSectionVisible;
    self.NTPRedesignViewController.feedTopSectionViewController =
        self.feedTopSectionCoordinator.viewController;
    self.NTPRedesignViewController.magicStackViewController =
        self.contentSuggestionsCoordinator.magicStackCollectionView;
    self.NTPRedesignViewController.NTPShortcutsHandler = self;
    feature_engagement::Tracker* tracker =
        feature_engagement::TrackerFactory::GetForProfile(self.profile);
    BOOL showLensBadge =
        tracker && tracker->ShouldTriggerHelpUI(
                       feature_engagement::kIPHiOSHomepageLensNewBadge);
    self.NTPRedesignViewController.useNewBadgeForLensButton = showLensBadge;
    BOOL showCustomizationBadge =
        tracker &&
        tracker->ShouldTriggerHelpUI(
            feature_engagement::kIPHiOSHomepageCustomizationNewBadge);
    self.NTPRedesignViewController.useNewBadgeForCustomizationMenu =
        showCustomizationBadge;
    self.NTPRedesignViewController.layoutGuideCenter =
        LayoutGuideCenterForBrowser(self.browser);
    [self configureMainViewControllerUsing:self.NTPRedesignViewController];
    return;
  }

  DCHECK(self.NTPViewController);

  self.feedWrapperViewController = [self.componentFactory
      feedWrapperViewControllerWithDelegate:self
                         feedViewController:self.feedViewController];
  self.NTPMediator.contentCollectionView =
      self.feedWrapperViewController.contentCollectionView;
  self.NTPMediator.screenSize =
      self.browser->GetSceneState().scene.screen.bounds.size;

  [self configureViewControllerProperties:self.NTPViewController];

  [self configureMainViewControllerUsing:self.NTPViewController];
}

// Configures the `_tabGroupIndicatorCoordinator` and sets the
// `tabGroupIndicatorView` to the `headerViewController`.
- (void)configureTabGroupIndicator {
  // The `_tabGroupIndicatorCoordinator` should be configured after the
  // `AdaptiveToolbarCoordinator` to gain access to the `NTPViewController`.
  UIViewController* baseVC = [self activeViewController];
  _tabGroupIndicatorCoordinator = [[TabGroupIndicatorCoordinator alloc]
      initWithBaseViewController:baseVC
                         browser:self.browser];
  _tabGroupIndicatorCoordinator.toolbarHeightDelegate = nil;
  _tabGroupIndicatorCoordinator.displayedOnNTP = YES;
  [_tabGroupIndicatorCoordinator start];
  self.headerView.tabGroupIndicatorView = _tabGroupIndicatorCoordinator.view;
}

// Configures the main ViewController managed by this Coordinator.
- (void)configureMainViewControllerUsing:
    (UIViewController*)containedViewController {
  [containedViewController
      willMoveToParentViewController:self.containerViewController];
  [self.containerViewController addChildViewController:containedViewController];
  [self.containerViewController.view addSubview:containedViewController.view];
  [containedViewController
      didMoveToParentViewController:self.containerViewController];

  containedViewController.view.translatesAutoresizingMaskIntoConstraints = NO;
  AddSameConstraints(containedViewController.view,
                     self.containerViewController.view);

  self.containedViewController = containedViewController;
}

#pragma mark - Properties

- (UIViewController*)activeViewController {
  return IsNTPRedesignEnabled() ? self.NTPRedesignViewController
                                : self.NTPViewController;
}

- (UIViewController*)viewController {
  DCHECK(self.started);
  if (self.isOffTheRecord) {
    return self.incognitoViewController;
  }
  return self.containerViewController;
}

- (FeedTopSectionCoordinator*)feedTopSectionCoordinator {
  if (![self isFeedVisible]) {
    if (_feedTopSectionCoordinator) {
      [_feedTopSectionCoordinator stop];
      _feedTopSectionCoordinator = nil;
    }
    return nil;
  }
  if (!_feedTopSectionCoordinator) {
    _feedTopSectionCoordinator = [self createFeedTopSectionCoordinator];
  }
  return _feedTopSectionCoordinator;
}

#pragma mark - NewTabPageHeaderCommands

- (void)updateForHeaderSizeChange {
  if (self.NTPViewController) {
    [self.NTPViewController updateHeightAboveFeed];
  }
}

- (void)fakeboxTapped {
  [self.NTPMetricsRecorder recordFakeOmniboxTapped];
  TriggerHapticFeedbackForSelectionChange();
  [self dismissCustomizationMenu];
  _fakeboxTapped = YES;
  if (MaybeShowComposebox(self.browser, ComposeboxEntrypoint::kNTPFakebox)) {
    return;
  }
  if (self.NTPViewController) {
    [self.NTPViewController focusOmnibox];
  }
}

- (void)fakeTapViewTapped {
  [self.NTPMetricsRecorder recordFakeTapViewTapped];
  [self fakeboxTapped];
}

- (void)identityDiscWasTapped:(UIView*)identityDisc {
  if (_accountMenuCoordinator) {
    // Double tap, or tap before dismissing of the previous one is complete.
    return;
  }
  if (_signinCoordinator.viewWillPersist) {
    return;
  }
  [_signinCoordinator stop];
  [self dismissCustomizationMenu];
  [self.NTPMetricsRecorder recordIdentityDiscTapped];
  BOOL isSignedIn =
      _identityManager->HasPrimaryAccount(signin::ConsentLevel::kSignin);
  if (![self isSignInAllowed]) {
    id<SettingsCommands> handler = HandlerForProtocol(
        self.browser->GetCommandDispatcher(), SettingsCommands);
    [handler
        showGoogleServicesSettingsFromViewController:self.baseViewController];
  } else if (isSignedIn) {
    [self showAccountMenu:identityDisc];
  } else {
    __weak __typeof(self) weakSelf = self;
    auto accessPoint = signin_metrics::AccessPoint::kNtpSignedOutIcon;
    auto promoAction =
        signin_metrics::PromoAction::PROMO_ACTION_NO_SIGNIN_PROMO;
    _signinCoordinator = [SigninCoordinator
        signinAndHistorySyncCoordinatorWithBaseViewController:
            self.baseViewController
                                                      browser:self.browser
                                                 contextStyle:
                                                     SigninContextStyle::
                                                         kDefault
                                                  accessPoint:accessPoint
                                                  promoAction:promoAction
                                          optionalHistorySync:YES
                                              fullscreenPromo:NO
                                         continuationProvider:
                                             DoNothingContinuationProvider()];
    _signinCoordinator.signinCompletion =
        ^(SigninCoordinator* coordinator,
          SigninCoordinatorResultOrIdentity result) {
          [weakSelf showSigninCommandDidFinishWithCoordinator:coordinator];
        };
    [_signinCoordinator start];
  }
}

- (void)customizationMenuWasTapped:(UIView*)customizationMenu {
  CHECK(!IsOverflowMenuHomeCustomizationEntrypointEnabled());
  if (_customizationCoordinator) {
    // The menu is already opened, so tapping an entrypoint again should close
    // it.
    [self dismissCustomizationMenu];
    return;
  }

  // Hide the 'new' badge for the current session after being tapped.
  [self.headerView hideBadgeOnCustomizationMenu];

  [self.NTPMetricsRecorder recordHomeCustomizationMenuOpenedFromEntrypoint:
                               HomeCustomizationEntrypoint::kMain];
  [self.contentSuggestionsCoordinator didOpenMainCustomizationMenu];
  [self openCustomizationMenuAtPage:CustomizationMenuPage::kMain animated:YES];
}

- (void)customizationMenuWasTapped {
  CHECK(IsOverflowMenuHomeCustomizationEntrypointEnabled());
  if (_customizationCoordinator) {
    // The menu is already opened, so tapping an entrypoint again should close
    // it.
    [self dismissCustomizationMenu];
    return;
  }

  [self.NTPMetricsRecorder recordHomeCustomizationMenuOpenedFromEntrypoint:
                               HomeCustomizationEntrypoint::kMain];
  [self.contentSuggestionsCoordinator didOpenMainCustomizationMenu];
  [self openCustomizationMenuAtPage:CustomizationMenuPage::kMain animated:YES];
}

- (void)toolsMenuWasTapped:(UIView*)toolsMenu {
  CHECK(IsChromeNextIaEnabled());
  base::RecordAction(base::UserMetricsAction("MobileToolbarShowMenuOnNTP"));
  base::RecordAction(
      base::UserMetricsAction("MobileToolbarNTPEntrypointShowMenu"));

  id<PopupMenuCommands> popupMenuHandler = HandlerForProtocol(
      self.browser->GetCommandDispatcher(), PopupMenuCommands);
  [popupMenuHandler showToolsMenuPopup];
}

// Dismisses the multimodal menu.
- (void)dismissMultimodalActionsMenu {
  [_composeboxMenuCoordinator dismissMenu];
}

#pragma mark - SigninPromoViewMediatorDelegate

// This also belongs to #pragma mark - SigninPromoViewMediatorDelegate
- (void)showSigninWithCommand:(ShowSigninCommand*)command {
  if (_signinCoordinator.viewWillPersist) {
    // There is a signin-coordinator currently being presented.
    // Let’s call the completion block of the command in order to inform the
    // giver of the command that the command is interrupted.
    SigninCoordinatorCompletionCallback completion = command.completion;
    if (completion) {
      // The coordinator argument is `nil` because this completion has never
      // been assigned to a signinCoordinator’s `signinCompletion`. It works
      // because the part that check the coordinator value is in the
      // `addSigninCompletion:` below, and so not integrated in the completion
      // function yet.
      completion(nil, base::unexpected(SigninCoordinatorResultInterrupted));
    }
    return;
  } else if (_signinCoordinator) {
    // There may be a signin-coordinator being presented. Due to uncertainty,
    // let’s close the current sign-in coordinator and start the new one.
    _signinCoordinator.signinCompletion(
        _signinCoordinator,
        base::unexpected(SigninCoordinatorResultInterrupted));
    // The signin-completion should have unset the sign-in coordinator.
    CHECK(!_signinCoordinator);
  }
  __weak __typeof(self) weakSelf = self;
  [command addSigninCompletion:^(SigninCoordinator* coordinator,
                                 SigninCoordinatorResultOrIdentity result) {
    [weakSelf showSigninCommandDidFinishWithCoordinator:coordinator];
  }];
  _signinCoordinator =
      [SigninCoordinator signinCoordinatorWithCommand:command
                                              browser:self.browser
                                   baseViewController:self.baseViewController];
  [_signinCoordinator start];
}

#pragma mark - DiscoverFeedVisibilityObserver

- (void)didChangeDiscoverFeedVisibility {
  // TODO(crbug.com/412691611): Consider moving to mediator after refactor.
  UIViewController* activeVC = [self activeViewController];
  if (!activeVC.viewLoaded) {
    return;
  }
  [self updateModuleVisibility];
}

#pragma mark - DiscoverFeedPreviewDelegate

- (UIViewController*)discoverFeedPreviewWithURL:(const GURL)URL {
  std::string referrerURL = base::GetFieldTrialParamValueByFeature(
      kOverrideFeedSettings, kFeedSettingDiscoverReferrerParameter);
  if (referrerURL.empty()) {
    referrerURL = kDefaultDiscoverReferrer;
  }

  self.linkPreviewCoordinator =
      [[LinkPreviewCoordinator alloc] initWithBrowser:self.browser URL:URL];
  self.linkPreviewCoordinator.referrer =
      web::Referrer(GURL(referrerURL), web::ReferrerPolicyDefault);
  [self.linkPreviewCoordinator start];
  return [self.linkPreviewCoordinator linkPreviewViewController];
}

- (void)didTapDiscoverFeedPreview {
  DCHECK(self.linkPreviewCoordinator);
  [self.linkPreviewCoordinator handlePreviewAction];
  [self.linkPreviewCoordinator stop];
  self.linkPreviewCoordinator = nil;
}

#pragma mark - FeedControlDelegate

- (NSUInteger)lastVisibleFeedCardIndex {
  return [self.feedWrapperViewController lastVisibleFeedCardIndex];
}

- (void)updateFeedForDefaultSearchEngineChanged {
  UIViewController* activeVC = [self activeViewController];
  if (!activeVC.viewLoaded) {
    return;
  }
  [self.feedHeaderViewController updateForDefaultSearchEngineChanged];
  [self updateFeedLayout];
  [self cancelOmniboxEdit];
  if (!IsNTPRedesignEnabled()) {
    [self.NTPViewController setContentOffsetToTop];
  }

  self.headerView.isGoogleDefaultSearchEngine =
      [self isGoogleDefaultSearchEngine];
}

#pragma mark - ContentSuggestionsDelegate

- (void)contentSuggestionsWasUpdated {
  if (IsNTPRedesignEnabled()) {
    return;
  }
  UIView* contentSuggestionsView =
      self.NTPViewController.contentSuggestionsViewController.view;
  if (!contentSuggestionsView.superview ||
      self.NTPViewController.view.bounds.size.width <= 0) {
    return;
  }
  // Force a layout on the superview so `contentSuggestionsView` and its
  // subviews are laid out and `contentSuggestionsView.frame` reflects the
  // updated height before updating the height above the feed.
  [contentSuggestionsView setNeedsLayout];
  [contentSuggestionsView.superview setNeedsLayout];
  [contentSuggestionsView.superview layoutIfNeeded];
  [self.NTPViewController updateHeightAboveFeed];
}

- (void)shareURL:(const GURL&)URL
           title:(NSString*)title
        fromView:(UIView*)view {
  SharingParams* params =
      [[SharingParams alloc] initWithURL:URL
                                   title:title
                                scenario:SharingScenario::MostVisitedEntry];
  UIViewController* baseVC = [self activeViewController];
  [_sharingCoordinator stop];
  _sharingCoordinator =
      [[SharingCoordinator alloc] initWithBaseViewController:baseVC
                                                     browser:self.browser
                                                      params:params
                                                  sourceItem:view];
  [_sharingCoordinator start];
}

- (void)openMagicStackCustomizationMenu {
  if (_customizationCoordinator) {
    // The menu is already opened, so tapping an entrypoint again should close
    // it.
    [self dismissCustomizationMenu];
    return;
  }

  [self.NTPMetricsRecorder recordHomeCustomizationMenuOpenedFromEntrypoint:
                               HomeCustomizationEntrypoint::kMagicStack];

  [self openCustomizationMenuAtPage:CustomizationMenuPage::kMagicStack
                           animated:NO];
}

- (void)openMainCustomizationMenuWithIconBubbleOnDismiss:
            (BOOL)withIconBubbleOnDismiss
                                          scrollToBottom:(BOOL)scrollToBottom {
  if (_customizationCoordinator) {
    return;
  }
  _presentCustomizationButtonBubbleOnDismiss = withIconBubbleOnDismiss;
  [self.NTPMetricsRecorder recordHomeCustomizationMenuOpenedFromEntrypoint:
                               HomeCustomizationEntrypoint::kPromo];
  [self openCustomizationMenuAtPage:CustomizationMenuPage::kMain animated:YES];
  if (scrollToBottom) {
    [_customizationCoordinator scrollMainPageToBottom];
  }
}

- (void)openSafariDataImport {
  UIViewController* baseVC = [self activeViewController];
  _safariDataImportExportCoordinator =
      [[SafariDataImportExportCoordinator alloc]
          initWithBaseViewController:baseVC
                             browser:self.browser];
  _safariDataImportExportCoordinator.delegate = self;
  [self.NTPMediator markSafariDataImportSetupListItemAsComplete];
  [_safariDataImportExportCoordinator start];
}

- (void)openNTPBackgroundPhotoPicker {
  UIViewController* baseVC = [self activeViewController];
  _customizationCoordinator = [[HomeCustomizationCoordinator alloc]
      initWithBaseViewController:baseVC
                         browser:self.browser];
  _customizationCoordinator.delegate = self;
  [_customizationCoordinator start];
  [_customizationCoordinator presentPhotoPicker];
}

- (void)presentCustomizationButtonBubble {
  if (!self.isScrolledToTop) {
    __weak __typeof(self) weakSelf = self;
    [UIView animateWithDuration:kMaterialDuration1
        animations:^{
          [weakSelf setContentOffsetToTop];
        }
        completion:^(BOOL finished) {
          [weakSelf presentCustomizationButtonBubbleNow];
        }];
    return;
  }
  [self presentCustomizationButtonBubbleNow];
}

- (BOOL)isNTPBypassed {
  if (!self.browser) {
    return NO;
  }
  OmniboxFocusBrowserAgent* omniboxFocusAgent =
      OmniboxFocusBrowserAgent::FromBrowser(self.browser);
  // TODO(crbug.com/493816082): Adapt for the new startup flow, where
  // `startupParameters` is always nil, so the post-opening action of external
  // intents isn't considered.
  AppStartupParameters* startupParameters =
      self.browser->GetSceneState().controller.startupParameters;
  return self.willFocusOmniboxAfterNewTabAnimation || _isBrowserViewObscured ||
         (omniboxFocusAgent && omniboxFocusAgent->IsOmniboxFocused()) ||
         startupParameters.postOpeningAction != NO_ACTION;
}

- (void)applyFocusedNTPWithUndoSnackbar {
  __weak __typeof(self) weakSelf = self;
  [self.NTPViewController animateHideMagicStackAndFeedWithCompletion:^{
    [weakSelf disableMagicStackAndFeedWithUndoSnackbar];
  }];
}

#pragma mark - FeedSignInPromoDelegate

- (void)showSignInUIFromSource:(FeedSignInPromoSource)source {
  // If the user is already signed in, do nothing.
  if (_identityManager &&
      _identityManager->HasPrimaryAccount(signin::ConsentLevel::kSignin)) {
    return;
  }
  // This flow shouldn't be offered if sign-in is disallowed.
  // In theory, the flow should not even have been offered to the user.
  if (![self isSignInAllowed]) {
    [self showSignInDisableMessage];
    [self.feedMetricsRecorder recordShowSyncnRelatedUIWithType:
                                  feed::FeedSyncPromo::kShowDisableToast];
    return;
  }
  if (_accountMenuCoordinator) {
    return;
  }
  if (_signinCoordinator.viewWillPersist) {
    return;
  }
  [_signinCoordinator stop];
  BOOL hasUserIdentities = [self hasIdentitiesOnDevice];

  signin_metrics::AccessPoint accessPoint =
      signin_metrics::AccessPoint::kNtpFeedCardMenuPromo;
  switch (source) {
    case FeedSignInCommandSourceBottom:
      // TODO(crbug.com/40066051): Strictly speaking this should record a bucket
      // other than kShowSyncFlow. But I don't think we care too much about this
      // particular histogram, just rename the bucket after launch.
      [self.feedMetricsRecorder
          recordShowSyncnRelatedUIWithType:feed::FeedSyncPromo::kShowSyncFlow];
      break;
    case FeedSignInCommandSourceCardMenu:
      accessPoint = signin_metrics::AccessPoint::kNtpFeedBottomPromo;
      [self.feedMetricsRecorder recordShowSignInRelatedUIWithType:
                                    feed::FeedSignInUI::kShowSignInOnlyFlow];
      [self.feedMetricsRecorder
          recordShowSignInOnlyUIWithUserId:hasUserIdentities];
      break;
  }
  __weak __typeof(self) weakSelf = self;
  UIViewController* baseVC = [self activeViewController];
  // If there are 0 identities, kInstantSignin requires less taps.
  if (hasUserIdentities) {
    _signinCoordinator = [SigninCoordinator
        consistencyPromoSigninCoordinatorWithBaseViewController:baseVC
                                                        browser:self.browser
                                                   contextStyle:
                                                       SigninContextStyle::
                                                           kDefault
                                                    accessPoint:accessPoint
                                                 prefilledEmail:nil
                                           confirmChangeProfile:nil
                                           prepareChangeProfile:nil
                                           continuationProvider:
                                               DoNothingContinuationProvider()];
  } else {
    Browser* browser = self.browser;
    CHECK_EQ(browser->type(), Browser::Type::kRegular);
    _signinCoordinator = [SigninCoordinator
        instantSigninCoordinatorWithBaseViewController:baseVC
                                               browser:browser
                                              identity:nil
                                          contextStyle:SigninContextStyle::
                                                           kDefault
                                           accessPoint:accessPoint
                                           promoAction:
                                               signin_metrics::PromoAction::
                                                   PROMO_ACTION_NO_SIGNIN_PROMO
                                  continuationProvider:
                                      DoNothingContinuationProvider()];
  }
  _signinCoordinator.signinCompletion =
      ^(SigninCoordinator* coordinator,
        SigninCoordinatorResultOrIdentity result) {
        [weakSelf showSigninCommandDidFinishWithCoordinator:coordinator];
      };
  [_signinCoordinator start];
  signin_metrics::RecordSigninUserActionForAccessPoint(accessPoint);
}

#pragma mark - FeedWrapperViewControllerDelegate

- (void)updateTheme {
  self.discoverFeedService->UpdateTheme();
}

#pragma mark - NewTabPageContentDelegate

- (void)signinPromoHasChangedVisibility:(BOOL)visible {
  [self.feedTopSectionCoordinator signinPromoHasChangedVisibility:visible];
}

- (void)cancelOmniboxEdit {
  id<BrowserCoordinatorCommands> browserCoordinatorHandler = HandlerForProtocol(
      self.browser->GetCommandDispatcher(), BrowserCoordinatorCommands);
  [browserCoordinatorHandler hideComposebox];
}

- (void)onFakeboxBlur {
  id<FakeboxFocuser> fakeboxFocuserHandler =
      HandlerForProtocol(self.browser->GetCommandDispatcher(), FakeboxFocuser);
  [fakeboxFocuserHandler onFakeboxBlur];
}

- (void)focusOmnibox {
  if (IsChromeNextIaEnabled()) {
    id<BrowserCoordinatorCommands> browserCoordinatorHandler =
        HandlerForProtocol(self.browser->GetCommandDispatcher(),
                           BrowserCoordinatorCommands);
    [browserCoordinatorHandler showComposebox];
  } else {
    id<FakeboxFocuser> fakeboxFocuserHandler = HandlerForProtocol(
        self.browser->GetCommandDispatcher(), FakeboxFocuser);
    id<FakeboxButtonsSnapshotProvider> snapshotProvider =
        IsNTPRedesignEnabled() ? self.NTPRedesignViewController
                               : self.headerView;
    [fakeboxFocuserHandler focusOmniboxFromFakebox:_fakeboxTapped
                                            pinned:[self isFakeboxPinned]
                    fakeboxButtonsSnapshotProvider:snapshotProvider];
  }
}

- (void)refreshNTPContent {
  self.discoverFeedService->RefreshFeed(
      FeedRefreshTrigger::kForegroundFeedVisibleOther);
}

- (void)updateModuleVisibility {
  [_customizationCoordinator updateMenuData];
  [self handleChangeInModules];
  [self setContentOffsetToTop];
  UIAccessibilityPostNotification(UIAccessibilityScreenChangedNotification,
                                  nil);
}

- (void)feedDidScroll {
  feature_engagement::TrackerFactory::GetForProfile(self.profile)
      ->NotifyEvent(feature_engagement::events::kIOSScrolledOnFeed);
}

- (void)didUpdateNTPTabOmniboxScrollProgress:(CGFloat)progress {
  [self.toolbarDelegate setScrollProgressForTabletOmnibox:progress];
}

#pragma mark - NewTabPageDelegate

- (void)updateFeedLayout {
  // If this coordinator has not finished [self start], the below will start
  // viewDidLoad before the UI is ready, failing DCHECKS.
  if (!self.started) {
    return;
  }
  // TODO(crbug.com/40252945): Investigate why this order is correct. Intuition
  // would be that the layout update should happen before telling UIKit to
  // relayout.
  [self.containedViewController.view setNeedsLayout];
  [self.containedViewController.view layoutIfNeeded];
  if (IsNTPRedesignEnabled()) {
    [self.NTPRedesignViewController updateFeedLayout];
  } else {
    [self.NTPViewController updateNTPLayout];
  }
}

- (void)setContentOffsetToTop {
  if (IsNTPRedesignEnabled()) {
    [self.NTPRedesignViewController scrollToTopAnimated:NO];
    return;
  }
  [self.NTPViewController setContentOffsetToTop];
}

- (BOOL)isGoogleDefaultSearchEngine {
  return search::DefaultSearchProviderIsGoogle(self.templateURLService);
}

- (BOOL)isStartSurface {
  // The web state is nil if the NTP is in another tab. In this case, it is
  // never a start surface.
  if (!self.webState) {
    return NO;
  }
  NewTabPageTabHelper* NTPHelper =
      NewTabPageTabHelper::FromWebState(self.webState);
  return NTPHelper && NTPHelper->ShouldShowStartSurface();
}

- (void)handleFeedTopSectionClosed {
  if (IsNTPRedesignEnabled()) {
    [self.NTPRedesignViewController handleFeedTopSectionClosed];
  } else {
    [self.NTPViewController updateScrollPositionForFeedTopSectionClosed];
  }
}

- (void)feedTopSectionDidUpdateVisibility:(BOOL)visible {
  if (IsNTPRedesignEnabled()) {
    self.NTPRedesignViewController.feedTopSectionVisible = visible;
  } else {
    self.NTPViewController.feedTopSectionVisible = visible;
  }
}

- (BOOL)isSignInAllowed {
  return self.authService->SigninEnabled();
}

#pragma mark - NewTabPageURLLoaderDelegate

- (void)loadURLInTab:(const GURL&)URL {
  UrlLoadingBrowserAgent::FromBrowser(self.browser)
      ->Load(UrlLoadParams::InCurrentTab(URL));
}

#pragma mark - NewTabPageActionsDelegate

- (void)recentTabTileOpenedAtIndex:(NSUInteger)index {
  RecordMagicStackClick(ContentSuggestionsModuleType::kTabResumption,
                        [self isStartSurface]);
  RecordHomeAction(IOSHomeActionType::kReturnToRecentTab,
                   [self isStartSurface]);
  RecordMagicStackTabResumptionClick(true, [self isStartSurface], index);
}

- (void)distantTabResumptionOpenedAtIndex:(NSUInteger)index {
  RecordMagicStackClick(ContentSuggestionsModuleType::kTabResumption,
                        [self isStartSurface]);
  RecordHomeAction(IOSHomeActionType::kOpenDistantTabResumption,
                   [self isStartSurface]);
  RecordMagicStackTabResumptionClick(false, [self isStartSurface], index);
}

- (void)recentTabTileDisplayedAtIndex:(NSUInteger)index {
  LogTabResumptionImpression(true, [self isStartSurface], index);
}

- (void)distantTabResumptionDisplayedAtIndex:(NSUInteger)index {
  LogTabResumptionImpression(false, [self isStartSurface], index);
}

- (void)feedArticleOpened {
  RecordHomeAction(IOSHomeActionType::kFeedCard, [self isStartSurface]);
}

- (void)mostVisitedTileOpened {
  RecordHomeAction(IOSHomeActionType::kMostVisitedTile, [self isStartSurface]);
}

- (void)aimInMostVisitedOpened {
  if (GetAimButtonRefactorArm() == AimButtonRefactorArm::kAimAsMvt) {
    RecordHomeAction(IOSHomeActionType::kAimInMostVisited,
                     [self isStartSurface]);
    [self.NTPMetricsRecorder recordAIMButtonTapped];
    [self notifyAIModeUsedSignal];
  }
}

- (void)standaloneAIMModuleOpened {
  RecordHomeAction(IOSHomeActionType::kStandaloneAIMModule,
                   [self isStartSurface]);
  [self.NTPMetricsRecorder recordAIMButtonTapped];
  [self notifyAIModeUsedSignal];
  [self launchAIM];
}

- (void)shortcutTileOpened {
  RecordMagicStackClick(ContentSuggestionsModuleType::kShortcuts,
                        [self isStartSurface]);
  RecordHomeAction(IOSHomeActionType::kShortcuts, [self isStartSurface]);
  [self dismissCustomizationMenu];
}

- (void)setUpListItemOpened {
  RecordHomeAction(IOSHomeActionType::kSetUpList, [self isStartSurface]);
  [self dismissCustomizationMenu];
}

- (void)safetyCheckOpened {
  RecordMagicStackClick(ContentSuggestionsModuleType::kSafetyCheck,
                        [self isStartSurface]);
  RecordHomeAction(IOSHomeActionType::kSafetyCheck, [self isStartSurface]);
  [self dismissCustomizationMenu];
}

- (void)priceTrackingPromoOpened {
  RecordMagicStackClick(ContentSuggestionsModuleType::kPriceTrackingPromo,
                        [self isStartSurface]);
  RecordHomeAction(IOSHomeActionType::kPriceTrackingPromo,
                   [self isStartSurface]);
}

- (void)tipsOpened {
  RecordMagicStackClick(ContentSuggestionsModuleType::kTips,
                        [self isStartSurface]);
  RecordHomeAction(IOSHomeActionType::kTips, [self isStartSurface]);
}

- (void)shopCardOpened {
  RecordMagicStackClick(ContentSuggestionsModuleType::kShopCard,
                        [self isStartSurface]);
  RecordHomeAction(IOSHomeActionType::kShopCard, [self isStartSurface]);
}

#pragma mark - OverscrollActionsControllerDelegate

- (void)overscrollActionNewTab:(OverscrollActionsController*)controller {
  id<SceneCommands> sceneHandler =
      HandlerForProtocol(self.browser->GetCommandDispatcher(), SceneCommands);
  [sceneHandler openURLInNewTab:[OpenNewTabCommand command]];
  [self.NTPMetricsRecorder
      recordOverscrollActionForType:OverscrollActionType::kOpenedNewTab];
}

- (void)overscrollActionCloseTab:(OverscrollActionsController*)controller {
  id<BrowserCoordinatorCommands> browserCoordinatorCommandsHandler =
      HandlerForProtocol(self.browser->GetCommandDispatcher(),
                         BrowserCoordinatorCommands);
  [browserCoordinatorCommandsHandler closeCurrentTab];
  [self.NTPMetricsRecorder
      recordOverscrollActionForType:OverscrollActionType::kCloseTab];
}

- (void)overscrollActionRefresh:(OverscrollActionsController*)controller {
  [self reload];
  [self.NTPMetricsRecorder
      recordOverscrollActionForType:OverscrollActionType::kPullToRefresh];
}

- (BOOL)shouldAllowOverscrollActionsForOverscrollActionsController:
    (OverscrollActionsController*)controller {
  return !_customizationCoordinator;
}

- (UIView*)toolbarSnapshotViewForOverscrollActionsController:
    (OverscrollActionsController*)controller {
  return nil;
}

- (UIView*)headerViewForOverscrollActionsController:
    (OverscrollActionsController*)controller {
  return self.feedWrapperViewController.view;
}

- (CGFloat)headerInsetForOverscrollActionsController:
    (OverscrollActionsController*)controller {
  if (IsNTPRedesignEnabled()) {
    return 0.0;
  }
  return [self.NTPViewController heightAboveFeed];
}

- (CGFloat)headerHeightForOverscrollActionsController:
    (OverscrollActionsController*)controller {
  CGFloat height = [self.headerView toolBarView].bounds.size.height;
  CGFloat topInset = self.feedWrapperViewController.view.safeAreaInsets.top;
  return height + topInset;
}

- (CGFloat)initialContentOffsetForOverscrollActionsController:
    (OverscrollActionsController*)controller {
  return -[self headerInsetForOverscrollActionsController:controller];
}

- (FullscreenController*)fullscreenControllerForOverscrollActionsController:
    (OverscrollActionsController*)controller {
  // Fullscreen isn't supported here.
  return nullptr;
}

- (id<FullscreenCommands>)fullscreenHandlerForOverscrollActionsController:
    (OverscrollActionsController*)controller {
  // Fullscreen isn't supported here.
  return nil;
}

#pragma mark - ProfileStateObserver

- (void)profileState:(ProfileState*)profileState
    didTransitionToInitStage:(ProfileInitStage)nextInitStage
               fromInitStage:(ProfileInitStage)fromInitStage {
  if (nextInitStage == ProfileInitStage::kFinal) {
    if (IsNTPRedesignEnabled()) {
      self.NTPRedesignViewController.focusAccessibilityOmniboxWhenViewAppears =
          YES;
    } else {
      self.NTPViewController.focusAccessibilityOmniboxWhenViewAppears = YES;
    }
    [self.headerView focusAccessibilityOnOmnibox];

    [profileState removeObserver:self];
  }
}

#pragma mark - DiscoverFeedObserverBridge

- (void)discoverFeedModelWasCreated {
  BOOL viewDidAppear = IsNTPRedesignEnabled()
                           ? self.NTPRedesignViewController.viewDidAppear
                           : self.NTPViewController.viewDidAppear;
  if (viewDidAppear) {
    [self handleChangeInModules];
    if (!IsNTPRedesignEnabled()) {
      [self.NTPViewController setContentOffsetToTop];
    }
  }
}

#pragma mark - IdentityManagerObserving

// TODO(crbug.com/346756363): Remove this method as it is replaced with
// `onIsSubjectToParentalControlsCapabilityChanged`.
- (void)primaryAccountDidChange:
    (const signin::PrimaryAccountChangeEvent&)event {
  // An account change may trigger after the coordinator has been stopped.
  // In this case do not process the event.
  if (!self.started) {
    return;
  }
  signin::PrimaryAccountChangeEvent::Type eventType =
      event.GetEventTypeFor(signin::ConsentLevel::kSignin);
  switch (eventType) {
    case signin::PrimaryAccountChangeEvent::Type::kSet:
    case signin::PrimaryAccountChangeEvent::Type::kCleared: {
      [self.contentSuggestionsCoordinator refresh];
      break;
    }
    case signin::PrimaryAccountChangeEvent::Type::kNone:
      break;
  }
}

#pragma mark - AuthenticationServiceObserving

- (void)onServiceStatusChanged {
  if (!self.authService->SigninEnabled()) {
    // If sign-in becomes disabled, the sign-in promo must be disabled too.
    // TODO(crbug.com/40280872): The sign-in promo should just be hidden
    // instead of resetting the hierarchy.
    [self handleChangeInModules];
    [self setContentOffsetToTop];
  }
}

#pragma mark - FamilyLinkUserCapabilitiesObserving

- (void)onIsSubjectToParentalControlsCapabilityChanged:
    (supervised_user::CapabilityUpdateState)capabilityUpdateState {
  BOOL isSubjectToParentalControl =
      (capabilityUpdateState ==
       supervised_user::CapabilityUpdateState::kSetToTrue);
  [self updateFeedWithIsSupervisedUser:isSubjectToParentalControl];
}

#pragma mark - SceneStateObserver

- (void)sceneState:(SceneState*)sceneState
    transitionedToActivationLevel:(SceneActivationLevel)level {
  // `SceneActivationLevelForegroundInactive` is called both when foregrounding
  // and backgrounding, and is thus not used as an indicator to trigger
  // visibility.
  if (self.webState && !self.visible &&
      level == SceneActivationLevelForegroundActive) {
    [self updateNTPIsVisible:YES];
  } else if (self.visible && level < SceneActivationLevelForegroundInactive) {
    [self updateNTPIsVisible:NO];
  }
}

#pragma mark - AccountMenuCoordinatorDelegate

// Update the state, to take into account that the account menu coordinator is
// stopped.
- (void)accountMenuCoordinatorWantsToBeStopped:
    (AccountMenuCoordinator*)coordinator {
  CHECK_EQ(_accountMenuCoordinator, coordinator);
  [self stopAccountMenuCoordinator];
}

#pragma mark - Private

// Notifies `TipsManagerIOS` that the user engaged with AI Mode.
- (void)notifyAIModeUsedSignal {
  ProfileIOS* profile = self.profile;
  if (!profile || profile->IsOffTheRecord()) {
    return;
  }
  // `TipsManagerIOS` can be null in unit tests where its factory is not
  // registered.
  if (TipsManagerIOS* tipsManager =
          TipsManagerIOSFactory::GetForProfile(profile)) {
    tipsManager->NotifySignal(
        segmentation_platform::tips_manager::signals::kAIModeUsed);
  }
}

// Called when the browser view's visibility state changes.
- (void)browserViewDidChangeToVisibilityState:
            (BrowserViewVisibilityState)currentState
                                    fromState:(BrowserViewVisibilityState)
                                                  previousState {
  _isBrowserViewObscured =
      currentState == BrowserViewVisibilityState::kCoveredByOmniboxPopup ||
      currentState == BrowserViewVisibilityState::kCoveredByVoiceSearch ||
      currentState == BrowserViewVisibilityState::kCoveredByModal;
  if (currentState == BrowserViewVisibilityState::kVisible &&
      self.isNTPActiveForCurrentWebState) {
    [self.contentSuggestionsCoordinator
            logDeferredEphemeralCardVisibilityIfNeeded];
  }
}

// Notifies the presenter of a contextual default browser promo opportunity.
- (void)maybeShowContextualDefaultBrowserPromo {
  // Contextual default browser promos are only shown in regular browsers; the
  // Feature Engagement Tracker is redirected to the regular profile in
  // Incognito, so an Incognito NTP must not trigger or consume the promo.
  if ([self isOffTheRecord]) {
    return;
  }

  CommandDispatcher* dispatcher = self.browser->GetCommandDispatcher();
  if (![dispatcher
          dispatchingForProtocol:@protocol(
                                     ContextualDefaultBrowserPromoCommands)]) {
    return;
  }

  [HandlerForProtocol(dispatcher, ContextualDefaultBrowserPromoCommands)
      maybeShowContextualDefaultBrowserPromo];
}

// Opens the AIM experience via composebox if eligible, otherwise via web.
- (void)launchAIM {
  if ([self canFocusComposeboxForAIM]) {
    ComposeboxFocusParams* params = [[ComposeboxFocusParams alloc]
        initWithEntrypoint:ComposeboxEntrypoint::kNTPAIMButton];

    ShowComposebox(self.browser, params);
    return;
  }

  [self openAIMWeb];
}

// Opens the AIM web page.
- (void)openAIMWeb {
  AIModeButtonServiceIOS* service =
      AIModeButtonServiceIOSFactory::GetForProfile(self.profile);
  if (!service) {
    return;
  }
  GURL URL = service->GetUrl();
  OpenNewTabCommand* command = [OpenNewTabCommand commandWithURLFromChrome:URL];
  command.extraHeaders =
      web_navigation_util::VariationHeadersForURL(URL, /*is_incognito=*/false);

  id<SceneCommands> sceneHandler =
      HandlerForProtocol(self.browser->GetCommandDispatcher(), SceneCommands);
  [sceneHandler openURLInNewTab:command];
}

- (void)stopSharingCoordinator {
  [_sharingCoordinator stop];
  _sharingCoordinator = nil;
}

- (void)stopAccountMenuCoordinator {
  [_accountMenuCoordinator stop];
  _accountMenuCoordinator.delegate = nil;
  _accountMenuCoordinator = nil;
}

- (void)stopSigninCoordinator {
  [_signinCoordinator stop];
  _signinCoordinator = nil;
}

- (void)showAccountMenu:(UIView*)identityDisc {
  _accountMenuCoordinator = [[AccountMenuCoordinator alloc]
      initWithBaseViewController:self.baseViewController
                         browser:self.browser
                      anchorView:identityDisc
                     accessPoint:AccountMenuAccessPoint::kNewTabPage
                             URL:GURL()];
  _accountMenuCoordinator.delegate = self;
  [_accountMenuCoordinator start];
}

- (bool)hasIdentitiesOnDevice {
  return !_identityManager->GetAccountsOnDevice().empty();
}

// Update the state, to take into account that the signin coordinator
// coordinator is stopped.
- (void)showSigninCommandDidFinishWithCoordinator:
    (SigninCoordinator*)coordinator {
  CHECK_EQ(_signinCoordinator, coordinator);
  [self stopSigninCoordinator];
}

// Updates the feed visibility or content based on the supervision state
// of the account defined in `value`.
- (void)updateFeedWithIsSupervisedUser:(BOOL)value {
  // This may be called asynchronously after the NTP has
  // been stopped and the object has been stopped. Ignore
  // the invocation.
  PrefService* prefService = self.prefService;
  if (!prefService) {
    return;
  }

  prefService->SetBoolean(prefs::kNTPContentSuggestionsForSupervisedUserEnabled,
                          !value);
}

- (void)updateStartForVisibilityChange:(BOOL)visible {
  if (visible && NewTabPageTabHelper::FromWebState(self.webState)
                     ->ShouldShowStartSurface()) {
    DiscoverFeedServiceFactory::GetForProfile(self.profile)
        ->SetIsShownOnStartSurface(true);
  }
  if (!visible && NewTabPageTabHelper::FromWebState(self.webState)
                      ->ShouldShowStartSurface()) {
    // This means the NTP going away was showing Start. Reset configuration
    // since it should not show Start after disappearing.
    NewTabPageTabHelper::FromWebState(self.webState)
        ->SetShowStartSurface(false);
  }
}

// Updates the NTP to take into account a change in module visibility
- (void)handleChangeInModules {
  if (IsNTPRedesignEnabled()) {
    if (self.feedViewController) {
      self.discoverFeedService->RemoveFeedViewController(
          self.feedViewController);
    }
    [_feedTopSectionCoordinator stop];
    _feedTopSectionCoordinator = nil;
    self.feedViewController = nil;
    if ([self.NTPMediator isFeedHeaderVisible]) {
      [self configureFeedAndHeader];
    } else {
      self.feedHeaderViewController = nil;
    }
    self.NTPRedesignViewController.feedViewController = self.feedViewController;
    self.NTPRedesignViewController.feedTopSectionVisible =
        self.feedTopSectionCoordinator.feedTopSectionVisible;
    self.NTPRedesignViewController.feedTopSectionViewController =
        self.feedTopSectionCoordinator.viewController;
    [self updateFeedLayout];
    return;
  }
  DCHECK(self.NTPViewController);

  [self.NTPViewController resetViewHierarchy];

  if (self.feedViewController) {
    self.discoverFeedService->RemoveFeedViewController(self.feedViewController);
  }

  [_feedTopSectionCoordinator stop];
  _feedTopSectionCoordinator = nil;

  self.feedWrapperViewController = nil;
  self.feedViewController = nil;

  // Fetches feed header and conditionally fetches feed. Feed can only be
  // visible if feed header is visible.
  if ([self.NTPMediator isFeedHeaderVisible]) {
    [self configureFeedAndHeader];
  } else {
    self.feedHeaderViewController = nil;
  }

  self.feedWrapperViewController = [self.componentFactory
      feedWrapperViewControllerWithDelegate:self
                         feedViewController:self.feedViewController];

  self.NTPMediator.contentCollectionView =
      self.feedWrapperViewController.contentCollectionView;

  [self configureViewControllerProperties:self.NTPViewController];

  [self.NTPViewController layoutContentInParentCollectionView];

  [self updateFeedLayout];
}

// Creates, configures and returns a feed view controller configuration.
- (DiscoverFeedViewControllerConfiguration*)feedViewControllerConfiguration {
  DiscoverFeedViewControllerConfiguration* viewControllerConfig =
      [[DiscoverFeedViewControllerConfiguration alloc] init];
  viewControllerConfig.browser = self.browser;
  viewControllerConfig.scrollDelegate =
      (id<UIScrollViewDelegate>)[self activeViewController];
  viewControllerConfig.previewDelegate = self;
  viewControllerConfig.signInPromoDelegate = self;

  return viewControllerConfig;
}

// Configures and returns the feed top section coordinator.
- (FeedTopSectionCoordinator*)createFeedTopSectionCoordinator {
  UIViewController* baseVC = [self activeViewController];
  DCHECK(baseVC);
  FeedTopSectionCoordinator* feedTopSectionCoordinator =
      [[FeedTopSectionCoordinator alloc]
          initWithBaseViewController:baseVC
                             browser:self.browser];
  feedTopSectionCoordinator.NTPDelegate = self;
  [feedTopSectionCoordinator start];
  return feedTopSectionCoordinator;
}

// Creates the Composebox menu coordinator for the plus button.
- (void)createMenuCoordinator {
  [_composeboxMenuCoordinator stop];
  _composeboxMenuCoordinator = [[ComposeboxMenuCoordinator alloc]
      initWithBaseViewController:self.baseViewController
                         browser:self.browser
                      entrypoint:ComposeboxEntrypoint::kNTPPlusButton];
  [_composeboxMenuCoordinator start];
}

// Stops and clears the menu coordinator.
- (void)stopMenuCoordinator {
  [_composeboxMenuCoordinator stop];
  _composeboxMenuCoordinator = nil;
}

// Private setter for the `webState` property.
- (void)setWebState:(web::WebState*)webState {
  if (_webState == webState) {
    return;
  }

  _webState = webState;
  self.NTPMediator.webState = _webState;
  self.contentSuggestionsCoordinator.webState = _webState;
  [_searchEngineLogoMediator setWebState:_webState];
}

// Called when the NTP changes visibility, either when the user navigates to
// or away from the NTP, or when the active WebState changes.
- (void)updateNTPIsVisible:(BOOL)visible {
  if (visible == self.visible) {
    return;
  }

  CHECK(self.webState);

  self.visible = visible;
  self.NTPViewController.NTPVisible = visible;
  self.NTPMediator.NTPVisible = visible;

  if (visible) {
    [_activityReporter reportActiveWithIncognito:self.isOffTheRecord];
  } else {
    [_activityReporter reportInactive];
  }

  if (!self.isOffTheRecord) {
    if (visible) {
      self.didAppearTime = base::TimeTicks::Now();

      [self.NTPMetricsRecorder
          recordCustomizationState:[self currentCustomizationState]];

      PrefService* prefService = self.prefService;
      BOOL safetyCheckEnabled = prefService->GetBoolean(
          safety_check::prefs::kSafetyCheckHomeModuleEnabled);
      BOOL tabResumptionEnabled = prefService->GetBoolean(
          ntp_tiles::prefs::kTabResumptionHomeModuleEnabled);
      BOOL tipsEnabled =
          prefService->GetBoolean(ntp_tiles::prefs::kTipsHomeModuleEnabled);
      [self.NTPMetricsRecorder
          recordMagicStackCustomizationStateWithSafetyCheck:safetyCheckEnabled
                                              tabResumption:tabResumptionEnabled
                                                       tips:tipsEnabled];

      // TODO(crbug.com/350990359): Deprecate IOS.NTP.Impression when Home
      // Customization launches.
      if ([self.NTPMediator isFeedHeaderVisible]) {
        [self.NTPMetricsRecorder
            recordHomeImpression:IOSNTPImpressionType::kFeedVisible
                  isStartSurface:[self isStartSurface]];
      } else {
        [self.NTPMetricsRecorder
            recordHomeImpression:IOSNTPImpressionType::kFeedDisabled
                  isStartSurface:[self isStartSurface]];
      }
    } else {
      if (!self.didAppearTime.is_null()) {
        [self.NTPMetricsRecorder
            recordTimeSpentInHome:(base::TimeTicks::Now() - self.didAppearTime)
                   isStartSurface:[self isStartSurface]];
        self.didAppearTime = base::TimeTicks();
      }
    }
    // Check if feed is visible before reporting NTP visibility as the feed
    // needs to be visible in order to use for metrics.
    if ([self isFeedVisible]) {
      [self.feedMetricsRecorder recordNTPDidChangeVisibility:visible];
    }
  }
}

// Returns whether the user policies allow them to sync.
- (BOOL)isSyncAllowedByPolicy {
  return !SyncServiceFactory::GetForProfile(self.profile)
              ->HasDisableReason(
                  syncer::SyncService::DISABLE_REASON_ENTERPRISE_POLICY);
}

// Shows sign-in disabled snackbar message.
- (void)showSignInDisableMessage {
  id<SnackbarCommands> handler =
      static_cast<id<SnackbarCommands>>(self.browser->GetCommandDispatcher());
  SnackbarMessage* message = [[SnackbarMessage alloc]
      initWithTitle:
          l10n_util::GetNSString(
              IDS_IOS_NTP_FEED_SIGNIN_PROMO_DISABLE_SNACKBAR_MESSAGE)];

  [handler showSnackbarMessage:message];
}

// Restores the saved scroll position of the NTP associated with `self.webState`
// if necessary.
- (void)restoreNTPScrollPosition {
  if ([self isStartSurface]) {
    [self.NTPMediator.scrollConsumer restoreScrollPosition:-CGFLOAT_MAX];
  } else {
    [self.NTPMediator restoreNTPScrollPositionForWebState:self.webState];
  }
}

// Opens the Home customization menu at a specific `page`.
- (void)openCustomizationMenuAtPage:(CustomizationMenuPage)page
                           animated:(BOOL)animated {
  UIViewController* baseVC = [self activeViewController];
  _customizationCoordinator = [[HomeCustomizationCoordinator alloc]
      initWithBaseViewController:baseVC
                         browser:self.browser];
  _customizationCoordinator.delegate = self;
  [_customizationCoordinator start];
  [_customizationCoordinator presentCustomizationMenuPage:page];
  feature_engagement::Tracker* tracker =
      feature_engagement::TrackerFactory::GetForProfile(self.profile);

  tracker->NotifyEvent(feature_engagement::events::kHomeCustomizationMenuUsed);
  if (page == CustomizationMenuPage::kMain) {
    tracker->NotifyEvent(
        feature_engagement::events::kHomeBackgroundCustomizationMenuUsed);
    if (IsNTPEphemeralThemeEnabled()) {
      tracker->NotifyEvent(
          feature_engagement::events::kEphemeralThemePromoUsed);
    }
  }
}

// Applies and stores the cached ephemeral theme if no custom background or
// color theme is currently set (or if an ephemeral theme is already active).
- (void)maybeApplyEphemeralTheme {
  if (!self.profile || !IsNTPEphemeralThemeEnabled()) {
    return;
  }
  HomeBackgroundCustomizationService* backgroundCustomizationService =
      HomeBackgroundCustomizationServiceFactory::GetForProfile(self.profile);
  if (backgroundCustomizationService) {
    backgroundCustomizationService->MaybeApplyEphemeralTheme();
  }
}

// Returns the current customization state represnting the visibility of NTP
// components.
- (IOSNTPImpressionCustomizationState)currentCustomizationState {
  PrefService* prefService = self.prefService;
  BOOL MVTEnabled =
      prefService->GetBoolean(ntp_tiles::prefs::kMostVisitedHomeModuleEnabled);
  BOOL magicStackEnabled =
      prefService->GetBoolean(ntp_tiles::prefs::kMagicStackHomeModuleEnabled);
  BOOL feedEnabled = [self.NTPMediator isFeedHeaderVisible];

  // All components enabled/disabled.
  if (MVTEnabled && magicStackEnabled && feedEnabled) {
    return IOSNTPImpressionCustomizationState::kAllEnabled;
  }
  if (!MVTEnabled && !magicStackEnabled && !feedEnabled) {
    return IOSNTPImpressionCustomizationState::kAllDisabled;
  }

  // 2 components enabled.
  if (MVTEnabled && magicStackEnabled && !feedEnabled) {
    return IOSNTPImpressionCustomizationState::kMVTAndMagicStackEnabled;
  }
  if (MVTEnabled && !magicStackEnabled && feedEnabled) {
    return IOSNTPImpressionCustomizationState::kMVTAndFeedEnabled;
  }
  if (!MVTEnabled && magicStackEnabled && feedEnabled) {
    return IOSNTPImpressionCustomizationState::kMagicStackAndFeedEnabled;
  }

  // 1 component enabled.
  if (MVTEnabled && !magicStackEnabled && !feedEnabled) {
    return IOSNTPImpressionCustomizationState::kMVTEnabled;
  }
  if (!MVTEnabled && magicStackEnabled && !feedEnabled) {
    return IOSNTPImpressionCustomizationState::kMagicStackEnabled;
  }
  if (!MVTEnabled && !magicStackEnabled && feedEnabled) {
    return IOSNTPImpressionCustomizationState::kFeedEnabled;
  }

  NOTREACHED();
}

// Presents the Fakebox Lens icon IPH bubble without checking scroll position.
- (void)presentLensIconBubbleNow {
  NSString* text = l10n_util::GetNSString(IDS_IOS_LENS_PROMO_IPH_TEXT);
  UIView* icon = [LayoutGuideCenterForBrowser(self.browser)
      referencedViewUnderName:kFakeboxLensIconGuide];
  CGPoint anchorPoint = [icon.superview convertPoint:icon.frame.origin
                                              toView:nil];
  anchorPoint.x += icon.frame.size.width / 2;
  anchorPoint.y += icon.frame.size.height;

  BubbleViewControllerPresenter* presenter =
      [[BubbleViewControllerPresenter alloc]
          initDefaultBubbleWithText:text
                     arrowDirection:BubbleArrowDirectionUp
                          alignment:BubbleAlignmentBottomOrTrailing
                  dismissalCallback:nil];
  // Discard if it doesn't fit in the view as it is currently shown.
  UIViewController* activeVC = [self activeViewController];
  if (![presenter canPresentInView:activeVC.view anchorPoint:anchorPoint]) {
    return;
  }
  [presenter presentInViewController:activeVC anchorPoint:anchorPoint];
  _fakeboxLensIconBubblePresenter = presenter;
}

// Presents the AI Mode button IPH bubble without checking scroll position.
- (void)presentAIModeBubbleNow {
  NSString* text = l10n_util::GetNSString(IDS_IOS_LEVEL_UP_AI_SEARCH_IPH);
  UIView* aimButton = [LayoutGuideCenterForBrowser(self.browser)
      referencedViewUnderName:kNTPAIMButtonGuide];
  if (!aimButton) {
    return;
  }
  CGPoint anchorPoint = [aimButton.superview convertPoint:aimButton.frame.origin
                                                   toView:nil];
  anchorPoint.x += aimButton.frame.size.width / 2;
  anchorPoint.y += aimButton.frame.size.height;

  BubbleViewControllerPresenter* presenter =
      [[BubbleViewControllerPresenter alloc]
          initDefaultBubbleWithText:text
                     arrowDirection:BubbleArrowDirectionUp
                          alignment:BubbleAlignmentTopOrLeading
                  dismissalCallback:nil];
  // Discard if it doesn't fit in the view as it is currently shown.
  UIViewController* viewController = [self activeViewController];
  if (![presenter canPresentInView:viewController.view
                       anchorPoint:anchorPoint]) {
    return;
  }
  [presenter presentInViewController:viewController anchorPoint:anchorPoint];
  _aimBubblePresenter = presenter;
}

// Returns `YES` if conditions to focus on Composebox for AI Mode are met.
- (BOOL)canFocusComposeboxForAIM {
  switch (GetAimButtonRefactorArm()) {
    case AimButtonRefactorArm::kAimAsMvt:
    case AimButtonRefactorArm::kAimAsModule:
    case AimButtonRefactorArm::kNoChips:
    case AimButtonRefactorArm::kDisabled:
      return NO;
    case AimButtonRefactorArm::kAttachImageQuickAction:
    case AimButtonRefactorArm::kImageGenerationQuickAction:
    case AimButtonRefactorArm::kGenerateAndAttachQuickActions:
    case AimButtonRefactorArm::kFocusComposeboxAimQuickAction:
      return [_composeboxInputStateManager isEligibleToAIM];
  }
}

// Presents the Home customization menu button IPH bubble without checking
// scroll position.
- (void)presentCustomizationButtonBubbleNow {
  NSString* text =
      l10n_util::GetNSString(IDS_IOS_MAGIC_STACK_TIP_NTP_THEME_IPH);
  UIView* menuButton = [LayoutGuideCenterForBrowser(self.browser)
      referencedViewUnderName:kFeedIPHNamedGuide];
  if (!menuButton) {
    return;
  }
  CGPoint anchorPoint =
      [menuButton.superview convertPoint:menuButton.frame.origin toView:nil];
  anchorPoint.x += menuButton.frame.size.width / 2;
  anchorPoint.y += menuButton.frame.size.height;
  BubbleViewControllerPresenter* presenter =
      [[BubbleViewControllerPresenter alloc]
          initDefaultBubbleWithText:text
                     arrowDirection:BubbleArrowDirectionUp
                          alignment:BubbleAlignmentTopOrLeading
                  dismissalCallback:nil];
  UIViewController* activeVC = [self activeViewController];
  if (![presenter canPresentInView:activeVC.view anchorPoint:anchorPoint]) {
    return;
  }
  [presenter presentInViewController:activeVC anchorPoint:anchorPoint];
  _customizationButtonBubblePresenter = presenter;
}

// Opens composebox with AI chip enabled and images attached after user finishes
// selecting from the gallery.
- (void)openComposeboxWithImages:
    (NSArray<ComposeboxPickerImageResult*>*)images {
  CHECK(AreAimMerchandisingQuickActionsEnabled());
  CHECK_GT(images.count, 0u);
  [self dismissComposeboxPicker];

  ComposeboxAttachmentSelection* attachments =
      [[ComposeboxAttachmentSelection alloc] initWithTabSelection:{}
                                                           images:images
                                                            files:nil
                                                       driveItems:nil];

  // With dynamic AIM fulfillment, the image opens in regular search and routing
  // decides whether it needs AI Mode.
  BOOL dynamicAimFulfillment = [_composeboxInputStateManager isEligibleToAIM] &&
                               IsDynamicAimFulfillmentEnabled(
                                   ComposeboxEntrypoint::kNTPAttachImageButton);
  omnibox::ToolMode toolMode = dynamicAimFulfillment
                                   ? omnibox::ToolMode::TOOL_MODE_UNSPECIFIED
                                   : omnibox::ToolMode::TOOL_MODE_AIM;
  ComposeboxFocusParams* params = [[ComposeboxFocusParams alloc]
      initWithEntrypoint:ComposeboxEntrypoint::kNTPAttachImageButton
                   query:nil
                toolMode:toolMode
               modelMode:omnibox::ModelMode::MODEL_MODE_UNSPECIFIED
          attachmentList:attachments];

  ShowComposebox(self.browser, params);
}

// Disables the Magic Stack and Discover feed and presents an undo snackbar.
- (void)disableMagicStackAndFeedWithUndoSnackbar {
  PrefService* prefService = self.prefService;
  Browser* browser = self.browser;
  if (!self.started || !prefService || !browser) {
    return;
  }
  DiscoverFeedVisibilityBrowserAgent* feedVisibilityAgent =
      DiscoverFeedVisibilityBrowserAgent::FromBrowser(browser);
  BOOL wasMagicStackEnabled =
      prefService->GetBoolean(ntp_tiles::prefs::kMagicStackHomeModuleEnabled);
  BOOL wasFeedEnabled = feedVisibilityAgent->IsEnabled();
  self.prefService->SetBoolean(ntp_tiles::prefs::kMagicStackHomeModuleEnabled,
                               false);
  feedVisibilityAgent->SetEnabled(false);
  __weak __typeof(self) weakSelf = self;
  SnackbarMessageAction* action = [[SnackbarMessageAction alloc] init];
  action.title =
      l10n_util::GetNSString(IDS_IOS_NTP_CUSTOMIZATION_SNACKBAR_ACTION);
  action.handler = ^{
    [weakSelf restoreMagicStackEnabled:wasMagicStackEnabled
                           feedEnabled:wasFeedEnabled];
  };
  SnackbarMessage* message = [[SnackbarMessage alloc]
      initWithTitle:l10n_util::GetNSString(
                        IDS_IOS_NTP_CUSTOMIZATION_SNACKBAR_MESSAGE)];
  message.action = action;
  message.completionHandler = ^(BOOL triggeredByUserAction) {
    if (!triggeredByUserAction) {
      [weakSelf presentCustomizationButtonBubble];
    }
  };
  id<SnackbarCommands> snackbarHandler = HandlerForProtocol(
      self.browser->GetCommandDispatcher(), SnackbarCommands);
  [snackbarHandler showSnackbarMessage:message];
}

// Restores the Magic Stack and Discover feed visibility when Undo is tapped.
- (void)restoreMagicStackEnabled:(BOOL)magicStackEnabled
                     feedEnabled:(BOOL)feedEnabled {
  if (!self.started || !self.prefService || !self.browser) {
    return;
  }
  base::UmaHistogramEnumeration(kTipsNTPCustomizationPromoActionHistogram,
                                IOSTipsNTPCustomizationPromoAction::kUndone);
  self.prefService->SetBoolean(ntp_tiles::prefs::kMagicStackHomeModuleEnabled,
                               magicStackEnabled);
  DiscoverFeedVisibilityBrowserAgent::FromBrowser(self.browser)
      ->SetEnabled(feedEnabled);
}

#pragma mark - HomeCustomizationDelegate

- (void)dismissCustomizationMenu {
  // Return early if the customization menu is not presented to avoid dismissing
  // another view controller.
  if (!_customizationCoordinator) {
    return;
  }

  BOOL shouldShowPhotoNotSyncedSnackbar =
      _customizationCoordinator.shouldShowPhotoNotSyncedSnackbarOnDismiss;

  [_customizationCoordinator stop];
  _customizationCoordinator = nil;

  if (shouldShowPhotoNotSyncedSnackbar) {
    id<SnackbarCommands> snackbarHandler = HandlerForProtocol(
        self.browser->GetCommandDispatcher(), SnackbarCommands);
    NSString* title = l10n_util::GetNSString(
        IDS_IOS_HOME_BACKGROUND_CUSTOMIZATION_USER_UPLOAD_NOT_SYNCED_SNACKBAR);
    SnackbarMessage* message = [[SnackbarMessage alloc] initWithTitle:title];
    [snackbarHandler showSnackbarMessageOverBrowserToolbar:message];
  }

  if (_presentCustomizationButtonBubbleOnDismiss) {
    _presentCustomizationButtonBubbleOnDismiss = NO;
    [self presentCustomizationButtonBubble];
  }
}

#pragma mark - NewTabPageShortcutsHandler

- (void)openLensViewFinder {
  RecordHomeAction(IOSHomeActionType::kLens, [self isStartSurface]);
  [self.NTPMetricsRecorder recordLensTapped];
  feature_engagement::TrackerFactory::GetForProfile(self.profile)
      ->NotifyEvent(feature_engagement::events::kIOSLensButtonUsed);
  TriggerHapticFeedbackForSelectionChange();
  OpenLensInputSelectionCommand* command = [[OpenLensInputSelectionCommand
      alloc]
          initWithEntryPoint:LensEntrypoint::NewTabPage
           presentationStyle:LensInputSelectionPresentationStyle::SlideFromRight
      presentationCompletion:nil];
  [self dismissCustomizationMenu];
  id<LensCommands> lensHandler =
      HandlerForProtocol(self.browser->GetCommandDispatcher(), LensCommands);
  [lensHandler openLensInputSelection:command];
}

- (void)openAIM {
  RecordHomeAction(IOSHomeActionType::kQuickActionAIM, [self isStartSurface]);
  [self.NTPMetricsRecorder recordAIMButtonTapped];
  [self notifyAIModeUsedSignal];
  [self launchAIM];
}

- (void)openAIMImageGeneration {
  CHECK(IsImageGenerationQuickActionEnabled());
  RecordHomeAction(IOSHomeActionType::kQuickActionAIMImageGeneration,
                   [self isStartSurface]);
  [self.NTPMetricsRecorder recordAIMImageGenerationButtonTapped];

  if ([self canFocusComposeboxForAIM]) {
    ComposeboxFocusParams* params = [[ComposeboxFocusParams alloc]
        initWithEntrypoint:ComposeboxEntrypoint::kNTPImageGenerationButton];
    ShowComposebox(self.browser, params);
  }
}

- (void)openAIMAttachImage {
  CHECK(AreAimMerchandisingQuickActionsEnabled());
  RecordHomeAction(IOSHomeActionType::kQuickActionAIMAttachImage,
                   [self isStartSurface]);
  [self.NTPMetricsRecorder recordAIMAttachImageButtonTapped];

  if ([self canFocusComposeboxForAIM]) {
    NSUInteger attachmentLimit =
        [_composeboxInputStateManager remainingNumberOfImagesAllowed];

    // Builds the picker presenter.
    _composeboxPickerPresenter = [[ComposeboxPickerPresenter alloc]
        initWithBaseViewController:self.baseViewController
                           browser:self.browser
         driveDisclaimerController:nullptr];
    _composeboxPickerPresenter.delegate = self;

    [_composeboxPickerPresenter presentGalleryPickerWithLimit:attachmentLimit];
  }
}

- (void)preloadVoiceSearch {
  id<VoiceSearchCommands> voiceSearchHandler = HandlerForProtocol(
      self.browser->GetCommandDispatcher(), VoiceSearchCommands);
  [voiceSearchHandler preloadVoiceSearch];
}

- (void)loadVoiceSearchFromView:(UIView*)voiceSearchSourceView {
  RecordHomeAction(IOSHomeActionType::kVoiceSearch, [self isStartSurface]);
  [self.NTPMetricsRecorder recordVoiceSearchTapped];
  [self dismissCustomizationMenu];

  LayoutGuideCenter* layoutGuideCenter =
      LayoutGuideCenterForBrowser(self.browser);
  [layoutGuideCenter referenceView:voiceSearchSourceView
                         underName:kVoiceSearchButtonGuide];

  id<VoiceSearchCommands> handler = HandlerForProtocol(
      self.browser->GetCommandDispatcher(), VoiceSearchCommands);
  [handler startVoiceSearch];
}

- (void)openIncognitoSearch {
  if (IsIncognitoModeDisabled(self.prefService)) {
    return;
  }
  RecordHomeAction(IOSHomeActionType::kQuickActionIncognito,
                   [self isStartSurface]);
  [self.NTPMetricsRecorder recordIncognitoTapped];
  [self dismissCustomizationMenu];

  OpenNewTabCommand* command = [OpenNewTabCommand commandWithIncognito:YES];
  command.shouldFocusOmnibox = YES;
  id<SceneCommands> sceneHandler =
      HandlerForProtocol(self.browser->GetCommandDispatcher(), SceneCommands);
  [UIView performWithoutAnimation:^{
    [sceneHandler openURLInNewTab:command];
  }];
}

- (void)openMultimodalActionsMenu {
  RecordHomeAction(IOSHomeActionType::kPlusButton, [self isStartSurface]);
  [self.NTPMetricsRecorder recordPlusButtonTapped];
  [self dismissCustomizationMenu];

  // Fallback to opening AIM if eligibility changed in the meantime and the NTP
  // was not reloaded since.
  if (!_aimEligibilityService->IsFuseboxEligible()) {
    [self openAIMWeb];
  }

  if (IsComposeboxPlusButtonBottomSheet()) {
    [_composeboxMenuCoordinator presentBottomSheetMenu];
  } else {
    id<BrowserCoordinatorCommands> browserCoordinatorHandler =
        HandlerForProtocol(self.browser->GetCommandDispatcher(),
                           BrowserCoordinatorCommands);
    [browserCoordinatorHandler
        showComposeboxFromEntrypoint:ComposeboxEntrypoint::kNTPPlusButton
                           withQuery:nil];
  }
}

- (void)didOpenContextualMultimodalActionsMenu {
  RecordHomeAction(IOSHomeActionType::kPlusButton, [self isStartSurface]);
  [self.NTPMetricsRecorder recordPlusButtonTapped];
  [_composeboxMenuCoordinator recordAttachmentsMenuOpen];
}

#pragma mark - TabGridStateObserving

- (void)willEnterTabGrid {
  [self clearPresentedState];
}

- (void)willExitTabGrid {
  // Do nothing.
}

#pragma mark - SafariDataImportChildCoordinatorDelegate

- (void)safariDataImportCoordinatorWillDismissWorkflow:
    (SafariDataImportExportCoordinator*)coordinator {
  // Return early if the Safari import is not presented to avoid dismissing
  // another view controller.
  if (!_safariDataImportExportCoordinator) {
    return;
  }
  [_safariDataImportExportCoordinator stop];
  _safariDataImportExportCoordinator = nil;
}

- (void)showHomeBackgroundCustomizationPromoWithUIHandler:
            (id<PromosManagerUIHandler>)uiHandler
                                shouldAlertFETOfDismissal:
                                    (BOOL)shouldAlertFETOfDismissal {
  // The promo includes an in-product help bubble for the menu button itself.
  if (self.browser) {
    [HandlerForProtocol(self.browser->GetCommandDispatcher(), HelpCommands)
        presentInProductHelpWithType:InProductHelpType::
                                         kHomeBackgroundCustomization];
  }

  if (_customizationCoordinator) {
    // Make sure to alert the coordinator if user education is active, so it
    // can alert the Feature Engagement Tracker on dismissal.
    _customizationCoordinator.openedForUserEducation =
        shouldAlertFETOfDismissal;
    _customizationCoordinator.promosManagerUIHandler = uiHandler;
    return;
  }

  // Hide the 'new' badge for the current session after being tapped.
  [self.headerView hideBadgeOnCustomizationMenu];

  [self.NTPMetricsRecorder recordHomeCustomizationMenuOpenedFromEntrypoint:
                               HomeCustomizationEntrypoint::kPromo];

  // Apply and store the cached ephemeral theme if no custom background or
  // color theme is currently set.
  [self maybeApplyEphemeralTheme];

  [self openCustomizationMenuAtPage:CustomizationMenuPage::kMain animated:YES];
  // Make sure to alert the coordinator if user education is active, so it can
  // alert the Feature Engagement Tracker on dismissal.
  _customizationCoordinator.openedForUserEducation = shouldAlertFETOfDismissal;
  _customizationCoordinator.promosManagerUIHandler = uiHandler;
}

#pragma mark - ComposeboxPickerPresenterDelegate

- (void)composeboxPickerPresenter:(ComposeboxPickerPresenter*)presenter
                    didPickImages:
                        (NSArray<ComposeboxPickerImageResult*>*)results {
  CHECK(AreAimMerchandisingQuickActionsEnabled());
  CHECK_EQ(_composeboxPickerPresenter, presenter);
  CHECK_GT(results.count, 0u);

  __weak __typeof(self) weakSelf = self;
  [_composeboxPickerPresenter dismissPickerWithCompletion:^{
    [weakSelf openComposeboxWithImages:results];
  }];
}

@end
