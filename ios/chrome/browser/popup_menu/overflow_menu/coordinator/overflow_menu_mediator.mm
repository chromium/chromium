// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/popup_menu/overflow_menu/coordinator/overflow_menu_mediator.h"

#import <optional>

#import "base/apple/foundation_util.h"
#import "base/callback_list.h"
#import "base/check_op.h"
#import "base/functional/bind.h"
#import "base/ios/block_types.h"
#import "base/metrics/histogram_functions.h"
#import "base/metrics/user_metrics.h"
#import "base/metrics/user_metrics_action.h"
#import "base/notimplemented.h"
#import "base/strings/sys_string_conversions.h"
#import "base/strings/utf_string_conversions.h"
#import "components/bookmarks/browser/bookmark_model.h"
#import "components/bookmarks/common/bookmark_pref_names.h"
#import "components/browsing_data/core/browsing_data_utils.h"
#import "components/feature_engagement/public/event_constants.h"
#import "components/feature_engagement/public/feature_constants.h"
#import "components/feature_engagement/public/tracker.h"
#import "components/image_fetcher/core/image_fetcher.h"
#import "components/language/ios/browser/ios_language_detection_tab_helper.h"
#import "components/language/ios/browser/ios_language_detection_tab_helper_observer_bridge.h"
#import "components/password_manager/core/browser/manage_passwords_referrer.h"
#import "components/prefs/ios/pref_observer_bridge.h"
#import "components/prefs/pref_change_registrar.h"
#import "components/prefs/pref_service.h"
#import "components/profile_metrics/browser_profile_type.h"
#import "components/reading_list/core/reading_list_model.h"
#import "components/reading_list/ios/reading_list_model_bridge_observer.h"
#import "components/search_engines/template_url_service.h"
#import "components/send_tab_to_self/features.h"
#import "components/signin/public/identity_manager/identity_manager.h"
#import "components/signin/public/identity_manager/objc/identity_manager_observer_bridge.h"
#import "components/signin/public/identity_manager/primary_account_change_event.h"
#import "components/subscription_eligibility/ai_subscription_tier_names.h"
#import "components/subscription_eligibility/objc/subscription_eligibility_observer_bridge.h"
#import "components/subscription_eligibility/subscription_eligibility_service.h"
#import "components/supervised_user/core/common/features.h"
#import "components/supervised_user/core/common/supervised_user_constants.h"
#import "components/sync/service/sync_service.h"
#import "components/sync/service/sync_user_settings.h"
#import "components/translate/core/browser/translate_manager.h"
#import "components/translate/core/browser/translate_prefs.h"
#import "ios/chrome/browser/authentication/account_menu/public/account_menu_constants.h"
#import "ios/chrome/browser/bookmarks/model/bookmark_model_bridge_observer.h"
#import "ios/chrome/browser/bubble/model/tab_based_iph_browser_agent.h"
#import "ios/chrome/browser/commerce/model/push_notification/push_notification_feature.h"
#import "ios/chrome/browser/default_browser/model/default_browser_interest_signals.h"
#import "ios/chrome/browser/default_browser/model/features.h"
#import "ios/chrome/browser/default_browser/model/utils.h"
#import "ios/chrome/browser/find_in_page/model/find_tab_helper.h"
#import "ios/chrome/browser/home_customization/model/home_background_customization_service.h"
#import "ios/chrome/browser/home_customization/model/user_uploaded_image_manager.h"
#import "ios/chrome/browser/intelligence/actor/model/actor_tab_helper.h"
#import "ios/chrome/browser/intelligence/bwg/model/gemini_service.h"
#import "ios/chrome/browser/intelligence/bwg/model/gemini_service_factory.h"
#import "ios/chrome/browser/intelligence/bwg/model/gemini_tab_helper.h"
#import "ios/chrome/browser/intelligence/bwg/utils/gemini_availability.h"
#import "ios/chrome/browser/intelligence/bwg/utils/gemini_constants.h"
#import "ios/chrome/browser/intelligence/features/features.h"
#import "ios/chrome/browser/intents/model/intents_donation_helper.h"
#import "ios/chrome/browser/lens_overlay/model/lens_overlay_tab_helper.h"
#import "ios/chrome/browser/lens_overlay/public/lens_overlay_availability.h"
#import "ios/chrome/browser/lens_overlay/public/lens_overlay_availability_utils.h"
#import "ios/chrome/browser/lens_overlay/public/lens_overlay_entrypoint.h"
#import "ios/chrome/browser/ntp/shared/metrics/feed_metrics_recorder.h"
#import "ios/chrome/browser/ntp/ui_bundled/new_tab_page_color_palette.h"
#import "ios/chrome/browser/ntp/ui_bundled/new_tab_page_color_palette_util.h"
#import "ios/chrome/browser/ntp/ui_bundled/theme_utils.h"
#import "ios/chrome/browser/overlays/model/public/overlay_presenter.h"
#import "ios/chrome/browser/overlays/model/public/overlay_presenter_observer_bridge.h"
#import "ios/chrome/browser/overlays/model/public/overlay_request.h"
#import "ios/chrome/browser/policy/model/browser_policy_connector_ios.h"
#import "ios/chrome/browser/policy/model/policy_util.h"
#import "ios/chrome/browser/policy/ui_bundled/user_policy_util.h"
#import "ios/chrome/browser/popup_menu/overflow_menu/coordinator/overflow_menu_orderer.h"
#import "ios/chrome/browser/popup_menu/overflow_menu/model/destination_usage_history.h"
#import "ios/chrome/browser/popup_menu/overflow_menu/public/features.h"
#import "ios/chrome/browser/popup_menu/overflow_menu/public/overflow_menu_constants.h"
#import "ios/chrome/browser/popup_menu/overflow_menu/ui/overflow_menu_metrics.h"
#import "ios/chrome/browser/popup_menu/overflow_menu/ui/ui_swift.h"
#import "ios/chrome/browser/popup_menu/public/popup_menu_constants.h"
#import "ios/chrome/browser/reader_mode/model/constants.h"
#import "ios/chrome/browser/reader_mode/model/reader_mode_tab_helper.h"
#import "ios/chrome/browser/reader_mode/model/reader_mode_web_state_utils.h"
#import "ios/chrome/browser/reading_list/ui_bundled/reading_list_utils.h"
#import "ios/chrome/browser/search_engines/model/search_engine_observer_bridge.h"
#import "ios/chrome/browser/search_engines/model/search_engines_util.h"
#import "ios/chrome/browser/settings/model/sync/utils/identity_error_util.h"
#import "ios/chrome/browser/shared/coordinator/scene/scene_state.h"
#import "ios/chrome/browser/shared/coordinator/scene/scene_state_observer.h"
#import "ios/chrome/browser/shared/model/profile/profile_ios.h"
#import "ios/chrome/browser/shared/model/url/chrome_url_constants.h"
#import "ios/chrome/browser/shared/model/url/url_util.h"
#import "ios/chrome/browser/shared/model/web_state_list/web_state_list.h"
#import "ios/chrome/browser/shared/model/web_state_list/web_state_list_observer_bridge.h"
#import "ios/chrome/browser/shared/public/commands/activity_service_commands.h"
#import "ios/chrome/browser/shared/public/commands/bookmarks_commands.h"
#import "ios/chrome/browser/shared/public/commands/browser_coordinator_commands.h"
#import "ios/chrome/browser/shared/public/commands/cobalt_commands.h"
#import "ios/chrome/browser/shared/public/commands/download_list_commands.h"
#import "ios/chrome/browser/shared/public/commands/find_in_page_commands.h"
#import "ios/chrome/browser/shared/public/commands/fullscreen_commands.h"
#import "ios/chrome/browser/shared/public/commands/gemini_commands.h"
#import "ios/chrome/browser/shared/public/commands/help_commands.h"
#import "ios/chrome/browser/shared/public/commands/lens_overlay_commands.h"
#import "ios/chrome/browser/shared/public/commands/level_up_commands.h"
#import "ios/chrome/browser/shared/public/commands/new_tab_page_commands.h"
#import "ios/chrome/browser/shared/public/commands/open_new_tab_command.h"
#import "ios/chrome/browser/shared/public/commands/overflow_menu_customization_commands.h"
#import "ios/chrome/browser/shared/public/commands/page_action_menu_commands.h"
#import "ios/chrome/browser/shared/public/commands/page_info_commands.h"
#import "ios/chrome/browser/shared/public/commands/picture_in_picture_commands.h"
#import "ios/chrome/browser/shared/public/commands/popup_menu_commands.h"
#import "ios/chrome/browser/shared/public/commands/price_tracked_items_commands.h"
#import "ios/chrome/browser/shared/public/commands/quick_delete_commands.h"
#import "ios/chrome/browser/shared/public/commands/reader_mode_commands.h"
#import "ios/chrome/browser/shared/public/commands/reading_list_add_command.h"
#import "ios/chrome/browser/shared/public/commands/reminder_notifications_commands.h"
#import "ios/chrome/browser/shared/public/commands/scene_commands.h"
#import "ios/chrome/browser/shared/public/commands/settings_commands.h"
#import "ios/chrome/browser/shared/public/commands/text_zoom_commands.h"
#import "ios/chrome/browser/shared/public/commands/whats_new_commands.h"
#import "ios/chrome/browser/shared/public/features/features.h"
#import "ios/chrome/browser/shared/public/features/system_flags.h"
#import "ios/chrome/browser/shared/ui/symbols/symbols.h"
#import "ios/chrome/browser/shared/ui/util/layout_guide_names.h"
#import "ios/chrome/browser/shared/ui/util/uikit_ui_util.h"
#import "ios/chrome/browser/shared/ui/util/util_swift.h"
#import "ios/chrome/browser/sharing/ui_bundled/sharing_metrics.h"
#import "ios/chrome/browser/sharing/ui_bundled/sharing_params.h"
#import "ios/chrome/browser/signin/model/authentication_service.h"
#import "ios/chrome/browser/signin/model/authentication_service_observer_bridge.h"
#import "ios/chrome/browser/signin/model/avatar/avatar_provider.h"
#import "ios/chrome/browser/signin/model/constants.h"
#import "ios/chrome/browser/supervised_user/model/supervised_user_capabilities.h"
#import "ios/chrome/browser/sync/model/sync_observer_bridge.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_utils.h"
#import "ios/chrome/browser/translate/model/chrome_ios_translate_client.h"
#import "ios/chrome/browser/web/model/font_size/font_size_tab_helper.h"
#import "ios/chrome/browser/web/model/web_navigation_browser_agent.h"
#import "ios/chrome/browser/whats_new/coordinator/whats_new_util.h"
#import "ios/chrome/browser/window_activities/model/window_activity_helpers.h"
#import "ios/chrome/common/ui/colors/semantic_color_names.h"
#import "ios/chrome/grit/ios_branded_strings.h"
#import "ios/chrome/grit/ios_strings.h"
#import "ios/public/provider/chrome/browser/cobalt/cobalt_api.h"
#import "ios/public/provider/chrome/browser/user_feedback/user_feedback_api.h"
#import "ios/web/common/features.h"
#import "ios/web/common/user_agent.h"
#import "ios/web/public/js_messaging/web_frame.h"
#import "ios/web/public/navigation/navigation_item.h"
#import "ios/web/public/navigation/navigation_manager.h"
#import "ios/web/public/web_client.h"
#import "ios/web/public/web_state.h"
#import "ios/web/public/web_state_observer_bridge.h"
#import "skia/ext/skia_utils_ios.h"
#import "ui/base/l10n/l10n_util.h"
#import "ui/base/l10n/l10n_util_mac.h"
#import "ui/gfx/image/image.h"

using base::RecordAction;
using base::UmaHistogramEnumeration;
using base::UserMetricsAction;
using experimental_flags::IsSpotlightDebuggingEnabled;

namespace {

#if BUILDFLAG(IOS_USE_BRANDED_ASSETS)
NSString* const kGeminiBrandedLogoSymbol = @"gemini_logo";
#else
NSString* const kGeminiNonBrandedLogoSymbol = @"sparkle";
#endif  // BUILDFLAG(IOS_USE_BRANDED_ASSETS)

// Custom symbol names.
NSString* const kArrowClockWiseSymbol = @"arrow_clockwise";
NSString* const kCameraLensSymbol = @"camera_lens";
NSString* const kChromeProductSymbol = @"chrome_product";
NSString* const kDownTrendSymbol = @"line_downtrend";
NSString* const kIncognitoSymbol = @"incognito";
NSString* const kPasswordSymbol = @"password";
NSString* const kReadingListSymbol = @"square_bullet_square";
NSString* const kRecentTabsSymbol = @"laptopcomputer_and_phone";
NSString* const kTranslateSymbol = @"translate";
NSString* const kTunerSymbol = @"tuner";

// Default symbol names.
NSString* const kAddBookmarkActionSymbol = @"star";
NSString* const kBellBadgeSymbol = @"bell.badge";
NSString* const kBookmarksSymbol = @"star";
NSString* const kCheckmarkSealSymbol = @"checkmark.seal";
NSString* const kChevronForwardSymbol = @"chevron.forward";
NSString* const kDesktopSymbol = @"desktopcomputer";
NSString* const kDownloadSymbol = @"arrow.down.circle";
NSString* const kEditActionSymbol = @"pencil";
NSString* const kExpandSymbol = @"arrow.up.left.and.arrow.down.right";
NSString* const kFindInPageActionSymbol = @"doc.text.magnifyingglass";
NSString* const kHelpSymbol = @"questionmark.circle";
NSString* const kHideActionSymbol = @"eye.slash";
NSString* const kHistorySymbol = @"clock.arrow.circlepath";
NSString* const kIPhoneSymbol = @"iphone";
NSString* const kMagicStackSymbol = @"wand.and.stars.inverse";
NSString* const kNewWindowActionSymbol = @"square.split.2x1";
NSString* const kPersonCropCircleSymbol = @"person.crop.circle";
NSString* const kPlusInCircleSymbol = @"plus.circle";
NSString* const kReaderModeSymbol = @"text.page";
NSString* const kReadLaterActionSymbol = @"text.badge.plus";
NSString* const kSettingsSymbol = @"gearshape";
NSString* const kShareSymbol = @"square.and.arrow.up";
NSString* const kTrashSymbol = @"trash";
NSString* const kWarningSymbol = @"exclamationmark.triangle";
NSString* const kXMarkSymbol = @"xmark";
NSString* const kZoomTextActionSymbol = @"plus.magnifyingglass";

// Approximate number of visible page actions by default.
const unsigned int kDefaultVisiblePageActionCount = 3u;

// The size of the color palette preview image.
constexpr CGFloat kPreviewImageSize = 24.0;

// Struct used to count and store the number of active WhatsNew badges,
// as the FET does not support showing multiple badges for the same FET feature
// at the same time.
struct WhatsNewActiveMenusData : public base::SupportsUserData::Data {
  // The number of active menus.
  int activeMenus = 0;

  // Key to use for this type in SupportsUserData
  static constexpr char key[] = "WhatsNewActiveMenusData";
};

typedef void (^Handler)(void);

OverflowMenuFooter* CreateOverflowMenuManagedFooter(
    int nameID,
    int linkID,
    NSString* accessibilityIdentifier,
    NSString* imageName,
    Handler handler) {
  NSString* name = l10n_util::GetNSString(nameID);
  NSString* link = l10n_util::GetNSString(linkID);
  return [[OverflowMenuFooter alloc] initWithName:name
                                             link:link
                                            image:[UIImage imageNamed:imageName]
                          accessibilityIdentifier:accessibilityIdentifier
                                          handler:handler];
}

// Retrieves a user-uploaded NTP background image using the
// `user_uploaded_image_manager`.
void GetUserUploadedNTPBackgroundPreview(
    const HomeUserUploadedBackground* user_uploaded_background,
    UserUploadedImageManager* user_uploaded_image_manager,
    base::OnceCallback<void(UIImage*)> custom_background_fetcher_callback) {
  CHECK(IsOverflowMenuHomeCustomizationEntrypointEnabled());
  CHECK(user_uploaded_background);
  CHECK(user_uploaded_image_manager);

  base::FilePath image_path(user_uploaded_background->image_path);
  CGSize target_size = CGSizeMake(kPreviewImageSize, kPreviewImageSize);

  user_uploaded_image_manager->LoadUserUploadedImage(
      image_path, target_size,
      base::BindOnce(
          [](base::OnceCallback<void(UIImage*)> callback,
             UIImage* fetched_image, CGSize, UserUploadedImageError) {
            std::move(callback).Run(fetched_image);
          },
          std::move(custom_background_fetcher_callback)));
}

// Retrieves a preset NTP background image using the `image_fetcher`.
void GetPresetNTPBackgroundPreview(
    const sync_pb::NtpCustomBackground* preset_image_background,
    image_fetcher::ImageFetcher* image_fetcher,
    base::OnceCallback<void(UIImage*)> custom_background_fetcher_callback) {
  CHECK(IsOverflowMenuHomeCustomizationEntrypointEnabled());
  CHECK(preset_image_background);
  CHECK(custom_background_fetcher_callback);

  const GURL image_url = GURL(preset_image_background->url());
  GURL thumbnail_url =
      AddOptionsToImageURL(RemoveOptionsFromImageURL(image_url.spec()).spec(),
                           GetThumbnailImageOptions());
  const char kImageFetcherUmaClient[] = "OverflowMenuNtpCustomization";

  image_fetcher::ImageFetcherParams params(NO_TRAFFIC_ANNOTATION_YET,
                                           kImageFetcherUmaClient);
  params.set_transcode_format(
      image_fetcher::ImageFetcherParams::TranscodeFormat::kJpeg);

  image_fetcher->FetchImage(
      thumbnail_url,
      base::BindOnce(
          [](base::OnceCallback<void(UIImage*)> callback,
             const gfx::Image& image, const image_fetcher::RequestMetadata&) {
            std::move(callback).Run(image.IsEmpty() ? nil : image.ToUIImage());
          },
          std::move(custom_background_fetcher_callback)),
      params);
}

}  // namespace

