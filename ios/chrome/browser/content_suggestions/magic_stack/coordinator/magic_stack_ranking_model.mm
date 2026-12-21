// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/content_suggestions/magic_stack/coordinator/magic_stack_ranking_model.h"

#import <algorithm>
#import <array>
#import <optional>
#import <string>
#import <string_view>
#import <utility>
#import <vector>

#import "base/check.h"
#import "base/containers/flat_map.h"
#import "base/functional/bind.h"
#import "base/ios/block_types.h"
#import "base/memory/raw_ptr.h"
#import "base/memory/scoped_refptr.h"
#import "base/metrics/histogram_functions.h"
#import "base/metrics/histogram_macros.h"
#import "base/notreached.h"
#import "base/time/time.h"
#import "base/values.h"
#import "components/bookmarks/browser/bookmark_model.h"
#import "components/bookmarks/browser/bookmark_node.h"
#import "components/commerce/core/commerce_feature_list.h"
#import "components/commerce/core/price_tracking_utils.h"
#import "components/commerce/core/shopping_service.h"
#import "components/ntp_tiles/pref_names.h"
#import "components/password_manager/core/common/password_manager_pref_names.h"
#import "components/power_bookmarks/core/power_bookmark_utils.h"
#import "components/power_bookmarks/core/proto/power_bookmark_meta.pb.h"
#import "components/power_bookmarks/core/proto/shopping_specifics.pb.h"
#import "components/prefs/ios/pref_observer_bridge.h"
#import "components/prefs/pref_change_registrar.h"
#import "components/prefs/pref_service.h"
#import "components/safe_browsing/core/common/safe_browsing_prefs.h"
#import "components/search/search.h"
#import "components/search_engines/template_url_service.h"
#import "components/segmentation_platform/embedder/home_modules/address_bar_position_ephemeral_module.h"
#import "components/segmentation_platform/embedder/home_modules/autofill_passwords_ephemeral_module.h"
#import "components/segmentation_platform/embedder/home_modules/constants.h"
#import "components/segmentation_platform/embedder/home_modules/enhanced_safe_browsing_ephemeral_module.h"
#import "components/segmentation_platform/embedder/home_modules/home_modules_card_registry_ios.h"
#import "components/segmentation_platform/embedder/home_modules/lens_ephemeral_module.h"
#import "components/segmentation_platform/embedder/home_modules/save_passwords_ephemeral_module.h"
#import "components/segmentation_platform/embedder/home_modules/send_tab_notification_promo.h"
#import "components/segmentation_platform/embedder/home_modules/tips_manager/constants.h"
#import "components/segmentation_platform/embedder/home_modules/tips_manager/signal_constants.h"
#import "components/segmentation_platform/public/constants.h"
#import "components/segmentation_platform/public/features.h"
#import "components/segmentation_platform/public/input_context.h"
#import "components/segmentation_platform/public/prediction_options.h"
#import "components/segmentation_platform/public/result.h"
#import "components/segmentation_platform/public/segmentation_platform_service.h"
#import "components/send_tab_to_self/features.h"
#import "components/send_tab_to_self/pref_names.h"
#import "google_apis/gaia/gaia_id.h"
#import "ios/chrome/browser/app_store_bundle/model/app_store_bundle_service.h"
#import "ios/chrome/browser/content_suggestions/app_bundle_promo/coordinator/app_bundle_promo_mediator.h"
#import "ios/chrome/browser/content_suggestions/app_bundle_promo/coordinator/app_bundle_promo_mediator_delegate.h"
#import "ios/chrome/browser/content_suggestions/app_bundle_promo/ui/app_bundle_promo_config.h"
#import "ios/chrome/browser/content_suggestions/default_browser/coordinator/default_browser_mediator.h"
#import "ios/chrome/browser/content_suggestions/default_browser/ui/default_browser_config.h"
#import "ios/chrome/browser/content_suggestions/level_up/ui/level_up_config.h"
#import "ios/chrome/browser/content_suggestions/magic_stack/coordinator/magic_stack_ranking_model_delegate.h"
#import "ios/chrome/browser/content_suggestions/magic_stack/public/magic_stack_utils.h"
#import "ios/chrome/browser/content_suggestions/model/content_suggestions_metrics_constants.h"
#import "ios/chrome/browser/content_suggestions/model/content_suggestions_metrics_recorder.h"
#import "ios/chrome/browser/content_suggestions/most_visited_tiles/coordinator/most_visited_tiles_mediator.h"
#import "ios/chrome/browser/content_suggestions/most_visited_tiles/ui/most_visited_tiles_config.h"
#import "ios/chrome/browser/content_suggestions/price_tracking_promo/coordinator/price_tracking_promo_mediator.h"
#import "ios/chrome/browser/content_suggestions/price_tracking_promo/coordinator/price_tracking_promo_mediator_delegate.h"
#import "ios/chrome/browser/content_suggestions/price_tracking_promo/model/price_tracking_promo_prefs.h"
#import "ios/chrome/browser/content_suggestions/price_tracking_promo/ui/price_tracking_promo_config.h"
#import "ios/chrome/browser/content_suggestions/public/content_suggestions_constants.h"
#import "ios/chrome/browser/content_suggestions/safety_check/coordinator/safety_check_magic_stack_mediator.h"
#import "ios/chrome/browser/content_suggestions/safety_check/coordinator/safety_check_magic_stack_mediator_delegate.h"
#import "ios/chrome/browser/content_suggestions/safety_check/model/safety_check_prefs.h"
#import "ios/chrome/browser/content_suggestions/safety_check/ui/safety_check_config.h"
#import "ios/chrome/browser/content_suggestions/send_tab_to_self/coordinator/send_tab_promo_mediator.h"
#import "ios/chrome/browser/content_suggestions/send_tab_to_self/coordinator/send_tab_promo_mediator_delegate.h"
#import "ios/chrome/browser/content_suggestions/send_tab_to_self/ui/send_tab_promo_config.h"
#import "ios/chrome/browser/content_suggestions/set_up_list/coordinator/set_up_list_mediator.h"
#import "ios/chrome/browser/content_suggestions/set_up_list/public/set_up_list_utils.h"
#import "ios/chrome/browser/content_suggestions/set_up_list/ui/set_up_list_config.h"
#import "ios/chrome/browser/content_suggestions/set_up_list/ui/set_up_list_item_view_data.h"
#import "ios/chrome/browser/content_suggestions/shop_card/coordinator/shop_card_mediator.h"
#import "ios/chrome/browser/content_suggestions/shop_card/coordinator/shop_card_mediator_delegate.h"
#import "ios/chrome/browser/content_suggestions/shop_card/ui/shop_card_config.h"
#import "ios/chrome/browser/content_suggestions/shortcuts/coordinator/shortcuts_mediator.h"
#import "ios/chrome/browser/content_suggestions/shortcuts/coordinator/shortcuts_mediator_delegate.h"
#import "ios/chrome/browser/content_suggestions/shortcuts/ui/shortcuts_config.h"
#import "ios/chrome/browser/content_suggestions/tab_resumption/coordinator/tab_resumption_mediator.h"
#import "ios/chrome/browser/content_suggestions/tab_resumption/coordinator/tab_resumption_mediator_delegate.h"
#import "ios/chrome/browser/content_suggestions/tab_resumption/ui/tab_resumption_config.h"
#import "ios/chrome/browser/content_suggestions/tips/coordinator/tips_magic_stack_mediator.h"
#import "ios/chrome/browser/content_suggestions/tips/coordinator/tips_magic_stack_mediator_delegate.h"
#import "ios/chrome/browser/content_suggestions/tips/ui/tips_module_config.h"
#import "ios/chrome/browser/default_browser/model/utils.h"
#import "ios/chrome/browser/home_customization/model/home_background_customization_service.h"
#import "ios/chrome/browser/intelligence/bwg/model/gemini_service.h"
#import "ios/chrome/browser/intelligence/bwg/utils/gemini_prefs.h"
#import "ios/chrome/browser/intelligence/features/features.h"
#import "ios/chrome/browser/lens/ui_bundled/lens_availability.h"
#import "ios/chrome/browser/lens/ui_bundled/lens_entrypoint.h"
#import "ios/chrome/browser/level_up/model/level_up_service.h"
#import "ios/chrome/browser/ntp/public/home_start_data_source.h"
#import "ios/chrome/browser/ntp_tiles/model/tab_resumption/tab_resumption_prefs.h"
#import "ios/chrome/browser/push_notification/model/push_notification_client_id.h"
#import "ios/chrome/browser/push_notification/model/push_notification_settings_util.h"
#import "ios/chrome/browser/safety_check/model/ios_chrome_safety_check_manager_constants.h"
#import "ios/chrome/browser/shared/model/application_context/application_context.h"
#import "ios/chrome/browser/shared/model/prefs/pref_names.h"
#import "ios/chrome/browser/shared/model/utils/first_run_util.h"
#import "ios/chrome/browser/shared/public/features/features.h"
#import "ios/chrome/browser/shared/public/features/system_flags.h"
#import "ios/chrome/browser/signin/model/authentication_service.h"
#import "ios/chrome/browser/tips_manager/model/tips_manager_ios.h"
#import "ios/chrome/grit/ios_strings.h"
#import "ui/base/device_form_factor.h"
#import "ui/base/l10n/l10n_util.h"

