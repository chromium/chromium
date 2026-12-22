// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/content_suggestions/coordinator/content_suggestions_coordinator.h"

#import <algorithm>
#import <optional>
#import <string>
#import <string_view>
#import <vector>

#import "base/apple/foundation_util.h"
#import "base/feature_list.h"
#import "base/i18n/language_tag.h"
#import "base/ios/block_types.h"
#import "base/ios/ios_util.h"
#import "base/memory/raw_ptr.h"
#import "base/metrics/histogram_functions.h"
#import "base/metrics/histogram_macros.h"
#import "base/metrics/user_metrics.h"
#import "base/metrics/user_metrics_action.h"
#import "base/strings/sys_string_conversions.h"
#import "components/application_locale_storage/application_locale_storage.h"
#import "components/commerce/core/commerce_feature_list.h"
#import "components/commerce/core/shopping_service.h"
#import "components/feed/core/v2/public/ios/pref_names.h"
#import "components/google/core/common/google_util.h"
#import "components/image_fetcher/core/image_data_fetcher.h"
#import "components/ntp_tiles/most_visited_sites.h"
#import "components/ntp_tiles/pref_names.h"
#import "components/password_manager/core/browser/ui/credential_ui_entry.h"
#import "components/password_manager/core/browser/ui/password_check_referrer.h"
#import "components/prefs/pref_service.h"
#import "components/search_engines/template_url.h"
#import "components/search_engines/template_url_prepopulate_data.h"
#import "components/search_engines/template_url_service.h"
#import "components/segmentation_platform/embedder/home_modules/constants.h"
#import "components/segmentation_platform/embedder/home_modules/home_modules_card_registry.h"
#import "components/segmentation_platform/embedder/home_modules/tips_manager/constants.h"
#import "components/segmentation_platform/public/features.h"
#import "components/segmentation_platform/public/segmentation_platform_service.h"
#import "components/send_tab_to_self/features.h"
#import "ios/chrome/app/application_delegate/app_state.h"
#import "ios/chrome/app/profile/profile_state.h"
#import "ios/chrome/app/tests_hook.h"
#import "ios/chrome/browser/aim/model/ai_mode_button_service_ios.h"
#import "ios/chrome/browser/aim/model/ai_mode_button_service_ios_factory.h"
#import "ios/chrome/browser/app_store_bundle/model/app_store_bundle_service_factory.h"
#import "ios/chrome/browser/authentication/ui_bundled/signin/signin_constants.h"
#import "ios/chrome/browser/authentication/ui_bundled/signin/signin_coordinator.h"
#import "ios/chrome/browser/bookmarks/model/bookmark_model_factory.h"
#import "ios/chrome/browser/commerce/model/push_notification/push_notification_feature.h"
#import "ios/chrome/browser/commerce/model/shopping_service_factory.h"
#import "ios/chrome/browser/content_suggestions/app_bundle_promo/coordinator/app_bundle_promo_mediator.h"
#import "ios/chrome/browser/content_suggestions/coordinator/content_suggestions_delegate.h"
#import "ios/chrome/browser/content_suggestions/coordinator/content_suggestions_mediator.h"
#import "ios/chrome/browser/content_suggestions/default_browser/coordinator/default_browser_mediator.h"
#import "ios/chrome/browser/content_suggestions/impression_limits/model/impression_limit_service_factory.h"
#import "ios/chrome/browser/content_suggestions/magic_stack/coordinator/magic_stack_ranking_model.h"
#import "ios/chrome/browser/content_suggestions/magic_stack/public/magic_stack_utils.h"
#import "ios/chrome/browser/content_suggestions/magic_stack/ui/magic_stack_collection_view.h"
#import "ios/chrome/browser/content_suggestions/magic_stack/ui/magic_stack_collection_view_audience.h"
#import "ios/chrome/browser/content_suggestions/magic_stack/ui/magic_stack_module_container_delegate.h"
#import "ios/chrome/browser/content_suggestions/model/content_suggestions_metrics_constants.h"
#import "ios/chrome/browser/content_suggestions/model/content_suggestions_metrics_recorder.h"
#import "ios/chrome/browser/content_suggestions/most_visited_tiles/coordinator/most_visited_tiles_mediator.h"
#import "ios/chrome/browser/content_suggestions/most_visited_tiles/public/pinned_site_action.h"
#import "ios/chrome/browser/content_suggestions/most_visited_tiles/ui/most_visited_item.h"
#import "ios/chrome/browser/content_suggestions/most_visited_tiles/ui/pinned_site_form_view_controller.h"
#import "ios/chrome/browser/content_suggestions/price_tracking_promo/coordinator/price_tracking_promo_action_delegate.h"
#import "ios/chrome/browser/content_suggestions/price_tracking_promo/coordinator/price_tracking_promo_mediator.h"
#import "ios/chrome/browser/content_suggestions/public/content_suggestions_constants.h"
#import "ios/chrome/browser/content_suggestions/public/ntp_home_constants.h"
#import "ios/chrome/browser/content_suggestions/safety_check/coordinator/safety_check_magic_stack_mediator.h"
#import "ios/chrome/browser/content_suggestions/safety_check/model/safety_check_utils.h"
#import "ios/chrome/browser/content_suggestions/safety_check/ui/safety_check_item_type.h"
#import "ios/chrome/browser/content_suggestions/send_tab_to_self/coordinator/send_tab_promo_mediator.h"
#import "ios/chrome/browser/content_suggestions/set_up_list/coordinator/set_up_list_default_browser_promo_coordinator.h"
#import "ios/chrome/browser/content_suggestions/set_up_list/coordinator/set_up_list_default_browser_promo_coordinator_delegate.h"
#import "ios/chrome/browser/content_suggestions/set_up_list/coordinator/set_up_list_mediator.h"
#import "ios/chrome/browser/content_suggestions/set_up_list/public/set_up_list_utils.h"
#import "ios/chrome/browser/content_suggestions/set_up_list/ui/set_up_list_item_view.h"
#import "ios/chrome/browser/content_suggestions/set_up_list/ui/set_up_list_show_more_view_controller.h"
#import "ios/chrome/browser/content_suggestions/set_up_list/ui/set_up_list_tap_delegate.h"
#import "ios/chrome/browser/content_suggestions/shop_card/coordinator/shop_card_action_delegate.h"
#import "ios/chrome/browser/content_suggestions/shop_card/coordinator/shop_card_mediator.h"
#import "ios/chrome/browser/content_suggestions/shortcuts/coordinator/shortcuts_mediator.h"
#import "ios/chrome/browser/content_suggestions/tab_resumption/coordinator/tab_resumption_mediator.h"
#import "ios/chrome/browser/content_suggestions/tips/coordinator/tips_magic_stack_mediator.h"
#import "ios/chrome/browser/content_suggestions/tips/coordinator/tips_ntp_customization_coordinator.h"
#import "ios/chrome/browser/content_suggestions/tips/model/tips_metrics.h"
#import "ios/chrome/browser/content_suggestions/tips/ui/tips_module_config.h"
#import "ios/chrome/browser/content_suggestions/ui/content_suggestions_collection_utils.h"
#import "ios/chrome/browser/content_suggestions/ui/content_suggestions_commands.h"
#import "ios/chrome/browser/content_suggestions/ui/content_suggestions_image_data_source.h"
#import "ios/chrome/browser/content_suggestions/ui/content_suggestions_view_controller.h"
#import "ios/chrome/browser/content_suggestions/ui/content_suggestions_view_controller_audience.h"
#import "ios/chrome/browser/default_browser/model/promo_source.h"
#import "ios/chrome/browser/default_browser/model/utils.h"
#import "ios/chrome/browser/discover_feed/model/discover_feed_service.h"
#import "ios/chrome/browser/discover_feed/model/discover_feed_service_factory.h"
#import "ios/chrome/browser/favicon/model/favicon_loader.h"
#import "ios/chrome/browser/favicon/model/ios_chrome_favicon_loader_factory.h"
#import "ios/chrome/browser/favicon/model/ios_chrome_large_icon_cache_factory.h"
#import "ios/chrome/browser/favicon/model/ios_chrome_large_icon_service_factory.h"
#import "ios/chrome/browser/favicon/model/large_icon_cache.h"
#import "ios/chrome/browser/feature_engagement/model/tracker_factory.h"
#import "ios/chrome/browser/history/model/history_service_factory.h"
#import "ios/chrome/browser/home_customization/coordinator/home_customization_delegate.h"
#import "ios/chrome/browser/home_customization/model/home_background_customization_service_factory.h"
#import "ios/chrome/browser/home_customization/utils/home_customization_constants.h"
#import "ios/chrome/browser/intelligence/bwg/model/gemini_service_factory.h"
#import "ios/chrome/browser/intelligence/bwg/utils/gemini_constants.h"
#import "ios/chrome/browser/intelligence/bwg/utils/gemini_entry_flow_result.h"
#import "ios/chrome/browser/intelligence/bwg/utils/gemini_prefs.h"
#import "ios/chrome/browser/lens/ui_bundled/lens_entrypoint.h"
#import "ios/chrome/browser/level_up/model/level_up_service_factory.h"
#import "ios/chrome/browser/menu/public/menu_histograms.h"
#import "ios/chrome/browser/menu/ui_bundled/browser_action_factory.h"
#import "ios/chrome/browser/ntp/model/new_tab_page_tab_helper.h"
#import "ios/chrome/browser/ntp/model/set_up_list_item_type.h"
#import "ios/chrome/browser/ntp/model/set_up_list_prefs.h"
#import "ios/chrome/browser/ntp/public/new_tab_page_actions_delegate.h"
#import "ios/chrome/browser/ntp/public/new_tab_page_constants.h"
#import "ios/chrome/browser/ntp/public/new_tab_page_delegate.h"
#import "ios/chrome/browser/ntp/public/new_tab_page_feature.h"
#import "ios/chrome/browser/ntp/public/new_tab_page_header_constants.h"
#import "ios/chrome/browser/ntp/shared/metrics/home_metrics.h"
#import "ios/chrome/browser/ntp_tiles/model/ios_most_visited_sites_factory.h"
#import "ios/chrome/browser/optimization_guide/model/optimization_guide_service_factory.h"
#import "ios/chrome/browser/passwords/model/password_checkup_utils.h"
#import "ios/chrome/browser/policy/model/policy_util.h"
#import "ios/chrome/browser/promos_manager/model/promos_manager_factory.h"
#import "ios/chrome/browser/push_notification/coordinator/notifications_opt_in_alert_coordinator.h"
#import "ios/chrome/browser/push_notification/model/constants.h"
#import "ios/chrome/browser/push_notification/model/provisional_push_notification_service.h"
#import "ios/chrome/browser/push_notification/model/provisional_push_notification_service_factory.h"
#import "ios/chrome/browser/push_notification/model/push_notification_client_id.h"
#import "ios/chrome/browser/push_notification/model/push_notification_service.h"
#import "ios/chrome/browser/push_notification/model/push_notification_settings_util.h"
#import "ios/chrome/browser/push_notification/model/push_notification_util.h"
#import "ios/chrome/browser/reading_list/model/reading_list_model_factory.h"
#import "ios/chrome/browser/safety_check/model/ios_chrome_safety_check_manager.h"
#import "ios/chrome/browser/safety_check/model/ios_chrome_safety_check_manager_factory.h"
#import "ios/chrome/browser/safety_check_notifications/utils/constants.h"
#import "ios/chrome/browser/safety_check_notifications/utils/utils.h"
#import "ios/chrome/browser/search_engines/model/template_url_service_factory.h"
#import "ios/chrome/browser/segmentation_platform/model/segmentation_platform_service_factory.h"
#import "ios/chrome/browser/shared/coordinator/alert/action_sheet_coordinator.h"
#import "ios/chrome/browser/shared/coordinator/alert/alert_coordinator.h"
#import "ios/chrome/browser/shared/coordinator/layout_guide/layout_guide_util.h"
#import "ios/chrome/browser/shared/coordinator/scene/scene_state.h"
#import "ios/chrome/browser/shared/model/application_context/application_context.h"
#import "ios/chrome/browser/shared/model/browser/browser.h"
#import "ios/chrome/browser/shared/model/prefs/pref_backed_boolean.h"
#import "ios/chrome/browser/shared/model/prefs/pref_names.h"
#import "ios/chrome/browser/shared/model/profile/profile_ios.h"
#import "ios/chrome/browser/shared/model/url/chrome_url_constants.h"
#import "ios/chrome/browser/shared/model/web_state_list/web_state_list.h"
#import "ios/chrome/browser/shared/public/commands/browser_coordinator_commands.h"
#import "ios/chrome/browser/shared/public/commands/command_dispatcher.h"
#import "ios/chrome/browser/shared/public/commands/credential_provider_promo_commands.h"
#import "ios/chrome/browser/shared/public/commands/gemini_commands.h"
#import "ios/chrome/browser/shared/public/commands/help_commands.h"
#import "ios/chrome/browser/shared/public/commands/lens_commands.h"
#import "ios/chrome/browser/shared/public/commands/level_up_commands.h"
#import "ios/chrome/browser/shared/public/commands/notifications_opt_in_commands.h"
#import "ios/chrome/browser/shared/public/commands/open_lens_input_selection_command.h"
#import "ios/chrome/browser/shared/public/commands/open_new_tab_command.h"
#import "ios/chrome/browser/shared/public/commands/picture_in_picture_commands.h"
#import "ios/chrome/browser/shared/public/commands/price_tracked_items_commands.h"
#import "ios/chrome/browser/shared/public/commands/scene_commands.h"
#import "ios/chrome/browser/shared/public/commands/search_image_with_lens_command.h"
#import "ios/chrome/browser/shared/public/commands/settings_commands.h"
#import "ios/chrome/browser/shared/public/commands/snackbar_commands.h"
#import "ios/chrome/browser/shared/public/commands/tips_passwords_commands.h"
#import "ios/chrome/browser/shared/public/commands/whats_new_commands.h"
#import "ios/chrome/browser/shared/public/features/features.h"
#import "ios/chrome/browser/shared/ui/util/uikit_ui_util.h"
#import "ios/chrome/browser/signin/model/authentication_service.h"
#import "ios/chrome/browser/signin/model/authentication_service_factory.h"
#import "ios/chrome/browser/signin/model/chrome_account_manager_service.h"
#import "ios/chrome/browser/signin/model/chrome_account_manager_service_factory.h"
#import "ios/chrome/browser/signin/model/identity_manager_factory.h"
#import "ios/chrome/browser/tips_manager/model/tips_manager_ios_factory.h"
#import "ios/chrome/browser/url_loading/model/url_loading_browser_agent.h"
#import "ios/chrome/browser/url_loading/model/url_loading_params.h"
#import "ios/chrome/grit/ios_branded_strings.h"
#import "ios/chrome/grit/ios_strings.h"
#import "ios/web/public/navigation/navigation_manager.h"
#import "ios/web/public/web_state.h"
#import "services/network/public/cpp/shared_url_loader_factory.h"
#import "third_party/search_engines_data/resources/definitions/prepopulated_engines.h"
#import "ui/base/l10n/l10n_util.h"
#import "ui/base/l10n/l10n_util_mac.h"
#import "url/gurl.h"