@interface OverflowMenuMediator () <AuthenticationServiceObserving,
                                    BookmarkModelBridgeObserver,
                                    CRWWebStateObserver,
                                    IdentityManagerObserving,
                                    IOSLanguageDetectionTabHelperObserving,
                                    OverflowMenuDestinationProvider,
                                    OverlayPresenterObserving,
                                    PrefObserverDelegate,
                                    ReadingListModelBridgeObserver,
                                    SceneStateObserver,
                                    SearchEngineObserving,
                                    SubscriptionEligibilityServiceObserving,
                                    SyncObserverModelBridge,
                                    WebStateListObserving> {
  std::unique_ptr<web::WebStateObserverBridge> _webStateObserver;
  std::unique_ptr<WebStateListObserverBridge> _webStateListObserver;
  base::CallbackListSubscription _webStateControlSubscription;

  // Observer for the content area overlay events
  std::unique_ptr<OverlayPresenterObserver> _overlayPresenterObserver;

  // Bridge to register for bookmark changes.
  std::unique_ptr<BookmarkModelBridge> _bookmarkModelBridge;

  // Bridge to register for reading list model changes.
  std::unique_ptr<ReadingListModelBridge> _readingListModelBridge;

  // Bridge to get notified of the language detection event.
  std::unique_ptr<language::IOSLanguageDetectionTabHelperObserverBridge>
      _iOSLanguageDetectionTabHelperObserverBridge;

  // Pref observer to track changes to prefs.
  std::unique_ptr<PrefObserverBridge> _prefObserverBridge;
  // Registrar for pref changes notifications.
  std::unique_ptr<PrefChangeRegistrar> _prefChangeRegistrar;
  // Search engine observer.
  std::unique_ptr<SearchEngineObserverBridge> _searchEngineObserver;

  // Whether or not model initialization has finished.
  BOOL _modelInitialized;

  // Bridge to register for AuthenticationService changes.
  std::unique_ptr<AuthenticationServiceObserverBridge>
      _authServiceObserverBridge;

  // Bridge to register for IdentityManager changes.
  std::unique_ptr<signin::IdentityManagerObserverBridge>
      _identityManagerObserverBridge;

  // Bridge to register for SubscriptionEligibilityService changes.
  std::unique_ptr<
      subscription_eligibility::SubscriptionEligibilityObserverBridge>
      _subscriptionEligibilityObserverBridge;

  // Bridge to register for SyncService changes.
  std::unique_ptr<SyncObserverBridge> _syncObserverBridge;

  // Whether an action (tap) was taken on the default browser promo shortcut.
  BOOL _defaultBrowserShortcutActionTaken;

  // The default browser promo type shown in this menu, if any. At most one
  // promo type is shown per menu.
  std::optional<DefaultBrowserPromoOverflowMenuType>
      _shownDefaultBrowserPromoType;

  // Whether an action (tap or hide) was taken on the default browser promo
  // destination.
  BOOL _defaultBrowserDestinationActionTaken;

  // Registration for user interface style trait changes on
  // `_baseViewController`.
  id<UITraitChangeRegistration> _traitChangeRegistration;
}

// The current web state.
@property(nonatomic, assign) web::WebState* webState;

// Whether or not the menu has been dismissed. Sometimes, the menu takes some
// time to dismiss after requesting dismissal, leading to errors were menu
// options are selected twice or at the wrong times (see crbug.com/1500367)
@property(nonatomic, assign) BOOL menuHasBeenDismissed;

// Whether an overlay is currently presented over the web content area.
@property(nonatomic, assign) BOOL webContentAreaShowingOverlay;

// Whether the web content is currently being blocked.
@property(nonatomic, assign) BOOL contentBlocked;

@property(nonatomic, strong) OverflowMenuDestination* bookmarksDestination;
@property(nonatomic, strong) OverflowMenuDestination* downloadsDestination;
@property(nonatomic, strong) OverflowMenuDestination* historyDestination;
@property(nonatomic, strong) OverflowMenuDestination* passwordsDestination;
@property(nonatomic, strong)
    OverflowMenuDestination* priceNotificationsDestination;
@property(nonatomic, strong) OverflowMenuDestination* readingListDestination;
@property(nonatomic, strong) OverflowMenuDestination* recentTabsDestination;
@property(nonatomic, strong) OverflowMenuDestination* settingsDestination;
@property(nonatomic, strong) OverflowMenuDestination* siteInfoDestination;
@property(nonatomic, strong) OverflowMenuDestination* whatsNewDestination;
@property(nonatomic, strong)
    OverflowMenuDestination* spotlightDebuggerDestination;
@property(nonatomic, strong) OverflowMenuDestination* cobaltDestination;
@property(nonatomic, strong) OverflowMenuDestination* levelUpDestination;
@property(nonatomic, strong) OverflowMenuDestination* defaultBrowserDestination;

@property(nonatomic, strong) OverflowMenuActionGroup* identityActionsGroup;
@property(nonatomic, strong) OverflowMenuActionGroup* customizationActionsGroup;
@property(nonatomic, strong) OverflowMenuActionGroup* appActionsGroup;
@property(nonatomic, strong) OverflowMenuActionGroup* pageActionsGroup;
@property(nonatomic, strong) OverflowMenuActionGroup* helpActionsGroup;
@property(nonatomic, strong) OverflowMenuActionGroup* editActionsGroup;

@property(nonatomic, strong) OverflowMenuAction* identityAction;

@property(nonatomic, strong) OverflowMenuAction* reloadAction;
@property(nonatomic, strong) OverflowMenuAction* stopLoadAction;
@property(nonatomic, strong) OverflowMenuAction* openTabAction;
@property(nonatomic, strong) OverflowMenuAction* openIncognitoTabAction;
@property(nonatomic, strong) OverflowMenuAction* openNewWindowAction;

@property(nonatomic, strong) OverflowMenuAction* clearBrowsingDataAction;
@property(nonatomic, strong) OverflowMenuAction* readerModeAction;
@property(nonatomic, strong) OverflowMenuAction* addBookmarkAction;
@property(nonatomic, strong) OverflowMenuAction* editBookmarkAction;
@property(nonatomic, strong) OverflowMenuAction* readLaterAction;
@property(nonatomic, strong) OverflowMenuAction* translateAction;
@property(nonatomic, strong) OverflowMenuAction* requestDesktopAction;
@property(nonatomic, strong) OverflowMenuAction* requestMobileAction;
@property(nonatomic, strong) OverflowMenuAction* findInPageAction;
@property(nonatomic, strong) OverflowMenuAction* textZoomAction;

@property(nonatomic, strong) OverflowMenuAction* reportIssueAction;
@property(nonatomic, strong) OverflowMenuAction* helpAction;
@property(nonatomic, strong) OverflowMenuAction* shareChromeAction;
@property(nonatomic, strong) OverflowMenuAction* defaultBrowserAction;

@property(nonatomic, strong) OverflowMenuAction* editActionsAction;
@property(nonatomic, strong) OverflowMenuAction* lensOverlayAction;

@property(nonatomic, strong) OverflowMenuAction* AIPrototypeAction;

@property(nonatomic, strong) OverflowMenuAction* setTabReminderAction;

@property(nonatomic, strong) OverflowMenuAction* askBWGAction;

@property(nonatomic, strong) OverflowMenuAction* customizeHomepageAction;

@end

@implementation OverflowMenuMediator

@synthesize shouldShowLevelUpWalkthroughIPH = _shouldShowLevelUpWalkthroughIPH;

- (instancetype)init {
  self = [super init];
  if (self) {
    _webStateObserver = std::make_unique<web::WebStateObserverBridge>(self);
    _webStateListObserver = std::make_unique<WebStateListObserverBridge>(self);
    _overlayPresenterObserver =
        std::make_unique<OverlayPresenterObserverBridge>(self);
  }
  return self;
}

- (void)disconnect {
  self.menuHasBeenDismissed = YES;

  if (_traitChangeRegistration) {
    [_baseViewController unregisterForTraitChanges:_traitChangeRegistration];
    _traitChangeRegistration = nil;
  }

  if (!_defaultBrowserShortcutActionTaken &&
      [self.helpActionsGroup.actions
          containsObject:self.defaultBrowserAction] &&
      self.defaultBrowserAction.shown) {
    base::UmaHistogramEnumeration(
        "IOS.DefaultBrowserPromo.OverflowMenu",
        IOSDefaultBrowserPromoOverflowMenuAction::kNoAction);
  }

  if (!_defaultBrowserDestinationActionTaken &&
      [self.model.destinations containsObject:self.defaultBrowserDestination] &&
      self.defaultBrowserDestination.shown) {
    base::UmaHistogramEnumeration(
        "IOS.DefaultBrowserPromo.OverflowMenu",
        IOSDefaultBrowserPromoOverflowMenuAction::kNoAction);
  }

  // Remove the model link so the other deallocations don't update the model
  // and thus the UI as the UI is dismissing.
  self.model = nil;
  self.menuOrderer = nil;

  self.webContentAreaOverlayPresenter = nullptr;

  if (self.engagementTracker) {
    if (self.readingListDestination.badge != BadgeTypeNone) {
      self.engagementTracker->Dismissed(
          feature_engagement::kIPHBadgedReadingListFeature);
    }

    if (self.whatsNewDestination.badge != BadgeTypeNone) {
      // Check if this is the last active menu with WhatsNew badge and dismiss
      // the FET if so.
      WhatsNewActiveMenusData* data = static_cast<WhatsNewActiveMenusData*>(
          self.engagementTracker->GetUserData(WhatsNewActiveMenusData::key));
      if (data) {
        data->activeMenus--;
        if (data->activeMenus <= 0) {
          self.engagementTracker->Dismissed(
              feature_engagement::kIPHWhatsNewUpdatedFeature);
          self.engagementTracker->RemoveUserData(WhatsNewActiveMenusData::key);
        }
      } else {
        self.engagementTracker->Dismissed(
            feature_engagement::kIPHWhatsNewUpdatedFeature);
      }
    }

    if (_shownDefaultBrowserPromoType) {
      DismissDefaultBrowserPromoOverflowMenu(self.engagementTracker);
      _shownDefaultBrowserPromoType.reset();
    }

    self.engagementTracker = nullptr;
  }

  self.webState = nullptr;
  self.webStateList = nullptr;
  self.sceneState = nil;

  self.bookmarkModel = nullptr;
  self.readingListModel = nullptr;
  self.profilePrefs = nullptr;
  self.localStatePrefs = nullptr;

  self.syncService = nullptr;
  self.browserManagementService = nullptr;

  _searchEngineObserver.reset();
  _authenticationService = nullptr;
  _authServiceObserverBridge.reset();
  _identityManager = nullptr;
  _identityManagerObserverBridge.reset();
  _subscriptionEligibilityService = nullptr;
  _subscriptionEligibilityObserverBridge.reset();
  _syncObserverBridge.reset();

  self.navigationAgent = nullptr;
  self.browserPolicyConnector = nullptr;
  self.promosManager = nullptr;
  self.readingListBrowserAgent = nullptr;
  self.tabBasedIPHBrowserAgent = nullptr;
  self.templateURLService = nullptr;
  self.backgroundCustomizationService = nullptr;
  self.userUploadedImageManager = nullptr;
  self.imageFetcher = nullptr;
  self.identityAvatarProvider = nullptr;
}

#pragma mark - Property getters/setters

- (void)setBaseViewController:(UIViewController*)baseViewController {
  if (_baseViewController == baseViewController) {
    return;
  }
  if (_traitChangeRegistration) {
    [_baseViewController unregisterForTraitChanges:_traitChangeRegistration];
    _traitChangeRegistration = nil;
  }
  _baseViewController = baseViewController;

  if (IsOverflowMenuHomeCustomizationEntrypointEnabled() && !self.incognito) {
    // Ensures the colors in the background preview are updated when
    // transitioning to light/dark mode.
    _traitChangeRegistration = [_baseViewController
        registerForTraitChanges:@[ UITraitUserInterfaceStyle.class ]
                     withTarget:self
                         action:
                             @selector(
                                 configureThemePreviewForCustomizeHomepageAction)];
  }
}

- (OverflowMenuAction*)customizeHomepageAction {
  CHECK(IsOverflowMenuHomeCustomizationEntrypointEnabled());
  if (self.incognito || ![self isCurrentWebPageNTP]) {
    // Only the non-incognito NTP supports the home customization action.
    return nil;
  }

  __weak __typeof(self) weakSelf = self;
  if (!_customizeHomepageAction) {
    _customizeHomepageAction =
        [self createOverflowMenuActionWithNameID:
                  IDS_IOS_TOOLS_MENU_CUSTOMIZE_HOME_PAGE
                                      actionType:overflow_menu::ActionType::
                                                     CustomizeHomePage
                                      symbolName:kChevronForwardSymbol
                                    systemSymbol:YES
                                monochromeSymbol:YES
                                 accessibilityID:kToolsMenuCustomizeHomePageId
                                    hideItemText:nil
                                         handler:^{
                                           [weakSelf openHomeCustomization];
                                         }];
    _customizeHomepageAction.symbolTintColor =
        [UIColor colorNamed:kTextQuaternaryColor];
    _customizeHomepageAction.fallbackPreviewImage =
        SymbolWithConfiguration(SymbolPencil, nil);
  }
  [self configureThemePreviewForCustomizeHomepageAction];
  return _customizeHomepageAction;
}

- (OverflowMenuAction*)editActionsAction {
  if (IsOverflowMenuNTPRefactorEnabled() && [self isCurrentWebPageNTP]) {
    // NTP does not support the edit actions button.
    return nil;
  }

  if (!_editActionsAction) {
    __weak __typeof(self) weakSelf = self;

    _editActionsAction = [self
        createOverflowMenuActionWithNameID:IDS_IOS_OVERFLOW_MENU_EDIT_ACTIONS
                                actionType:overflow_menu::ActionType::
                                               EditActions
                                symbolName:nil
                              systemSymbol:NO
                          monochromeSymbol:NO
                           accessibilityID:kToolsMenuEditActionsId
                              hideItemText:nil
                                   handler:^{
                                     [weakSelf beginCustomization];
                                   }];
    _editActionsAction.automaticallyUnhighlight = NO;
    _editActionsAction.useButtonStyling = YES;
  }
  return _editActionsAction;
}

- (void)setModel:(OverflowMenuModel*)model {
  _model = model;
  if (_model) {
    [self initializeModel];
    [self updateModelItemsState];
    // Any state that is required for re-ordering the menu overall (e.g. badges)
    // must be ready by this point. After this, the only order-based changes
    // that will be observed are those that show/hide whole destinations.
    [_menuOrderer reorderDestinationsForInitialMenu];
    [self updateModel];
  }
}

- (void)setMenuOrderer:(OverflowMenuOrderer*)menuOrderer {
  if (self.menuOrderer.destinationProvider == self) {
    self.menuOrderer.destinationProvider = nil;
  }
  if (self.menuOrderer.actionProvider == self) {
    self.menuOrderer.actionProvider = nil;
  }
  _menuOrderer = menuOrderer;
  self.menuOrderer.destinationProvider = self;
  self.menuOrderer.actionProvider = self;

  [self updateModel];
}

- (void)setIncognito:(BOOL)incognito {
  _incognito = incognito;
  [self updateModel];
}

- (void)setWebState:(web::WebState*)webState {
  if (_webState) {
    _webState->RemoveObserver(_webStateObserver.get());
  }
  _iOSLanguageDetectionTabHelperObserverBridge.reset();

  _webState = webState;
  [self updateWebStateControlObservation];

  if (_webState) {
    [self updateModel];
    _webState->AddObserver(_webStateObserver.get());

    // Observe the language::IOSLanguageDetectionTabHelper for `_webState`.
    _iOSLanguageDetectionTabHelperObserverBridge =
        std::make_unique<language::IOSLanguageDetectionTabHelperObserverBridge>(
            language::IOSLanguageDetectionTabHelper::FromWebState(_webState),
            self);
  }
}

- (void)setWebStateList:(WebStateList*)webStateList {
  if (_webStateList) {
    _webStateList->RemoveObserver(_webStateListObserver.get());
  }

  _webStateList = webStateList;

  self.webState = (_webStateList) ? _webStateList->GetActiveWebState() : nil;

  if (_webStateList) {
    _webStateList->AddObserver(_webStateListObserver.get());
  }
}

- (void)setSceneState:(SceneState*)sceneState {
  if (_sceneState == sceneState) {
    return;
  }
  [_sceneState removeObserver:self];
  _sceneState = sceneState;
  [_sceneState addObserver:self];
  [self updateModel];
}