using segmentation_platform::TipIdentifier;
using segmentation_platform::TipIdentifierForOutputLabel;
using segmentation_platform::home_modules::AddressBarPositionEphemeralModule;
using segmentation_platform::home_modules::AutofillPasswordsEphemeralModule;
using segmentation_platform::home_modules::EnhancedSafeBrowsingEphemeralModule;
using segmentation_platform::home_modules::LensEphemeralModule;
using segmentation_platform::home_modules::SavePasswordsEphemeralModule;

namespace {

// High-level user intent of a permanent Magic Stack module, used to determine
// surface-aware ranking adjustments on Start vs. NTP.
enum class MagicStackCardIntent {
  // Modules focused on resuming a prior session or task (e.g. `TabResumption`).
  // Boosted on the Start surface.
  kResume,
  // Modules focused on accelerating common actions (e.g. `Shortcuts`).
  // Boosted on the mid-session NTP surface.
  kAccelerate,
  // Modules with no surface-specific ranking boost.
  kNeutral,
};

// Maps a segmentation output `label` to its `ContentSuggestionsModuleType`, or
// `std::nullopt` for deprecated or unrecognized labels.
// TODO(crbug.com/391002352): Remove `kParcelTracking` entirely.
std::optional<ContentSuggestionsModuleType> ModuleTypeForSegmentationLabel(
    std::string_view label) {
  static constexpr auto kLabelToModuleType =
      std::to_array<std::pair<const char*, ContentSuggestionsModuleType>>({
          {segmentation_platform::kMostVisitedTiles,
           ContentSuggestionsModuleType::kMostVisited},
          {segmentation_platform::kShortcuts,
           ContentSuggestionsModuleType::kShortcuts},
          {segmentation_platform::kSafetyCheck,
           ContentSuggestionsModuleType::kSafetyCheck},
          {segmentation_platform::kTabResumption,
           ContentSuggestionsModuleType::kTabResumption},
          {segmentation_platform::kShopCard,
           ContentSuggestionsModuleType::kShopCard},
          {segmentation_platform::kLevelUp,
           ContentSuggestionsModuleType::kLevelUp},
      });
  for (const auto& [segmentation_label, module_type] : kLabelToModuleType) {
    if (label == segmentation_label) {
      return module_type;
    }
  }
  return std::nullopt;
}

// Returns the ranking intent category for `module_type`.
MagicStackCardIntent CardIntentForModuleType(
    ContentSuggestionsModuleType module_type) {
  switch (module_type) {
    case ContentSuggestionsModuleType::kTabResumption:
      return MagicStackCardIntent::kResume;
    case ContentSuggestionsModuleType::kShortcuts:
      return MagicStackCardIntent::kAccelerate;
    case ContentSuggestionsModuleType::kInvalid:
    case ContentSuggestionsModuleType::kMostVisited:
    case ContentSuggestionsModuleType::kSetUpListDefaultBrowser:
    case ContentSuggestionsModuleType::kSetUpListAutofill:
    case ContentSuggestionsModuleType::kCompactedSetUpList:
    case ContentSuggestionsModuleType::kSetUpListAllSet:
    case ContentSuggestionsModuleType::kSafetyCheck:
    case ContentSuggestionsModuleType::kSetUpListNotifications:
    case ContentSuggestionsModuleType::kPlaceholder:
    case ContentSuggestionsModuleType::kPriceTrackingPromo:
    case ContentSuggestionsModuleType::kTipsWithProductImage:
    case ContentSuggestionsModuleType::kTips:
    case ContentSuggestionsModuleType::kSendTabPromo:
    case ContentSuggestionsModuleType::kShopCard:
    case ContentSuggestionsModuleType::kAppBundlePromo:
    case ContentSuggestionsModuleType::kDefaultBrowser:
    case ContentSuggestionsModuleType::kLevelUp:
    case ContentSuggestionsModuleType::kTipsNTPThemeActionable:
      return MagicStackCardIntent::kNeutral;
  }
  NOTREACHED();
}

}  // namespace

@interface MagicStackRankingModel () <AppBundlePromoMediatorDelegate,
                                      DefaultBrowserDelegate,
                                      PriceTrackingPromoMediatorDelegate,
                                      SafetyCheckMagicStackMediatorDelegate,
                                      SendTabPromoMediatorDelegate,
                                      SetUpListMediatorAudience,
                                      ShopCardMediatorDelegate,
                                      ShortcutsMediatorDelegate,
                                      TabResumptionMediatorDelegate,
                                      TipsMagicStackMediatorDelegate,
                                      PrefObserverDelegate>
// For testing-only
@property(nonatomic, assign) BOOL hasReceivedMagicStackResponse;
@property(nonatomic, assign) BOOL hasReceivedEphemericalCardResponse;
@end

@implementation MagicStackRankingModel {
  raw_ptr<segmentation_platform::SegmentationPlatformService, DanglingUntriaged>
      _segmentationService;
  raw_ptr<commerce::ShoppingService, DanglingUntriaged> _shoppingService;
  raw_ptr<AppStoreBundleService, DanglingUntriaged> _appStoreBundleService;
  raw_ptr<AuthenticationService, DanglingUntriaged> _authService;
  raw_ptr<PrefService, DanglingUntriaged> _prefService;
  // The latest module ranking returned from the SegmentationService.
  NSArray<NSNumber*>* _magicStackOrderFromSegmentation;
  // The latest raw module scores returned from the SegmentationService when
  // surface-aware ranking is enabled, retained so late-arriving context (e.g.
  // a cross-device Tab Resumption item) can recompute the surface-aware order.
  base::flat_map<std::string, float> _rawSegmentationScores;
  // YES if the module ranking has been received from the SegmentationService.
  BOOL _magicStackOrderFromSegmentationReceived;
  // The latest Magic Stack module order sent up to the consumer. This includes
  // any omissions due to filtering from `_magicStackOrderFromSegmentation` and
  // any additions beyond `_magicStackOrderFromSegmentation` (e.g. Set Up List).
  NSArray<MagicStackModule*>* _latestMagicStackConfigOrder;
  // Module mediators.
  MostVisitedTilesMediator* _mostVisitedTilesMediator;
  SetUpListMediator* _setUpListMediator;
  TabResumptionMediator* _tabResumptionMediator;
  PriceTrackingPromoMediator* _priceTrackingPromoMediator;
  ShopCardMediator* _shopCardMediator;
  ShortcutsMediator* _shortcutsMediator;
  SafetyCheckMagicStackMediator* _safetyCheckMediator;
  SendTabPromoMediator* _sendTabPromoMediator;
  TipsMagicStackMediator* _tipsMediator;
  AppBundlePromoMediator* _appBundlePromoMediator;
  DefaultBrowserMediator* _defaultBrowserMediator;
  raw_ptr<TipsManagerIOS, DanglingUntriaged> _tipsManager;
  ContentSuggestionsModuleType _ephemeralCardToShow;
  raw_ptr<TemplateURLService, DanglingUntriaged> _templateURLService;
  raw_ptr<bookmarks::BookmarkModel, DanglingUntriaged> _bookmarkModel;
  raw_ptr<LevelUpService, DanglingUntriaged> _levelUpService;
  // Registrar for user Pref changes notifications.
  PrefChangeRegistrar _prefChangeRegistrar;
  // Bridge to listen to Pref changes.
  std::unique_ptr<PrefObserverBridge> _prefObserverBridge;
  raw_ptr<HomeBackgroundCustomizationService> _backgroundCustomizationService;
  raw_ptr<GeminiService> _geminiService;
}