namespace {

// The identifier for the pin site form height detent.
NSString* const kPinSiteFormDetentIdentifier = @"kPinSiteFormDetentIdentifier";

// Returns the localized target URL for the Magic Stack Gemini tip, falling back
// to the unlocalized URL when application locale storage is unavailable or has
// an empty language tag.
GURL GetGeminiMagicStackTipTargetURL() {
  GURL targetURL(kGeminiMagicStackTipURL);
  ApplicationLocaleStorage* localeStorage =
      GetApplicationContext()->GetApplicationLocaleStorage();
  if (!localeStorage) {
    return targetURL;
  }
  std::string_view locale = localeStorage->GetTag().tag_string();
  if (locale.empty()) {
    return targetURL;
  }
  return google_util::AppendGoogleLocaleParam(targetURL, std::string(locale));
}

// Maps a `GeminiEntryFlowResult` to the corresponding Magic Stack Gemini tip
// funnel outcome bucket.
IOSTipsGeminiFlowOutcome GeminiTipFlowOutcomeForResult(
    GeminiEntryFlowResult result,
    BOOL isFirstSession) {
  switch (result) {
    case kGeminiEntryFlowResultSuccess:
      return isFirstSession ? IOSTipsGeminiFlowOutcome::kSuccessFREAccepted
                            : IOSTipsGeminiFlowOutcome::kSuccessFloatyOpened;
    case kGeminiEntryFlowResultCancelled:
      return IOSTipsGeminiFlowOutcome::kSignInCancelled;
    case kGeminiEntryFlowResultNoConsent:
      return IOSTipsGeminiFlowOutcome::kFRECancelled;
    case kGeminiEntryFlowResultAccountIneligibleByEnterprise:
      return IOSTipsGeminiFlowOutcome::kAccountIneligibleEnterprise;
    case kGeminiEntryFlowResultAccountIneligibleByGemini:
      return IOSTipsGeminiFlowOutcome::kAccountIneligibleWorkspace;
    case kGeminiEntryFlowResultAccountCapabilityRestricted:
      return IOSTipsGeminiFlowOutcome::kAccountIneligibleCapability;
    case kGeminiEntryFlowResultPageIneligible:
      return IOSTipsGeminiFlowOutcome::kPageLoadFailedOrIneligible;
    case kGeminiEntryFlowResultTimeout:
    case kGeminiEntryFlowResultUnknown:
      return IOSTipsGeminiFlowOutcome::kUnknownError;
  }
}

// Logs the user's decision to opt-in or opt-out of Safety Check notifications
// from the Magic Stack. Determines the source based on the `viaContextMenu`
// flag: if `true`, the action is logged as originating from the long-press
// menu; otherwise, it is logged as originating from the top-right action
// button.
void LogSafetyCheckNotificationOptIn(bool viaContextMenu) {
  if (viaContextMenu) {
    LogSafetyCheckNotificationOptInSource(
        SafetyCheckNotificationsOptInSource::kMagicStackLongPressMenuOptIn,
        SafetyCheckNotificationsOptInSource::kMagicStackLongPressMenuOptOut);
  } else {
    LogSafetyCheckNotificationOptInSource(
        SafetyCheckNotificationsOptInSource::
            kMagicStackTopRightActionButtonOptIn,
        SafetyCheckNotificationsOptInSource::
            kMagicStackTopRightActionButtonOptOut);
  }
}

}  // namespace

using segmentation_platform::TipIdentifier;

@interface ContentSuggestionsCoordinator () <
    ContentSuggestionsCommands,
    ContentSuggestionsViewControllerAudience,
    MagicStackCollectionViewControllerAudience,
    MagicStackModuleContainerDelegate,
    NotificationsOptInAlertCoordinatorDelegate,
    PriceTrackingPromoActionDelegate,
    SetUpListDefaultBrowserPromoCoordinatorDelegate,
    SetUpListTapDelegate,
    ShopCardActionDelegate,
    TipsNTPCustomizationCoordinatorDelegate,
    UIAdaptivePresentationControllerDelegate>

@property(nonatomic, strong)
    ContentSuggestionsViewController* contentSuggestionsViewController;
// The mediator used by this coordinator.
@property(nonatomic, strong)
    ContentSuggestionsMediator* contentSuggestionsMediator;
@property(nonatomic, strong) SetUpListMediator* setUpListMediator;
@property(nonatomic, strong) TipsMagicStackMediator* tipsMediator;

@end

@implementation ContentSuggestionsCoordinator {
  // The coordinator that displays the Default Browser Promo for the Set Up
  // List.
  SetUpListDefaultBrowserPromoCoordinator* _defaultBrowserPromoCoordinator;

  // The Show More Menu presented from the Set Up List in the Magic Stack.
  SetUpListShowMoreViewController* _setUpListShowMoreViewController;

  // The coordinator used to present an alert to enable notifications.
  // Used for Tips, Safety Check, Send Tab, and Price Tracking promo modules.
  NotificationsOptInAlertCoordinator* _notificationsOptInAlertCoordinator;

  MagicStackRankingModel* _magicStackRankingModel;

  // Module mediators.
  ShortcutsMediator* _shortcutsMediator;
  SafetyCheckMagicStackMediator* _safetyCheckMediator;
  AppBundlePromoMediator* _appBundlePromoMediator;
  MostVisitedTilesMediator* _mostVisitedTilesMediator;
  TabResumptionMediator* _tabResumptionMediator;
  PriceTrackingPromoMediator* _priceTrackingPromoMediator;
  ShopCardMediator* _shopCardMediator;
  SendTabPromoMediator* _sendTabPromoMediator;
  SigninCoordinator* _signinCoordinator;
  MagicStackCollectionViewController* _magicStackCollectionView;
  DefaultBrowserMediator* _defaultBrowserMediator;
  TipsNTPCustomizationCoordinator* _tipsNTPCustomizationCoordinator;

  raw_ptr<segmentation_platform::SegmentationPlatformService>
      _segmentationService;
  raw_ptr<web::WebState> _webState;

  // Authentication Service for the user's signed-in state.
  raw_ptr<AuthenticationService> _authService;

  // Ephemeral card whose visibility logging was deferred because the NTP was
  // bypassed when the card was initially shown.
  std::optional<ContentSuggestionsModuleType> _deferredEphemeralCard;

  // YES when a tap or inline interaction has already been recorded for the
  // current Tips card impression.
  BOOL _hasRecordedTipInteraction;

  // YES while a Magic Stack Gemini tip tap has an entry flow in progress.
  BOOL _geminiTipFlowInProgress;

  // YES when a mid-flow signed-in `-refresh` already reset the Magic Stack and
  // marked the Gemini tip interacted, so deferred completion skips removal.
  BOOL _geminiTipDismissedByRefresh;
}