- (void)setBookmarkModel:(bookmarks::BookmarkModel*)bookmarkModel {
  _bookmarkModelBridge.reset();

  _bookmarkModel = bookmarkModel;

  if (bookmarkModel) {
    _bookmarkModelBridge =
        std::make_unique<BookmarkModelBridge>(self, bookmarkModel);
  }

  [self updateModel];
}

- (void)setReadingListModel:(ReadingListModel*)readingListModel {
  _readingListModelBridge.reset();

  _readingListModel = readingListModel;

  if (readingListModel) {
    _readingListModelBridge =
        std::make_unique<ReadingListModelBridge>(self, readingListModel);
  }

  [self updateModel];
}

- (void)setProfilePrefs:(PrefService*)profilePrefs {
  _prefObserverBridge.reset();
  _prefChangeRegistrar.reset();

  _profilePrefs = profilePrefs;

  if (_profilePrefs) {
    _prefChangeRegistrar = std::make_unique<PrefChangeRegistrar>();
    _prefChangeRegistrar->Init(profilePrefs);
    _prefObserverBridge.reset(new PrefObserverBridge(self));
    _prefObserverBridge->ObserveChangesForPreference(
        bookmarks::prefs::kEditBookmarksEnabled, _prefChangeRegistrar.get());
  }
}

- (void)setEngagementTracker:(feature_engagement::Tracker*)engagementTracker {
  _engagementTracker = engagementTracker;

  if (!engagementTracker) {
    return;
  }

  [self updateModel];
}

- (void)setWebContentAreaOverlayPresenter:
    (OverlayPresenter*)webContentAreaOverlayPresenter {
  if (_webContentAreaOverlayPresenter) {
    _webContentAreaOverlayPresenter->RemoveObserver(
        _overlayPresenterObserver.get());
    self.webContentAreaShowingOverlay = NO;
  }

  _webContentAreaOverlayPresenter = webContentAreaOverlayPresenter;

  if (_webContentAreaOverlayPresenter) {
    _webContentAreaOverlayPresenter->AddObserver(
        _overlayPresenterObserver.get());
    self.webContentAreaShowingOverlay =
        _webContentAreaOverlayPresenter->IsShowingOverlayUI();
  }
}

- (void)setWebContentAreaShowingOverlay:(BOOL)webContentAreaShowingOverlay {
  if (_webContentAreaShowingOverlay == webContentAreaShowingOverlay) {
    return;
  }
  _webContentAreaShowingOverlay = webContentAreaShowingOverlay;
  [self updateModel];
}

- (void)setSyncService:(syncer::SyncService*)syncService {
  _syncObserverBridge.reset();
  _syncService = syncService;

  if (!syncService) {
    return;
  }

  _syncObserverBridge =
      std::make_unique<SyncObserverBridge>(self, _syncService);
  [self updateModel];
}

- (void)setIdentityManager:(signin::IdentityManager*)identityManager {
  _identityManagerObserverBridge.reset();
  _identityManager = identityManager;
  if (_identityManager) {
    _identityManagerObserverBridge =
        std::make_unique<signin::IdentityManagerObserverBridge>(
            _identityManager, self);
  }
  [self updateModel];
}

- (void)setAuthenticationService:(AuthenticationService*)authenticationService {
  _authServiceObserverBridge.reset();
  _authenticationService = authenticationService;
  if (_authenticationService) {
    _authServiceObserverBridge =
        std::make_unique<AuthenticationServiceObserverBridge>(
            _authenticationService, self);
  }
  [self updateModel];
}

- (void)setSubscriptionEligibilityService:
    (subscription_eligibility::SubscriptionEligibilityService*)
        subscriptionEligibilityService {
  _subscriptionEligibilityObserverBridge.reset();
  _subscriptionEligibilityService = subscriptionEligibilityService;
  if (_subscriptionEligibilityService) {
    _subscriptionEligibilityObserverBridge = std::make_unique<
        subscription_eligibility::SubscriptionEligibilityObserverBridge>(
        _subscriptionEligibilityService, self);
  }
  [self updateModel];
}

- (void)setTemplateURLService:(TemplateURLService*)templateURLService {
  _templateURLService = templateURLService;
  if (_templateURLService) {
    _searchEngineObserver =
        std::make_unique<SearchEngineObserverBridge>(self, _templateURLService);
    [self searchEngineChanged];
  } else {
    _searchEngineObserver.reset();
  }
}

- (void)setBrowserManagementService:
    (policy::BrowserManagementService*)browserManagementService {
  _browserManagementService = browserManagementService;
  [self updateModel];
}

#pragma mark - Model Creation

- (void)initializeModel {
  _modelInitialized = NO;

  __weak __typeof(self) weakSelf = self;

  // Bookmarks destination.
  self.bookmarksDestination = [self newBookmarksDestination];

  // Downloads destination.
  self.downloadsDestination = [self newDownloadsDestination];

  // History destination.
  self.historyDestination = [self newHistoryDestination];

  // Passwords destination.
  self.passwordsDestination = [self newPasswordsDestination];

  // Price Tracking destination.
  self.priceNotificationsDestination = [self newPriceNotificationsDestination];

  // Reading List destination.
  self.readingListDestination = [self newReadingListDestination];

  // Recent Tabs destination.
  self.recentTabsDestination = [self newRecentTabsDestination];

  // Settings destination.
  self.settingsDestination = [self newSettingsDestination];

  self.spotlightDebuggerDestination = [self newSpotlightDebuggerDestination];

  // Cobalt destination.
  self.cobaltDestination = [self newCobaltDestination];

  // WhatsNew destination.
  self.whatsNewDestination = [self newWhatsNewDestination];

  // Site Info destination.
  self.siteInfoDestination = [self newSiteInfoDestination];

  // Level Up destination.
  self.levelUpDestination = [self newLevelUpDestination];

  // Default Browser destination.
  self.defaultBrowserDestination = [self newDefaultBrowserDestination];

  [self logTranslateAvailability];

  if (!self.incognito) {
    self.identityAction = [self newIdentityAction];
    [self updateIdentityAction];
  }

  self.reloadAction =
      [self createOverflowMenuActionWithNameID:IDS_IOS_TOOLS_MENU_RELOAD
                                    actionType:overflow_menu::ActionType::Reload
                                    symbolName:kArrowClockWiseSymbol
                                  systemSymbol:NO
                              monochromeSymbol:NO
                               accessibilityID:kToolsMenuReload
                                  hideItemText:nil
                                       handler:^{
                                         [weakSelf reload];
                                       }];

  self.stopLoadAction =
      [self createOverflowMenuActionWithNameID:IDS_IOS_TOOLS_MENU_STOP
                                    actionType:overflow_menu::ActionType::Reload
                                    symbolName:kXMarkSymbol
                                  systemSymbol:YES
                              monochromeSymbol:NO
                               accessibilityID:kToolsMenuStop
                                  hideItemText:nil
                                       handler:^{
                                         [weakSelf stopLoading];
                                       }];

  self.openTabAction =
      [self createOverflowMenuActionWithNameID:IDS_IOS_TOOLS_MENU_NEW_TAB
                                    actionType:overflow_menu::ActionType::NewTab
                                    symbolName:kPlusInCircleSymbol
                                  systemSymbol:YES
                              monochromeSymbol:NO
                               accessibilityID:kToolsMenuNewTabId
                                  hideItemText:nil
                                       handler:^{
                                         [weakSelf openTab];
                                       }];

  self.openIncognitoTabAction = [self
      createOverflowMenuActionWithNameID:IDS_IOS_TOOLS_MENU_NEW_INCOGNITO_TAB
                              actionType:overflow_menu::ActionType::
                                             NewIncognitoTab
                              symbolName:kIncognitoSymbol
                            systemSymbol:NO
                        monochromeSymbol:NO
                         accessibilityID:kToolsMenuNewIncognitoTabId
                            hideItemText:nil
                                 handler:^{
                                   [weakSelf openIncognitoTab];
                                 }];

  self.openNewWindowAction = [self
      createOverflowMenuActionWithNameID:IDS_IOS_TOOLS_MENU_NEW_WINDOW
                              actionType:overflow_menu::ActionType::NewWindow
                              symbolName:kNewWindowActionSymbol
                            systemSymbol:YES
                        monochromeSymbol:NO
                         accessibilityID:kToolsMenuNewWindowId
                            hideItemText:nil
                                 handler:^{
                                   [weakSelf openNewWindow];
                                 }];

  self.clearBrowsingDataAction = [self newClearBrowsingDataAction];

  self.addBookmarkAction = [self newAddBookmarkAction];

  NSString* editBookmarkHideItemText =
      l10n_util::GetNSString(IDS_IOS_OVERFLOW_MENU_HIDE_ACTION_EDIT_BOOKMARK);
  self.editBookmarkAction = [self
      createOverflowMenuActionWithNameID:IDS_IOS_TOOLS_MENU_EDIT_BOOKMARK
                              actionType:overflow_menu::ActionType::Bookmark
                              symbolName:kEditActionSymbol
                            systemSymbol:YES
                        monochromeSymbol:NO
                         accessibilityID:kToolsMenuEditBookmark
                            hideItemText:editBookmarkHideItemText
                                 handler:^{
                                   [weakSelf addOrEditBookmark];
                                 }];

  self.readLaterAction = [self newReadLaterAction];

  self.translateAction = [self newTranslateAction];

  self.requestDesktopAction = [self newRequestDesktopAction];

  NSString* requestMobileHideItemText =
      l10n_util::GetNSString(IDS_IOS_OVERFLOW_MENU_HIDE_ACTION_MOBILE_SITE);
  self.requestMobileAction = [self
      createOverflowMenuActionWithNameID:IDS_IOS_TOOLS_MENU_REQUEST_MOBILE_SITE
                              actionType:overflow_menu::ActionType::DesktopSite
                              symbolName:kIPhoneSymbol
                            systemSymbol:YES
                        monochromeSymbol:YES
                         accessibilityID:kToolsMenuRequestMobileId
                            hideItemText:requestMobileHideItemText
                                 handler:^{
                                   [weakSelf requestMobileSite];
                                 }];

  self.findInPageAction = [self newFindInPageAction];

  self.textZoomAction = [self newTextZoomAction];

  self.reportIssueAction =
      [self createOverflowMenuActionWithNameID:IDS_IOS_OPTIONS_REPORT_AN_ISSUE
                                    actionType:overflow_menu::ActionType::
                                                   ReportAnIssue
                                    symbolName:kWarningSymbol
                                  systemSymbol:YES
                              monochromeSymbol:NO
                               accessibilityID:kToolsMenuReportAnIssueId
                                  hideItemText:nil
                                       handler:^{
                                         [weakSelf reportAnIssue];
                                       }];

  self.helpAction =
      [self createOverflowMenuActionWithNameID:IDS_IOS_TOOLS_MENU_HELP_MOBILE
                                    actionType:overflow_menu::ActionType::Help
                                    symbolName:kHelpSymbol
                                  systemSymbol:YES
                              monochromeSymbol:NO
                               accessibilityID:kToolsMenuHelpId
                                  hideItemText:nil
                                       handler:^{
                                         [weakSelf openHelp];
                                       }];

  self.shareChromeAction = [self
      createOverflowMenuActionWithNameID:IDS_IOS_OVERFLOW_MENU_SHARE_CHROME
                              actionType:overflow_menu::ActionType::ShareChrome
                              symbolName:kShareSymbol
                            systemSymbol:YES
                        monochromeSymbol:NO
                         accessibilityID:kToolsMenuShareChromeId
                            hideItemText:nil
                                 handler:^{
                                   [weakSelf showShareSheetForChromeApp];
                                 }];

  self.defaultBrowserAction =
      [self createOverflowMenuActionWithNameID:
                IDS_IOS_OVERFLOW_MENU_SET_CHROME_AS_DEFAULT
                                    actionType:overflow_menu::ActionType::
                                                   DefaultBrowser
                                    symbolName:kChromeProductSymbol
                                  systemSymbol:NO
                              monochromeSymbol:NO
                               accessibilityID:kToolsMenuDefaultBrowserId
                                  hideItemText:nil
                                       handler:^{
                                         [weakSelf openDefaultBrowserSettings];
                                       }];

  if ([self isLensOverlayAvailable]) {
    self.lensOverlayAction = [self openLensOverlayAction];
  }

  if (experimental_flags::EnableAIPrototypingMenu()) {
    self.AIPrototypeAction = [self openAIPrototypeAction];
  }

  if ([self isGeminiAvailable]) {
    self.askBWGAction = [self openAskBWGAction];
  }

  self.readerModeAction = [self toggleReaderModeAction];

  if (send_tab_to_self::AreIOSTabRemindersEnabled()) {
    self.setTabReminderAction = [self newSetTabReminderAction];
  }

  // The app actions vary based on page state, so they are set in
  // `-updateModel`.
  self.appActionsGroup =
      [[OverflowMenuActionGroup alloc] initWithGroupName:@"app_actions"
                                                 actions:@[]
                                                  footer:nil];

  // The page actions vary based on page state, so they are set in
  // `-updateModel`.
  self.pageActionsGroup =
      [[OverflowMenuActionGroup alloc] initWithGroupName:@"page_actions"
                                                 actions:@[]
                                                  footer:nil];
  self.menuOrderer.pageActionsGroup = self.pageActionsGroup;

  // Footer and actions vary based on state, so they're set in -updateModel.
  self.helpActionsGroup =
      [[OverflowMenuActionGroup alloc] initWithGroupName:@"help_actions"
                                                 actions:@[]
                                                  footer:nil];

  self.editActionsGroup = [[OverflowMenuActionGroup alloc]
      initWithGroupName:@"edit_actions"
                actions:self.editActionsAction ? @[ self.editActionsAction ]
                                               : @[]
                 footer:nil];

  if (!self.incognito) {
    self.identityActionsGroup =
        [[OverflowMenuActionGroup alloc] initWithGroupName:kIdentityGroupName
                                                   actions:@[]
                                                    footer:nil];
  }

  if (IsOverflowMenuHomeCustomizationEntrypointEnabled()) {
    self.customizationActionsGroup = [[OverflowMenuActionGroup alloc]
        initWithGroupName:@"customization_actions"
                  actions:self.customizeHomepageAction
                              ? @[ self.customizeHomepageAction ]
                              : @[]
                   footer:nil];
  }

  self.model.actionGroups = @[
    self.appActionsGroup, self.pageActionsGroup, self.editActionsGroup,
    self.helpActionsGroup
  ];
  _modelInitialized = YES;
}

- (OverflowMenuAction*)toggleReaderModeAction {

  BOOL isReaderModeActive = [self isReaderModeActive];
  int nameID = isReaderModeActive ? IDS_IOS_TOOLS_MENU_HIDE_READER_MODE
                                  : IDS_IOS_TOOLS_MENU_READER_MODE;
  int hideID = isReaderModeActive
                   ? IDS_IOS_OVERFLOW_MENU_HIDE_ACTION_TURN_OFF_READING_MODE
                   : IDS_IOS_OVERFLOW_MENU_HIDE_ACTION_TURN_ON_READING_MODE;
  NSString* hideString = l10n_util::GetNSString(hideID);
  __weak __typeof(self) weakSelf = self;
  OverflowMenuAction* action = [self
      createOverflowMenuActionWithNameID:nameID
                              actionType:overflow_menu::ActionType::ReaderMode
                              symbolName:kReaderModeSymbol
                            systemSymbol:YES
                        monochromeSymbol:NO
                         accessibilityID:kToolsMenuReaderMode
                            hideItemText:hideString
                                 handler:^{
                                   base::RecordAction(UserMetricsAction(
                                       "MobileMenuReaderMode"));
                                   [weakSelf setReaderModeVisibility:
                                                 !isReaderModeActive];
                                 }];

  // Show "New" label icon if Reader mode is eligible for triggering and
  // currently available for the page.
  if (self.isReaderModeEnabled && self.engagementTracker &&
      self.engagementTracker->ShouldTriggerHelpUI(
          feature_engagement::kIPHBadgedReaderModeFeature)) {
    action.displayNewLabelIcon = YES;

    self.engagementTracker->Dismissed(
        feature_engagement::kIPHBadgedReaderModeFeature);
  }

  return action;
}

- (OverflowMenuAction*)newAddBookmarkAction {
  __weak __typeof(self) weakSelf = self;
  NSString* hideItemText = l10n_util::GetNSString(
      IDS_IOS_OVERFLOW_MENU_HIDE_ACTION_ADD_TO_BOOKMARKS);
  return [self
      createOverflowMenuActionWithNameID:IDS_IOS_TOOLS_MENU_ADD_TO_BOOKMARKS
                              actionType:overflow_menu::ActionType::Bookmark
                              symbolName:kAddBookmarkActionSymbol
                            systemSymbol:YES
                        monochromeSymbol:NO
                         accessibilityID:kToolsMenuAddToBookmarks
                            hideItemText:hideItemText
                                 handler:^{
                                   [weakSelf addOrEditBookmark];
                                 }];
}