- (instancetype)
       initWithSegmentationService:
           (segmentation_platform::SegmentationPlatformService*)
               segmentationService
                   shoppingService:(commerce::ShoppingService*)shoppingService
                       authService:(AuthenticationService*)authenticationService
                       prefService:(PrefService*)prefService
                   moduleMediators:(NSArray*)moduleMediators
                       tipsManager:(TipsManagerIOS*)tipsManager
                templateURLService:(TemplateURLService*)templateURLService
             appStoreBundleService:(AppStoreBundleService*)appStoreBundleService
                     bookmarkModel:(bookmarks::BookmarkModel*)bookmarkModel
                    levelUpService:(LevelUpService*)levelUpService
    backgroundCustomizationService:
        (HomeBackgroundCustomizationService*)backgroundCustomizationService
                     geminiService:(GeminiService*)geminiService {
  self = [super init];
  if (self) {
    _segmentationService = segmentationService;
    _shoppingService = shoppingService;
    _appStoreBundleService = appStoreBundleService;
    _authService = authenticationService;
    _prefService = prefService;
    _ephemeralCardToShow = ContentSuggestionsModuleType::kInvalid;
    _templateURLService = templateURLService;
    _bookmarkModel = bookmarkModel;
    _tipsManager = tipsManager;
    _levelUpService = levelUpService;
    _backgroundCustomizationService = backgroundCustomizationService;
    _geminiService = geminiService;

    for (id mediator in moduleMediators) {
      if ([mediator isKindOfClass:[MostVisitedTilesMediator class]]) {
        _mostVisitedTilesMediator =
            static_cast<MostVisitedTilesMediator*>(mediator);
      } else if ([mediator isKindOfClass:[SetUpListMediator class]]) {
        _setUpListMediator = static_cast<SetUpListMediator*>(mediator);
        _setUpListMediator.audience = self;
      } else if ([mediator isKindOfClass:[TabResumptionMediator class]]) {
        _tabResumptionMediator = static_cast<TabResumptionMediator*>(mediator);
        _tabResumptionMediator.delegate = self;
      } else if ([mediator isKindOfClass:[ShopCardMediator class]]) {
        _shopCardMediator = static_cast<ShopCardMediator*>(mediator);
        _shopCardMediator.delegate = self;
      } else if ([mediator isKindOfClass:[ShortcutsMediator class]]) {
        _shortcutsMediator = static_cast<ShortcutsMediator*>(mediator);
        _shortcutsMediator.delegate = self;
      } else if ([mediator isKindOfClass:[PriceTrackingPromoMediator class]]) {
        _priceTrackingPromoMediator =
            static_cast<PriceTrackingPromoMediator*>(mediator);
        _priceTrackingPromoMediator.delegate = self;
      } else if ([mediator
                     isKindOfClass:[SafetyCheckMagicStackMediator class]]) {
        _safetyCheckMediator =
            static_cast<SafetyCheckMagicStackMediator*>(mediator);
        _safetyCheckMediator.delegate = self;
      } else if ([mediator isKindOfClass:[TipsMagicStackMediator class]]) {
        _tipsMediator = static_cast<TipsMagicStackMediator*>(mediator);
        _tipsMediator.delegate = self;
      } else if ([mediator isKindOfClass:[SendTabPromoMediator class]]) {
        _sendTabPromoMediator = static_cast<SendTabPromoMediator*>(mediator);
        _sendTabPromoMediator.delegate = self;
      } else if ([mediator isKindOfClass:[AppBundlePromoMediator class]]) {
        _appBundlePromoMediator =
            static_cast<AppBundlePromoMediator*>(mediator);
        _appBundlePromoMediator.delegate = self;
      } else if ([mediator isKindOfClass:[DefaultBrowserMediator class]]) {
        _defaultBrowserMediator =
            static_cast<DefaultBrowserMediator*>(mediator);
        _defaultBrowserMediator.delegate = self;
      } else {
        // Known module mediators need to be handled.
        NOTREACHED();
      }
    }
    if (_prefService && IsLevelUpEnabled()) {
      _prefChangeRegistrar.Init(_prefService);
      _prefObserverBridge = std::make_unique<PrefObserverBridge>(self);
      _prefObserverBridge->ObserveChangesForPreference(prefs::kLevelUpOptIn,
                                                       &_prefChangeRegistrar);
      _prefObserverBridge->ObserveChangesForPreference(
          prefs::kLevelUpCompletedTasks, &_prefChangeRegistrar);
    }
  }
  return self;
}

- (void)disconnect {
  _mostVisitedTilesMediator = nil;
  _setUpListMediator = nil;
  _tabResumptionMediator = nil;
  _priceTrackingPromoMediator = nil;
  _shortcutsMediator = nil;
  _safetyCheckMediator = nil;
  _sendTabPromoMediator = nil;
  _shopCardMediator = nil;
  _tipsMediator = nil;
  _tipsManager = nil;
  _appBundlePromoMediator = nil;
  _prefChangeRegistrar.Reset();
  _prefObserverBridge.reset();
  _backgroundCustomizationService = nullptr;
  _geminiService = nullptr;
  _levelUpHandler = nil;
  _rawSegmentationScores.clear();
}

#pragma mark - Public

- (void)fetchLatestMagicStackRanking {
  _magicStackOrderFromSegmentationReceived = NO;
  _magicStackOrderFromSegmentation = nil;
  _rawSegmentationScores.clear();
  _latestMagicStackConfigOrder = nil;
  _ephemeralCardToShow = ContentSuggestionsModuleType::kInvalid;
  [self fetchEphemeralCardFromSegmentationPlatform];
  [self fetchMagicStackModuleRankingFromSegmentationPlatform];
}

- (void)logMagicStackEngagementForType:(ContentSuggestionsModuleType)type {
  [ContentSuggestionsMetricsRecorder
      recordMagicStackModuleEngagementForType:type
                                      atIndex:
                                          [self indexForMagicStackModule:type]];
}

#pragma mark - ShopCardMediatorDelegate

- (void)shopCardMediatorDidReconfigureItem {
  if (_prefService->GetBoolean(kPriceTrackingPromoDisabled)) {
    return;
  }
  ShopCardConfig* config = _shopCardMediator.shopCardItemToShow;
  [self.delegate magicStackRankingModel:self didReconfigureItem:config];
}

- (void)removeShopCard {
  [self.delegate magicStackRankingModel:self
                          didRemoveItem:_shopCardMediator.shopCardItemToShow
                                animate:YES
                         withCompletion:nil];
}

- (void)insertShopCard {
  if (!_shopCardMediator.shopCardItemToShow || ![self isMagicStackOrderReady]) {
    return;
  }

  NSArray<MagicStackModule*>* rank = [self latestMagicStackConfigRank];
  NSUInteger index = [rank indexOfObject:_shopCardMediator.shopCardItemToShow];
  if (index == NSNotFound) {
    return;
  }
  [self.delegate magicStackRankingModel:self
                          didInsertItem:_shopCardMediator.shopCardItemToShow
                                atIndex:index];
}

#pragma mark - SetUpListMediatorAudience

- (void)removeSetUpList {
  base::UmaHistogramEnumeration(
      kMagicStackModuleDisabledHistogram,
      ContentSuggestionsModuleType::kCompactedSetUpList);
  [self.delegate magicStackRankingModel:self
                          didRemoveItem:_setUpListMediator.setUpListConfigs[0]
                                animate:YES
                         withCompletion:nil];
}

- (void)replaceSetUpListWithAllSet:(SetUpListConfig*)allSetConfig {
  [self.delegate magicStackRankingModel:self
                         didReplaceItem:_setUpListMediator.setUpListConfigs[0]
                               withItem:allSetConfig];
}

#pragma mark - SafetyCheckMagicStackMediatorDelegate

- (void)safetyCheckMagicStackMediatorDidReconfigureItem {
  if (safety_check_prefs::IsSafetyCheckInMagicStackDisabled(_prefService)) {
    return;
  }
  SafetyCheckConfig* config = _safetyCheckMediator.safetyCheckConfig;
  [self.delegate magicStackRankingModel:self didReconfigureItem:config];
}

- (void)removeSafetyCheckModule {
  if (![self isMagicStackOrderReady]) {
    return;
  }

  base::UmaHistogramEnumeration(kMagicStackModuleDisabledHistogram,
                                ContentSuggestionsModuleType::kSafetyCheck);
  [self.delegate magicStackRankingModel:self
                          didRemoveItem:_safetyCheckMediator.safetyCheckConfig
                                animate:YES
                         withCompletion:nil];
}