- (void)start {
  // TODO(crbug.com/470320455): Replace all usages of
  // `static_cast<id<AnyCommand>>(dispatcher)` by
  // `HandlerForProtocol(dispatcher, AnyCommand)` in this method.
  DCHECK(self.browser);
  DCHECK(self.NTPActionsDelegate);
  if (self.started) {
    // Prevent this coordinator from being started twice in a row.
    return;
  }
  _started = YES;

  ProfileIOS* profile = self.profile;
  PrefService* prefs = profile->GetPrefs();

  _segmentationService =
      segmentation_platform::SegmentationPlatformServiceFactory::GetForProfile(
          profile);

  _authService = AuthenticationServiceFactory::GetForProfile(profile);

  // TODO(crbug.com/366182129): Move Safety Check provisional notification
  // enrollment to `SafetyCheckNotificationClient` once
  // `ProvisionalPushNotificationService` circular dependencies are fixed.
    if (ProvisionalPushNotificationService* service =
            ProvisionalPushNotificationServiceFactory::GetForProfile(profile)) {
      service->EnrollUserToProvisionalNotifications(
          ProvisionalPushNotificationService::ClientIdState::kDisabled,
          {PushNotificationClientId::kSafetyCheck});
    }

  favicon::LargeIconService* largeIconService =
      IOSChromeLargeIconServiceFactory::GetForProfile(profile);

  LargeIconCache* cache =
      IOSChromeLargeIconCacheFactory::GetForProfile(profile);

  std::unique_ptr<ntp_tiles::MostVisitedSites> mostVisitedFactory =
      IOSMostVisitedSitesFactory::NewForBrowserState(profile);

  ReadingListModel* readingListModel =
      ReadingListModelFactory::GetForProfile(profile);

  signin::IdentityManager* identityManager =
      IdentityManagerFactory::GetForProfile(profile);

  commerce::ShoppingService* shoppingService =
      commerce::ShoppingServiceFactory::GetForProfile(profile);

  self.contentSuggestionsMediator = [[ContentSuggestionsMediator alloc] init];

  ChromeAccountManagerService* accountManagerService =
      ChromeAccountManagerServiceFactory::GetForProfile(profile);

  history::HistoryService* historyService =
      ios::HistoryServiceFactory::GetForProfile(profile);

  feature_engagement::Tracker* engagementTracker =
      feature_engagement::TrackerFactory::GetForProfile(profile);

  NSMutableArray* moduleMediators = [NSMutableArray array];

  if (!IsNTPRedesignEnabled()) {
    AIModeButtonServiceIOS* aimButtonService =
        GetAimButtonRefactorArm() == AimButtonRefactorArm::kAimAsMvt
            ? AIModeButtonServiceIOSFactory::GetForProfile(profile)
            : nil;
    _mostVisitedTilesMediator = [[MostVisitedTilesMediator alloc]
        initWithMostVisitedSite:std::move(mostVisitedFactory)
                 historyService:historyService
                    prefService:prefs
               largeIconService:largeIconService
                 largeIconCache:cache
         URLLoadingBrowserAgent:UrlLoadingBrowserAgent::FromBrowser(
                                    self.browser)
          accountManagerService:accountManagerService
              engagementTracker:engagementTracker
              layoutGuideCenter:LayoutGuideCenterForBrowser(self.browser)
            aiModeButtonService:aimButtonService];
    _mostVisitedTilesMediator.contentSuggestionsDelegate = self.delegate;
    _mostVisitedTilesMediator.actionFactory = [[BrowserActionFactory alloc]
        initWithBrowser:self.browser
               scenario:kMenuScenarioHistogramMostVisitedEntry];
    _mostVisitedTilesMediator.snackbarHandler = HandlerForProtocol(
        self.browser->GetCommandDispatcher(), SnackbarCommands);
    _mostVisitedTilesMediator.helpHandler =
        HandlerForProtocol(self.browser->GetCommandDispatcher(), HelpCommands);
    _mostVisitedTilesMediator.NTPActionsDelegate = self.NTPActionsDelegate;
    [moduleMediators addObject:_mostVisitedTilesMediator];
    self.contentSuggestionsMediator.mostVisitedTilesMediator =
        _mostVisitedTilesMediator;
  }

  _shortcutsMediator = [[ShortcutsMediator alloc]
      initWithReadingListModel:readingListModel
      featureEngagementTracker:feature_engagement::TrackerFactory::
                                   GetForProfile(profile)
               identityManager:identityManager];
  _shortcutsMediator.NTPActionsDelegate = self.NTPActionsDelegate;
  _shortcutsMediator.dispatcher = static_cast<
      id<SceneCommands, BrowserCoordinatorCommands, WhatsNewCommands>>(
      self.browser->GetCommandDispatcher());
  [moduleMediators addObject:_shortcutsMediator];
  self.contentSuggestionsMediator.shortcutsMediator = _shortcutsMediator;

  _tabResumptionMediator = [[TabResumptionMediator alloc]
            initWithLocalState:GetApplicationContext()->GetLocalState()
                   prefService:prefs
               identityManager:identityManager
                       browser:self.browser
      optimizationGuideService:OptimizationGuideServiceFactory::GetForProfile(
                                   profile)
               shoppingService:commerce::ShoppingServiceFactory::GetForProfile(
                                   profile)];
  _tabResumptionMediator.NTPActionsDelegate = self.NTPActionsDelegate;

  [moduleMediators addObject:_tabResumptionMediator];
  if (IsPriceTrackingPromoCardEnabled(shoppingService, _authService, prefs)) {
    _priceTrackingPromoMediator = [[PriceTrackingPromoMediator alloc]
        initWithShoppingService:commerce::ShoppingServiceFactory::GetForProfile(
                                    profile)
                  bookmarkModel:ios::BookmarkModelFactory::GetForProfile(
                                    profile)
                   imageFetcher:std::make_unique<
                                    image_fetcher::ImageDataFetcher>(
                                    profile->GetSharedURLLoaderFactory())
                    prefService:prefs
                     localState:GetApplicationContext()->GetLocalState()
        pushNotificationService:GetApplicationContext()
                                    ->GetPushNotificationService()
          authenticationService:_authService
                  faviconLoader:IOSChromeFaviconLoaderFactory::GetForProfile(
                                    profile)];
    _priceTrackingPromoMediator.dispatcher =
        static_cast<id<SceneCommands, SnackbarCommands>>(
            self.browser->GetCommandDispatcher());
    _priceTrackingPromoMediator.actionDelegate = self;
    _priceTrackingPromoMediator.NTPActionsDelegate = self.NTPActionsDelegate;
    [moduleMediators addObject:_priceTrackingPromoMediator];
  }
  // Only users that are eligible for ShoppingList are eligible for the
  // ShopCard.
  if (shoppingService->IsShoppingListEligible()) {
    _shopCardMediator = [[ShopCardMediator alloc]
        initWithShoppingService:commerce::ShoppingServiceFactory::GetForProfile(
                                    profile)
                    prefService:prefs
                  bookmarkModel:ios::BookmarkModelFactory::GetForProfile(
                                    profile)
                   imageFetcher:std::make_unique<
                                    image_fetcher::ImageDataFetcher>(
                                    profile->GetSharedURLLoaderFactory())
                  faviconLoader:IOSChromeFaviconLoaderFactory::GetForProfile(
                                    profile)
         impressionLimitService:ImpressionLimitServiceFactory::GetForProfile(
                                    profile)];
    _shopCardMediator.NTPActionsDelegate = self.NTPActionsDelegate;
    [moduleMediators addObject:_shopCardMediator];
    _shopCardMediator.shopCardActionDelegate = self;
  }

  IOSChromeSafetyCheckManager* safetyCheckManager =
      IOSChromeSafetyCheckManagerFactory::GetForProfile(profile);
  _safetyCheckMediator = [[SafetyCheckMagicStackMediator alloc]
      initWithSafetyCheckManager:safetyCheckManager
                      localState:GetApplicationContext()->GetLocalState()
                       userState:prefs
                    profileState:self.browser->GetSceneState().profileState];
  _safetyCheckMediator.presentationAudience = self;
  [moduleMediators addObject:_safetyCheckMediator];

    FaviconLoader* faviconLoader =
        IOSChromeFaviconLoaderFactory::GetForProfile(profile);

    _sendTabPromoMediator =
        [[SendTabPromoMediator alloc] initWithFaviconLoader:faviconLoader
                                                prefService:prefs];
    _sendTabPromoMediator.notificationsDelegate = self;
    [moduleMediators addObject:_sendTabPromoMediator];

  BOOL areTipsCardsEnabled =
      prefs->GetBoolean(ntp_tiles::prefs::kTipsHomeModuleEnabled);

  if (areTipsCardsEnabled) {
    _tipsMediator = [[TipsMagicStackMediator alloc]
                    initWithIdentifier:TipIdentifier::kUnknown
                    profilePrefService:prefs
                       shoppingService:commerce::ShoppingServiceFactory::
                                           GetForProfile(profile)
                         bookmarkModel:ios::BookmarkModelFactory::GetForProfile(
                                           profile)
                          imageFetcher:std::make_unique<
                                           image_fetcher::ImageDataFetcher>(
                                           profile->GetSharedURLLoaderFactory())
        backgroundCustomizationService:
            HomeBackgroundCustomizationServiceFactory::GetForProfile(profile)
                 localStatePrefService:GetApplicationContext()->GetLocalState()
                 authenticationService:_authService];
    _tipsMediator.presentationAudience = self;
    [moduleMediators addObject:_tipsMediator];

    _appBundlePromoMediator = [[AppBundlePromoMediator alloc]
        initWithAppStoreBundleService:AppStoreBundleServiceFactory::
                                          GetForProfile(profile)
                   profilePrefService:prefs];
    _appBundlePromoMediator.presentationAudience = self;
    [moduleMediators addObject:_appBundlePromoMediator];

    _defaultBrowserMediator =
        [[DefaultBrowserMediator alloc] initWithProfilePrefService:prefs];
    _defaultBrowserMediator.presentationAudience = self;
    [moduleMediators addObject:_defaultBrowserMediator];
  }

  ContentSuggestionsViewController* viewController =
      [[ContentSuggestionsViewController alloc] init];
  viewController.audience = self;
  viewController.urlLoadingBrowserAgent =
      UrlLoadingBrowserAgent::FromBrowser(self.browser);
  self.contentSuggestionsViewController = viewController;

  BOOL isSetupListEnabled = set_up_list_utils::IsSetUpListActive(
      GetApplicationContext()->GetLocalState(), prefs);
  if (isSetupListEnabled) {
    const TemplateURL* defaultSearchURLTemplate =
        ios::TemplateURLServiceFactory::GetForProfile(profile)
            ->GetDefaultSearchProvider();
    BOOL isDefaultSearchEngine = defaultSearchURLTemplate &&
                                 defaultSearchURLTemplate->prepopulate_id() ==
                                     TemplateURLPrepopulateData::google.id;
    _setUpListMediator = [[SetUpListMediator alloc]
          initWithPrefService:prefs
              identityManager:identityManager
                   sceneState:self.browser->GetSceneState()
        isDefaultSearchEngine:isDefaultSearchEngine
         priceTrackingEnabled:IsPriceTrackingEnabled(profile)];
    _setUpListMediator.commandHandler = self;
    _setUpListMediator.delegate = self.delegate;
    self.contentSuggestionsMediator.setUpListMediator = _setUpListMediator;
    [moduleMediators addObject:_setUpListMediator];
  }
  _magicStackRankingModel = [[MagicStackRankingModel alloc]
         initWithSegmentationService:_segmentationService
                     shoppingService:commerce::ShoppingServiceFactory::
                                         GetForProfile(profile)
                         authService:_authService
                         prefService:prefs
                     moduleMediators:moduleMediators
                         tipsManager:TipsManagerIOSFactory::GetForProfile(
                                         profile)
                  templateURLService:ios::TemplateURLServiceFactory::
                                         GetForProfile(profile)
               appStoreBundleService:AppStoreBundleServiceFactory::
                                         GetForProfile(profile)
                       bookmarkModel:ios::BookmarkModelFactory::GetForProfile(
                                         profile)
                      levelUpService:LevelUpServiceFactory::GetForProfile(
                                         profile)
      backgroundCustomizationService:HomeBackgroundCustomizationServiceFactory::
                                         GetForProfile(profile)
                       geminiService:GeminiServiceFactory::GetForProfile(
                                         profile)];
  self.contentSuggestionsMediator.magicStackRankingModel =
      _magicStackRankingModel;
  _magicStackRankingModel.delegate = self.contentSuggestionsMediator;
  _magicStackRankingModel.homeStartDataSource = self.homeStartDataSource;
  if (IsLevelUpEnabled()) {
    _magicStackRankingModel.levelUpHandler = HandlerForProtocol(
        self.browser->GetCommandDispatcher(), LevelUpCommands);
  }

  MagicStackLayoutType layoutType = IsNTPRedesignEnabled()
                                        ? MagicStackLayoutType::kSmartStack
                                        : MagicStackLayoutType::kClassic;
  _magicStackCollectionView = [[MagicStackCollectionViewController alloc]
      initWithLayoutType:layoutType];
  _magicStackCollectionView.showsEditButton = !IsNTPRedesignEnabled();
  _magicStackCollectionView.audience = self;
  if (!IsNTPRedesignEnabled()) {
    _mostVisitedTilesMediator.consumer = self.contentSuggestionsViewController;
  }

  self.contentSuggestionsMediator.magicStackConsumer =
      _magicStackCollectionView;
  self.contentSuggestionsMediator.consumer =
      self.contentSuggestionsViewController;
  [self.browser->GetCommandDispatcher()
      startDispatchingToTarget:self
                   forProtocol:@protocol(ContentSuggestionsCommands)];
  if (!IsNTPRedesignEnabled()) {
    _mostVisitedTilesMediator.contentSuggestionsHandler = HandlerForProtocol(
        self.browser->GetCommandDispatcher(), ContentSuggestionsCommands);
  }
}