- (OverflowMenuAction*)openLensOverlayAction {
  NSString* hideItemText =
      l10n_util::GetNSString(IDS_IOS_OVERFLOW_MENU_HIDE_ACTION_LENS_OVERLAY);
  __weak __typeof(self) weakSelf = self;
  return [self
      createOverflowMenuActionWithNameID:IDS_IOS_CONTENT_CONTEXT_OPENLENSOVERLAY
                              actionType:overflow_menu::ActionType::LensOverlay
                              symbolName:kCameraLensSymbol
                            systemSymbol:NO
                        monochromeSymbol:NO
                         accessibilityID:kToolsMenuOpenLensOverlay
                            hideItemText:hideItemText
                                 handler:^{
                                   [weakSelf startLensOverlay];
                                 }];
}

- (OverflowMenuAction*)openAIPrototypeAction {
  __weak __typeof(self) weakSelf = self;
  return [self
      createOverflowMenuActionWithNameID:IDS_IOS_CONTENT_CONTEXT_OPENAIPROTOTYPE
                              actionType:overflow_menu::ActionType::AIPrototype
                              symbolName:kMagicStackSymbol
                            systemSymbol:YES
                        monochromeSymbol:NO
                         accessibilityID:kToolsMenuOpenAIPrototype
                            hideItemText:nil
                                 handler:^{
                                   [weakSelf startAIPrototype];
                                 }];
}

- (OverflowMenuAction*)openAskBWGAction {
  __weak __typeof(self) weakSelf = self;
#if BUILDFLAG(IOS_USE_BRANDED_ASSETS)
  BOOL isBrandedIcon = YES;
  NSString* symbolName = kGeminiBrandedLogoSymbol;
#else
  BOOL isBrandedIcon = NO;
  NSString* symbolName = kGeminiNonBrandedLogoSymbol;
#endif
  return
      [self createOverflowMenuActionWithName:l10n_util::GetNSString(
                                                 IDS_IOS_AI_HUB_GEMINI_LABEL)
                                  actionType:overflow_menu::ActionType::AskBWG
                                  symbolName:symbolName
                                systemSymbol:!isBrandedIcon
                            monochromeSymbol:NO
                             accessibilityID:kToolsMenuOpenAskBWG
                                hideItemText:nil
                                     handler:^{
                                       [weakSelf startAskGemini];
                                     }];
}

- (OverflowMenuAction*)newReadLaterAction {
  __weak __typeof(self) weakSelf = self;
  NSString* hideItemText =
      l10n_util::GetNSString(IDS_IOS_OVERFLOW_MENU_HIDE_ACTION_READING_LIST);
  return [self
      createOverflowMenuActionWithNameID:
          IDS_IOS_CONTENT_CONTEXT_ADDTOREADINGLIST
                              actionType:overflow_menu::ActionType::ReadingList
                              symbolName:kReadLaterActionSymbol
                            systemSymbol:YES
                        monochromeSymbol:NO
                         accessibilityID:kToolsMenuReadLater
                            hideItemText:hideItemText
                                 handler:^{
                                   [weakSelf addToReadingList];
                                 }];
}

// Creates the "Set a Reminder" action for the overflow menu.
// This action allows users to set a reminder for a tab.
- (OverflowMenuAction*)newSetTabReminderAction {
  NSString* hideItemText = l10n_util::GetNSString(
      IDS_IOS_REMINDER_NOTIFICATIONS_HIDE_SET_A_REMINDER);

  __weak __typeof(self) weakSelf = self;

  OverflowMenuAction* action = [self
      createOverflowMenuActionWithNameID:
          IDS_IOS_REMINDER_NOTIFICATIONS_SET_A_REMINDER
                              actionType:overflow_menu::ActionType::
                                             SetTabReminder
                              symbolName:kBellBadgeSymbol
                            systemSymbol:YES
                        monochromeSymbol:NO
                         accessibilityID:kToolsMenuSetTabReminder
                            hideItemText:hideItemText
                                 handler:^{
                                   [weakSelf notifySetTabReminderActionTapped];
                                 }];

  if (self.engagementTracker &&
      self.engagementTracker->ShouldTriggerHelpUI(
          feature_engagement::
              kIPHiOSReminderNotificationsOverflowMenuNewBadgeFeature)) {
    action.displayNewLabelIcon = YES;

    self.engagementTracker->Dismissed(
        feature_engagement::
            kIPHiOSReminderNotificationsOverflowMenuNewBadgeFeature);
  }

  return action;
}

// Notifies the FET that the user tapped the "Set a Reminder" action.
- (void)notifySetTabReminderActionTapped {
  CHECK(send_tab_to_self::AreIOSTabRemindersEnabled());

  if (self.engagementTracker) {
    self.engagementTracker->NotifyEvent(
        feature_engagement::events::kIOSOverflowMenuSetTabReminderTapped);
  }

  [self showSetTabReminderUI];
}

- (OverflowMenuAction*)newClearBrowsingDataAction {
  __weak __typeof(self) weakSelf = self;
  NSString* hideItemText = l10n_util::GetNSString(
      IDS_IOS_OVERFLOW_MENU_HIDE_ACTION_CLEAR_BROWSING_DATA);
  return [self
      createOverflowMenuActionWithNameID:IDS_IOS_TOOLS_MENU_CLEAR_BROWSING_DATA
                              actionType:overflow_menu::ActionType::
                                             ClearBrowsingData
                              symbolName:kTrashSymbol
                            systemSymbol:YES
                        monochromeSymbol:NO
                         accessibilityID:kToolsMenuClearBrowsingData
                            hideItemText:hideItemText
                                 handler:^{
                                   [weakSelf openClearBrowsingData];
                                 }];
}

- (OverflowMenuAction*)newIdentityAction {
  __weak __typeof(self) weakSelf = self;
  // The name, the subtitle and the image will be will set in
  // `updateIdentityAction` method.
  return
      [self createOverflowMenuActionWithName:@""
                                  actionType:overflow_menu::ActionType::Identity
                                  symbolName:kPersonCropCircleSymbol
                                systemSymbol:YES
                            monochromeSymbol:NO
                             accessibilityID:kToolsMenuIdentityId
                                hideItemText:nil
                                     handler:^{
                                       [weakSelf showAccountMenu];
                                     }];
}

- (OverflowMenuAction*)newTranslateAction {
  __weak __typeof(self) weakSelf = self;
  return [self
      createOverflowMenuActionWithNameID:IDS_IOS_TOOLS_MENU_TRANSLATE
                              actionType:overflow_menu::ActionType::Translate
                              symbolName:kTranslateSymbol
                            systemSymbol:NO
                        monochromeSymbol:NO
                         accessibilityID:kToolsMenuTranslateId
                            hideItemText:
                                l10n_util::GetNSString(
                                    IDS_IOS_OVERFLOW_MENU_HIDE_ACTION_TRANSLATE)
                                 handler:^{
                                   [weakSelf translatePage];
                                 }];
}

- (OverflowMenuAction*)newRequestDesktopAction {
  __weak __typeof(self) weakSelf = self;
  NSString* hideItemText =
      l10n_util::GetNSString(IDS_IOS_OVERFLOW_MENU_HIDE_ACTION_DESKTOP_SITE);
  return [self
      createOverflowMenuActionWithNameID:IDS_IOS_TOOLS_MENU_REQUEST_DESKTOP_SITE
                              actionType:overflow_menu::ActionType::DesktopSite
                              symbolName:kDesktopSymbol
                            systemSymbol:YES
                        monochromeSymbol:YES
                         accessibilityID:kToolsMenuRequestDesktopId
                            hideItemText:hideItemText
                                 handler:^{
                                   [weakSelf requestDesktopSite];
                                 }];
}

- (OverflowMenuAction*)newFindInPageAction {
  __weak __typeof(self) weakSelf = self;
  NSString* hideItemText =
      l10n_util::GetNSString(IDS_IOS_OVERFLOW_MENU_HIDE_ACTION_FIND_IN_PAGE);
  return [self
      createOverflowMenuActionWithNameID:IDS_IOS_TOOLS_MENU_FIND_IN_PAGE
                              actionType:overflow_menu::ActionType::FindInPage
                              symbolName:kFindInPageActionSymbol
                            systemSymbol:YES
                        monochromeSymbol:NO
                         accessibilityID:kToolsMenuFindInPageId
                            hideItemText:hideItemText
                                 handler:^{
                                   [weakSelf openFindInPage];
                                 }];
}

- (OverflowMenuAction*)newTextZoomAction {
  __weak __typeof(self) weakSelf = self;
  return [self
      createOverflowMenuActionWithNameID:IDS_IOS_TOOLS_MENU_TEXT_ZOOM
                              actionType:overflow_menu::ActionType::TextZoom
                              symbolName:kZoomTextActionSymbol
                            systemSymbol:YES
                        monochromeSymbol:NO
                         accessibilityID:kToolsMenuTextZoom
                            hideItemText:
                                l10n_util::GetNSString(
                                    IDS_IOS_OVERFLOW_MENU_HIDE_ACTION_TEXT_ZOOM)
                                 handler:^{
                                   [weakSelf openTextZoom];
                                 }];
}

- (OverflowMenuDestination*)newBookmarksDestination {
  __weak __typeof(self) weakSelf = self;
  return
      [self createOverflowMenuDestination:IDS_IOS_TOOLS_MENU_BOOKMARKS
                              destination:overflow_menu::Destination::Bookmarks
                               symbolName:kBookmarksSymbol
                             systemSymbol:YES
                          accessibilityID:kToolsMenuBookmarksId
                                  handler:^{
                                    [weakSelf openBookmarks];
                                  }];
}

- (OverflowMenuDestination*)newHistoryDestination {
  __weak __typeof(self) weakSelf = self;
  return [self createOverflowMenuDestination:IDS_IOS_TOOLS_MENU_HISTORY
                                 destination:overflow_menu::Destination::History
                                  symbolName:kHistorySymbol
                                systemSymbol:YES
                             accessibilityID:kToolsMenuHistoryId
                                     handler:^{
                                       [weakSelf openHistory];
                                     }];
}

- (OverflowMenuDestination*)newReadingListDestination {
  __weak __typeof(self) weakSelf = self;
  return [self
      createOverflowMenuDestination:IDS_IOS_TOOLS_MENU_READING_LIST
                        destination:overflow_menu::Destination::ReadingList
                         symbolName:kReadingListSymbol
                       systemSymbol:NO
                    accessibilityID:kToolsMenuReadingListId
                            handler:^{
                              [weakSelf openReadingList];
                            }];
}

- (OverflowMenuDestination*)newLevelUpDestination {
  __weak __typeof(self) weakSelf = self;
  return [self createOverflowMenuDestination:IDS_IOS_TOOLS_MENU_LEVEL_UP
                                 destination:overflow_menu::Destination::LevelUp
                                  symbolName:@"arrowshape.up"
                                systemSymbol:YES
                             accessibilityID:kToolsMenuLevelUpId
                                     handler:^{
                                       [weakSelf openLevelUp];
                                     }];
}

- (OverflowMenuDestination*)newPasswordsDestination {
  __weak __typeof(self) weakSelf = self;
  return
      [self createOverflowMenuDestination:IDS_IOS_TOOLS_MENU_PASSWORD_MANAGER
                              destination:overflow_menu::Destination::Passwords
                               symbolName:kPasswordSymbol
                             systemSymbol:NO
                          accessibilityID:kToolsMenuPasswordsId
                                  handler:^{
                                    [weakSelf openPasswords];
                                  }];
}

- (OverflowMenuDestination*)newDownloadsDestination {
  __weak __typeof(self) weakSelf = self;
  return
      [self createOverflowMenuDestination:IDS_IOS_TOOLS_MENU_DOWNLOADS
                              destination:overflow_menu::Destination::Downloads
                               symbolName:kDownloadSymbol
                             systemSymbol:YES
                          accessibilityID:kToolsMenuDownloadsId
                                  handler:^{
                                    [weakSelf openDownloads];
                                  }];
}

- (OverflowMenuDestination*)newRecentTabsDestination {
  __weak __typeof(self) weakSelf = self;
  return
      [self createOverflowMenuDestination:IDS_IOS_TOOLS_MENU_RECENT_TABS
                              destination:overflow_menu::Destination::RecentTabs
                               symbolName:kRecentTabsSymbol
                             systemSymbol:NO
                          accessibilityID:kToolsMenuOtherDevicesId
                                  handler:^{
                                    [weakSelf openRecentTabs];
                                  }];
}

- (OverflowMenuDestination*)newSiteInfoDestination {
  __weak __typeof(self) weakSelf = self;
  OverflowMenuDestination* destination =
      [self createOverflowMenuDestination:IDS_IOS_TOOLS_MENU_SITE_INFORMATION
                              destination:overflow_menu::Destination::SiteInfo
                               symbolName:kTunerSymbol
                             systemSymbol:NO
                          accessibilityID:kToolsMenuSiteInformation
                                  handler:^{
                                    [weakSelf openSiteInformation];
                                  }];
  destination.canBeHidden = NO;
  return destination;
}

- (OverflowMenuDestination*)newSettingsDestination {
  __weak __typeof(self) weakSelf = self;
  OverflowMenuDestination* destination =
      [self createOverflowMenuDestination:IDS_IOS_TOOLS_MENU_SETTINGS
                              destination:overflow_menu::Destination::Settings
                               symbolName:kSettingsSymbol
                             systemSymbol:YES
                          accessibilityID:kToolsMenuSettingsId
                                  handler:^{
                                    [weakSelf openSettings];
                                  }];
  destination.canBeHidden = NO;
  return destination;
}

- (OverflowMenuDestination*)newWhatsNewDestination {
  __weak __typeof(self) weakSelf = self;
  return
      [self createOverflowMenuDestination:IDS_IOS_TOOLS_MENU_WHATS_NEW
                              destination:overflow_menu::Destination::WhatsNew
                               symbolName:kCheckmarkSealSymbol
                             systemSymbol:YES
                          accessibilityID:kToolsMenuWhatsNewId
                                  handler:^{
                                    [weakSelf openWhatsNew];
                                  }];
}

- (OverflowMenuDestination*)newSpotlightDebuggerDestination {
  __weak __typeof(self) weakSelf = self;
  return [self destinationForSpotlightDebugger:^{
    [weakSelf openSpotlightDebugger];
  }];
}

- (OverflowMenuDestination*)newCobaltDestination {
  auto destinationParameters =
      ios::provider::GetCobaltOverflowMenuDestinationParameters();
  if (destinationParameters.destination_name_id == 0) {
    return nil;
  }
  __weak __typeof(self) weakSelf = self;
  return [self
      createOverflowMenuDestination:destinationParameters.destination_name_id
                        destination:destinationParameters.destination
                         symbolName:destinationParameters.symbol_name
                       systemSymbol:destinationParameters.system_symbol
                    accessibilityID:destinationParameters.accessibility_id
                            handler:^{
                              [weakSelf openCobalt];
                            }];
}

- (OverflowMenuDestination*)newPriceNotificationsDestination {
  __weak __typeof(self) weakSelf = self;
  return [self createOverflowMenuDestination:IDS_IOS_TOOLS_MENU_PRICE_TRACKING
                                 destination:overflow_menu::Destination::
                                                 PriceNotifications
                                  symbolName:kDownTrendSymbol
                                systemSymbol:NO
                             accessibilityID:kToolsMenuPriceNotifications
                                     handler:^{
                                       [weakSelf openPriceNotifications];
                                     }];
}

- (OverflowMenuDestination*)newDefaultBrowserDestination {
  __weak __typeof(self) weakSelf = self;
  return [self
      createOverflowMenuDestination:IDS_IOS_TOOLS_MENU_USE_CHROME_AS_DEFAULT
                        destination:overflow_menu::Destination::DefaultBrowser
                         symbolName:kChromeProductSymbol
                       systemSymbol:NO
                    accessibilityID:kToolsMenuDefaultBrowserId
                            handler:^{
                              [weakSelf openDefaultBrowserDestination];
                            }];
}

- (NSString*)hideItemTextForDestination:
    (overflow_menu::Destination)destination {
  switch (destination) {
    case overflow_menu::Destination::SiteInfo:
    case overflow_menu::Destination::Settings:
    case overflow_menu::Destination::SpotlightDebugger:
    case overflow_menu::Destination::Cobalt:
      // These items are unhideable.
      return nil;
    case overflow_menu::Destination::DefaultBrowser:
      return l10n_util::GetNSString(
          IDS_IOS_OVERFLOW_MENU_HIDE_DESTINATION_USE_CHROME_AS_DEFAULT);
    case overflow_menu::Destination::LevelUp:
      return l10n_util::GetNSString(
          IDS_IOS_OVERFLOW_MENU_HIDE_DESTINATION_LEVEL_UP);
    case overflow_menu::Destination::Bookmarks:
      return l10n_util::GetNSString(
          IDS_IOS_OVERFLOW_MENU_HIDE_DESTINATION_BOOKMARKS);
    case overflow_menu::Destination::History:
      return l10n_util::GetNSString(
          IDS_IOS_OVERFLOW_MENU_HIDE_DESTINATION_HISTORY);
    case overflow_menu::Destination::ReadingList:
      return l10n_util::GetNSString(
          IDS_IOS_OVERFLOW_MENU_HIDE_DESTINATION_READING_LIST);
    case overflow_menu::Destination::Passwords:
      return l10n_util::GetNSString(
          IDS_IOS_OVERFLOW_MENU_HIDE_DESTINATION_PASSWORDS);
    case overflow_menu::Destination::Downloads:
      return l10n_util::GetNSString(
          IDS_IOS_OVERFLOW_MENU_HIDE_DESTINATION_DOWNLOADS);
    case overflow_menu::Destination::RecentTabs:
      return l10n_util::GetNSString(
          IDS_IOS_OVERFLOW_MENU_HIDE_DESTINATION_RECENT_TABS);
    case overflow_menu::Destination::WhatsNew:
      return l10n_util::GetNSString(
          IDS_IOS_OVERFLOW_MENU_HIDE_DESTINATION_WHATS_NEW);
    case overflow_menu::Destination::PriceNotifications:
      return l10n_util::GetNSString(
          IDS_IOS_OVERFLOW_MENU_HIDE_DESTINATION_PRICE_NOTIFICATIONS);
  }
}