#pragma mark - SendTabPromoMediatorDelegate

- (void)sentTabReceived {
  MagicStackModule* config = _sendTabPromoMediator.sendTabPromoConfigToShow;
  NSArray<MagicStackModule*>* rank = [self latestMagicStackConfigRank];
  NSUInteger index = [rank indexOfObject:config];
  if (index == NSNotFound) {
    return;
  }
  [self.delegate magicStackRankingModel:self
                          didInsertItem:config
                                atIndex:index];
}

- (void)removeSendTabPromoModule {
  base::UmaHistogramEnumeration(kMagicStackModuleDisabledHistogram,
                                ContentSuggestionsModuleType::kSendTabPromo);
  [self.delegate
      magicStackRankingModel:self
               didRemoveItem:_sendTabPromoMediator.sendTabPromoConfigToShow
                     animate:YES
              withCompletion:nil];
}

#pragma mark - TipsMagicStackMediatorDelegate

- (void)tipsMagicStackMediatorDidReconfigureItem {
  if (!_prefService->GetBoolean(ntp_tiles::prefs::kTipsHomeModuleEnabled)) {
    return;
  }

  MagicStackModule* config = _tipsMediator.activeConfig;
  [self.delegate magicStackRankingModel:self didReconfigureItem:config];
}

- (void)removeTipsModuleWithCompletion:(ProceduralBlock)completion {
  if (![self isMagicStackOrderReady]) {
    return;
  }

  base::UmaHistogramEnumeration(kMagicStackModuleDisabledHistogram,
                                ContentSuggestionsModuleType::kTips);

  [self.delegate magicStackRankingModel:self
                          didRemoveItem:_tipsMediator.activeConfig
                                animate:YES
                         withCompletion:completion];
}

#pragma mark - AppBundlePromoMediatorDelegate

- (void)removeAppBundlePromoModuleWithCompletion:(ProceduralBlock)completion {
  if (![self isMagicStackOrderReady]) {
    return;
  }

  [self.delegate magicStackRankingModel:self
                          didRemoveItem:_appBundlePromoMediator.config
                                animate:YES
                         withCompletion:completion];
}

#pragma mark - DefaultBrowserDelegate

- (void)removeDefaultBrowserPromoModuleWithCompletion:
    (ProceduralBlock)completion {
  if (![self isMagicStackOrderReady]) {
    return;
  }

  [self.delegate magicStackRankingModel:self
                          didRemoveItem:_defaultBrowserMediator.config
                                animate:YES
                         withCompletion:completion];
}

#pragma mark - ShortcutsMediatorDelegate

- (void)shortcutsMediatorDidReconfigureItem {
  [self.delegate magicStackRankingModel:self
                     didReconfigureItem:_shortcutsMediator.shortcutsConfig];
}

#pragma mark - TabResumptionMediatorDelegate

- (void)tabResumptionMediatorDidReceiveItem {
  if (tab_resumption_prefs::IsTabResumptionDisabled(_prefService)) {
    return;
  }

  [self showTabResumptionWithItem:_tabResumptionMediator.itemConfig];
}

- (void)tabResumptionMediatorDidReconfigureItem {
  if (tab_resumption_prefs::IsTabResumptionDisabled(_prefService)) {
    return;
  }
  TabResumptionConfig* config = _tabResumptionMediator.itemConfig;
  [self.delegate magicStackRankingModel:self didReconfigureItem:config];
}

- (void)removeTabResumptionModule {
  [self.delegate magicStackRankingModel:self
                          didRemoveItem:_tabResumptionMediator.itemConfig
                                animate:NO
                         withCompletion:nil];
}

#pragma mark - PrefObserverDelegate

- (void)onPreferenceChanged:(const std::string&)preferenceName {
  if (preferenceName == prefs::kLevelUpOptIn ||
      preferenceName == prefs::kLevelUpCompletedTasks) {
    if (![self isMagicStackOrderReady]) {
      return;
    }
    _latestMagicStackConfigOrder = [self latestMagicStackConfigRank];
    [self.delegate magicStackRankingModel:self
                 didGetLatestRankingOrder:_latestMagicStackConfigOrder];
  }
}

- (NSUInteger)indexForMagicStackModule:
    (ContentSuggestionsModuleType)moduleType {
  return [_latestMagicStackConfigOrder
      indexOfObjectPassingTest:^BOOL(MagicStackModule* config, NSUInteger idx,
                                     BOOL* stop) {
        return config.type == moduleType;
      }];
}

#pragma mark - PriceTrackingPromoMediatorDelegate

- (void)priceTrackingPromoMediatorDidReconfigureItem {
  if (_prefService->GetBoolean(kPriceTrackingPromoDisabled)) {
    return;
  }
  PriceTrackingPromoConfig* config =
      _priceTrackingPromoMediator.priceTrackingPromoConfigToShow;
  [self.delegate magicStackRankingModel:self didReconfigureItem:config];
}

- (void)newSubscriptionAvailable {
  MagicStackModule* config =
      _priceTrackingPromoMediator.priceTrackingPromoConfigToShow;
  NSArray<MagicStackModule*>* rank = [self latestMagicStackConfigRank];
  NSUInteger index = [rank indexOfObject:config];
  if (index == NSNotFound) {
    return;
  }
  [self.delegate magicStackRankingModel:self
                          didInsertItem:config
                                atIndex:index];
}

- (void)promoWasTapped {
  [self logMagicStackEngagementForType:ContentSuggestionsModuleType::
                                           kPriceTrackingPromo];
}

- (void)removePriceTrackingPromo {
  [self.delegate magicStackRankingModel:self
                          didRemoveItem:_priceTrackingPromoMediator
                                            .priceTrackingPromoConfigToShow
                                animate:YES
                         withCompletion:nil];
}

#pragma mark - Private