- (void)stop {
  _deferredEphemeralCard = std::nullopt;
  _hasRecordedTipInteraction = NO;
  _geminiTipFlowInProgress = NO;
  _geminiTipDismissedByRefresh = NO;
  _segmentationService = nullptr;
  _authService = nullptr;
  _webState = nullptr;
  [_shortcutsMediator disconnect];
  _shortcutsMediator = nil;
  [_safetyCheckMediator disconnect];
  _safetyCheckMediator = nil;
  [_sendTabPromoMediator disconnect];
  _sendTabPromoMediator = nil;
  [_tipsMediator disconnect];
  _tipsMediator = nil;
  [_setUpListMediator disconnect];
  _setUpListMediator = nil;
  if (!IsNTPRedesignEnabled()) {
    [_mostVisitedTilesMediator disconnect];
    _mostVisitedTilesMediator = nil;
  }
  [_tabResumptionMediator disconnect];
  _tabResumptionMediator = nil;
  [_magicStackRankingModel disconnect];
  _magicStackRankingModel = nil;
  [_appBundlePromoMediator disconnect];
  _appBundlePromoMediator = nil;
  [_defaultBrowserMediator disconnect];
  _defaultBrowserMediator = nil;
  [_priceTrackingPromoMediator disconnect];
  _priceTrackingPromoMediator = nil;
  [_shopCardMediator disconnect];
  _shopCardMediator = nil;
  [self.contentSuggestionsMediator disconnect];
  self.contentSuggestionsMediator = nil;
  self.contentSuggestionsViewController.audience = nil;
  self.contentSuggestionsViewController.urlLoadingBrowserAgent = nullptr;
  self.contentSuggestionsViewController = nil;
  [self clearPresentedState];
  [self.browser->GetCommandDispatcher()
      stopDispatchingForProtocol:@protocol(ContentSuggestionsCommands)];
  _started = NO;
}

- (ContentSuggestionsViewController*)viewController {
  return self.contentSuggestionsViewController;
}

- (void)clearPresentedState {
  _geminiTipFlowInProgress = NO;
  [_defaultBrowserPromoCoordinator stop];
  _defaultBrowserPromoCoordinator = nil;
  [_notificationsOptInAlertCoordinator stop];
  _notificationsOptInAlertCoordinator = nil;
  [self stopSigninCoordinator];
  [_tipsNTPCustomizationCoordinator stop];
  _tipsNTPCustomizationCoordinator = nil;
  [_setUpListShowMoreViewController.presentingViewController
      dismissViewControllerAnimated:NO
                         completion:nil];
  _setUpListShowMoreViewController = nil;
}

#pragma mark - Public methods

- (void)didOpenMainCustomizationMenu {
  if (!_tipsMediator ||
      _tipsMediator.config.identifier != TipIdentifier::kNTPTheme) {
    return;
  }
  segmentation_platform::home_modules::HomeModulesCardRegistry* registry =
      segmentation_platform::SegmentationPlatformServiceFactory::
          GetHomeCardRegistryForProfile(self.profile);
  if (registry) {
    registry->NotifyCardInteracted(
        segmentation_platform::kNTPThemeEphemeralModule);
  }
  [_tipsMediator removeModuleWithCompletion:nil];
}

- (web::WebState*)webState {
  return _webState.get();
}

- (void)setWebState:(web::WebState*)webState {
  if (_webState == webState) {
    return;
  }
  if (_webState) {
    [_tipsMediator completeInPlaceInteractionIfNeeded];
  }
  _webState = webState;
  _deferredEphemeralCard = std::nullopt;
}

- (void)refresh {
  _deferredEphemeralCard = std::nullopt;
  _hasRecordedTipInteraction = NO;
  [_magicStackCollectionView reset];
  // Refresh in case there are new MVT to show.
  if (!IsNTPRedesignEnabled()) {
    [_mostVisitedTilesMediator refreshMostVisitedTiles];
  }
  [_safetyCheckMediator reset];
  [_priceTrackingPromoMediator reset];
  // If a signed-out Gemini tip entry flow is in flight and the user has now
  // signed in, mark the Gemini card interacted before re-fetching the Magic
  // Stack ranking so the signed-in refresh does not re-show the Gemini tip.
  if (_geminiTipFlowInProgress && _authService &&
      _authService->HasPrimaryIdentity()) {
    [self notifyTipInteracted:TipIdentifier::kGemini];
    _geminiTipDismissedByRefresh = YES;
  }
  [_magicStackRankingModel fetchLatestMagicStackRanking];
  // Fetch after resetting ranking since subscriptions could be returned
  // synchronously.
  [_priceTrackingPromoMediator fetchLatestSubscription];
}

- (void)logDeferredEphemeralCardVisibilityIfNeeded {
  if (!_deferredEphemeralCard.has_value()) {
    return;
  }
  [self logEphemeralCardVisibility:_deferredEphemeralCard.value()];
}

#pragma mark - ContentSuggestionsCommands and Helpers

- (void)showSetUpListSeeMoreMenuExpanded:(BOOL)expanded {
  [_setUpListShowMoreViewController.presentingViewController
      dismissViewControllerAnimated:NO
                         completion:nil];
  NSArray<SetUpListItemViewData*>* items = [self.setUpListMediator allItems];

  _setUpListShowMoreViewController =
      [[SetUpListShowMoreViewController alloc] initWithItems:items];
  _setUpListShowMoreViewController.tapDelegate = self;

  UINavigationController* navController = [[UINavigationController alloc]
      initWithRootViewController:_setUpListShowMoreViewController];
  navController.modalPresentationStyle = UIModalPresentationPageSheet;
  navController.presentationController.delegate = self;

  UISheetPresentationController* presentationController =
      navController.sheetPresentationController;

  presentationController.prefersEdgeAttachedInCompactHeight = YES;
  presentationController.widthFollowsPreferredContentSizeWhenEdgeAttached = YES;
  presentationController.detents = @[
    [UISheetPresentationControllerDetent mediumDetent],
    [UISheetPresentationControllerDetent largeDetent]
  ];
  if (expanded) {
    presentationController.selectedDetentIdentifier =
        UISheetPresentationControllerDetentIdentifierLarge;
  }

  [_magicStackCollectionView presentViewController:navController
                                          animated:YES
                                        completion:nil];
}

- (void)showPinnedSiteCreator {
  [self presentViewControllerWithPinnedSiteAction:PinnedSiteAction::kCreate
                                          forItem:nil];
}

- (void)showPinnedSiteEditorForItem:(MostVisitedItem*)item {
  [self presentViewControllerWithPinnedSiteAction:PinnedSiteAction::kModify
                                          forItem:item];
}

// Presents the form to pin a site to the most visited tile in a
// navigation controller. If the form is used for site editing, provide original
// `item` for placeholding purpose.
- (void)presentViewControllerWithPinnedSiteAction:(PinnedSiteAction)action
                                          forItem:(MostVisitedItem*)item {
  if (action == PinnedSiteAction::kModify) {
    CHECK(item);
  }
  PinnedSiteFormViewController* viewController =
      [[PinnedSiteFormViewController alloc] initWithAction:action forItem:item];
  if (!IsNTPRedesignEnabled()) {
    viewController.mutator = _mostVisitedTilesMediator;
  }
  UINavigationController* navController = [[UINavigationController alloc]
      initWithRootViewController:viewController];
  navController.modalPresentationStyle = UIModalPresentationFormSheet;
  UISheetPresentationController* sheetPresentationController =
      navController.sheetPresentationController;
  auto detentResolver = ^CGFloat(
      id<UISheetPresentationControllerDetentResolutionContext> context) {
    /// Use the same detent height as othe form sheets for home customization.
    return kBottomSheetDetentHeight;
  };
  sheetPresentationController.detents = @[ [UISheetPresentationControllerDetent
      customDetentWithIdentifier:kPinSiteFormDetentIdentifier
                        resolver:detentResolver] ];
  sheetPresentationController.prefersEdgeAttachedInCompactHeight = YES;
  navController.presentationController.delegate = viewController;
  [self.contentSuggestionsViewController presentViewController:navController
                                                      animated:YES
                                                    completion:nil];
}