#pragma mark - Model Creation Utilities

// Creates an OverflowMenuDestination to be displayed in the destinations
// carousel.
- (OverflowMenuDestination*)
    createOverflowMenuDestination:(int)nameID
                      destination:(overflow_menu::Destination)destination
                       symbolName:(NSString*)symbolName
                     systemSymbol:(BOOL)systemSymbol
                  accessibilityID:(NSString*)accessibilityID
                          handler:(Handler)handler {
  __weak __typeof(self) weakSelf = self;

  NSString* name = l10n_util::GetNSString(nameID);

  auto handlerWithMetrics = ^{
    if (!weakSelf || weakSelf.menuHasBeenDismissed) {
      return;
    }
    overflow_menu::RecordUmaActionForDestination(
        destination, [weakSelf isCurrentWebPageNTP]);

    [weakSelf.menuOrderer recordClickForDestination:destination];

    [weakSelf logFeatureEngagementEventForClickOnDestination:destination];

    handler();
  };

  OverflowMenuDestination* result =
      [[OverflowMenuDestination alloc] initWithName:name
                                         symbolName:symbolName
                                       systemSymbol:systemSymbol
                                   monochromeSymbol:NO
                            accessibilityIdentifier:accessibilityID
                                 enterpriseDisabled:NO
                                displayNewLabelIcon:NO
                                            handler:handlerWithMetrics];

  result.destination = static_cast<NSInteger>(destination);
  if (!IsOverflowMenuNTPRefactorEnabled() || ![self isCurrentWebPageNTP]) {
    NSMutableArray<OverflowMenuLongPressItem*>* longPressItems =
        [[NSMutableArray alloc] init];

    NSString* hideItemText = [self hideItemTextForDestination:destination];
    if (hideItemText) {
      [longPressItems addObject:[[OverflowMenuLongPressItem alloc]
                                    initWithTitle:hideItemText
                                       symbolName:kHideActionSymbol
                                          handler:^{
                                            [weakSelf
                                                hideDestination:destination];
                                          }]];
    }
    [longPressItems
        addObject:[[OverflowMenuLongPressItem alloc]
                      initWithTitle:l10n_util::GetNSString(
                                        IDS_IOS_OVERFLOW_MENU_EDIT_ACTIONS)
                         symbolName:kEditActionSymbol
                            handler:^{
                              [weakSelf beginCustomization];
                            }]];
    result.longPressItems = longPressItems;
  }

  __weak __typeof(result) weakResult = result;
  result.onShownToggleCallback = ^{
    [weakSelf onShownToggledForDestination:weakResult];
  };

  return result;
}

// Creates an OverflowMenuAction with the given name to be displayed.
- (OverflowMenuAction*)
    createOverflowMenuActionWithName:(NSString*)name
                          actionType:(overflow_menu::ActionType)actionType
                          symbolName:(NSString*)symbolName
                        systemSymbol:(BOOL)systemSymbol
                    monochromeSymbol:(BOOL)monochromeSymbol
                     accessibilityID:(NSString*)accessibilityID
                        hideItemText:(NSString*)hideItemText
                             handler:(Handler)handler {
  Handler newHandler =
      [self fullOverflowMenuActionHandlerForActionType:actionType
                                               handler:handler];

  OverflowMenuAction* action =
      [[OverflowMenuAction alloc] initWithName:name
                                    symbolName:symbolName
                                  systemSymbol:systemSymbol
                              monochromeSymbol:monochromeSymbol
                       accessibilityIdentifier:accessibilityID
                            enterpriseDisabled:NO
                           displayNewLabelIcon:NO
                                       handler:newHandler];
  action.actionType = static_cast<NSInteger>(actionType);

  if (!IsOverflowMenuNTPRefactorEnabled() || ![self isCurrentWebPageNTP]) {
    ActionRanking reorderableActions = [self basePageActions];
    // If this action is not reorderable, then don't add any longpress items.
    bool actionIsReorderable =
        std::find(reorderableActions.begin(), reorderableActions.end(),
                  actionType) != reorderableActions.end();
    if (actionIsReorderable) {
      action.longPressItems =
          [self actionLongPressItemsForActionType:actionType
                                     hideItemText:hideItemText];
    }
  }
  return action;
}

// Creates an OverflowMenuAction with the given nameID as a localized string ID
// to be displayed.
- (OverflowMenuAction*)
    createOverflowMenuActionWithNameID:(int)nameID
                            actionType:(overflow_menu::ActionType)actionType
                            symbolName:(NSString*)symbolName
                          systemSymbol:(BOOL)systemSymbol
                      monochromeSymbol:(BOOL)monochromeSymbol
                       accessibilityID:(NSString*)accessibilityID
                          hideItemText:(NSString*)hideItemText
                               handler:(Handler)handler {
  NSString* name = l10n_util::GetNSString(nameID);

  return [self createOverflowMenuActionWithName:name
                                     actionType:actionType
                                     symbolName:symbolName
                                   systemSymbol:systemSymbol
                               monochromeSymbol:monochromeSymbol
                                accessibilityID:accessibilityID
                                   hideItemText:hideItemText
                                        handler:handler];
}

// Adds any necessary additions to the handler for any specific action.
- (Handler)fullOverflowMenuActionHandlerForActionType:
               (overflow_menu::ActionType)actionType
                                              handler:(Handler)handler {
  __weak __typeof(self) weakSelf = self;
  return ^{
    if (!weakSelf || weakSelf.menuHasBeenDismissed) {
      return;
    }
    // Ensures that the floaty doesn't show when another view controller is
    // presented as a result of an overflow item being tapped.
    [weakSelf.geminiHandler
        hideFloatyIfInvokedAnimated:NO
                         fromSource:gemini::FloatyUpdateSource::ViewTransition];
    [weakSelf logFeatureEngagementEventForClickOnAction:actionType];
    handler();
  };
}

// Returns the LongPress items for the given action and hide item text. Can
// be used if actions need to update their name after action creation, as
// the hide item text should correspond to the name.
- (NSArray<OverflowMenuLongPressItem*>*)
    actionLongPressItemsForActionType:(overflow_menu::ActionType)actionType
                         hideItemText:(NSString*)hideItemText {
  __weak __typeof(self) weakSelf = self;
  NSMutableArray<OverflowMenuLongPressItem*>* longPressItems =
      [[NSMutableArray alloc] init];
  if (hideItemText) {
    [longPressItems addObject:[[OverflowMenuLongPressItem alloc]
                                  initWithTitle:hideItemText
                                     symbolName:kHideActionSymbol
                                        handler:^{
                                          [weakSelf hideActionType:actionType];
                                        }]];
  }
  [longPressItems
      addObject:[[OverflowMenuLongPressItem alloc]
                    initWithTitle:l10n_util::GetNSString(
                                      IDS_IOS_OVERFLOW_MENU_EDIT_ACTIONS)
                       symbolName:kEditActionSymbol
                          handler:^{
                            [weakSelf
                                beginCustomizationFromActionType:actionType];
                          }]];
  return [longPressItems copy];
}

#pragma mark - Private

// Returns whether the default browser promo of `type` should be shown in this
// menu. The first promo type that passes
// `ShouldShowDefaultBrowserPromoOverflowMenu()` is latched for the menu's
// lifetime, so the promo stays stable across model updates, other promo types
// are not shown alongside it, and the shared promo refcount is only incremented
// once per menu.
- (BOOL)shouldShowDefaultBrowserPromoOfType:
    (DefaultBrowserPromoOverflowMenuType)type {
  if (!_shownDefaultBrowserPromoType) {
    if (!ShouldShowDefaultBrowserPromoOverflowMenu(type,
                                                   self.engagementTracker)) {
      return NO;
    }
    _shownDefaultBrowserPromoType = type;
  }
  return *_shownDefaultBrowserPromoType == type;
}

// Creates an OverflowMenuDestination for the Spotlight debugger.
- (OverflowMenuDestination*)destinationForSpotlightDebugger:(Handler)handler {
  OverflowMenuDestination* result =
      [[OverflowMenuDestination alloc] initWithName:@"Spotlight Debugger"
                                         symbolName:kSettingsSymbol
                                       systemSymbol:YES
                                   monochromeSymbol:NO
                            accessibilityIdentifier:@"Spotlight Debugger"
                                 enterpriseDisabled:NO
                                displayNewLabelIcon:NO
                                            handler:handler];
  result.destination =
      static_cast<NSInteger>(overflow_menu::Destination::SpotlightDebugger);
  return result;
}

- (DestinationRanking)baseDestinations {
  std::vector<overflow_menu::Destination> destinations = {
      overflow_menu::Destination::Bookmarks,
      overflow_menu::Destination::History,
      overflow_menu::Destination::ReadingList,
      overflow_menu::Destination::Passwords,
      overflow_menu::Destination::Downloads,
      overflow_menu::Destination::RecentTabs,
      overflow_menu::Destination::SiteInfo,
      overflow_menu::Destination::Settings,
      overflow_menu::Destination::PriceNotifications,
      overflow_menu::Destination::WhatsNew,
  };

  if (IsLevelUpEnabled()) {
    destinations.push_back(overflow_menu::Destination::LevelUp);
  }

  if ([self shouldShowDefaultBrowserPromoOfType:
                DefaultBrowserPromoOverflowMenuType::kDestination]) {
    destinations.push_back(overflow_menu::Destination::DefaultBrowser);
  }

  destinations.push_back(overflow_menu::Destination::Cobalt);

  return destinations;
}

// Helper for `-actionForActionType:`. Returns the overflow menu action for the
// given `actionType`.
- (OverflowMenuAction*)baseActionForActionType:
    (overflow_menu::ActionType)actionType {
  switch (actionType) {
    case overflow_menu::ActionType::Reload:
      return ([self isPageLoading]) ? self.stopLoadAction : self.reloadAction;
    case overflow_menu::ActionType::NewTab:
      return self.openTabAction;
    case overflow_menu::ActionType::NewIncognitoTab:
      return self.openIncognitoTabAction;
    case overflow_menu::ActionType::NewWindow:
      return self.openNewWindowAction;
    case overflow_menu::ActionType::Bookmark: {
      BOOL pageIsBookmarked =
          self.webState && self.bookmarkModel &&
          self.bookmarkModel->IsBookmarked(self.webState->GetVisibleURL());
      return (pageIsBookmarked) ? self.editBookmarkAction
                                : self.addBookmarkAction;
    }
    case overflow_menu::ActionType::ReadingList:
      return self.readLaterAction;
    case overflow_menu::ActionType::ClearBrowsingData:
      // Showing the Clear Browsing Data Action would be confusing in incognito.
      return (self.incognito) ? nil : self.clearBrowsingDataAction;
    case overflow_menu::ActionType::Translate:
      return self.translateAction;
    case overflow_menu::ActionType::DesktopSite:
      return ([self userAgentType] != web::UserAgentType::DESKTOP)
                 ? self.requestDesktopAction
                 : self.requestMobileAction;
    case overflow_menu::ActionType::FindInPage:
      return self.findInPageAction;
    case overflow_menu::ActionType::TextZoom:
      return self.textZoomAction;
    case overflow_menu::ActionType::ReportAnIssue:
      return self.reportIssueAction;
    case overflow_menu::ActionType::Help:
      return self.helpAction;
    case overflow_menu::ActionType::ShareChrome:
      return self.shareChromeAction;
    case overflow_menu::ActionType::DefaultBrowser:
      return self.defaultBrowserAction;
    case overflow_menu::ActionType::EditActions:
      return self.editActionsAction;
    case overflow_menu::ActionType::LensOverlay:
      return self.lensOverlayAction;
    case overflow_menu::ActionType::AIPrototype:
      return self.AIPrototypeAction;
    case overflow_menu::ActionType::SetTabReminder:
      return (self.incognito || !send_tab_to_self::AreIOSTabRemindersEnabled())
                 ? nil
                 : self.setTabReminderAction;
    case overflow_menu::ActionType::ReaderMode:
      return self.readerModeAction;
    case overflow_menu::ActionType::AskBWG:
      return self.askBWGAction;
    case overflow_menu::ActionType::Identity:
      return self.identityAction;
    case overflow_menu::ActionType::CustomizeHomePage:
      CHECK(IsOverflowMenuHomeCustomizationEntrypointEnabled());
      return self.customizeHomepageAction;
  }
}

// Returns YES if the Overflow Menu should indicate an identity error.
- (BOOL)shouldIndicateIdentityError {
  if (!self.syncService) {
    return NO;
  }

  return GetAccountErrorUIInfo(self.syncService) != nil;
}

// LINT.IfChange(IsTrustedVaultKeyRequiredForPreferredDataTypes)
// Returns YES if the Overflow Menu should indicate a missing Trusted Vault key
// error. This code should be in sync with the code that decides whether the
// Trusted Vault promo widget should be displayed in the Password Manager
// settings UI.
- (BOOL)shouldIndicateMissingTrustedVaultKeyForPasswordsError {
  if (!self.syncService) {
    return NO;
  }

  return self.syncService->GetUserSettings()
      ->IsTrustedVaultKeyRequiredForPreferredDataTypes();
}
// LINT.ThenChange(/ios/chrome/browser/settings/ui_bundled/password/passwords_mediator.mm:IsTrustedVaultKeyRequiredForPreferredDataTypes)

// Updates the model to match the current page state.
- (void)updateModel {
  if (!_modelInitialized) {
    return;
  }
  // First update the items' states, and then update all the orders.
  [self updateModelItemsState];
  [self updateModelOrdering];
}

// Updates the state of the individual model items (actions, destinations,
// group footers).
- (void)updateModelItemsState {
  // If the model hasn't been created, there's no need to update.
  if (!self.model) {
    return;
  }

  bool hasMachineLevelPolicies =
      _browserPolicyConnector &&
      _browserPolicyConnector->HasMachineLevelPolicies();
  bool canFetchUserPolicies =
      _authenticationService && _profilePrefs &&
      CanFetchUserPolicy(_authenticationService, _profilePrefs);
  // Set footer (on last section), if any.
  web::BrowserState* browserState =
      self.webState ? self.webState->GetBrowserState() : nullptr;
  ProfileIOS* profile = ProfileIOS::FromBrowserState(browserState);
  __weak __typeof(self) weakSelf = self;
  if (hasMachineLevelPolicies || canFetchUserPolicies) {
    // Set the Enterprise footer if there are machine level or user level
    // (aka ProfileIOS level) policies.
    self.helpActionsGroup.footer = CreateOverflowMenuManagedFooter(
        IDS_IOS_TOOLS_MENU_ENTERPRISE_MANAGED,
        IDS_IOS_TOOLS_MENU_ENTERPRISE_LEARN_MORE, kTextMenuEnterpriseInfo,
        @"overflow_menu_footer_managed", ^{
          [weakSelf enterpriseLearnMore];
        });
  } else if (profile && supervised_user::IsSubjectToParentalControls(profile)) {
    self.helpActionsGroup.footer = CreateOverflowMenuManagedFooter(
        IDS_IOS_TOOLS_MENU_PARENT_MANAGED, IDS_IOS_TOOLS_MENU_PARENT_LEARN_MORE,
        kTextMenuFamilyLinkInfo, @"overflow_menu_footer_family_link", ^{
          [weakSelf parentLearnMore];
        });
  } else {
    self.helpActionsGroup.footer = nil;
  }

  // The "Add to Reading List" functionality requires JavaScript execution,
  // which is paused while overlays are displayed over the web content area.
  self.readLaterAction.enabled =
      !self.webContentAreaShowingOverlay && [self isCurrentURLWebURL];

  BOOL bookmarkEnabled =
      [self isCurrentURLWebURL] && [self isEditBookmarksEnabled];
  self.addBookmarkAction.enabled = bookmarkEnabled;
  self.editBookmarkAction.enabled = bookmarkEnabled;
  self.translateAction.enabled = [self isTranslateEnabled];
  self.findInPageAction.enabled = [self isFindInPageEnabled];
  self.textZoomAction.enabled = [self isTextZoomEnabled];
  // Default to enabled when `navigationAgent` is unset (e.g., in tests that
  // do not configure a `WebNavigationBrowserAgent`).
  WebNavigationBrowserAgent* navigationAgent = self.navigationAgent;
  web::WebState* webState = self.webState;
  self.reloadAction.enabled =
      !navigationAgent || navigationAgent->CanReload(webState);
  self.stopLoadAction.enabled =
      !navigationAgent || navigationAgent->CanStopLoading(webState);
  self.requestDesktopAction.enabled =
      [self userAgentType] == web::UserAgentType::MOBILE;
  self.requestMobileAction.enabled =
      [self userAgentType] == web::UserAgentType::DESKTOP;

  // Enable/disable items based on enterprise policies.
  self.openTabAction.enterpriseDisabled =
      IsIncognitoModeForced(self.profilePrefs);
  self.openIncognitoTabAction.enterpriseDisabled =
      IsIncognitoModeDisabled(self.profilePrefs);

  if (IsLensOverlayAllowedByPolicy(_profilePrefs)) {
    self.lensOverlayAction.enabled = [self isLensOverlayEnabled];
  }

  self.readerModeAction.enabled = [self isReaderModeEnabled];

  self.askBWGAction.enabled = [self isGeminiAvailable];

}