// Starts a fetch of the ephemeral card to show from Segmentation.
- (void)fetchEphemeralCardFromSegmentationPlatform {
  segmentation_platform::PredictionOptions options;
  options.on_demand_execution = true;
  auto inputContext =
      base::MakeRefCounted<segmentation_platform::InputContext>();
  inputContext->metadata_args.emplace(
      segmentation_platform::kIsNewUser,
      segmentation_platform::processing::ProcessedValue::FromFloat(
          IsFirstRunRecent(
              set_up_list_utils::SetUpListDurationPastFirstRun())));

  inputContext->metadata_args.emplace(
      segmentation_platform::kIsSynced,
      segmentation_platform::processing::ProcessedValue::FromFloat(
          _shoppingService->IsShoppingListEligible()));

  inputContext->metadata_args.emplace(
      segmentation_platform::kSendTabInfobarReceivedInLastSession,
      segmentation_platform::processing::ProcessedValue::FromFloat(
          !_prefService
               ->GetString(send_tab_to_self::prefs::
                               kIOSSendTabToSelfLastReceivedTabURLPref)
               .empty()));

  bool ntpThemeTipEnabled = base::FeatureList::IsEnabled(
      segmentation_platform::features::kMagicStackNTPThemeTipIos);
  bool ntpCustomizationTipEnabled = base::FeatureList::IsEnabled(
      segmentation_platform::features::kMagicStackNTPCustomizationTipIos);
  bool tipsNotificationTipEnabled = base::FeatureList::IsEnabled(
      segmentation_platform::features::kMagicStackTipsNotificationTipIos);
  bool geminiTipEnabled = base::FeatureList::IsEnabled(
      segmentation_platform::features::kMagicStackGeminiTipIos);

  if (_tipsManager) {
    // Profile signals
    inputContext->metadata_args.emplace(
        segmentation_platform::kLensNotUsedRecently,
        segmentation_platform::processing::ProcessedValue::FromFloat(
            !_tipsManager->WasSignalFiredWithin(
                segmentation_platform::tips_manager::signals::kLensUsed,
                base::Days(30))));

    inputContext->metadata_args.emplace(
        segmentation_platform::tips_manager::signals::kOpenedShoppingWebsite,
        segmentation_platform::processing::ProcessedValue::FromFloat(
            _tipsManager->WasSignalFired(segmentation_platform::tips_manager::
                                             signals::kOpenedShoppingWebsite)));

    inputContext->metadata_args.emplace(
        segmentation_platform::tips_manager::signals::
            kOpenedWebsiteInAnotherLanguage,
        segmentation_platform::processing::ProcessedValue::FromFloat(
            _tipsManager->WasSignalFired(
                segmentation_platform::tips_manager::signals::
                    kOpenedWebsiteInAnotherLanguage)));

    inputContext->metadata_args.emplace(
        segmentation_platform::kNoSavedPasswords,
        segmentation_platform::processing::ProcessedValue::FromFloat(
            !_tipsManager->WasSignalFired(segmentation_platform::tips_manager::
                                              signals::kSavedPasswords)));

    inputContext->metadata_args.emplace(
        segmentation_platform::tips_manager::signals::kUsedGoogleTranslation,
        segmentation_platform::processing::ProcessedValue::FromFloat(
            _tipsManager->WasSignalFired(segmentation_platform::tips_manager::
                                             signals::kUsedGoogleTranslation)));

    inputContext->metadata_args.emplace(
        segmentation_platform::kDidNotUsePasswordAutofill,
        segmentation_platform::processing::ProcessedValue::FromFloat(
            !_tipsManager->WasSignalFired(segmentation_platform::tips_manager::
                                              signals::kUsedPasswordAutofill)));

    inputContext->metadata_args.emplace(
        segmentation_platform::kLacksEnhancedSafeBrowsing,
        segmentation_platform::processing::ProcessedValue::FromFloat(
            !_prefService->GetBoolean(prefs::kSafeBrowsingEnhanced)));

    inputContext->metadata_args.emplace(
        segmentation_platform::kPasswordManagerAllowedByEnterprisePolicy,
        segmentation_platform::processing::ProcessedValue::FromFloat(
            _prefService->GetBoolean(
                password_manager::prefs::kCredentialsEnableService)));

    inputContext->metadata_args.emplace(
        segmentation_platform::kEnhancedSafeBrowsingAllowedByEnterprisePolicy,
        segmentation_platform::processing::ProcessedValue::FromFloat(
            !safe_browsing::IsSafeBrowsingPolicyManaged(*_prefService)));

    // Local signals
    inputContext->metadata_args.emplace(
        segmentation_platform::kDidNotSeeAddressBarPositionChoiceScreen,
        segmentation_platform::processing::ProcessedValue::FromFloat(
            !_tipsManager->WasSignalFired(
                segmentation_platform::tips_manager::signals::
                    kAddressBarPositionChoiceScreenDisplayed)));
    if (tipsNotificationTipEnabled) {
      inputContext->metadata_args.emplace(
          segmentation_platform::kTipsOptInPromptNotReceivedRecently,
          segmentation_platform::processing::ProcessedValue::FromFloat(
              !_tipsManager->WasSignalFiredWithin(
                  segmentation_platform::tips_manager::signals::
                      kTipsNotificationOptInPromptReceived,
                  base::Days(60))));
    }

    // Miscellaneous signals
    BOOL isPhone = ui::GetDeviceFormFactor() == ui::DEVICE_FORM_FACTOR_PHONE;

    inputContext->metadata_args.emplace(
        segmentation_platform::kIsPhoneFormFactor,
        segmentation_platform::processing::ProcessedValue::FromFloat(isPhone));

    inputContext->metadata_args.emplace(
        segmentation_platform::kLensAllowedByEnterprisePolicy,
        segmentation_platform::processing::ProcessedValue::FromFloat(
            [self isLensEnabled]));

    CHECK(_appStoreBundleService);
    inputContext->metadata_args.emplace(
        segmentation_platform::kAppBundleAppsInstalledCount,
        segmentation_platform::processing::ProcessedValue::FromFloat(
            static_cast<float>(
                _appStoreBundleService->GetInstalledAppCount())));

    inputContext->metadata_args.emplace(
        segmentation_platform::kIsDefaultBrowserChromeIos,
        segmentation_platform::processing::ProcessedValue::FromFloat(
            IsChromeLikelyDefaultBrowser()));

    if (ntpThemeTipEnabled) {
      inputContext->metadata_args.emplace(
          segmentation_platform::kNTPBackgroundNotSelectedRecently,
          segmentation_platform::processing::ProcessedValue::FromFloat(
              !_tipsManager->WasSignalFiredWithin(
                  segmentation_platform::tips_manager::signals::
                      kNTPBackgroundSelected,
                  base::Days(90))));
    }
    if (ntpCustomizationTipEnabled) {
      inputContext->metadata_args.emplace(
          segmentation_platform::kNeverCustomizeNTP,
          segmentation_platform::processing::ProcessedValue::FromFloat(
              !_tipsManager->WasSignalFired(
                  segmentation_platform::tips_manager::signals::
                      kNTPCustomized)));
    }
  }

  if (tipsNotificationTipEnabled) {
    // TipsNotification is an app-wide client, not tied to any account. An empty
    // `GaiaId` is passed.
    bool notOptedIntoTipsNotifications =
        !push_notification_settings::
            GetMobileNotificationPermissionStatusForClient(
                PushNotificationClientId::kTips, GaiaId());
    inputContext->metadata_args.emplace(
        segmentation_platform::kNotOptInTipsNotifications,
        segmentation_platform::processing::ProcessedValue::FromFloat(
            notOptedIntoTipsNotifications));
  }

  if (ntpThemeTipEnabled && _backgroundCustomizationService) {
    const bool hasNoNTPBackground =
        !_backgroundCustomizationService->GetCurrentCustomBackground()
             .has_value() &&
        !_backgroundCustomizationService->GetCurrentColorTheme().has_value();

    inputContext->metadata_args.emplace(
        segmentation_platform::kLacksNTPBackground,
        segmentation_platform::processing::ProcessedValue::FromFloat(
            hasNoNTPBackground));
  }

  if (geminiTipEnabled) {
    static constexpr base::TimeDelta kGeminiTipRecencyWindow = base::Days(30);

    inputContext->metadata_args.emplace(
        segmentation_platform::kGeminiLocationEligible,
        segmentation_platform::processing::ProcessedValue::FromFloat(
            IsPageActionMenuEnabled()));

    inputContext->metadata_args.emplace(
        segmentation_platform::kGeminiAccountAndPolicyEligible,
        segmentation_platform::processing::ProcessedValue::FromFloat(
            [self isGeminiAccountAndPolicyEligible]));

    // Check both the persisted interaction timestamp (to bootstrap returning
    // Gemini users who interacted before TipsManager tracking) and
    // `TipsManager`'s signal history.
    const base::Time lastGeminiInteraction =
        _prefService->GetTime(prefs::kLastGeminiInteractionTimestamp);
    const bool usedGeminiViaPref =
        !lastGeminiInteraction.is_null() &&
        (base::Time::Now() - lastGeminiInteraction) < kGeminiTipRecencyWindow;
    const bool usedGeminiViaTipsManager =
        _tipsManager &&
        _tipsManager->WasSignalFiredWithin(
            segmentation_platform::tips_manager::signals::kGeminiUsed,
            kGeminiTipRecencyWindow);
    inputContext->metadata_args.emplace(
        segmentation_platform::kGeminiNotUsedRecently,
        segmentation_platform::processing::ProcessedValue::FromFloat(
            !usedGeminiViaPref && !usedGeminiViaTipsManager));

    const bool aiModeNotUsedRecently =
        !_tipsManager ||
        !_tipsManager->WasSignalFiredWithin(
            segmentation_platform::tips_manager::signals::kAIModeUsed,
            kGeminiTipRecencyWindow);
    inputContext->metadata_args.emplace(
        segmentation_platform::kAIModeNotUsedRecently,
        segmentation_platform::processing::ProcessedValue::FromFloat(
            aiModeNotUsedRecently));
  }

  __weak MagicStackRankingModel* weakSelf = self;
  _segmentationService->GetClassificationResult(
      segmentation_platform::kEphemeralHomeModuleBackendKey, options,
      inputContext,
      base::BindOnce(
          ^(const segmentation_platform::ClassificationResult& result) {
            weakSelf.hasReceivedEphemericalCardResponse = YES;
            [weakSelf didReceiveEphemeralCardSegmentationResult:result];
          }));
}