#pragma mark - ContentSuggestionsViewControllerAudience

- (void)viewWillDisappear {
  DiscoverFeedServiceFactory::GetForProfile(self.profile)
      ->SetIsShownOnStartSurface(false);
}

- (void)contentSuggestionsWasUpdated {
  [self.delegate contentSuggestionsWasUpdated];
}

- (void)didTapAIMModule {
  CHECK_EQ(GetAimButtonRefactorArm(), AimButtonRefactorArm::kAimAsModule);
  [self.NTPActionsDelegate standaloneAIMModuleOpened];
}

- (void)didSelectTip:(segmentation_platform::TipIdentifier)tip {
  CHECK(_tipsMediator);

  if (tip == TipIdentifier::kGemini) {
    [self handleGeminiTipSelected];
    return;
  }

  // Log the Tips (Magic Stack) Module tap immediately before starting the
  // removal animation so click metrics are not dropped if the animation is
  // interrupted.
  [self recordTipInteractionIfNeeded:tip];

  __weak __typeof(self) weakSelf = self;

  ProceduralBlock completion = ^{
    [weakSelf openTipDestination:tip];
  };

  [_tipsMediator removeModuleWithCompletion:completion];
}

// Removes the App Bundle promo from the Magic Stack and opens the App Store
// page to install the Best of Google bundle.
- (void)didSelectAppBundlePromo {
  CHECK(_appBundlePromoMediator);

  __weak __typeof(self) weakSelf = self;
  [_appBundlePromoMediator removeModuleWithCompletion:^{
    [weakSelf presentAppStoreBundlePage];
  }];
}

// Presents the Best of Google bundle install page in the App Store.
- (void)presentAppStoreBundlePage {
  [_appBundlePromoMediator
      presentAppStoreBundlePage:self.magicStackCollectionView
                 withCompletion:nil];
}

- (void)didTapDefaultBrowserPromo {
  [_magicStackRankingModel logMagicStackEngagementForType:
                               ContentSuggestionsModuleType::kDefaultBrowser];
  id<PictureInPictureCommands> PIPHandler = HandlerForProtocol(
      self.browser->GetCommandDispatcher(), PictureInPictureCommands);
  OpenIOSDefaultBrowserSettingsPage(/*force_default_apps_if_available=*/false,
                                    /*ui_application_to_use=*/nil, PIPHandler);
}

- (void)openTipDestination:(segmentation_platform::TipIdentifier)tip {
  CHECK(_tipsMediator);
  [self.customizationDelegate dismissCustomizationMenu];
  switch (tip) {
    case TipIdentifier::kUnknown:
      NOTREACHED();
    case TipIdentifier::kLensShop:
    case TipIdentifier::kLensSearch:
    case TipIdentifier::kLensTranslate: {
      LensEntrypoint entryPoint = tip == TipIdentifier::kLensTranslate
                                      ? LensEntrypoint::TranslateOnebox
                                      : LensEntrypoint::NewTabPage;

      if (tip == TipIdentifier::kLensShop &&
          _tipsMediator.config.productImageData.length > 0) {
        UIImage* productImage =
            [UIImage imageWithData:_tipsMediator.config.productImageData];

        if (productImage) {
          // C2PA: Product image would not have C2PA metadata. b/541315801
          SearchImageWithLensCommand* command =
              [[SearchImageWithLensCommand alloc] initWithImage:productImage
                                                     entryPoint:entryPoint];

          [HandlerForProtocol(self.browser->GetCommandDispatcher(),
                              LensCommands) searchImageWithLens:command];

          break;
        }
      }

      OpenLensInputSelectionCommand* command =
          [[OpenLensInputSelectionCommand alloc]
                  initWithEntryPoint:entryPoint
                   presentationStyle:LensInputSelectionPresentationStyle::
                                         SlideFromRight
              presentationCompletion:nil];

      command.presentNTPLensIconBubbleOnDismiss = YES;

      [HandlerForProtocol(self.browser->GetCommandDispatcher(), LensCommands)
          openLensInputSelection:command];

      break;
    }
    case TipIdentifier::kAddressBarPosition:
      [HandlerForProtocol(self.browser->GetCommandDispatcher(),
                          BrowserCoordinatorCommands)
          showOmniboxPositionChoice];
      break;
    case TipIdentifier::kEnhancedSafeBrowsing: {
        [HandlerForProtocol(self.browser->GetCommandDispatcher(),
                            BrowserCoordinatorCommands)
            showEnhancedSafeBrowsingPromo];
      break;
    }
    case TipIdentifier::kSavePasswords:
    case TipIdentifier::kAutofillPasswords: {
      [HandlerForProtocol(self.browser->GetCommandDispatcher(),
                          TipsPasswordsCommands)
          showPasswordsTipForIdentifier:_tipsMediator.config.identifier];
      break;
    }
    case TipIdentifier::kNTPTheme: {
      [self.delegate openMainCustomizationMenuWithIconBubbleOnDismiss:YES
                                                       scrollToBottom:NO];
      break;
    }
    case TipIdentifier::kTipsNotifications: {
      CHECK(!segmentation_platform::features::
                IsMagicStackTipsNotificationTipIosActionableEnabled());
      [HandlerForProtocol(self.browser->GetCommandDispatcher(),
                          NotificationsOptInCommands)
          showNotificationsOptInFromAccessPoint:NotificationOptInAccessPoint::
                                                    kTips
                             baseViewController:self.magicStackCollectionView];
      break;
    }
    case TipIdentifier::kNTPCustomization: {
      if (segmentation_platform::features::
              IsMagicStackNTPCustomizationTipIosActionableEnabled()) {
        [_tipsNTPCustomizationCoordinator stop];
        _tipsNTPCustomizationCoordinator =
            [[TipsNTPCustomizationCoordinator alloc]
                initWithBaseViewController:self.magicStackCollectionView
                                   browser:self.browser];
        _tipsNTPCustomizationCoordinator.delegate = self;
        [_tipsNTPCustomizationCoordinator start];
        break;
      }
      [self.delegate openMainCustomizationMenuWithIconBubbleOnDismiss:YES
                                                       scrollToBottom:YES];
      break;
    }
    case TipIdentifier::kGemini:
      // Handled directly in `-didSelectTip:` via `-handleGeminiTipSelected`.
      NOTREACHED();
  }
}

- (void)didSelectNTPThemePhotoPicker {
  base::UmaHistogramEnumeration(
      kTipsNTPThemeActionHistogram,
      IOSTipsNTPThemeActionableAction::kPhotoPickerOpened);
  [self recordTipInteractionIfNeeded:TipIdentifier::kNTPTheme];
  [self.delegate openNTPBackgroundPhotoPicker];
}

- (void)didSelectNTPThemeOption {
  [self recordTipInteractionIfNeeded:TipIdentifier::kNTPTheme];
}

- (void)didSaveNTPThemeBackgroundPhoto {
  [self.delegate presentCustomizationButtonBubble];
}

- (void)didToggleTipsNotificationsSwitch:(BOOL)enabled {
  base::UmaHistogramBoolean(kTipsNotificationsActionHistogram, enabled);
  [self recordTipInteractionIfNeeded:TipIdentifier::kTipsNotifications];
  if (enabled) {
    [self enableNotifications:ContentSuggestionsModuleType::kTips
               viaContextMenu:NO];
  } else {
    [self disableNotifications:ContentSuggestionsModuleType::kTips
                viaContextMenu:NO];
  }
}

#pragma mark - MagicStackCollectionViewAudience

- (void)didTapMagicStackEditButton {
  base::RecordAction(base::UserMetricsAction("IOSMagicStackSettingsOpened"));
  [self.delegate openMagicStackCustomizationMenu];
}

- (void)logEphemeralCardVisibility:(ContentSuggestionsModuleType)card {
  if ([self.delegate isNTPBypassed]) {
    _deferredEphemeralCard = card;
    return;
  }
  _deferredEphemeralCard = std::nullopt;
  segmentation_platform::home_modules::HomeModulesCardRegistry* registry =
      segmentation_platform::SegmentationPlatformServiceFactory::
          GetHomeCardRegistryForProfile(self.profile);

  switch (card) {
    case ContentSuggestionsModuleType::kPriceTrackingPromo:
      registry->NotifyCardShown(
          segmentation_platform::kPriceTrackingNotificationPromo);
      break;
    case ContentSuggestionsModuleType::kSendTabPromo:
      registry->NotifyCardShown(
          segmentation_platform::kSendTabNotificationPromo);
      break;
    case ContentSuggestionsModuleType::kTipsWithProductImage:
    case ContentSuggestionsModuleType::kTips:
    case ContentSuggestionsModuleType::kTipsNTPThemeActionable: {
      CHECK(_tipsMediator);
      TipIdentifier tipIdentifier = _tipsMediator.config.identifier;
      std::optional<std::string_view> name =
          OutputLabelForTipIdentifier(tipIdentifier);
      if (name.has_value()) {
        registry->NotifyCardShown(std::string(name.value()).c_str());
        // Log the Tips (Magic Stack) Module that was displayed to the user.
        base::UmaHistogramEnumeration(
            kTipsMagicStackModuleDisplayedTypeHistogram, tipIdentifier);
        if (tipIdentifier == TipIdentifier::kGemini) {
          base::UmaHistogramEnumeration(kTipsGeminiDisplayedUserStateHistogram,
                                        [self currentGeminiTipUserState]);
        }
        break;
      }
      [[fallthrough]];
    }
    case ContentSuggestionsModuleType::kAppBundlePromo: {
      registry->NotifyCardShown(
          segmentation_platform::kAppBundlePromoEphemeralModule);
      UMA_HISTOGRAM_BOOLEAN(kAppBundlePromoImpression, true);
      break;
    }
    case ContentSuggestionsModuleType::kDefaultBrowser: {
      registry->NotifyCardShown(
          segmentation_platform::kDefaultBrowserPromoEphemeralModule);
      break;
    }
    default:
      NOTREACHED();
  }
}

- (void)logTopModuleImpressionForType:(ContentSuggestionsModuleType)moduleType {
  LogTopModuleImpressionForType(moduleType, self.profile->GetPrefs());
}