// Updates the order of the items in each section or group.
- (void)updateModelOrdering {
  // If the model hasn't been created, there's no need to update.
  if (!self.model) {
    return;
  }

  [self.menuOrderer updateDestinations];

  NSMutableArray<OverflowMenuAction*>* appActions =
      [[NSMutableArray alloc] init];

  BOOL showReloadStopAction;
  if (IsChromeNextIaEnabled()) {
    showReloadStopAction = !CanShowTabStrip(self.baseViewController);
  } else {
    // The reload/stop action is only shown when the reload button is not in the
    // toolbar. The reload button is shown in the toolbar when the toolbar is
    // not split.
    showReloadStopAction = IsSplitToolbarMode(self.baseViewController);
  }
  if (showReloadStopAction) {
    OverflowMenuAction* reloadStopAction =
        ([self isPageLoading]) ? self.stopLoadAction : self.reloadAction;
    [appActions addObject:reloadStopAction];
  }

  [appActions
      addObjectsFromArray:@[ self.openTabAction, self.openIncognitoTabAction ]];

  if (self.sceneState.multipleScenesAvailable) {
    [appActions addObject:self.openNewWindowAction];
  }

  self.appActionsGroup.actions = appActions;

  [self.menuOrderer updatePageActions];

  NSMutableArray<OverflowMenuAction*>* helpActions =
      [[NSMutableArray alloc] init];

  if (ios::provider::IsUserFeedbackSupported() && [self canSubmitFeedback]) {
    [helpActions addObject:self.reportIssueAction];
  }

  [helpActions addObject:self.helpAction];
  [helpActions addObject:self.shareChromeAction];

  if ([self shouldShowDefaultBrowserPromoOfType:
                DefaultBrowserPromoOverflowMenuType::kShortcuts]) {
    [helpActions addObject:self.defaultBrowserAction];
  }

  self.helpActionsGroup.actions = helpActions;

  NSMutableArray<OverflowMenuActionGroup*>* actionGroups =
      [[NSMutableArray alloc] init];

  if (self.authenticationService && !self.incognito) {
    NSMutableArray<OverflowMenuAction*>* identityActions =
        [NSMutableArray array];
    if (self.authenticationService->SigninEnabled() &&
        self.authenticationService->GetPrimaryIdentity()) {
      [self updateIdentityAction];
      [identityActions addObject:self.identityAction];
    }
    self.identityActionsGroup.actions = identityActions;

    if (identityActions.count > 0) {
      [actionGroups addObject:self.identityActionsGroup];
    }
  }

  if (IsOverflowMenuHomeCustomizationEntrypointEnabled()) {
    [actionGroups addObject:self.customizationActionsGroup];
  }

  [actionGroups addObjectsFromArray:@[
    self.appActionsGroup, self.pageActionsGroup, self.editActionsGroup,
    self.helpActionsGroup
  ]];

  self.model.actionGroups = actionGroups;
}

// Sets the colors or thumbnail image for a preview of the current NTP
// background to be shown in the action to show the home customization menu.
- (void)configureThemePreviewForCustomizeHomepageAction {
  CHECK(IsOverflowMenuHomeCustomizationEntrypointEnabled());
  CHECK(!self.incognito);
  if (!self.backgroundCustomizationService) {
    // Do not show a preview for the current background.
    _customizeHomepageAction.previewImage = nil;
    return;
  }

  std::optional<HomeCustomBackground> customBackground =
      self.backgroundCustomizationService->GetCurrentCustomBackground();

  if (customBackground.has_value()) {
    // Custom background image.
    const HomeUserUploadedBackground* userUploadedBackground =
        std::get_if<HomeUserUploadedBackground>(&customBackground.value());
    const sync_pb::NtpCustomBackground* presetImageBackground =
        std::get_if<sync_pb::NtpCustomBackground>(&customBackground.value());

    __weak OverflowMenuAction* customizeHomepageAction =
        _customizeHomepageAction;

    if (userUploadedBackground && self.userUploadedImageManager) {
      // User-uploaded background active.
      GetUserUploadedNTPBackgroundPreview(
          userUploadedBackground, self.userUploadedImageManager,
          base::BindOnce(^(UIImage* image) {
            customizeHomepageAction.previewImage = image;
          }));
    } else if (presetImageBackground && self.imageFetcher) {
      // Preset background active.
      GetPresetNTPBackgroundPreview(presetImageBackground, self.imageFetcher,
                                    base::BindOnce(^(UIImage* image) {
                                      customizeHomepageAction.previewImage =
                                          image;
                                    }));
    } else {
      _customizeHomepageAction.previewImage = nil;
    }
    return;
  }

  // Preview image for a color palette.
  std::optional<sync_pb::UserColorTheme> colorTheme =
      self.backgroundCustomizationService->GetCurrentColorTheme();
  UITraitCollection* traitCollection = self.baseViewController.traitCollection;

  /// TODO(crbug.com/534705391): Investigate getting color palette previews from
  /// home customization instead of drawing them in this mediator.
  if (colorTheme.has_value()) {
    // Custom color theme.
    UIColor* seedColor = skia::UIColorFromSkColor(colorTheme->color());
    ui::ColorProviderKey::SchemeVariant schemeVariant =
        ProtoEnumToSchemeVariant(colorTheme->browser_color_variant());
    NewTabPageColorPalette* customColorPalette =
        CreateColorPaletteFromSeedColor(seedColor, schemeVariant);
    _customizeHomepageAction.previewImage = CreatePreviewImageForColorPalette(
        customColorPalette, kPreviewImageSize, traitCollection);
  } else {
    // Default (un-themed).
    _customizeHomepageAction.previewImage = CreatePreviewImageForColorPalette(
        DefaultNTPColorPalette(), kPreviewImageSize, traitCollection);
  }
}

#pragma mark - AuthenticationServiceObserving

- (void)onServiceStatusChanged {
  [self updateModel];
}

#pragma mark - Private

// Returns the center of the tools menu button in window coordinates.
- (CGPoint)toolsMenuButtonCenter {
  UIView* toolsMenu =
      [self.layoutGuideCenter referencedViewUnderName:kToolsMenuGuide];
  if (!toolsMenu) {
    return CGPointZero;
  }
  return [toolsMenu.superview convertPoint:toolsMenu.center toView:nil];
}

- (void)updateIdentityAction {
  if (self.incognito || !self.identityAction || !self.authenticationService ||
      !self.authenticationService->SigninEnabled() ||
      !self.authenticationService->HasPrimaryIdentity()) {
    return;
  }
  id<SystemIdentity> primaryIdentity =
      self.authenticationService->GetPrimaryIdentity();
  self.identityAction.name = primaryIdentity.userFullName;
  self.identityAction.subtitle = primaryIdentity.userEmail;
  self.identityAction.symbolName = nil;
  if (self.identityAvatarProvider) {
    self.identityAction.image = self.identityAvatarProvider->GetIdentityAvatar(
        primaryIdentity, IdentityAvatarSize::Regular);
  }
  BOOL showsAITierRing =
      ![self shouldIndicateIdentityError] &&
      self.subscriptionEligibilityService &&
      IsAiSubscriptionAvatarRingFollowupIOSEnabled() &&
      subscription_eligibility::GetAiSubscriptionTierDisplayInfo(
          self.subscriptionEligibilityService->GetAiSubscriptionTier())
          .show_decoration;
  self.identityAction.showsAITierRing = showsAITierRing;
  if (showsAITierRing) {
    self.identityAction.customAccessibilityLabel =
        primaryIdentity.userFullName.length
            ? l10n_util::GetNSStringF(
                  IDS_IOS_ACCOUNT_TABLE_VIEW_ITEM_WITH_NAME_AND_EMAIL_GOOGLE_MEMBERSHIP,
                  base::SysNSStringToUTF16(primaryIdentity.userFullName),
                  base::SysNSStringToUTF16(primaryIdentity.userEmail))
            : l10n_util::GetNSStringF(
                  IDS_IOS_ACCOUNT_TABLE_VIEW_ITEM_WITH_EMAIL_GOOGLE_MEMBERSHIP,
                  base::SysNSStringToUTF16(primaryIdentity.userEmail));
  } else {
    self.identityAction.customAccessibilityLabel = nil;
  }
}

// Returns whether the page can be manually translated. If `forceMenuLogging` is
// true the translate client will log this result.
- (BOOL)canManuallyTranslate:(BOOL)forceMenuLogging {
  if (!self.webState) {
    return NO;
  }

  auto* translate_client =
      ChromeIOSTranslateClient::FromWebState(self.webState);
  if (!translate_client) {
    return NO;
  }

  translate::TranslateManager* translate_manager =
      translate_client->GetTranslateManager();
  DCHECK(translate_manager);
  return translate_manager->CanManuallyTranslate(forceMenuLogging);
}

// Returns whether translate is enabled on the current page.
- (BOOL)isTranslateEnabled {
  return [self canManuallyTranslate:NO] && ![self isLensOverlayVisible];
}

// Returns whether lens overlay is enabled on the current page.
- (BOOL)isLensOverlayAvailable {
  return IsLensOverlayEntrypointAvailable(
      LensOverlayEntrypoint::kOverflowMenu, _profilePrefs,
      self.templateURLService, self.webState,
      self.baseViewController.traitCollection);
}

// Returns whether lens overlay is enabled on the current page.
- (BOOL)isLensOverlayEnabled {
  return !IsLensOverlayVisible(self.webState);
}

// Returns whether Lens Overlay is currently being displayed.
- (BOOL)isLensOverlayVisible {
  return IsLensOverlayVisible(self.webState);
}

// Determines whether or not translate is available on the page and logs the
// result. This method should only be called once per popup menu shown.
- (void)logTranslateAvailability {
  [self canManuallyTranslate:YES];
}

// Whether find in page is enabled.
- (BOOL)isFindInPageEnabled {
  if (!self.webState) {
    return NO;
  }

  FindTabHelper* helper = FindTabHelper::FromWebState(self.webState);
  return (helper && helper->CurrentPageSupportsFindInPage() &&
          !helper->IsFindUIActive());
}

// Whether Reader mode is enabled.
- (BOOL)isReaderModeEnabled {
  if (!self.webState) {
    return NO;
  }

  ReaderModeTabHelper* helper =
      ReaderModeTabHelper::FromWebState(self.webState);
  if (!helper || helper->CurrentPageDistillationAlreadyFailed()) {
    return NO;
  }

  return helper->CurrentPageIsEligibleForReaderMode();
}

// Whether Reader mode is active.
- (BOOL)isReaderModeActive {
  return IsReaderModeActiveInWebState(self.webState);
}

// Whether or not text zoom is enabled for this page.
- (BOOL)isTextZoomEnabled {
  if (self.webContentAreaShowingOverlay) {
    return NO;
  }

  if (!self.webState) {
    return NO;
  }

  if (IsOverflowMenuNTPRefactorEnabled() && [self isCurrentWebPageNTP]) {
    return NO;
  }

  FontSizeTabHelper* helper = FontSizeTabHelper::FromWebState(self.webState);
  if (!helper || helper->IsTextZoomUIActive()) {
    return NO;
  }
  return helper->CurrentPageSupportsTextZoom() || [self isReaderModeActive];
}

// Returns YES if user is allowed to edit any bookmarks.
- (BOOL)isEditBookmarksEnabled {
  return self.profilePrefs->GetBoolean(bookmarks::prefs::kEditBookmarksEnabled);
}

// Whether the page is currently loading.
- (BOOL)isPageLoading {
  return (self.webState) ? self.webState->IsLoading() : NO;
}

// Whether the current page is a web page.
- (BOOL)isCurrentURLWebURL {
  if (!self.webState) {
    return NO;
  }

  const GURL& URL = self.webState->GetLastCommittedURL();
  return URL.is_valid() && !web::GetWebClient()->IsAppSpecificURL(URL);
}

// Whether the current web page is the NTP.
- (BOOL)isCurrentWebPageNTP {
  if (!self.webState) {
    return NO;
  }
  web::NavigationItem* navItem =
      self.webState->GetNavigationManager()->GetVisibleItem();
  if (!navItem) {
    return NO;
  }
  const GURL& URL = navItem->GetURL();

  return URL.spec() == kChromeUIAboutNewTabURL ||
         URL.spec() == kChromeUINewTabURL;
}

// Whether the current web page has available site info. Page Info describes
// the committed page, so it is not offered before the first commit.
- (BOOL)currentWebPageSupportsSiteInfo {
  if (!self.webState) {
    return NO;
  }
  web::NavigationItem* navItem =
      self.webState->GetNavigationManager()->GetLastCommittedItem();
  if (!navItem) {
    return NO;
  }
  // Do not show site info for NTP. Check the committed item, as the visible
  // item may be a pending navigation away from the NTP.
  if (IsUrlNtp(navItem->GetURL())) {
    return NO;
  }

  if (self.contentBlocked) {
    return NO;
  }

  return navItem->GetVirtualURL().is_valid();
}

// Returns the UserAgentType currently in use.
- (web::UserAgentType)userAgentType {
  if (!self.webState) {
    return web::UserAgentType::NONE;
  }
  web::NavigationItem* visibleItem =
      self.webState->GetNavigationManager()->GetVisibleItem();
  if (!visibleItem) {
    return web::UserAgentType::NONE;
  }

  return visibleItem->GetUserAgentType();
}

- (void)dismissMenuWithCompletion:(ProceduralBlock)completion {
  self.menuHasBeenDismissed = YES;
  [self.popupMenuHandler dismissPopupMenuAnimated:YES completion:completion];
}

- (void)dismissMenu {
  [self dismissMenuWithCompletion:nil];
}

// Possibly logs a feature engagement tracker event when the user clicks on a
// destination.
- (void)logFeatureEngagementEventForClickOnDestination:
    (overflow_menu::Destination)destination {
  if (DestinationWasInitiallyVisible(
          destination, self.model.destinations,
          self.menuOrderer.visibleDestinationsCount)) {
    return;
  }

  if (self.engagementTracker) {
    self.engagementTracker->NotifyEvent(
        feature_engagement::events::kIOSOverflowMenuOffscreenItemUsed);
  }
}

// Possibly logs a feature engagement tracker event when the user clicks on an
// action.
- (void)logFeatureEngagementEventForClickOnAction:
    (overflow_menu::ActionType)action {
  if (ActionWasInitiallyVisible(action, self.pageActionsGroup.actions,
                                kDefaultVisiblePageActionCount)) {
    return;
  }

  if (self.engagementTracker) {
    self.engagementTracker->NotifyEvent(
        feature_engagement::events::kIOSOverflowMenuOffscreenItemUsed);
  }
}

// Returns whether the Ask Gemini feature is currently available for the web
// state.
- (BOOL)isGeminiAvailable {
  if (!_webState) {
    return NO;
  }

  if (IsOverflowMenuNTPRefactorEnabled() && [self isCurrentWebPageNTP]) {
    return NO;
  }

  ProfileIOS* profile =
      ProfileIOS::FromBrowserState(_webState->GetBrowserState());
  return gemini::IsGeminiAvailable(gemini::EntryPoint::OverflowMenu, profile,
                                   _webState)
      .enabled;
}

// Subscribes to actor control state changes on `self.webState` so the reload
// and stop menu actions stay in sync while the menu is open.
- (void)updateWebStateControlObservation {
  __weak __typeof(self) weakSelf = self;
  _webStateControlSubscription =
      ActorTabHelper::ObserveControlState(self.webState, base::BindRepeating(^{
                                            [weakSelf updateModel];
                                          }));
}

#pragma mark - CRWWebStateObserver

- (void)webState:(web::WebState*)webState didLoadPageWithSuccess:(BOOL)success {
  DCHECK_EQ(_webState, webState);
  [self updateModel];
}

- (void)webState:(web::WebState*)webState
    didStartNavigation:(web::NavigationContext*)navigation {
  DCHECK_EQ(_webState, webState);
  [self updateModel];
}

- (void)webState:(web::WebState*)webState
    didFinishNavigation:(web::NavigationContext*)navigation {
  DCHECK_EQ(_webState, webState);
  [self updateModel];
}

- (void)webStateDidStartLoading:(web::WebState*)webState {
  DCHECK_EQ(_webState, webState);
  [self updateModel];
}

- (void)webStateDidStopLoading:(web::WebState*)webState {
  DCHECK_EQ(_webState, webState);
  [self updateModel];
}

- (void)webStateDidChangeBackForwardState:(web::WebState*)webState {
  DCHECK_EQ(_webState, webState);
  [self updateModel];
}

- (void)webStateDidChangeVisibleSecurityState:(web::WebState*)webState {
  DCHECK_EQ(_webState, webState);
  [self updateModel];
}