// Handles the ephemeral card Segmentation response and adds a card if there is
// one to show.
- (void)didReceiveEphemeralCardSegmentationResult:
    (const segmentation_platform::ClassificationResult&)result {
  // If an ephemeral card has already been selected for this ranking cycle,
  // do not process another result. This prevents duplicate insertions if the
  // segmentation callback fires multiple times (race condition).
  if (_ephemeralCardToShow != ContentSuggestionsModuleType::kInvalid) {
    return;
  }

  if (result.status != segmentation_platform::PredictionStatus::kSucceeded) {
    return;
  }

  MagicStackModule* card;

  BOOL areTipsCardsEnabled =
      _prefService->GetBoolean(ntp_tiles::prefs::kTipsHomeModuleEnabled);

  for (const std::string& label : result.ordered_labels) {
    if (label == segmentation_platform::kPriceTrackingNotificationPromo) {
      if (IsPriceTrackingPromoCardEnabled(_shoppingService, _authService,
                                          _prefService)) {
        _ephemeralCardToShow =
            ContentSuggestionsModuleType::kPriceTrackingPromo;
        card = _priceTrackingPromoMediator.priceTrackingPromoConfigToShow;
        break;
      }
    } else if (segmentation_platform::home_modules::HomeModulesCardRegistryIOS::
                   IsEphemeralTipsModuleLabel(label) &&
               areTipsCardsEnabled) {
      TipIdentifier tipIdentifier = TipIdentifierForOutputLabel(label);

      if (tipIdentifier != TipIdentifier::kUnknown) {
          [_tipsMediator reconfigureWithTipIdentifier:tipIdentifier];
          card = _tipsMediator.activeConfig;
          _ephemeralCardToShow = card.type;
          break;
      }
    } else if (label == segmentation_platform::kSendTabNotificationPromo) {
      _ephemeralCardToShow = ContentSuggestionsModuleType::kSendTabPromo;
      card = _sendTabPromoMediator.sendTabPromoConfigToShow;
      break;
    } else if (label == segmentation_platform::kAppBundlePromoEphemeralModule &&
               areTipsCardsEnabled) {
      _ephemeralCardToShow = ContentSuggestionsModuleType::kAppBundlePromo;
      card = _appBundlePromoMediator.config;
      break;
    } else if (label ==
                   segmentation_platform::kDefaultBrowserPromoEphemeralModule &&
               areTipsCardsEnabled) {
      _ephemeralCardToShow = ContentSuggestionsModuleType::kDefaultBrowser;
      card = _defaultBrowserMediator.config;
      break;
    }
  }
  if (_ephemeralCardToShow != ContentSuggestionsModuleType::kInvalid && card) {
    [self addEphemeralCardToMagicStack:card];
  }
}

// Re-calculates the Magic Stack order and inserts the new ephemeral `card` if
// the Magic Stack ranking has been received.
- (void)addEphemeralCardToMagicStack:(MagicStackModule*)card {
  if (!_magicStackOrderFromSegmentationReceived) {
    return;
  }

  _latestMagicStackConfigOrder = [self latestMagicStackConfigRank];
  [self.delegate magicStackRankingModel:self didInsertItem:card atIndex:0];
}

// Starts a fetch of the Segmentation module ranking.
- (void)fetchMagicStackModuleRankingFromSegmentationPlatform {
  auto inputContext =
      base::MakeRefCounted<segmentation_platform::InputContext>();
  inputContext->metadata_args.emplace(
      segmentation_platform::kIsShowingStartSurface,
      segmentation_platform::processing::ProcessedValue::FromFloat(
          [self.homeStartDataSource isStartSurface]));
  int mvtFreshnessImpressionCount = _prefService->GetInteger(
      prefs::kIosMagicStackSegmentationMVTImpressionsSinceFreshness);
  inputContext->metadata_args.emplace(
      segmentation_platform::kMostVisitedTilesFreshness,
      segmentation_platform::processing::ProcessedValue::FromFloat(
          mvtFreshnessImpressionCount));
  int shortcutsFreshnessImpressionCount = _prefService->GetInteger(
      prefs::kIosMagicStackSegmentationShortcutsImpressionsSinceFreshness);
  inputContext->metadata_args.emplace(
      segmentation_platform::kShortcutsFreshness,
      segmentation_platform::processing::ProcessedValue::FromFloat(
          shortcutsFreshnessImpressionCount));
  int safetyCheckFreshnessImpressionCount = _prefService->GetInteger(
      prefs::kIosMagicStackSegmentationSafetyCheckImpressionsSinceFreshness);
  inputContext->metadata_args.emplace(
      segmentation_platform::kSafetyCheckFreshness,
      segmentation_platform::processing::ProcessedValue::FromFloat(
          safetyCheckFreshnessImpressionCount));
  int tabResumptionFreshnessImpressionCount = _prefService->GetInteger(
      prefs::kIosMagicStackSegmentationTabResumptionImpressionsSinceFreshness);
  inputContext->metadata_args.emplace(
      segmentation_platform::kTabResumptionFreshness,
      segmentation_platform::processing::ProcessedValue::FromFloat(
          tabResumptionFreshnessImpressionCount));
  // TODO(crbug.com/398880309): Parcel tracking is deprecated; keep passing -1
  // until `kParcelTrackingFreshness` is removed from the segmentation model.
  inputContext->metadata_args.emplace(
      segmentation_platform::kParcelTrackingFreshness,
      segmentation_platform::processing::ProcessedValue::FromFloat(-1));
  int shopCardFreshnessImpressionCount = _prefService->GetInteger(
      prefs::kIosMagicStackSegmentationShopCardImpressionsSinceFreshness);
  inputContext->metadata_args.emplace(
      segmentation_platform::kShopCardFreshness,
      segmentation_platform::processing::ProcessedValue::FromFloat(
          shopCardFreshnessImpressionCount));
  int levelUpFreshnessImpressionCount = _prefService->GetInteger(
      prefs::kIosMagicStackSegmentationLevelUpImpressionsSinceFreshness);
  inputContext->metadata_args.emplace(
      segmentation_platform::kLevelUpFreshness,
      segmentation_platform::processing::ProcessedValue::FromFloat(
          levelUpFreshnessImpressionCount));
  segmentation_platform::PredictionOptions options;

  // Ignores tab resumption freshness since local tab always logs a freshness
  // signal for Start.
  BOOL hasNoFreshnessSignal = shortcutsFreshnessImpressionCount != 0 &&
                              levelUpFreshnessImpressionCount != 0;
  hasNoFreshnessSignal =
      hasNoFreshnessSignal && safetyCheckFreshnessImpressionCount != 0;
  if (hasNoFreshnessSignal && [self.homeStartDataSource isStartSurface]) {
    options = segmentation_platform::PredictionOptions::ForCached(true);
  } else {
    options = segmentation_platform::PredictionOptions::ForOnDemand(true);
  }
  options.can_update_cache_for_future_requests = true;
  inputContext->metadata_args.emplace(
      segmentation_platform::kNumPriceDropsInShoppingList,
      segmentation_platform::processing::ProcessedValue::FromFloat(-1.0f));
  // Only users that are eligible for ShoppingList are eligible for the
  // ShopCard.
  if (_shoppingService->IsShoppingListEligible()) {
    __weak MagicStackRankingModel* weakSelf = self;
    GetAllPriceTrackedBookmarks(
        _shoppingService, _bookmarkModel,
        base::BindOnce(^(
            std::vector<const bookmarks::BookmarkNode*> subscriptions) {
          inputContext->metadata_args.insert_or_assign(
              segmentation_platform::kNumPriceDropsInShoppingList,
              segmentation_platform::processing::ProcessedValue::FromFloat(
                  [weakSelf getNumPriceDrops:subscriptions]));
          [weakSelf getClassificationResult:options inputContext:inputContext];
        }));
  } else {
    [self getClassificationResult:options inputContext:inputContext];
  }
}

- (int)getNumPriceDrops:
    (std::vector<const bookmarks::BookmarkNode*>)subscriptions {
  int num_price_drops = 0;
  for (const bookmarks::BookmarkNode* bookmark : subscriptions) {
    std::unique_ptr<power_bookmarks::PowerBookmarkMeta> meta =
        power_bookmarks::GetNodePowerBookmarkMeta(_bookmarkModel, bookmark);
    if (!meta || !meta->has_shopping_specifics()) {
      continue;
    }
    const power_bookmarks::ShoppingSpecifics& specifics =
        meta->shopping_specifics();

    if (specifics.previous_price().has_amount_micros() &&
        specifics.previous_price().amount_micros() >= 0) {
      num_price_drops++;
    }
  }
  return num_price_drops;
}