#pragma mark - MagicStackModuleContainerDelegate

- (void)seeMoreWasTappedForModuleType:(ContentSuggestionsModuleType)type {
  [self.customizationDelegate dismissCustomizationMenu];
  switch (type) {
    case ContentSuggestionsModuleType::kSafetyCheck:
      [self didSelectSafetyCheckItem:SafetyCheckItemType::kDefault];
      break;
    case ContentSuggestionsModuleType::kCompactedSetUpList: {
      BOOL expanded = !IsCompactWidth(
          _magicStackCollectionView.view.window.traitCollection);
      [self showSetUpListSeeMoreMenuExpanded:expanded];
      break;
    }
    case ContentSuggestionsModuleType::kTabResumption:
      [self showMagicStackRecentTabs];
      break;
    case ContentSuggestionsModuleType::kShopCard: {
      id<PriceTrackedItemsCommands> priceNotificationsCommands =
          HandlerForProtocol(self.browser->GetCommandDispatcher(),
                             PriceTrackedItemsCommands);
      [priceNotificationsCommands showPriceTrackedItems];
      break;
    }
    case ContentSuggestionsModuleType::kTipsNTPThemeActionable:
      base::UmaHistogramEnumeration(
          kTipsNTPThemeActionHistogram,
          IOSTipsNTPThemeActionableAction::kSeeMoreTapped);
      [_tipsMediator logEngagementIfNeededForType:ContentSuggestionsModuleType::
                                                      kTipsNTPThemeActionable];
      [self didSelectTip:segmentation_platform::TipIdentifier::kNTPTheme];
      break;
    default:
      break;
  }
}

- (void)neverShowModuleType:(ContentSuggestionsModuleType)type {
  switch (type) {
    case ContentSuggestionsModuleType::kMostVisited:
      if (!IsNTPRedesignEnabled()) {
        [_mostVisitedTilesMediator disableModule];
      }
      break;
    case ContentSuggestionsModuleType::kTabResumption:
      [_tabResumptionMediator disableModule];
      break;
    case ContentSuggestionsModuleType::kSafetyCheck:
      [_safetyCheckMediator disableModule];
      break;
    case ContentSuggestionsModuleType::kPriceTrackingPromo: {
      base::RecordAction(base::UserMetricsAction(
          "Commerce.PriceTracking.MagicStackPromo.Hidden"));
      [_priceTrackingPromoMediator disableModule];
      break;
    }
    case ContentSuggestionsModuleType::kSendTabPromo: {
      // The Send Tab Promo has an impression limit of 1, so it's sufficient to
      // just hide the module.
      [_sendTabPromoMediator dismissModule];
      break;
    }
    case ContentSuggestionsModuleType::kSetUpListDefaultBrowser:
    case ContentSuggestionsModuleType::kSetUpListAutofill:
    case ContentSuggestionsModuleType::kSetUpListNotifications:
    case ContentSuggestionsModuleType::kCompactedSetUpList:
    case ContentSuggestionsModuleType::kTipsWithProductImage:
    case ContentSuggestionsModuleType::kTips:
    case ContentSuggestionsModuleType::kAppBundlePromo:
    case ContentSuggestionsModuleType::kDefaultBrowser:
    case ContentSuggestionsModuleType::kTipsNTPThemeActionable: {
      // Disable all cards with "Chrome Tips" header.
      [self disableTipsModules];
      break;
    }
    case ContentSuggestionsModuleType::kShopCard: {
      [_shopCardMediator disableModule];
      break;
    }
    default:
      break;
  }
}

// Returns the `PushNotificationClientId` associated with the specified `type`.
// Currently, push notifications are exclusively supported by the Set Up List
// and Safety Check modules.
- (PushNotificationClientId)pushNotificationClientId:
    (ContentSuggestionsModuleType)type {
  // This is only supported for Tips, Send Tab, Safety Check, and Price
  // Tracking Promo modules.
  CHECK(IsTipsModuleType(type) ||
        type == ContentSuggestionsModuleType::kSafetyCheck ||
        type == ContentSuggestionsModuleType::kSendTabPromo ||
        type == ContentSuggestionsModuleType::kPriceTrackingPromo);

  if (type == ContentSuggestionsModuleType::kSafetyCheck) {
    return PushNotificationClientId::kSafetyCheck;
  }

  if (IsTipsModuleType(type)) {
    return PushNotificationClientId::kTips;
  }

  if (type == ContentSuggestionsModuleType::kSendTabPromo) {
    return PushNotificationClientId::kSendTab;
  }

  if (type == ContentSuggestionsModuleType::kPriceTrackingPromo) {
    return PushNotificationClientId::kCommerce;
  }

  NOTREACHED();
}

// Retrieves the message ID for the push notification feature title associated
// with the specified `ContentSuggestionsModuleType`. Currently, push
// notifications are exclusively supported by the Set Up List, Send Tab, and
// Safety Check modules.
- (int)pushNotificationTitleMessageId:(ContentSuggestionsModuleType)type {
  // This is only supported for Tips, Send Tab, Safety Check, and Price
  // Tracking Promo modules.
  CHECK(IsTipsModuleType(type) ||
        type == ContentSuggestionsModuleType::kSafetyCheck ||
        type == ContentSuggestionsModuleType::kSendTabPromo ||
        type == ContentSuggestionsModuleType::kPriceTrackingPromo);

  if (type == ContentSuggestionsModuleType::kSafetyCheck) {
    return IDS_IOS_SAFETY_CHECK_TITLE;
  }

  if (IsTipsModuleType(type)) {
    return IDS_IOS_MAGIC_STACK_TIP_TITLE;
  }

  if (type == ContentSuggestionsModuleType::kSendTabPromo) {
    return IDS_IOS_SEND_TAB_PROMO_FEATURE_NAME_FOR_SNACKBAR;
  }

  if (type == ContentSuggestionsModuleType::kPriceTrackingPromo) {
    return IDS_IOS_CONTENT_SUGGESTIONS_PRICE_TRACKING_PROMO_TITLE;
  }

  NOTREACHED();
}

- (NotificationOptInAccessPoint)convertModuleTypeToNotificationOptInAccessPoint:
    (ContentSuggestionsModuleType)type {
  switch (type) {
    case ContentSuggestionsModuleType::kSafetyCheck:
      return NotificationOptInAccessPoint::kSafetyCheck;
    case ContentSuggestionsModuleType::kSendTabPromo:
      return NotificationOptInAccessPoint::kSendTabMagicStackPromo;
    case ContentSuggestionsModuleType::kSetUpListDefaultBrowser:
    case ContentSuggestionsModuleType::kSetUpListAutofill:
    case ContentSuggestionsModuleType::kSetUpListNotifications:
    case ContentSuggestionsModuleType::kCompactedSetUpList:
    case ContentSuggestionsModuleType::kSetUpListAllSet:
      return NotificationOptInAccessPoint::kSetUpList;
    case ContentSuggestionsModuleType::kTipsWithProductImage:
    case ContentSuggestionsModuleType::kTips:
    case ContentSuggestionsModuleType::kTipsNTPThemeActionable:
    case ContentSuggestionsModuleType::kAppBundlePromo:
    case ContentSuggestionsModuleType::kDefaultBrowser:
      return NotificationOptInAccessPoint::kTips;
    case ContentSuggestionsModuleType::kPriceTrackingPromo:
      return NotificationOptInAccessPoint::kPriceTrackingMagicStackPromo;
    default:
      NOTREACHED();
  }
}

- (void)enableNotifications:(ContentSuggestionsModuleType)type
             viaContextMenu:(BOOL)viaContextMenu {
  // This is only supported for Tips, Send Tab, and Safety Check
  // modules.
  CHECK(IsTipsModuleType(type) ||
        type == ContentSuggestionsModuleType::kSafetyCheck ||
        type == ContentSuggestionsModuleType::kSendTabPromo);

  LogSafetyCheckNotificationOptIn(viaContextMenu);

  // Ask user for permission to opt-in to notifications.
  [_notificationsOptInAlertCoordinator stop];

  _notificationsOptInAlertCoordinator =
      [[NotificationsOptInAlertCoordinator alloc]
          initWithBaseViewController:self.magicStackCollectionView
                             browser:self.browser];
  _notificationsOptInAlertCoordinator.accessPoint =
      [self convertModuleTypeToNotificationOptInAccessPoint:type];
  _notificationsOptInAlertCoordinator.delegate = self;

  const PushNotificationClientId clientId =
      [self pushNotificationClientId:type];

  _notificationsOptInAlertCoordinator.clientIds = std::vector{clientId};

  int featureTitle = [self pushNotificationTitleMessageId:type];

  _notificationsOptInAlertCoordinator.confirmationMessage =
      l10n_util::GetNSStringF(IDS_IOS_NOTIFICATIONS_CONFIRMATION_MESSAGE,
                              l10n_util::GetStringUTF16(featureTitle));

  [_notificationsOptInAlertCoordinator start];
}

- (void)disableNotifications:(ContentSuggestionsModuleType)type
              viaContextMenu:(BOOL)viaContextMenu {
  // This is only supported for Tips, Send Tab, and Safety Check
  // modules.
  CHECK(IsTipsModuleType(type) ||
        type == ContentSuggestionsModuleType::kSafetyCheck ||
        type == ContentSuggestionsModuleType::kSendTabPromo);

  LogSafetyCheckNotificationOptIn(viaContextMenu);

  id<SystemIdentity> identity = _authService->GetPrimaryIdentity();

  const PushNotificationClientId clientId =
      [self pushNotificationClientId:type];

  GetApplicationContext()->GetPushNotificationService()->SetPreference(
      identity.gaiaId, clientId, false);

  // Show confirmation snackbar.
  NSString* buttonText =
      l10n_util::GetNSString(IDS_IOS_NOTIFICATIONS_MANAGE_SETTINGS);

  int featureTitle = [self pushNotificationTitleMessageId:type];

  NSString* message =
      l10n_util::GetNSStringF(IDS_IOS_NOTIFICATIONS_CONFIRMATION_MESSAGE_OFF,
                              l10n_util::GetStringUTF16(featureTitle));

  CommandDispatcher* dispatcher = self.browser->GetCommandDispatcher();

  id<SnackbarCommands> snackbarHandler =
      HandlerForProtocol(dispatcher, SnackbarCommands);

  __weak id<SettingsCommands> weakSettingsHandler =
      HandlerForProtocol(dispatcher, SettingsCommands);

  [snackbarHandler showSnackbarWithMessage:message
                                buttonText:buttonText
                             messageAction:^{
                               [weakSettingsHandler showNotificationsSettings];
                             }
                          completionAction:nil];
}

- (void)customizeCardsWasTapped {
  [self didTapMagicStackEditButton];
}

#pragma mark - SafetyCheckViewDelegate