- (void)webStateRealized:(web::WebState*)webState {
  CHECK_EQ(self.webState, webState);
  [self updateWebStateControlObservation];
  [self updateModel];
}

- (void)webStateDestroyed:(web::WebState*)webState {
  DCHECK_EQ(_webState, webState);
  self.webState = nullptr;
}

#pragma mark - WebStateListObserving

- (void)didChangeWebStateList:(WebStateList*)webStateList
                       change:(const WebStateListChange&)change
                       status:(const WebStateListStatus&)status {
  if (!status.active_web_state_change()) {
    return;
  }
  self.webState = status.new_active_web_state;
}

#pragma mark - BookmarkModelBridgeObserver

// If an added or removed bookmark is the same as the current url, update the
// toolbar so the star highlight is kept in sync.
- (void)didChangeChildrenForNode:(const bookmarks::BookmarkNode*)bookmarkNode {
  if (self.bookmarkModel->IsDoingExtensiveChanges()) {
    return;
  }
  [self updateModel];
}

// If all bookmarks are removed, update the toolbar so the star highlight is
// kept in sync.
- (void)bookmarkModelRemovedAllNodes {
  [self updateModel];
}

// In case we are on a bookmarked page before the model is loaded.
- (void)bookmarkModelLoaded {
  [self updateModel];
}

- (void)didChangeNode:(const bookmarks::BookmarkNode*)bookmarkNode {
  if (self.bookmarkModel->IsDoingExtensiveChanges()) {
    return;
  }
  [self updateModel];
}
- (void)didMoveNode:(const bookmarks::BookmarkNode*)bookmarkNode
         fromParent:(const bookmarks::BookmarkNode*)oldParent
           toParent:(const bookmarks::BookmarkNode*)newParent {
  // No-op -- required by BookmarkModelBridgeObserver but not used.
}
- (void)didDeleteNode:(const bookmarks::BookmarkNode*)node
           fromFolder:(const bookmarks::BookmarkNode*)folder {
  [self updateModel];
}

- (void)extensiveBookmarkChangesEnded {
  [self updateModel];
}

#pragma mark - ReadingListModelBridgeObserver

- (void)readingListModelLoaded:(const ReadingListModel*)model {
  [self updateModel];
}

- (void)readingListModelDidApplyChanges:(const ReadingListModel*)model {
  [self updateModel];
}

#pragma mark - SearchEngineObserving

- (void)searchEngineChanged {
  [self updateModel];
}

- (void)templateURLServiceShuttingDown:(TemplateURLService*)urlService {
  _templateURLService = nullptr;
}

#pragma mark - BrowserContentConsumer

- (void)setContentBlocked:(BOOL)contentBlocked {
  if (_contentBlocked == contentBlocked) {
    return;
  }
  _contentBlocked = contentBlocked;
  [self updateModel];
}

#pragma mark - PrefObserverDelegate

- (void)onPreferenceChanged:(const std::string&)preferenceName {
  if (preferenceName == bookmarks::prefs::kEditBookmarksEnabled) {
    [self updateModel];
  }
}

#pragma mark - IOSLanguageDetectionTabHelperObserving

- (void)iOSLanguageDetectionTabHelper:
            (language::IOSLanguageDetectionTabHelper*)tabHelper
                 didDetermineLanguage:
                     (const translate::LanguageDetectionDetails&)details {
  [self updateModel];
}

#pragma mark - OverlayPresenterObserving

- (void)overlayPresenter:(OverlayPresenter*)presenter
    willShowOverlayForRequest:(OverlayRequest*)request
          initialPresentation:(BOOL)initialPresentation {
  self.webContentAreaShowingOverlay = YES;
}

- (void)overlayPresenter:(OverlayPresenter*)presenter
    didHideOverlayForRequest:(OverlayRequest*)request {
  self.webContentAreaShowingOverlay = NO;
}

- (void)overlayPresenterDestroyed:(OverlayPresenter*)presenter {
  self.webContentAreaOverlayPresenter = nullptr;
}

#pragma mark - OverflowMenuDestinationProvider

- (OverflowMenuDestination*)destinationForDestinationType:
    (overflow_menu::Destination)destinationType {
  switch (destinationType) {
    case overflow_menu::Destination::Bookmarks:
      return self.bookmarksDestination;
    case overflow_menu::Destination::History:
      return (self.incognito) ? nil : self.historyDestination;
    case overflow_menu::Destination::ReadingList:
      // Set badges if necessary.
      if (self.engagementTracker &&
          self.engagementTracker->ShouldTriggerHelpUI(
              feature_engagement::kIPHBadgedReadingListFeature)) {
        self.readingListDestination.badge = BadgeTypePromo;
      }
      return self.readingListModel->loaded() ? self.readingListDestination
                                             : nil;
    case overflow_menu::Destination::Passwords:
      if ([self shouldIndicateMissingTrustedVaultKeyForPasswordsError]) {
        self.passwordsDestination.badge = BadgeTypeError;
      }
      return self.passwordsDestination;
    case overflow_menu::Destination::Downloads:
      return self.downloadsDestination;
    case overflow_menu::Destination::RecentTabs:
      return self.incognito ? nil : self.recentTabsDestination;
    case overflow_menu::Destination::SiteInfo:
      return ([self currentWebPageSupportsSiteInfo]) ? self.siteInfoDestination
                                                     : nil;
    case overflow_menu::Destination::Settings:
      if ([self shouldIndicateIdentityError]) {
        self.settingsDestination.badge = BadgeTypeError;
      } else if (self.hasSettingsBlueDot) {
        self.settingsDestination.badge = BadgeTypePromo;
      }
      return self.settingsDestination;
    case overflow_menu::Destination::WhatsNew:
      // Possibly set the new label badge if it was never used before.
      if (self.whatsNewDestination.badge == BadgeTypeNone &&
          !WasWhatsNewUsed() && self.engagementTracker) {
        // First check if another active menu (e.g. in another window) has an
        // active badge. If so, just set the badge here without querying the
        // FET. Only query the FET if there is no currently active badge.
        WhatsNewActiveMenusData* data = static_cast<WhatsNewActiveMenusData*>(
            self.engagementTracker->GetUserData(WhatsNewActiveMenusData::key));
        if (data) {
          self.whatsNewDestination.badge = BadgeTypeNew;
          data->activeMenus++;
        } else if (self.engagementTracker->ShouldTriggerHelpUI(
                       feature_engagement::kIPHWhatsNewUpdatedFeature)) {
          std::unique_ptr<WhatsNewActiveMenusData> new_data =
              std::make_unique<WhatsNewActiveMenusData>();
          new_data->activeMenus++;
          self.engagementTracker->SetUserData(WhatsNewActiveMenusData::key,
                                              std::move(new_data));
          self.whatsNewDestination.badge = BadgeTypeNew;
        }
      }
      return self.whatsNewDestination;
    case overflow_menu::Destination::SpotlightDebugger:
      return self.spotlightDebuggerDestination;
    case overflow_menu::Destination::Cobalt:
      if (!web::features::IsCobaltEnabled()) {
        return nil;
      }
      if (!self.browserManagementService) {
        return nil;
      }
      if (self.browserManagementService->IsManaged()) {
        return nil;
      }
      return self.cobaltDestination;
    case overflow_menu::Destination::PriceNotifications: {
      BOOL priceNotificationsActive =
          self.webState && IsPriceTrackingEnabled(ProfileIOS::FromBrowserState(
                               self.webState->GetBrowserState()));
      return (priceNotificationsActive) ? self.priceNotificationsDestination
                                        : nil;
    }
    case overflow_menu::Destination::LevelUp:
      return self.levelUpDestination;
    case overflow_menu::Destination::DefaultBrowser:
      if ([self shouldShowDefaultBrowserPromoOfType:
                    DefaultBrowserPromoOverflowMenuType::kDestination]) {
        return self.defaultBrowserDestination;
      }
      return nil;
  }
}

- (OverflowMenuDestination*)customizationDestinationForDestinationType:
    (overflow_menu::Destination)destinationType {
  switch (destinationType) {
    case overflow_menu::Destination::Bookmarks:
      return [self newBookmarksDestination];
    case overflow_menu::Destination::History:
      return [self newHistoryDestination];
    case overflow_menu::Destination::ReadingList:
      return [self newReadingListDestination];
    case overflow_menu::Destination::Passwords:
      return [self newPasswordsDestination];
    case overflow_menu::Destination::Downloads:
      return [self newDownloadsDestination];
    case overflow_menu::Destination::RecentTabs:
      return [self newRecentTabsDestination];
    case overflow_menu::Destination::SiteInfo:
      return [self newSiteInfoDestination];
    case overflow_menu::Destination::Settings:
      return [self newSettingsDestination];
    case overflow_menu::Destination::WhatsNew:
      return [self newWhatsNewDestination];
    case overflow_menu::Destination::SpotlightDebugger:
      return [self newSpotlightDebuggerDestination];
    case overflow_menu::Destination::Cobalt:
      return [self newCobaltDestination];
    case overflow_menu::Destination::PriceNotifications:
      return [self newPriceNotificationsDestination];
    case overflow_menu::Destination::LevelUp:
      return [self newLevelUpDestination];
    case overflow_menu::Destination::DefaultBrowser:
      return [self newDefaultBrowserDestination];
  }
}

- (void)destinationCustomizationCompleted {
  if (self.engagementTracker &&
      self.settingsDestination.badge == BadgeTypePromo) {
    self.engagementTracker->NotifyEvent(
        feature_engagement::events::kBlueDotOverflowMenuCustomized);
    [self.popupMenuHandler updateToolsMenuBlueDotVisibility];
  }
}

#pragma mark - OverflowMenuActionProvider

- (ActionRanking)basePageActions {
  ActionRanking actions;

  if (send_tab_to_self::AreIOSTabRemindersEnabled() && !self.incognito) {
    actions.push_back(overflow_menu::ActionType::SetTabReminder);
  }

  actions.push_back(overflow_menu::ActionType::Bookmark);
  actions.push_back(overflow_menu::ActionType::ReadingList);
  actions.push_back(overflow_menu::ActionType::ClearBrowsingData);
  actions.push_back(overflow_menu::ActionType::Translate);
  actions.push_back(overflow_menu::ActionType::DesktopSite);
  actions.push_back(overflow_menu::ActionType::FindInPage);
  actions.push_back(overflow_menu::ActionType::TextZoom);

  if ([self isLensOverlayAvailable]) {
    actions.push_back(overflow_menu::ActionType::LensOverlay);
  }

  if (experimental_flags::EnableAIPrototypingMenu()) {
    actions.push_back(overflow_menu::ActionType::AIPrototype);
  }

  if ([self isGeminiAvailable]) {
    actions.push_back(overflow_menu::ActionType::AskBWG);
  }

  actions.push_back(overflow_menu::ActionType::ReaderMode);
  return actions;
}

- (OverflowMenuAction*)actionForActionType:
    (overflow_menu::ActionType)actionType {
  OverflowMenuAction* action = [self baseActionForActionType:actionType];
  if (IsOverflowMenuNTPRefactorEnabled()) {
    if (action && !action.enabled && [self isCurrentWebPageNTP]) {
      // NTP does not support disabled actions.
      return nil;
    }
  }
  return action;
}

// Returns an action for the given `actionType` suitable for displaying in a
// customization UI. This means that it should not depend on any page state
// for things like choosing which variant of an action to show (e.g. Add to
// Bookmarks vs Edit Bookmarks) and shouldn't be enabled based on page state.
- (OverflowMenuAction*)customizationActionForActionType:
    (overflow_menu::ActionType)actionType {
  switch (actionType) {
      // These actions should not be customizable.
    case overflow_menu::ActionType::Reload:
    case overflow_menu::ActionType::NewTab:
    case overflow_menu::ActionType::NewIncognitoTab:
    case overflow_menu::ActionType::NewWindow:
    case overflow_menu::ActionType::ReportAnIssue:
    case overflow_menu::ActionType::Help:
    case overflow_menu::ActionType::ShareChrome:
    case overflow_menu::ActionType::DefaultBrowser:
    case overflow_menu::ActionType::EditActions:
    case overflow_menu::ActionType::Identity:
    case overflow_menu::ActionType::CustomizeHomePage:
      NOTREACHED();
    case overflow_menu::ActionType::Bookmark:
      return [self newAddBookmarkAction];
    case overflow_menu::ActionType::ReadingList:
      return [self newReadLaterAction];
    case overflow_menu::ActionType::ClearBrowsingData:
      return [self newClearBrowsingDataAction];
    case overflow_menu::ActionType::Translate:
      return [self newTranslateAction];
    case overflow_menu::ActionType::DesktopSite:
      return [self newRequestDesktopAction];
    case overflow_menu::ActionType::FindInPage:
      return [self newFindInPageAction];
    case overflow_menu::ActionType::TextZoom:
      return [self newTextZoomAction];
    case overflow_menu::ActionType::LensOverlay:
      return [self openLensOverlayAction];
    case overflow_menu::ActionType::AIPrototype:
      return [self openAIPrototypeAction];
    case overflow_menu::ActionType::SetTabReminder:
      return [self newSetTabReminderAction];
    case overflow_menu::ActionType::ReaderMode:
      return [self toggleReaderModeAction];
    case overflow_menu::ActionType::AskBWG:
      return [self openAskBWGAction];
  }
}

#pragma mark - Action handlers

// Dismisses the menu and reloads the current page.
- (void)reload {
  RecordAction(UserMetricsAction("MobileMenuReload"));
  if (self.tabBasedIPHBrowserAgent) {
    self.tabBasedIPHBrowserAgent->NotifyMultiGestureRefreshEvent();
  }
  // Dismissing the menu disconnects the mediator, so save anything cleaned up
  // there.
  WebNavigationBrowserAgent* navigationAgent = self.navigationAgent;
  [self dismissMenu];
  if (navigationAgent) {
    navigationAgent->Reload();
  }
}

// Dismisses the menu and stops the current page load.
- (void)stopLoading {
  RecordAction(UserMetricsAction("MobileMenuStop"));
  // Dismissing the menu disconnects the mediator, so save anything cleaned up
  // there.
  WebNavigationBrowserAgent* navigationAgent = self.navigationAgent;
  [self dismissMenu];
  if (navigationAgent) {
    navigationAgent->StopLoading();
  }
}

// Dismisses the menu and opens a new tab.
- (void)openTab {
  RecordAction(UserMetricsAction("MobileMenuNewTab"));
  RecordAction(UserMetricsAction("MobileTabNewTab"));

  [self dismissMenu];
  [self.sceneHandler
      openURLInNewTab:[OpenNewTabCommand
                          commandWithIncognito:NO
                                   originPoint:[self toolsMenuButtonCenter]]];
}

// Dismisses the menu and opens a new incognito tab.
- (void)openIncognitoTab {
  RecordAction(UserMetricsAction("MobileMenuNewIncognitoTab"));
  [self dismissMenu];
  [self.sceneHandler
      openURLInNewTab:[OpenNewTabCommand
                          commandWithIncognito:YES
                                   originPoint:[self toolsMenuButtonCenter]]];
}

// Dismisses the menu and opens a new window.
- (void)openNewWindow {
  RecordAction(UserMetricsAction("MobileMenuNewWindow"));
  [self dismissMenu];
  [self.sceneHandler
      openNewWindowWithActivity:ActivityToLoadURL(WindowActivityToolsOrigin,
                                                  GURL(kChromeUINewTabURL))];
}

// Dismisses the menu and opens the Clear Browsing Data screen.
- (void)openClearBrowsingData {
  RecordAction(UserMetricsAction("MobileMenuClearBrowsingData"));
  base::UmaHistogramEnumeration(
      browsing_data::kDeleteBrowsingDataDialogHistogram,
      browsing_data::DeleteBrowsingDataDialogAction::
          kMenuItemEntryPointSelected);

  [self dismissMenu];
  [self.quickDeleteHandler showQuickDeleteAndCanPerformRadialWipeAnimation:YES];
}

// Dismisses the menu and adds the current page as a bookmark or opens the
// bookmark edit screen if the current page is bookmarked.
- (void)addOrEditBookmark {
  RecordAction(UserMetricsAction("MobileMenuAddToOrEditBookmark"));
  // Dismissing the menu disconnects the mediator, so save anything cleaned up
  // there.
  web::WebState* currentWebState = self.webState;
  [self dismissMenu];
  if (!currentWebState) {
    return;
  }
  [self.bookmarksHandler addBookmarkForWebState:currentWebState];
}

// Dismisses the menu and adds the current page to the reading list.
- (void)addToReadingList {
  RecordAction(UserMetricsAction("MobileMenuReadLater"));

  web::WebState* webState = self.webState;
  if (!webState) {
    return;
  }

  // Fetching the canonical URL is asynchronous (and happen on a background
  // thread), so the operation can be started before the UI is dismissed.
  reading_list::AddToReadingListUsingCanonicalUrl(self.readingListBrowserAgent,
                                                  webState);

  [self dismissMenu];
}

// Dismisses the menu and starts translating the current page.
- (void)translatePage {
  base::RecordAction(UserMetricsAction("MobileMenuTranslate"));
  [self dismissMenu];
  [self.browserCoordinatorHandler showTranslate];
}