- (void)getClassificationResult:
            (const segmentation_platform::PredictionOptions&)options
                   inputContext:
                       (scoped_refptr<segmentation_platform::InputContext>)
                           inputContext {
  __weak MagicStackRankingModel* weakSelf = self;
  if (IsMagicStackSurfaceAwareRankingEnabled()) {
    _segmentationService->GetAnnotatedNumericResult(
        segmentation_platform::kIosModuleRankerKey, options, inputContext,
        base::BindOnce(
            [](__typeof(self) strongSelf,
               const segmentation_platform::AnnotatedNumericResult& result) {
              [strongSelf didReceiveNumericSegmentationResult:result];
            },
            weakSelf));
    return;
  }
  _segmentationService->GetClassificationResult(
      segmentation_platform::kIosModuleRankerKey, options, inputContext,
      base::BindOnce(
          ^(const segmentation_platform::ClassificationResult& result) {
            weakSelf.hasReceivedMagicStackResponse = YES;
            [weakSelf didReceiveSegmentationServiceResult:result];
          }));
}

// Applies surface-aware additive score boosts to `result` and updates the Magic
// Stack module order.
- (void)didReceiveNumericSegmentationResult:
    (const segmentation_platform::AnnotatedNumericResult&)result {
  self.hasReceivedMagicStackResponse = YES;
  if (result.status != segmentation_platform::PredictionStatus::kSucceeded) {
    return;
  }

  base::flat_map<std::string, float> rawScores = result.GetAllResults();
  if (rawScores.empty()) {
    return;
  }

  _rawSegmentationScores = std::move(rawScores);
  [self updateMagicStackOrder:[self computeSurfaceAwareMagicStackOrder]];
}

// Computes the ranked permanent module order from `_rawSegmentationScores`
// using the active surface and current mediator state.
- (NSMutableArray<NSNumber*>*)computeSurfaceAwareMagicStackOrder {
  BOOL isStartSurface = [self.homeStartDataSource isStartSurface];
  std::vector<std::pair<ContentSuggestionsModuleType, double>> scoredModules;
  scoredModules.reserve(_rawSegmentationScores.size());
  for (const auto& [label, rawScore] : _rawSegmentationScores) {
    std::optional<ContentSuggestionsModuleType> moduleType =
        ModuleTypeForSegmentationLabel(label);
    if (!moduleType.has_value()) {
      continue;
    }
    double adjustedScore =
        rawScore + [self scoreOffsetForModuleType:*moduleType
                                   isStartSurface:isStartSurface];
    scoredModules.emplace_back(*moduleType, adjustedScore);
  }

  std::stable_sort(
      scoredModules.begin(), scoredModules.end(),
      [](const auto& a, const auto& b) { return a.second > b.second; });

  NSMutableArray<NSNumber*>* magicStackOrder = [NSMutableArray array];
  for (const auto& [moduleType, score] : scoredModules) {
    [magicStackOrder addObject:@(int(moduleType))];
  }
  if (IsLevelUpEnabled() &&
      ![magicStackOrder
          containsObject:@(int(ContentSuggestionsModuleType::kLevelUp))]) {
    [magicStackOrder addObject:@(int(ContentSuggestionsModuleType::kLevelUp))];
  }
  return magicStackOrder;
}

// Returns the additive score offset applied to `moduleType` based on its card
// intent and whether the active surface is Start or NTP.
- (double)scoreOffsetForModuleType:(ContentSuggestionsModuleType)moduleType
                    isStartSurface:(BOOL)isStartSurface {
  switch (CardIntentForModuleType(moduleType)) {
    case MagicStackCardIntent::kResume: {
      if (!isStartSurface) {
        return 0.0;
      }
      double offset = kMagicStackStartSurfaceResumeBoost.Get();
      // Synced cross-device tabs can receive an extra Start boost. Guard
      // `tabConfig` explicitly because `kLastSyncedTab == 0`.
      TabResumptionConfig* tabConfig = _tabResumptionMediator.itemConfig;
      BOOL isCrossDeviceTabResumption =
          moduleType == ContentSuggestionsModuleType::kTabResumption &&
          tabConfig &&
          tabConfig.itemType == TabResumptionItemType::kLastSyncedTab;
      if (isCrossDeviceTabResumption) {
        offset += kMagicStackStartSurfaceCrossDeviceBoost.Get();
      }
      return offset;
    }
    case MagicStackCardIntent::kAccelerate:
      return isStartSurface ? 0.0 : kMagicStackNTPAccelerateBoost.Get();
    case MagicStackCardIntent::kNeutral:
      return 0.0;
  }
  NOTREACHED();
}

- (void)didReceiveSegmentationServiceResult:
    (const segmentation_platform::ClassificationResult&)result {
  if (result.status != segmentation_platform::PredictionStatus::kSucceeded) {
    return;
  }

  NSMutableArray<NSNumber*>* magicStackOrder = [NSMutableArray array];
  for (const std::string& label : result.ordered_labels) {
    std::optional<ContentSuggestionsModuleType> moduleType =
        ModuleTypeForSegmentationLabel(label);
    if (!moduleType.has_value()) {
      continue;
    }
    [magicStackOrder addObject:@(int(*moduleType))];
  }
  [self updateMagicStackOrder:magicStackOrder];
}

// Publishes the ranked permanent `magicStackOrder` from segmentation and
// notifies the delegate.
- (void)updateMagicStackOrder:(NSMutableArray<NSNumber*>*)magicStackOrder {
  if (IsLevelUpEnabled() &&
      ![magicStackOrder
          containsObject:@(int(ContentSuggestionsModuleType::kLevelUp))]) {
    [magicStackOrder addObject:@(int(ContentSuggestionsModuleType::kLevelUp))];
  }

  _magicStackOrderFromSegmentationReceived = YES;
  _magicStackOrderFromSegmentation = magicStackOrder;
  _latestMagicStackConfigOrder = [self latestMagicStackConfigRank];
  [self.delegate magicStackRankingModel:self
               didGetLatestRankingOrder:_latestMagicStackConfigOrder];
}

- (NSArray<MagicStackModule*>*)latestMagicStackConfigRank {
  NSMutableArray<MagicStackModule*>* magicStackOrder = [NSMutableArray array];

  // Always add Set Up List at the front.
  if ([_setUpListMediator shouldShowSetUpList]) {
    [magicStackOrder addObjectsFromArray:[_setUpListMediator setUpListConfigs]];
  }
  // Currently assume ephemeral cards are always added to the front of the Magic
  // Stack when it can show.
  switch (_ephemeralCardToShow) {
    case ContentSuggestionsModuleType::kPriceTrackingPromo:
      if (_priceTrackingPromoMediator &&
          _priceTrackingPromoMediator.priceTrackingPromoConfigToShow) {
        [magicStackOrder addObject:_priceTrackingPromoMediator
                                       .priceTrackingPromoConfigToShow];
      }
      break;
    case ContentSuggestionsModuleType::kSendTabPromo:
      if (_sendTabPromoMediator &&
          _sendTabPromoMediator.sendTabPromoConfigToShow) {
        [magicStackOrder
            addObject:_sendTabPromoMediator.sendTabPromoConfigToShow];
      }
      break;
    case ContentSuggestionsModuleType::kTips:
    case ContentSuggestionsModuleType::kTipsWithProductImage:
    case ContentSuggestionsModuleType::kTipsNTPThemeActionable: {
      if (_tipsMediator && _tipsMediator.activeConfig) {
        [magicStackOrder addObject:_tipsMediator.activeConfig];
      }
      break;
    }
    case ContentSuggestionsModuleType::kAppBundlePromo:
      if (_appBundlePromoMediator && _appBundlePromoMediator.config) {
        [magicStackOrder addObject:_appBundlePromoMediator.config];
      }
      break;
    case ContentSuggestionsModuleType::kDefaultBrowser:
      if (_defaultBrowserMediator) {
        [magicStackOrder addObject:_defaultBrowserMediator.config];
      }
      break;
    case ContentSuggestionsModuleType::kLevelUp: {
      if (IsLevelUpEnabled()) {
        LevelUpConfig* config = [self createLevelUpConfig];
        if (config) {
          [magicStackOrder addObject:config];
        }
      }
      break;
    }
    default:
      break;
  }
  for (NSNumber* moduleNumber in _magicStackOrderFromSegmentation) {
    ContentSuggestionsModuleType moduleType =
        (ContentSuggestionsModuleType)[moduleNumber intValue];
    switch (moduleType) {
      case ContentSuggestionsModuleType::kMostVisited: {
        break;
      }
      case ContentSuggestionsModuleType::kTabResumption:
        if (![self shouldShowTabResumption]) {
          break;
        }
        [magicStackOrder addObject:_tabResumptionMediator.itemConfig];
        break;
      case ContentSuggestionsModuleType::kSafetyCheck: {
        // Handles adding Safety Check to Magic Stack. Disables/hides if:
        // - Manually disabled or disabled via preferences.
        // - No current or previous issues, to avoid consistently displaying the
        // "All Safe" state and taking up carousel space for other modules.
        // - Irrelevant modules are hidden and it's not the first ranked module.
        if (safety_check_prefs::IsSafetyCheckInMagicStackDisabled(
                _prefService)) {
          base::UmaHistogramEnumeration(
              kIOSSafetyCheckMagicStackHiddenReason,
              IOSSafetyCheckHiddenReason::kManuallyDisabled);
          break;
        }

        int previousIssuesCount = _prefService->GetInteger(
            prefs::kHomeCustomizationMagicStackSafetyCheckIssuesCount);

        int issuesCount =
            [_safetyCheckMediator.safetyCheckConfig numberOfIssues];

        BOOL hidden = ShouldHideSafetyCheckModuleIfNoIssues() &&
                      (previousIssuesCount == 0) &&
                      (previousIssuesCount == issuesCount);

        if (hidden) {
          base::UmaHistogramEnumeration(kIOSSafetyCheckMagicStackHiddenReason,
                                        IOSSafetyCheckHiddenReason::kNoIssues);
          break;
        }

        [magicStackOrder addObject:_safetyCheckMediator.safetyCheckConfig];

        break;
      }
      case ContentSuggestionsModuleType::kShortcuts:
        [magicStackOrder addObject:_shortcutsMediator.shortcutsConfig];
        break;
      case ContentSuggestionsModuleType::kShopCard:
        if (_shopCardMediator && _shopCardMediator.shopCardItemToShow) {
          [magicStackOrder addObject:_shopCardMediator.shopCardItemToShow];
        }
        break;
      case ContentSuggestionsModuleType::kLevelUp: {
        if ([self shouldShowLevelUp]) {
          LevelUpConfig* config = [self createLevelUpConfig];
          if (config) {
            [magicStackOrder addObject:config];
          }
        }
        break;
      }
      default:
        // These module types should not have been added by the logic
        // receiving the order list from Segmentation.
        NOTREACHED();
    }
  }
  return magicStackOrder;
}