// Called when a Safety Check item is selected by the user. Depending on the
// Safety Check item `type`, this method fires a UI command to present the
// Update Chrome page, Password Checkup, or Safety Check half sheet.
- (void)didSelectSafetyCheckItem:(SafetyCheckItemType)type {
  [self.NTPActionsDelegate safetyCheckOpened];
  Browser* browser = self.browser;
  [_magicStackRankingModel logMagicStackEngagementForType:
                               ContentSuggestionsModuleType::kSafetyCheck];

  IOSChromeSafetyCheckManager* safetyCheckManager =
      IOSChromeSafetyCheckManagerFactory::GetForProfile(browser->GetProfile());

  id<SceneCommands> sceneHandler =
      HandlerForProtocol(browser->GetCommandDispatcher(), SceneCommands);
  id<SettingsCommands> settingsHandler =
      HandlerForProtocol(browser->GetCommandDispatcher(), SettingsCommands);

  switch (type) {
    case SafetyCheckItemType::kUpdateChrome: {
      const GURL& chrome_upgrade_url =
          safetyCheckManager->GetChromeAppUpgradeUrl();
      HandleSafetyCheckUpdateChromeTap(chrome_upgrade_url, sceneHandler);
      break;
    }
    case SafetyCheckItemType::kPassword: {
      std::vector<password_manager::CredentialUIEntry> insecure_credentials =
          safetyCheckManager->GetInsecureCredentials();

      password_manager::InsecurePasswordCounts insecure_password_counts =
          safetyCheckManager->GetInsecurePasswordCounts();

      HandleSafetyCheckPasswordTap(
          insecure_credentials, insecure_password_counts,
          password_manager::PasswordCheckReferrer::kSafetyCheckMagicStack,
          sceneHandler, settingsHandler);

      break;
    }
    case SafetyCheckItemType::kSafeBrowsing:
      [settingsHandler showSafeBrowsingSettings];
      break;
    case SafetyCheckItemType::kAllSafe:
    case SafetyCheckItemType::kRunning:
    case SafetyCheckItemType::kDefault:
      password_manager::PasswordCheckReferrer referrer =
          password_manager::PasswordCheckReferrer::kSafetyCheckMagicStack;
      [settingsHandler showAndStartSafetyCheckForReferrer:referrer];
      break;
  }
}

#pragma mark - SetUpListTapDelegate

- (void)didTapSetUpListItemView:(SetUpListItemView*)view {
  [self didSelectSetUpListItem:view.type];
}

- (void)didSelectSetUpListItem:(SetUpListItemType)type {
  if (set_up_list_utils::ShouldShowCompactedSetUpListModule()) {
    [_magicStackRankingModel
        logMagicStackEngagementForType:ContentSuggestionsModuleType::
                                           kCompactedSetUpList];
  } else {
    [_magicStackRankingModel
        logMagicStackEngagementForType:SetUpListModuleTypeForSetUpListType(
                                           type)];
  }
  [ContentSuggestionsMetricsRecorder recordSetUpListItemSelected:type];
  [self.NTPActionsDelegate setUpListItemOpened];
  PrefService* localState = GetApplicationContext()->GetLocalState();
  set_up_list_prefs::RecordInteraction(localState);

  __weak ContentSuggestionsCoordinator* weakSelf = self;
  ProceduralBlock completionBlock = ^{
    [weakSelf showUIForSelectedSetUpListItem:type];
  };

  if (_setUpListShowMoreViewController) {
    [_setUpListShowMoreViewController.presentingViewController
        dismissViewControllerAnimated:YES
                           completion:completionBlock];
    _setUpListShowMoreViewController = nil;
  } else {
    completionBlock();
  }
}

- (void)dismissSeeMoreViewController {
  DCHECK(_setUpListShowMoreViewController);
  [_setUpListShowMoreViewController.presentingViewController
      dismissViewControllerAnimated:YES
                         completion:nil];
  _setUpListShowMoreViewController = nil;
}

#pragma mark - UIAdaptivePresentationControllerDelegate

- (void)presentationControllerDidDismiss:
    (UIPresentationController*)presentationController {
  UIViewController* dismissedViewController =
      presentationController.presentedViewController;
  if (dismissedViewController ==
      _setUpListShowMoreViewController.navigationController) {
    _setUpListShowMoreViewController = nil;
  }
}

#pragma mark - SetUpList Helpers

// Displays the UI for the given SetUpListItemType.
- (void)showUIForSelectedSetUpListItem:(SetUpListItemType)type {
  if (!_started) {
    return;
  }
  switch (type) {
    case SetUpListItemType::kDefaultBrowser:
      if (IsDefaultAppsDestinationAvailable()) {
        id<SettingsCommands> settingsHandler = HandlerForProtocol(
            self.browser->GetCommandDispatcher(), SettingsCommands);
        [settingsHandler
            showDefaultBrowserSettingsFromViewController:nil
                                            sourceForUMA:
                                                DefaultBrowserSettingsPageSource::
                                                    kSetUpList];
        LogToFETDefaultBrowserPromoShown(
            feature_engagement::TrackerFactory::GetForProfile(self.profile));
        return;
      }
      [self showDefaultBrowserPromo];
      break;
    case SetUpListItemType::kAutofill:
      [self showCredentialProviderPromo];
      break;
    case SetUpListItemType::kNotifications:
      [HandlerForProtocol(self.browser->GetCommandDispatcher(),
                          NotificationsOptInCommands)
          showNotificationsOptInFromAccessPoint:NotificationOptInAccessPoint::
                                                    kSetUpList
                             baseViewController:self.magicStackCollectionView];
      break;
    case SetUpListItemType::kAllSet:
      NOTREACHED();
  }
}

// Shows the Default Browser Promo.
- (void)showDefaultBrowserPromo {
  // Stop the coordinator if it is already running. If the user swipes to
  // dismiss a previous instance and then clicks the item again the
  // previous instance may not have been stopped yet due to the animation.
  [_defaultBrowserPromoCoordinator stop];

  _defaultBrowserPromoCoordinator =
      [[SetUpListDefaultBrowserPromoCoordinator alloc]
          initWithBaseViewController:self.magicStackCollectionView
                             browser:self.browser
                         application:[UIApplication sharedApplication]];
  _defaultBrowserPromoCoordinator.delegate = self;
  [_defaultBrowserPromoCoordinator start];
}

// Stops the SigninCoordinator.
- (void)stopSigninCoordinator {
  [_signinCoordinator stop];
  _signinCoordinator = nil;
}

// Shows the Credential Provider Promo using the SetUpList trigger.
- (void)showCredentialProviderPromo {
  [HandlerForProtocol(self.browser->GetCommandDispatcher(),
                      CredentialProviderPromoCommands)
      showCredentialProviderPromoWithTrigger:CredentialProviderPromoTrigger::
                                                 SetUpList];
}

#pragma mark - NotificationsOptInAlertCoordinatorDelegate

- (void)notificationsOptInAlertCoordinator:
            (NotificationsOptInAlertCoordinator*)alertCoordinator
                                    result:
                                        (NotificationsOptInAlertResult)result {
  CHECK_EQ(_notificationsOptInAlertCoordinator, alertCoordinator);
  std::vector<PushNotificationClientId> clientIDs =
      alertCoordinator.clientIds.value();
  if (std::ranges::contains(clientIDs, PushNotificationClientId::kTips)) {
    [_tipsMediator
        setTipsNotificationsSwitchEnabled:
            (result == NotificationsOptInAlertResult::kPermissionGranted)];
  }
  if (result != NotificationsOptInAlertResult::kOpenedSettings) {
    [_notificationsOptInAlertCoordinator stop];
    _notificationsOptInAlertCoordinator = nil;
    if (std::find(clientIDs.begin(), clientIDs.end(),
                  PushNotificationClientId::kSendTab) != clientIDs.end()) {
      [_sendTabPromoMediator dismissModule];
    }
    if (std::find(clientIDs.begin(), clientIDs.end(),
                  PushNotificationClientId::kCommerce) != clientIDs.end()) {
      base::RecordAction(base::UserMetricsAction(
          "Commerce.PriceTracking.MagicStackPromo.Reenable.Deny"));
      [_priceTrackingPromoMediator disableModule];
    }
  }
}

- (void)notificationsOptInAlertCoordinatorReturnedFromSettings:
    (NotificationsOptInAlertCoordinator*)alertCoordinator {
  CHECK_EQ(_notificationsOptInAlertCoordinator, alertCoordinator);
  std::vector<PushNotificationClientId> clientIDs =
      alertCoordinator.clientIds.value();
  [_notificationsOptInAlertCoordinator stop];
  _notificationsOptInAlertCoordinator = nil;
  bool hasPriceTrackingClient =
      std::find(clientIDs.begin(), clientIDs.end(),
                PushNotificationClientId::kCommerce) != clientIDs.end();
  if (hasPriceTrackingClient) {
    // Record that the user tapped "Go to Settings" for Price Tracking.
    base::RecordAction(base::UserMetricsAction(
        "Commerce.PriceTracking.MagicStackPromo.Reenable.Allow"));
  }
  __weak ContentSuggestionsCoordinator* weakSelf = self;
  [PushNotificationUtil getPermissionSettings:^(
                            UNNotificationSettings* settings) {
    [weakSelf updateNotificationForNotificationSetting:settings
                                             clientIDs:clientIDs
                                hasPriceTrackingClient:hasPriceTrackingClient];
  }];
}

#pragma mark - PriceTrackingPromoActionDelegate

- (void)showPriceTrackingPromoAlertCoordinator {
  [_notificationsOptInAlertCoordinator stop];
  _notificationsOptInAlertCoordinator =
      [[NotificationsOptInAlertCoordinator alloc]
          initWithBaseViewController:self.magicStackCollectionView
                             browser:self.browser];
  _notificationsOptInAlertCoordinator.clientIds =
      std::vector{PushNotificationClientId::kCommerce};
  _notificationsOptInAlertCoordinator.accessPoint =
      NotificationOptInAccessPoint::kPriceTrackingMagicStackPromo;
  _notificationsOptInAlertCoordinator.alertMessage = l10n_util::GetNSString(
      IDS_IOS_CONTENT_SUGGESTIONS_PRICE_TRACKING_PROMO_SETTINGS_TURN_ON_NOTIFICATIONS_TEXT);
  _notificationsOptInAlertCoordinator.delegate = self;
  [_notificationsOptInAlertCoordinator start];
}

#pragma mark - SetUpListDefaultBrowserPromoCoordinatorDelegate

- (void)setUpListDefaultBrowserPromoDidFinish:(BOOL)success {
  [_defaultBrowserPromoCoordinator stop];
  _defaultBrowserPromoCoordinator = nil;
}

#pragma mark - ShopCardActionDelegate