// Dismisses the menu and requests the desktop version of the current page
- (void)requestDesktopSite {
  RecordAction(UserMetricsAction("MobileMenuRequestDesktopSite"));
  // Dismissing the menu disconnects the mediator, so save anything cleaned up
  // there.
  WebNavigationBrowserAgent* navigationAgent = self.navigationAgent;
  [self dismissMenu];
  if (navigationAgent) {
    navigationAgent->RequestDesktopSite();
  }
  [self.helpHandler
      presentInProductHelpWithType:InProductHelpType::kDefaultSiteView];
}

// Dismisses the menu and requests the mobile version of the current page
- (void)requestMobileSite {
  RecordAction(UserMetricsAction("MobileMenuRequestMobileSite"));
  // Dismissing the menu disconnects the mediator, so save anything cleaned up
  // there.
  WebNavigationBrowserAgent* navigationAgent = self.navigationAgent;
  [self dismissMenu];
  if (navigationAgent) {
    navigationAgent->RequestMobileSite();
  }
}

// Dismisses the menu and opens Find In Page
- (void)openFindInPage {
  RecordAction(UserMetricsAction("MobileMenuFindInPage"));
  [self dismissMenu];
  [self.findInPageHandler openFindInPage];
}

// Dismisses the menu and opens the account menu.
- (void)showAccountMenu {
  // The tap is handled asynchronously, so the user could have signed out or
  // sign-in could have been disabled while the menu was open.
  if (!self.authenticationService ||
      !self.authenticationService->SigninEnabled() ||
      !self.authenticationService->HasPrimaryIdentity()) {
    return;
  }
  RecordAction(UserMetricsAction("MobileMenuIdentityMenu"));
  [self dismissMenu];
  [self.sceneHandler
      showAccountMenuWithAccessPoint:AccountMenuAccessPoint::kOverflowMenu];
}

// Dismisses the menu and opens Text Zoom
- (void)openTextZoom {
  RecordAction(UserMetricsAction("MobileMenuTextZoom"));
  [self dismissMenu];
  [self.textZoomHandler openTextZoom];
}

// Returns whether the user can submit feedback based on capabilities.
// TODO(crbug.com/512043635): Should always call the feedback UI once migrated
// to Aloha feedback. Aloha feedback is responsible for checking the capability.
- (BOOL)canSubmitFeedback {
  if (!IsFeedbackEntryPointsRequireCanSubmitFeedbackCapabilityEnabled()) {
    return YES;
  }
  if (!self.identityManager) {
    return YES;
  }
  CoreAccountInfo primaryAccount = self.identityManager->GetPrimaryAccountInfo(
      signin::ConsentLevel::kSignin);
  if (primaryAccount.IsEmpty()) {
    return YES;
  }
  AccountInfo accountInfo =
      self.identityManager->FindExtendedAccountInfo(primaryAccount);
  return accountInfo.GetAccountCapabilities().can_submit_feedback() !=
         signin::Tribool::kFalse;
}

// Dismisses the menu and opens the Report an Issue screen.
- (void)reportAnIssue {
  RecordAction(UserMetricsAction("MobileMenuReportAnIssue"));
  [self dismissMenu];
  [self.sceneHandler
      showReportAnIssueFromViewController:self.baseViewController
                                   sender:UserFeedbackSender::ToolsMenu];
}

// Dismisses the menu and opens the help screen.
- (void)openHelp {
  RecordAction(UserMetricsAction("MobileMenuHelp"));
  [self dismissMenu];
  [self.browserCoordinatorHandler showHelpPage];
}

// Begins the action edit flow.
- (void)beginCustomization {
  if (self.menuHasBeenDismissed) {
    return;
  }
  // Clear the new badge if it's active.
  self.editActionsAction.displayNewLabelIcon = NO;
  self.editActionsAction.highlighted = NO;
  [self.overflowMenuCustomizationHandler showMenuCustomization];
}

- (void)beginCustomizationFromActionType:(overflow_menu::ActionType)actionType {
  if (self.menuHasBeenDismissed) {
    return;
  }
  [self.overflowMenuCustomizationHandler
      showMenuCustomizationFromActionType:actionType];
}

- (void)hideDestination:(overflow_menu::Destination)destination {
  if (self.menuHasBeenDismissed) {
    return;
  }
  if (destination == overflow_menu::Destination::DefaultBrowser) {
    _defaultBrowserDestinationActionTaken = YES;
    base::UmaHistogramEnumeration(
        "IOS.DefaultBrowserPromo.OverflowMenu",
        IOSDefaultBrowserPromoOverflowMenuAction::kHidden);
    if (self.engagementTracker) {
      self.engagementTracker->NotifyEvent(
          feature_engagement::events::
              kDefaultBrowserPromoOverflowMenuDestinationUsed);
    }
  }
  DestinationCustomizationModel* destinationCustomizationModel =
      self.menuOrderer.destinationCustomizationModel;
  for (OverflowMenuDestination* menuDestination in destinationCustomizationModel
           .shownDestinations) {
    if (menuDestination.destination == static_cast<int>(destination)) {
      menuDestination.shown = NO;
    }
  }
  [self.menuOrderer commitDestinationsUpdate];
}

- (void)hideActionType:(overflow_menu::ActionType)actionType {
  if (self.menuHasBeenDismissed) {
    return;
  }
  ActionCustomizationModel* actionCustomizationModel =
      self.menuOrderer.actionCustomizationModel;
  for (OverflowMenuAction* action in actionCustomizationModel.shownActions) {
    if (action.actionType == static_cast<int>(actionType)) {
      action.shown = NO;
    }
  }
  [self.menuOrderer commitActionsUpdate];
}

// Creates and opens the lens overlay UI.
- (void)startLensOverlay {
  RecordAction(UserMetricsAction("MobileMenuLensOverlay"));
  [self dismissMenu];
  [self.lensOverlayHandler
      createAndShowLensUI:YES
               entrypoint:LensOverlayEntrypoint::kOverflowMenu
               completion:nil];
}

// Creates and opens the AIPrototype UI.
- (void)startAIPrototype {
  [self dismissMenu];
  [self.sceneHandler openAIMenu];
}

// Starts ask Gemini.
- (void)startAskGemini {
  __weak id<GeminiCommands> weakGeminiHandler = self.geminiHandler;
  __weak UIViewController* weakBaseViewController = self.baseViewController;
  [self dismissMenuWithCompletion:^{
    id<GeminiCommands> strongGeminiHandler = weakGeminiHandler;
    SEL selector =
        @selector(startGeminiEntryFlowWithStartupState:baseViewController:
                  showSnackbarOnCompletion:completion:);
    if (![strongGeminiHandler respondsToSelector:selector]) {
      return;
    }
    [strongGeminiHandler
        startGeminiEntryFlowWithStartupState:
            [[GeminiStartupState alloc]
                initWithEntryPoint:gemini::EntryPoint::OverflowMenu]
                          baseViewController:weakBaseViewController
                    showSnackbarOnCompletion:YES
                                  completion:nil];
  }];
}

// Opens the "Set a reminder" screen for the user's current tab.
- (void)showSetTabReminderUI {
  CHECK(send_tab_to_self::AreIOSTabRemindersEnabled());

  [self dismissMenu];
  [self.reminderNotificationsHandler
      showSetTabReminderUI:SetTabReminderEntryPoint::kOverflowMenu];
}

// Sets the Reader mode UI visibility.
- (void)setReaderModeVisibility:(BOOL)visible {
  if (visible) {
    [self.readerModeHandler
        showReaderModeFromAccessPoint:ReaderModeAccessPoint::kToolsMenu];
  } else {
    [self.readerModeHandler hideReaderMode];
  }
  [self dismissMenu];
}

#pragma mark - Destinations Handlers

// Dismisses the menu and opens bookmarks.
- (void)openBookmarks {
  [self dismissMenu];
  [self.browserCoordinatorHandler showBookmarksManager];
}

// Dismisses the menu and opens Level Up.
- (void)openLevelUp {
  [self dismissMenu];
  [self.levelUpHandler showLevelUp];
}

// Dismisses the menu and opens share sheet to share Chrome's app store link
- (void)showShareSheetForChromeApp {
  [self dismissMenu];
  [self.activityServiceHandler showShareSheetForChromeApp];
}

// Dismisses the menu and opens default browser settings.
- (void)openDefaultBrowserSettings {
  _defaultBrowserShortcutActionTaken = YES;
  base::UmaHistogramEnumeration(
      "IOS.DefaultBrowserPromo.OverflowMenu",
      IOSDefaultBrowserPromoOverflowMenuAction::kTapped);
  if (self.engagementTracker) {
    self.engagementTracker->NotifyEvent(
        feature_engagement::events::
            kDefaultBrowserPromoOverflowMenuShortcutsUsed);
  }
  __weak id<PictureInPictureCommands> weakPipHandler =
      self.pictureInPictureHandler;
  [self dismissMenuWithCompletion:^{
    OpenIOSDefaultBrowserSettingsPage(/*force_default_apps_if_available=*/true,
                                      /*ui_application_to_use=*/nil,
                                      weakPipHandler);
  }];
}

// Dismisses the menu and opens history.
- (void)openHistory {
  if (base::FeatureList::IsEnabled(
          feature_engagement::kIPHiOSHistoryOnOverflowMenuFeature) &&
      self.engagementTracker) {
    self.engagementTracker->NotifyEvent(
        feature_engagement::events::kHistoryOnOverflowMenuUsed);
  }
  [IntentDonationHelper donateIntent:IntentType::kViewHistory];
  [self dismissMenu];
  [self.sceneHandler showHistory];
}

// Dismisses the menu and opens reading list.
- (void)openReadingList {
  [self dismissMenu];
  [self.browserCoordinatorHandler showReadingList];
}

// Dismisses the menu and opens password list.
- (void)openPasswords {
  UmaHistogramEnumeration(
      "PasswordManager.ManagePasswordsReferrer",
      password_manager::ManagePasswordsReferrer::kChromeMenuItem);
  [self dismissMenu];
  [self.settingsHandler
      showSavedPasswordsSettingsFromViewController:self.baseViewController
                   shouldShowLevelUpWalkthroughIPH:
                       self.shouldShowLevelUpWalkthroughIPH];
}

// Dismisses the menu and opens Cobalt.
- (void)openCobalt {
  [self dismissMenu];
  [self.cobaltHandler showCobalt];
}

// Dismisses the menu and opens price notifications list.
- (void)openPriceNotifications {
  RecordAction(UserMetricsAction("MobileMenuPriceNotifications"));
  if (self.engagementTracker) {
    self.engagementTracker->NotifyEvent(
        feature_engagement::events::kPriceNotificationsUsed);
  }
  [self dismissMenu];
  [self.priceNotificationHandler showPriceTrackedItemsWithCurrentPage];
}

// Dismisses the menu and opens downloads.
- (void)openDownloads {
  [self dismissMenu];
  [self.downloadListHandler showDownloadList];
}

// Dismisses the menu and opens recent tabs.
- (void)openRecentTabs {
  [self dismissMenu];
  [self.browserCoordinatorHandler showRecentTabs];
}

// Dismisses the menu and shows page information.
- (void)openSiteInformation {
  [self dismissMenu];
  [self.pageInfoHandler showPageInfo];
}

// Dismisses the menu and opens What's New.
- (void)openWhatsNew {
  [self dismissMenu];
  [self.whatsNewHandler showWhatsNew];
}

// Dismisses the menu and opens settings.
- (void)openSettings {
  if (self.engagementTracker) {
    self.engagementTracker->NotifyEvent(
        feature_engagement::events::kSettingsOnOverflowMenuUsed);
  }

  [self dismissMenu];
  profile_metrics::BrowserProfileType type =
      self.incognito ? profile_metrics::BrowserProfileType::kIncognito
                     : profile_metrics::BrowserProfileType::kRegular;
  UmaHistogramEnumeration("Settings.OpenSettingsFromMenu.PerProfileType", type);
  [self.sceneHandler
       showSettingsFromViewController:self.baseViewController
             hasDefaultBrowserBlueDot:(self.settingsDestination.badge ==
                                       BadgeTypePromo)
      shouldShowLevelUpWalkthroughIPH:self.shouldShowLevelUpWalkthroughIPH];
}

// Dismisses the menu and opens default browser settings.
- (void)openDefaultBrowserDestination {
  _defaultBrowserDestinationActionTaken = YES;
  base::UmaHistogramEnumeration(
      "IOS.DefaultBrowserPromo.OverflowMenu",
      IOSDefaultBrowserPromoOverflowMenuAction::kTapped);
  if (self.engagementTracker) {
    self.engagementTracker->NotifyEvent(
        feature_engagement::events::
            kDefaultBrowserPromoOverflowMenuDestinationUsed);
  }

  __weak id<PictureInPictureCommands> weakPipHandler =
      self.pictureInPictureHandler;
  [self dismissMenuWithCompletion:^{
    OpenIOSDefaultBrowserSettingsPage(/*force_default_apps_if_available=*/true,
                                      /*ui_application_to_use=*/nil,
                                      weakPipHandler);
  }];
}

// Presents the home customization menu.
- (void)openHomeCustomization {
  CHECK(IsOverflowMenuHomeCustomizationEntrypointEnabled());
  [self dismissMenu];
  [self.NTPCommandHandler customizationMenuWasTapped];
}

- (void)enterpriseLearnMore {
  if (self.menuHasBeenDismissed) {
    return;
  }
  [self dismissMenu];
  OpenNewTabCommand* command =
      [OpenNewTabCommand commandWithURLFromChrome:GURL(kChromeUIManagementURL)];
  command.originPoint = [self toolsMenuButtonCenter];
  [self.sceneHandler openURLInNewTab:command];
}

- (void)parentLearnMore {
  if (self.menuHasBeenDismissed) {
    return;
  }
  [self dismissMenu];
  GURL familyLinkURL = GURL(supervised_user::kManagedByParentUiMoreInfoUrl);
  OpenNewTabCommand* command =
      [OpenNewTabCommand commandWithURLFromChrome:familyLinkURL];
  command.originPoint = [self toolsMenuButtonCenter];
  [self.sceneHandler openURLInNewTab:command];
}

- (void)openSpotlightDebugger {
  if (self.menuHasBeenDismissed) {
    return;
  }
  DCHECK(IsSpotlightDebuggingEnabled());
  [self dismissMenu];
  [self.browserCoordinatorHandler showSpotlightDebugger];
}

// Make any necessary updates for when `destination`'s shown state is toggled.
- (void)onShownToggledForDestination:(OverflowMenuDestination*)destination {
  // If customization is not in progress, there's no need to update any UI.
  if (!self.menuOrderer.isDestinationCustomizationInProgress) {
    return;
  }

  overflow_menu::Destination destinationType =
      static_cast<overflow_menu::Destination>(destination.destination);
  overflow_menu::ActionType correspondingActionType;
  NSString* subtitle;
  switch (destinationType) {
    case overflow_menu::Destination::History:
    case overflow_menu::Destination::Passwords:
    case overflow_menu::Destination::Downloads:
    case overflow_menu::Destination::RecentTabs:
    case overflow_menu::Destination::SiteInfo:
    case overflow_menu::Destination::Settings:
    case overflow_menu::Destination::WhatsNew:
    case overflow_menu::Destination::SpotlightDebugger:
    case overflow_menu::Destination::Cobalt:
    case overflow_menu::Destination::PriceNotifications:
    case overflow_menu::Destination::LevelUp:
    case overflow_menu::Destination::DefaultBrowser:
      // Most destinations have no corresponding destination and nothing special
      // to be done when their shown state is toggled.
      return;
    case overflow_menu::Destination::Bookmarks:
      correspondingActionType = overflow_menu::ActionType::Bookmark;
      subtitle = l10n_util::GetNSString(
          IDS_IOS_OVERFLOW_MENU_HIDDEN_BOOKMARKS_SUBTITLE);
      break;
    case overflow_menu::Destination::ReadingList:
      correspondingActionType = overflow_menu::ActionType::ReadingList;
      subtitle = l10n_util::GetNSString(
          IDS_IOS_OVERFLOW_MENU_HIDDEN_READING_LIST_SUBTITLE);
      break;
  }

  [self.menuOrderer customizationUpdateToggledShown:destination.shown
                                forLinkedActionType:correspondingActionType
                                     actionSubtitle:subtitle];
}

#pragma mark - IdentityManagerObserving

- (void)primaryAccountDidChange:
    (const signin::PrimaryAccountChangeEvent&)event {
  switch (event.GetEventTypeFor(signin::ConsentLevel::kSignin)) {
    case signin::PrimaryAccountChangeEvent::Type::kNone:
      break;
    case signin::PrimaryAccountChangeEvent::Type::kSet:
    case signin::PrimaryAccountChangeEvent::Type::kCleared:
      [self updateModel];
      break;
  }
}

- (void)extendedAccountInfoDidUpdate:(const AccountInfo&)info {
  [self updateModel];
}

#pragma mark - SubscriptionEligibilityServiceObserving

- (void)aiSubscriptionTierDidUpdate:(int32_t)newSubscriptionTier {
  [self updateModel];
}

#pragma mark - SyncObserverModelBridge

- (void)onSyncStateChanged {
  [self updateModel];
}

#pragma mark - SceneStateObserver

- (void)sceneState:(SceneState*)sceneState
    multipleScenesAvailabilityDidChange:(BOOL)multipleScenesAvailable {
  [self updateModel];
}

@end