// Returns NO if client is expecting the order from Segmentation and it has not
// returned yet.
- (BOOL)isMagicStackOrderReady {
  return _magicStackOrderFromSegmentationReceived;
}

// Shows the tab resumption tile with the given `item` configuration.
- (void)showTabResumptionWithItem:(TabResumptionConfig*)config {
  if (tab_resumption_prefs::IsLastOpenedURL(config.tabURL, _prefService)) {
    return;
  }

  if (![self isMagicStackOrderReady]) {
    return;
  }
  if (IsMagicStackSurfaceAwareRankingEnabled() &&
      !_rawSegmentationScores.empty() && config &&
      config.itemType == TabResumptionItemType::kLastSyncedTab) {
    _magicStackOrderFromSegmentation =
        [self computeSurfaceAwareMagicStackOrder];
  }
  NSArray<MagicStackModule*>* rank = [self latestMagicStackConfigRank];
  NSUInteger index = [rank indexOfObject:config];
  _latestMagicStackConfigOrder = rank;
  [self.delegate magicStackRankingModel:self
                          didInsertItem:config
                                atIndex:index];
}

// Returns YES if the tab resumption module should added into the Magic Stack.
- (BOOL)shouldShowTabResumption {
  return !tab_resumption_prefs::IsTabResumptionDisabled(_prefService) &&
         _tabResumptionMediator.itemConfig;
}

// Returns `YES` if Lens is enabled.
- (BOOL)isLensEnabled {
  bool isGoogleDefaultSearchProvider =
      search::DefaultSearchProviderIsGoogle(_templateURLService);

  return lens_availability::CheckAndLogAvailabilityForLensEntryPoint(
      LensEntrypoint::NewTabPage, isGoogleDefaultSearchProvider);
}

// Returns `YES` if the user's account and enterprise policy allow showing the
// Gemini Magic Stack tip.
- (BOOL)isGeminiAccountAndPolicyEligible {
  if (!gemini::GeminiAllowedByPolicy(_prefService)) {
    return NO;
  }

  if (_authService && _authService->HasPrimaryIdentity()) {
    // `_geminiService` can be null when Gemini is unavailable for the current
    // profile or test environment.
    if (!_geminiService) {
      return NO;
    }
    _geminiService->CheckGeminiEnterpriseEligibilityIfNeeded();
    return _geminiService->IsProfileEligibleForGemini();
  }

  // Signed-out users are eligible when sign-in is enabled. Do not check
  // `AccountCapabilities` on device accounts since they are unavailable on iOS.
  return _authService && _authService->SigninEnabled();
}

// Returns YES if all tasks in `category` are completed.
- (BOOL)isCategoryCompleted:(LevelUpTaskCategory)category {
  if (!_levelUpService) {
    return YES;
  }
  for (const auto& [type, taskInfo] : _levelUpService->GetTasks()) {
    if (taskInfo->GetCategory() == category &&
        !_levelUpService->IsTaskCompleted(type)) {
      return NO;
    }
  }
  return YES;
}

// Returns the category for the Level Up card based on the latest completed
// task.
- (std::optional<LevelUpTaskCategory>)levelUpCategory {
  const base::ListValue& completedTasks =
      _prefService->GetList(prefs::kLevelUpCompletedTasks);
  if (!completedTasks.empty()) {
    std::string latestTaskId = completedTasks.back().GetString();
    for (const auto& [type, taskInfo] : _levelUpService->GetTasks()) {
      if (TaskTypeToString(type) == latestTaskId) {
        LevelUpTaskCategory latestCategory = taskInfo->GetCategory();
        if (![self isCategoryCompleted:latestCategory]) {
          return latestCategory;
        }
      }
    }
  }

  // If the latest category was fully completed, find the first category with
  // incomplete tasks.
  std::vector<LevelUpTaskCategory> categories = {
      LevelUpTaskCategory::kProductivity, LevelUpTaskCategory::kSearch,
      LevelUpTaskCategory::kSafety};

  for (LevelUpTaskCategory category : categories) {
    if (![self isCategoryCompleted:category]) {
      return category;
    }
  }

  // If all categories are completed, return empty so the card won't
  // be shown.
  return std::nullopt;
}

// Returns the title for the given `category`.
- (NSString*)titleForCategory:(LevelUpTaskCategory)category {
  switch (category) {
    case LevelUpTaskCategory::kProductivity:
      return l10n_util::GetNSString(IDS_IOS_LEVEL_UP_PRODUCTIVITY_TITLE);
    case LevelUpTaskCategory::kSearch:
      return l10n_util::GetNSString(IDS_IOS_LEVEL_UP_SEARCH_TITLE);
    case LevelUpTaskCategory::kSafety:
      return l10n_util::GetNSString(IDS_IOS_LEVEL_UP_SAFETY_TITLE);
  }
}

// Returns YES if the Level Up module should be added into the Magic Stack.
- (BOOL)shouldShowLevelUp {
  return IsLevelUpEnabled() && _prefService &&
         _prefService->GetBoolean(prefs::kLevelUpOptIn);
}

// Returns the configured LevelUpConfig if incomplete tasks exist, or nil
// otherwise.
- (LevelUpConfig*)createLevelUpConfig {
  if (![self shouldShowLevelUp]) {
    return nil;
  }
  std::optional<LevelUpTaskCategory> category = [self levelUpCategory];
  if (!category) {
    return nil;
  }
  auto [remaining, total] = _levelUpService->GetTasksRemainingForNextLevel();
  LevelUpConfig* config = [[LevelUpConfig alloc] init];
  config.titleText = [self titleForCategory:*category];
  config.descriptionText = l10n_util::GetPluralNSStringF(
      IDS_IOS_LEVEL_UP_TASKS_REMAINING, remaining);
  config.progressTotal = total;
  config.progressCompleted = total - remaining;
  config.commandHandler = self.levelUpHandler;
  return config;
}

#pragma mark - Testing category methods
- (int)getNumPriceDropsForTesting:
    (std::vector<const bookmarks::BookmarkNode*>)subscriptions {
  return [self getNumPriceDrops:subscriptions];
}

@end