- (void)openURL:(GURL)url {
  NSInteger new_web_state_index =
      self.browser->GetWebStateList()->GetIndexOfInactiveWebStateWithURL(url);
  UrlLoadingBrowserAgent* urlLoadingBrowserAgent =
      UrlLoadingBrowserAgent::FromBrowser(self.browser);
  if (new_web_state_index == WebStateList::kInvalidIndex) {
    urlLoadingBrowserAgent->Load(UrlLoadParams::InNewTab(url));
  } else {
    web::NavigationManager::WebLoadParams webLoadParams =
        web::NavigationManager::WebLoadParams(url);
    UrlLoadParams params = UrlLoadParams::SwitchToTab(webLoadParams);
    params.web_params.transition_type = ui::PAGE_TRANSITION_AUTO_BOOKMARK;
    urlLoadingBrowserAgent->Load(params);
  }
}

#pragma mark - TipsNTPCustomizationCoordinatorDelegate

- (void)tipsNTPCustomizationCoordinator:
            (TipsNTPCustomizationCoordinator*)coordinator
                    didFinishWithAccept:(BOOL)didAccept {
  [_tipsNTPCustomizationCoordinator stop];
  _tipsNTPCustomizationCoordinator = nil;
  [self notifyTipInteracted:TipIdentifier::kNTPCustomization];
  base::UmaHistogramEnumeration(
      kTipsNTPCustomizationPromoActionHistogram,
      didAccept ? IOSTipsNTPCustomizationPromoAction::kAccepted
                : IOSTipsNTPCustomizationPromoAction::kCancelled);
  if (didAccept) {
    [self.delegate applyFocusedNTPWithUndoSnackbar];
  }
}

#pragma mark - Helpers

- (void)showMagicStackRecentTabs {
  CommandDispatcher* dispatcher = self.browser->GetCommandDispatcher();
  id<BrowserCoordinatorCommands> browserCoordinatorCommands =
      HandlerForProtocol(dispatcher, BrowserCoordinatorCommands);
  [browserCoordinatorCommands showRecentTabs];
}

// Display the notification settings.
- (void)showNotificationSettings {
  [ContentSuggestionsMetricsRecorder
      recordContentNotificationSnackbarEvent:ContentNotificationSnackbarEvent::
                                                 kActionButtonTapped];
  id<SettingsCommands> settingsHandler = HandlerForProtocol(
      self.browser->GetCommandDispatcher(), SettingsCommands);
  [settingsHandler showNotificationsSettings];
}

// Handles the result of checking notification permission settings after the
// user returns to Chrome from the iOS Settings app.
- (void)
    updateNotificationForNotificationSetting:(UNNotificationSettings*)settings
                                   clientIDs:
                                       (std::vector<PushNotificationClientId>)
                                           clientIDs
                      hasPriceTrackingClient:(BOOL)hasPriceTrackingClient {
  if (settings.authorizationStatus == UNAuthorizationStatusAuthorized) {
    for (PushNotificationClientId clientID : clientIDs) {
      if (clientID == PushNotificationClientId::kCommerce) {
        // Price Tracking requires enabling both the push notification pref
        // and the email notification pref, and shows a PT-specific snackbar.
        [_priceTrackingPromoMediator
            enablePriceTrackingSettingsAndShowSnackbar];
      } else {
        [self enableNotifications:[self contentSuggestionsModuleType:clientID]
                   viaContextMenu:NO];
      }
    }
  }
  if (hasPriceTrackingClient) {
    [_priceTrackingPromoMediator disableModule];
  }
}

// Returns the ContentSuggestionsModuleType associated with `clientId`.
- (ContentSuggestionsModuleType)contentSuggestionsModuleType:
    (PushNotificationClientId)clientId {
  switch (clientId) {
    case PushNotificationClientId::kCommerce:
      return ContentSuggestionsModuleType::kPriceTrackingPromo;
    case PushNotificationClientId::kTips:
      return ContentSuggestionsModuleType::kTips;
    case PushNotificationClientId::kSafetyCheck:
      return ContentSuggestionsModuleType::kSafetyCheck;
    case PushNotificationClientId::kSendTab:
      return ContentSuggestionsModuleType::kSendTabPromo;
    default:
      NOTREACHED();
  }
}

// Disables Magic Stack cards with the "Chrome Tips" header.
- (void)disableTipsModules {
  PrefService* prefs = self.profile->GetPrefs();
  prefs->SetBoolean(ntp_tiles::prefs::kTipsHomeModuleEnabled, false);
}

// Records the common Tips card interaction metrics and notifies the card
// registry at most once per card impression. The registry notification is
// deferred for the actionable NTP customization tip.
- (void)recordTipInteractionIfNeeded:(segmentation_platform::TipIdentifier)tip {
  if (_hasRecordedTipInteraction) {
    return;
  }
  _hasRecordedTipInteraction = YES;
  base::UmaHistogramEnumeration(kTipsMagicStackModuleTappedTypeHistogram, tip);
  [self.NTPActionsDelegate tipsOpened];

  // The actionable NTP customization tip is marked as interacted when its promo
  // finishes, so that it is shown again if the app is terminated before then.
  if (tip == TipIdentifier::kNTPCustomization &&
      segmentation_platform::features::
          IsMagicStackNTPCustomizationTipIosActionableEnabled()) {
    return;
  }
  [self notifyTipInteracted:tip];
}

// Marks `tip` as interacted, so that it is no longer shown in the Magic Stack.
- (void)notifyTipInteracted:(TipIdentifier)tip {
  std::optional<std::string_view> name = OutputLabelForTipIdentifier(tip);
  if (!name.has_value()) {
    return;
  }
  segmentation_platform::home_modules::HomeModulesCardRegistry* registry =
      segmentation_platform::SegmentationPlatformServiceFactory::
          GetHomeCardRegistryForProfile(self.profile);
  CHECK(registry);
  registry->NotifyCardInteracted(name.value());
}

// Returns the user's current sign-in and Gemini opt-in state for Magic Stack
// Gemini tip funnel metrics and tap routing.
- (IOSTipsGeminiUserState)currentGeminiTipUserState {
  // `_authService` may be null when sign-in is unavailable.
  if (!_authService || !_authService->HasPrimaryIdentity()) {
    return IOSTipsGeminiUserState::kSignedOut;
  }
  return gemini::DidUserConsentToGemini(self.profile->GetPrefs())
             ? IOSTipsGeminiUserState::kSignedInOptedIn
             : IOSTipsGeminiUserState::kSignedInNotOptedIn;
}

// Routes taps on the Magic Stack Gemini tip through the Gemini entry flow,
// deferring card dismissal for signed-out users until the flow finishes
// without sign-in cancellation.
- (void)handleGeminiTipSelected {
  // Ignore duplicate taps while an entry flow is already in flight.
  if (_geminiTipFlowInProgress) {
    return;
  }
  _geminiTipDismissedByRefresh = NO;
  [self.customizationDelegate dismissCustomizationMenu];

  IOSTipsGeminiUserState userState = [self currentGeminiTipUserState];
  base::UmaHistogramEnumeration(kTipsGeminiTappedUserStateHistogram, userState);

  GeminiStartupState* startupState = [[GeminiStartupState alloc]
      initWithEntryPoint:gemini::EntryPoint::MagicStackTip];
  startupState.targetURL = GetGeminiMagicStackTipTargetURL();

  if (userState != IOSTipsGeminiUserState::kSignedOut) {
    [self recordTipInteractionIfNeeded:TipIdentifier::kGemini];
    _geminiTipFlowInProgress = YES;
    __weak __typeof(self) weakSelf = self;
    [_tipsMediator removeModuleWithCompletion:^{
      [weakSelf startGeminiEntryFlowWithStartupState:startupState
                                     deferredRemoval:NO];
    }];
    return;
  }

  // For signed-out users, log tap metrics at most once per impression without
  // marking the card interacted or removing it yet so cancelling sign-in keeps
  // the tip visible.
  if (!_hasRecordedTipInteraction) {
    _hasRecordedTipInteraction = YES;
    base::UmaHistogramEnumeration(kTipsMagicStackModuleTappedTypeHistogram,
                                  TipIdentifier::kGemini);
    [self.NTPActionsDelegate tipsOpened];
  }
  _geminiTipFlowInProgress = YES;
  [self startGeminiEntryFlowWithStartupState:startupState deferredRemoval:YES];
}

// Invokes `GeminiCommands` to start the Gemini entry flow for `startupState`.
- (void)startGeminiEntryFlowWithStartupState:(GeminiStartupState*)startupState
                             deferredRemoval:(BOOL)deferredRemoval {
  // Ignore if the coordinator stopped before module removal completed.
  if (!self.started) {
    return;
  }
  id<GeminiCommands> geminiHandler =
      HandlerForProtocol(self.browser->GetCommandDispatcher(), GeminiCommands);
  __weak __typeof(self) weakSelf = self;
  // Pass `nil` for `baseViewController` so `SceneCoordinator` presents on the
  // persistent scene/browser view controller, which remains in the window
  // hierarchy after `targetURL` opens in a new tab.
  [geminiHandler
      startGeminiEntryFlowWithStartupState:startupState
                        baseViewController:nil
                  showSnackbarOnCompletion:YES
                                completion:^(GeminiEntryFlowResult result) {
                                  [weakSelf
                                      handleGeminiEntryFlowResult:result
                                                     startupState:startupState
                                                  deferredRemoval:
                                                      deferredRemoval];
                                }];
}

// Handles completion of the Gemini entry flow launched from the Magic Stack
// Gemini tip, logging the funnel outcome and finalizing deferred removal when
// applicable.
- (void)handleGeminiEntryFlowResult:(GeminiEntryFlowResult)result
                       startupState:(GeminiStartupState*)startupState
                    deferredRemoval:(BOOL)deferredRemoval {
  BOOL dismissedByRefresh = _geminiTipDismissedByRefresh;
  _geminiTipFlowInProgress = NO;
  _geminiTipDismissedByRefresh = NO;
  base::UmaHistogramEnumeration(
      kTipsGeminiFlowOutcomeHistogram,
      GeminiTipFlowOutcomeForResult(result, startupState.isFirstSession));

  // Do not access profile services or mediators if the coordinator stopped
  // while the entry flow was in flight.
  if (!self.started || !deferredRemoval ||
      result == kGeminiEntryFlowResultCancelled) {
    return;
  }

  [self notifyTipInteracted:TipIdentifier::kGemini];
  // Skip removal if a mid-flow signed-in `-refresh` already reset the Magic
  // Stack and marked the card interacted (since `_tipsMediator` keeps
  // `TipIdentifier::kGemini` when no replacement tip is selected, and calling
  // `-removeModuleWithCompletion:` would emit a spurious
  // `kMagicStackModuleDisabledHistogram` sample), or if `_tipsMediator` was
  // reconfigured to a different tip card.
  if (!dismissedByRefresh &&
      _tipsMediator.config.identifier == TipIdentifier::kGemini) {
    [_tipsMediator removeModuleWithCompletion:nil];
  }
}

@end
