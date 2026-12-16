// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/content_suggestions/most_visited_tiles/coordinator/most_visited_tiles_mediator.h"

#import <algorithm>
#import <optional>

#import "base/apple/foundation_util.h"
#import "base/callback_list.h"
#import "base/check.h"
#import "base/ios/ios_util.h"
#import "base/memory/raw_ptr.h"
#import "base/metrics/user_metrics.h"
#import "base/strings/sys_string_conversions.h"
#import "base/task/cancelable_task_tracker.h"
#import "base/time/time.h"
#import "base/values.h"
#import "components/feature_engagement/public/event_constants.h"
#import "components/feature_engagement/public/feature_constants.h"
#import "components/feature_engagement/public/tracker.h"
#import "components/history/core/browser/history_service.h"
#import "components/ntp_tiles/metrics.h"
#import "components/ntp_tiles/most_visited_sites.h"
#import "components/ntp_tiles/ntp_tile.h"
#import "components/ntp_tiles/pref_names.h"
#import "components/ntp_tiles/tile_source.h"
#import "components/prefs/pref_change_registrar.h"
#import "components/prefs/pref_service.h"
#import "components/search_engines/util.h"
#import "components/strings/grit/components_strings.h"
#import "components/url_formatter/url_fixer.h"
#import "ios/chrome/browser/aim/model/ai_mode_button_service_ios.h"
#import "ios/chrome/browser/content_suggestions/coordinator/content_suggestions_delegate.h"
#import "ios/chrome/browser/content_suggestions/model/content_suggestions_metrics_recorder.h"
#import "ios/chrome/browser/content_suggestions/most_visited_tiles/public/metrics.h"
#import "ios/chrome/browser/content_suggestions/most_visited_tiles/ui/most_visited_item.h"
#import "ios/chrome/browser/content_suggestions/most_visited_tiles/ui/most_visited_tile_view.h"
#import "ios/chrome/browser/content_suggestions/most_visited_tiles/ui/most_visited_tiles_config.h"
#import "ios/chrome/browser/content_suggestions/public/content_suggestions_constants.h"
#import "ios/chrome/browser/content_suggestions/ui/cells/content_suggestions_tile_constants.h"
#import "ios/chrome/browser/content_suggestions/ui/cells/content_suggestions_tile_saver.h"
#import "ios/chrome/browser/content_suggestions/ui/content_suggestions_actions_provider.h"
#import "ios/chrome/browser/content_suggestions/ui/content_suggestions_commands.h"
#import "ios/chrome/browser/content_suggestions/ui/content_suggestions_consumer.h"
#import "ios/chrome/browser/favicon/ui_bundled/favicon_attributes_provider.h"
#import "ios/chrome/browser/favicon/ui_bundled/favicon_attributes_with_payload.h"
#import "ios/chrome/browser/menu/ui_bundled/browser_action_factory.h"
#import "ios/chrome/browser/net/model/crurl.h"
#import "ios/chrome/browser/ntp/ui_bundled/new_tab_page_actions_delegate.h"
#import "ios/chrome/browser/ntp/ui_bundled/new_tab_page_feature.h"
#import "ios/chrome/browser/ntp/ui_bundled/new_tab_page_utils.h"
#import "ios/chrome/browser/ntp_tiles/model/most_visited_sites_observer_bridge.h"
#import "ios/chrome/browser/policy/model/policy_util.h"
#import "ios/chrome/browser/shared/model/application_context/application_context.h"
#import "ios/chrome/browser/shared/model/prefs/pref_names.h"
#import "ios/chrome/browser/shared/model/utils/observable_boolean.h"
#import "ios/chrome/browser/shared/public/commands/help_commands.h"
#import "ios/chrome/browser/shared/public/commands/snackbar_commands.h"
#import "ios/chrome/browser/shared/public/features/features.h"
#import "ios/chrome/browser/shared/public/snackbar/snackbar_message.h"
#import "ios/chrome/browser/shared/public/snackbar/snackbar_message_action.h"
#import "ios/chrome/browser/shared/ui/util/rtl_geometry.h"
#import "ios/chrome/browser/shared/ui/util/uikit_ui_util.h"
#import "ios/chrome/browser/url_loading/model/url_loading_browser_agent.h"
#import "ios/chrome/browser/url_loading/model/url_loading_params.h"
#import "ios/chrome/common/app_group/app_group_constants.h"
#import "ios/chrome/common/ui/favicon/favicon_attributes.h"
#import "ios/chrome/grit/ios_strings.h"
#import "ui/base/device_form_factor.h"
#import "ui/base/l10n/l10n_util_mac.h"

namespace {

using l10n_util::GetNSString;
using ntp_tiles::TileSource;

// Maximum number of most visited tiles fetched that are not pinned sites.
const NSInteger kMaxNumNonCustomMostVisitedTiles = 4;


// Size below which the provider returns a colored tile instead of an image.
const CGFloat kMagicStackMostVisitedFaviconMinimalSize = 18;

// Number of repeating visits of a site to trigger an in-product help.
const int kRepeatingVisitsToTriggerIPH = 3;

// Returns YES if an in-product help should be triggered, based on the result of
// querying visits of a URL.
BOOL ShouldTriggerIPHForURLVisits(history::QueryURLAndVisitsResult result) {
  if (!result.success || result.visits.size() < kRepeatingVisitsToTriggerIPH) {
    return NO;
  }
  base::Time earliest_visit_time = result.visits.back().visit_time;
  return (base::Time::Now() - earliest_visit_time) < base::Days(7);
}

// Fix up and validate the `url`. If the url is invalid, return an empty URL.
GURL GetValidUrl(NSString* urlString) {
  GURL fixedUpURL = url_formatter::FixupURL(base::SysNSStringToUTF8(urlString),
                                            std::string());
  if ((fixedUpURL.IsStandard() || fixedUpURL.SchemeIs("chrome")) &&
      fixedUpURL.is_valid()) {
    return fixedUpURL;
  }
  return GURL();
}

// Returns the number of custom links in `items` before `target_index`.
NSUInteger CountCustomLinksBefore(NSArray<MostVisitedItem*>* items,
                                  NSUInteger target_index) {
  NSUInteger count = 0;
  for (NSUInteger i = 0; i < target_index && i < items.count; i++) {
    if (items[i].source == TileSource::CUSTOM_LINKS) {
      count++;
    }
  }
  return count;
}

}  // namespace

@interface MostVisitedTilesMediator () <ContentSuggestionsActionsProvider,
                                        MostVisitedSitesObserving>
@end

@implementation MostVisitedTilesMediator {
  std::unique_ptr<ntp_tiles::MostVisitedSites> _mostVisitedSites;
  std::unique_ptr<ntp_tiles::MostVisitedSitesObserverBridge> _mostVisitedBridge;
  FaviconAttributesProvider* _mostVisitedAttributesProvider;
  std::map<GURL, FaviconCompletionHandler> _mostVisitedFetchFaviconCallbacks;
  NSMutableArray<MostVisitedItem*>* _freshMostVisitedItems;
  // Last set of tiles received from `MostVisitedSites`.
  std::optional<ntp_tiles::NTPTilesVector> _lastMostVisitedTiles;
  // Most visited items from the `MostVisitedSites` service currently displayed.
  MostVisitedTilesConfig* _mostVisitedConfig;
  // Whether incognito mode is available.
  BOOL _incognitoAvailable;
  BOOL _recordedPageImpression;
  raw_ptr<history::HistoryService> _historyService;
  raw_ptr<PrefService> _prefService;
  PrefChangeRegistrar _prefChangeRegistrar;
  raw_ptr<UrlLoadingBrowserAgent> _URLLoadingBrowserAgent;
  raw_ptr<ChromeAccountManagerService> _accountManagerService;
  raw_ptr<feature_engagement::Tracker> _engagementTracker;
  raw_ptr<AIModeButtonServiceIOS> _aiModeButtonService;
  base::CallbackListSubscription _aiModeButtonStateSubscription;
  LayoutGuideCenter* _layoutGuideCenter;
  // The last snackbar message displayed that is related to the most visited
  // tiles.
  NSString* _lastSnackbarMessage;
  // Tracker for cancellable tasks initiated by the mediator.
  base::CancelableTaskTracker _cancelableTaskTracker;
}

- (instancetype)
    initWithMostVisitedSite:
        (std::unique_ptr<ntp_tiles::MostVisitedSites>)mostVisitedSites
             historyService:(history::HistoryService*)historyService
                prefService:(PrefService*)prefService
           largeIconService:(favicon::LargeIconService*)largeIconService
             largeIconCache:(LargeIconCache*)largeIconCache
     URLLoadingBrowserAgent:(UrlLoadingBrowserAgent*)URLLoadingBrowserAgent
      accountManagerService:(ChromeAccountManagerService*)accountManagerService
          engagementTracker:(feature_engagement::Tracker*)engagementTracker
          layoutGuideCenter:(LayoutGuideCenter*)layoutGuideCenter
        aiModeButtonService:(AIModeButtonServiceIOS*)aiModeButtonService {
  self = [super init];
  if (self) {
    CHECK(historyService);
    CHECK(engagementTracker);
    _prefService = prefService;
    _prefChangeRegistrar.Init(_prefService);
    _URLLoadingBrowserAgent = URLLoadingBrowserAgent;
    if (GetAimButtonRefactorArm() == AimButtonRefactorArm::kAimAsMvt) {
      _aiModeButtonService = aiModeButtonService;
      if (_aiModeButtonService) {
        __weak __typeof(self) weakSelf = self;
        _aiModeButtonStateSubscription =
            _aiModeButtonService->RegisterStateChangedCallback(
                base::BindRepeating(^{
                  [weakSelf updateAIMAvailability];
                }));
      }
    }
    _accountManagerService = accountManagerService;
    _historyService = historyService;
    _engagementTracker = engagementTracker;
    _layoutGuideCenter = layoutGuideCenter;
    _incognitoAvailable = !IsIncognitoModeDisabled(prefService);
    _mostVisitedAttributesProvider = [[FaviconAttributesProvider alloc]
        initWithFaviconSize:kMagicStackFaviconWidth
             minFaviconSize:kMagicStackMostVisitedFaviconMinimalSize
           largeIconService:largeIconService];
    // Set a cache only for the Most Visited provider, as the cache is
    // overwritten for every new results and the size of the favicon fetched for
    // the suggestions is much smaller.
    _mostVisitedAttributesProvider.cache = largeIconCache;

    _mostVisitedSites = std::move(mostVisitedSites);
    _mostVisitedBridge =
        std::make_unique<ntp_tiles::MostVisitedSitesObserverBridge>(
            self, _mostVisitedSites.get());
    _mostVisitedSites->EnableTileTypes(
        ntp_tiles::MostVisitedSites::EnableTileTypesOptions()
            .with_top_sites(true)
            .with_custom_links(true));
    _mostVisitedSites->AddMostVisitedURLsObserver(
        _mostVisitedBridge.get(), kContentSuggestionsMostVisitedTilesMax,
        kMaxNumNonCustomMostVisitedTiles);
  }
  return self;
}

#pragma mark - Public

- (void)disconnect {
  if (_lastSnackbarMessage) {
    [self.snackbarHandler dismissSnackbarWithMessage:_lastSnackbarMessage
                                            animated:YES];
  }
  _cancelableTaskTracker.TryCancelAll();
  if (GetAimButtonRefactorArm() == AimButtonRefactorArm::kAimAsMvt) {
    _aiModeButtonStateSubscription = {};
    _aiModeButtonService = nullptr;
  }
  _mostVisitedBridge.reset();
  _mostVisitedSites.reset();
  _lastMostVisitedTiles.reset();
  _mostVisitedAttributesProvider = nil;
  _historyService = nullptr;
  _engagementTracker = nullptr;
  _accountManagerService = nullptr;
  _URLLoadingBrowserAgent = nullptr;
  _prefChangeRegistrar.RemoveAll();
  _prefService = nullptr;
}

- (void)refreshMostVisitedTiles {
  // Refresh in case there are new MVT to show.
  _mostVisitedSites->Refresh();
}

- (void)disableModule {
  _prefService->SetBoolean(ntp_tiles::prefs::kMostVisitedHomeModuleEnabled,
                           false);
}

#pragma mark - Accessors & Mutators

- (void)setConsumer:(id<ContentSuggestionsConsumer>)consumer {
  _consumer = consumer;
  if (IsNTPRedesignEnabled() && _consumer && _mostVisitedConfig) {
    [_consumer setMostVisitedTilesConfig:_mostVisitedConfig];
  }
}

#pragma mark - MostVisitedSitesObserving

- (void)mostVisitedSites:(ntp_tiles::MostVisitedSites*)mostVisitedSites
          didUpdateTiles:(const ntp_tiles::NTPTilesVector&)tiles {
  // This is used by the shortcuts widget.
  content_suggestions_tile_saver::SaveMostVisitedToDisk(
      tiles, _mostVisitedAttributesProvider,
      app_group::ShortcutsWidgetFaviconsFolder(), _accountManagerService);
  _lastMostVisitedTiles = tiles;
  BOOL showAimTile = [self buildMostVisitedItemsFromTiles:tiles];

  if (tiles.size() && !_recordedPageImpression) {
    _recordedPageImpression = YES;
    [self recordMostVisitedTilesDisplayed];
    ntp_tiles::metrics::RecordPageImpression(tiles.size());
    if (GetAimButtonRefactorArm() == AimButtonRefactorArm::kAimAsMvt) {
      if (_aiModeButtonService) {
        _aiModeButtonService->RecordEntrypointShown(showAimTile);
      }
    }
  }
}

- (void)mostVisitedSites:(ntp_tiles::MostVisitedSites*)mostVisitedSites
    didUpdateFaviconForURL:(const GURL&)siteURL {
  // This is used by the shortcuts widget.
  content_suggestions_tile_saver::UpdateSingleFavicon(
      siteURL, _mostVisitedAttributesProvider,
      app_group::ShortcutsWidgetFaviconsFolder(), _accountManagerService);

  for (MostVisitedItem* item in _mostVisitedConfig.mostVisitedItems) {
    if (item.URL == siteURL) {
      FaviconCompletionHandler completion =
          _mostVisitedFetchFaviconCallbacks[siteURL];
      if (completion) {
        [_mostVisitedAttributesProvider
            fetchFaviconAttributesForURL:siteURL
                              completion:completion];
      }
      return;
    }
  }
}

#pragma mark - ContentSuggestionsImageDataSource

- (void)fetchFaviconForURL:(const GURL&)URL
                completion:(FaviconCompletionHandler)completion {
  _mostVisitedFetchFaviconCallbacks[URL] = completion;
  [_mostVisitedAttributesProvider fetchFaviconAttributesForURL:URL
                                                    completion:completion];
}

#pragma mark - MostVisitedTilesCommands

- (void)mostVisitedTileTapped:(UIGestureRecognizer*)sender {
  MostVisitedTileView* mostVisitedView =
      static_cast<MostVisitedTileView*>(sender.view);
  MostVisitedItem* mostVisitedItem =
      base::apple::ObjCCastStrict<MostVisitedItem>(
          mostVisitedView.configuration);

  [self logMostVisitedOpening:mostVisitedItem atIndex:mostVisitedItem.index];

  GURL targetURL = [self navigableURLForItem:mostVisitedItem];
  UrlLoadParams params = UrlLoadParams::InCurrentTab(targetURL);
  params.web_params.transition_type = ui::PAGE_TRANSITION_AUTO_BOOKMARK;
  _URLLoadingBrowserAgent->Load(params);
}

- (void)moveMostVisitedItem:(MostVisitedItem*)item toIndex:(NSUInteger)index {
  if (GetAimButtonRefactorArm() == AimButtonRefactorArm::kAimAsMvt) {
    NSMutableArray<MostVisitedItem*>* reordered =
        [_mostVisitedConfig.mostVisitedItems mutableCopy];
    // Match by tile identity rather than pointer equality because
    // `MostVisitedTileView` copies its `MostVisitedItem` configuration.
    const TileSource itemSource = item.source;
    const GURL itemURL = item.URL;
    NSUInteger fromIndex =
        [reordered indexOfObjectPassingTest:^BOOL(MostVisitedItem* existingItem,
                                                  NSUInteger idx, BOOL* stop) {
          const TileSource existingSource = existingItem.source;
          if (itemSource == TileSource::AI_MODE) {
            return existingSource == TileSource::AI_MODE;
          }
          return existingSource == itemSource && existingItem.URL == itemURL;
        }];
    if (fromIndex == NSNotFound || fromIndex == index ||
        index >= reordered.count) {
      return;
    }
    MostVisitedItem* movingItem = reordered[fromIndex];

    NSUInteger fromCustomLinkIndex =
        CountCustomLinksBefore(reordered, fromIndex);

    [reordered removeObjectAtIndex:fromIndex];
    [reordered insertObject:movingItem atIndex:index];
    for (NSUInteger i = 0; i < reordered.count; i++) {
      reordered[i].index = static_cast<int>(i);
    }

    for (NSUInteger i = 0; i < reordered.count; i++) {
      if (reordered[i].source == TileSource::AI_MODE) {
        _prefService->SetInteger(prefs::kIosMostVisitedAiModeTileIndex,
                                 static_cast<int>(i));
        break;
      }
    }

    NSUInteger toCustomLinkIndex = CountCustomLinksBefore(reordered, index);

    if (movingItem.source == TileSource::AI_MODE ||
        fromCustomLinkIndex == toCustomLinkIndex) {
      _freshMostVisitedItems = reordered;
      [self useFreshMostVisited];
    } else {
      _mostVisitedSites->ReorderCustomLink(movingItem.URL, toCustomLinkIndex);
    }
  } else {
    _mostVisitedSites->ReorderCustomLink(item.URL, index);
  }

  RecordReorderUserAction();
  if (GetAimButtonRefactorArm() == AimButtonRefactorArm::kAimAsMvt) {
    if (item.source == TileSource::AI_MODE) {
      RecordAimTileMovedToIndex(static_cast<int>(index));
    }
  }

  // VoiceOver announcement.
  NSString* announcement = l10n_util::GetNSStringF(
      IDS_IOS_CONTENT_SUGGESTIONS_MOVE_ANNOUNCEMENT,
      base::SysNSStringToUTF16(item.title),
      base::SysNSStringToUTF16([NSString stringWithFormat:@"%lu", index + 1]));
  UIAccessibilityPostNotification(UIAccessibilityAnnouncementNotification,
                                  announcement);
}

- (void)openModalToAddPinnedSite {
  [self.contentSuggestionsHandler showPinnedSiteCreator];
  RecordAddSiteUserAction();
}

#pragma mark - ContentSuggestionsActionsProvider

- (NSArray<UIMenuElement*>*)defaultContextMenuElementsForItem:
                                (MostVisitedItem*)item
                                                     fromView:(UIView*)view {
  // Record that this context menu was shown to the user.
  RecordMenuShown(kMenuScenarioHistogramMostVisitedEntry);
  return [self actionsForItem:item fromView:view];
}

- (NSArray<UIAccessibilityCustomAction*>*)
    accessibilityCustomActionsForItem:(MostVisitedItem*)item
                             fromView:(UIView*)view {
  // Return no actions if the mediator has been disconnected.
  if (!_prefService) {
    return @[];
  }
  // Add actions from the context menu.
  NSArray<UIAction*>* actions = [self actionsForItem:item fromView:view];
  NSMutableArray<UIAccessibilityCustomAction*>* accessibilityActions =
      [[NSMutableArray alloc] init];
  __weak UIView* weakView = view;
  for (UIAction* action in actions) {
    if (action.attributes & UIMenuElementAttributesDisabled) {
      continue;
    }
    [accessibilityActions
        addObject:[[UIAccessibilityCustomAction alloc]
                       initWithName:action.title
                      actionHandler:^BOOL(
                          UIAccessibilityCustomAction* customAction) {
                        [action performWithSender:weakView target:nil];
                        return YES;
                      }]];
  }
  // Add reorder custom actions.
  if (item.isPinned) {
    __weak MostVisitedTilesMediator* weakSelf = self;
    NSUInteger index = static_cast<NSUInteger>(item.index);
    NSString* moveLeftTitle =
        GetNSString(IDS_IOS_CONTENT_SUGGESTIONS_MOVE_LEFT);
    NSString* moveRightTitle =
        GetNSString(IDS_IOS_CONTENT_SUGGESTIONS_MOVE_RIGHT);
    if (index > 0) {
      [accessibilityActions
          addObject:[[UIAccessibilityCustomAction alloc]
                         initWithName:UseRTLLayout() ? moveRightTitle
                                                     : moveLeftTitle
                        actionHandler:^BOOL(
                            UIAccessibilityCustomAction* customAction) {
                          [weakSelf moveMostVisitedItem:item toIndex:index - 1];
                          return YES;
                        }]];
    }
    NSArray<MostVisitedItem*>* items = _mostVisitedConfig.mostVisitedItems;
    if (index + 1 < items.count && items[index + 1].isPinned) {
      [accessibilityActions
          addObject:[[UIAccessibilityCustomAction alloc]
                         initWithName:UseRTLLayout() ? moveLeftTitle
                                                     : moveRightTitle
                        actionHandler:^BOOL(
                            UIAccessibilityCustomAction* customAction) {
                          [weakSelf moveMostVisitedItem:item toIndex:index + 1];
                          return YES;
                        }]];
    }
  }
  return accessibilityActions;
}

#pragma mark - MostVisitedTilesPinnedSiteMutator

- (PinnedSiteMutationResult)addPinnedSiteWithTitle:(NSString*)title
                                               URL:(NSString*)URL {
  GURL fixedUpURL = GetValidUrl(URL);
  if (fixedUpURL.is_empty()) {
    return PinnedSiteMutationResult::kURLInvalid;
  }
  if (!_mostVisitedSites->AddCustomLink(fixedUpURL,
                                        base::SysNSStringToUTF16(title))) {
    return PinnedSiteMutationResult::kURLExisted;
  }
  int oldAimIndex = -1;
  if (GetAimButtonRefactorArm() == AimButtonRefactorArm::kAimAsMvt &&
      IsAimZeroStateURL(fixedUpURL)) {
    oldAimIndex =
        _prefService->GetInteger(prefs::kIosMostVisitedAiModeTileIndex);
    _prefService->SetInteger(prefs::kIosMostVisitedAiModeTileIndex, -1);
  }
  _engagementTracker->NotifyEvent(
      feature_engagement::events::kIOSPinMVTSiteUsed);
  __weak MostVisitedTilesMediator* weakSelf = self;
  [self showSnackbarWithMessage:
            GetNSString(
                IDS_IOS_CONTENT_SUGGESTIONS_PIN_SITE_SNACKBAR_ADDED_AND_PINNED)
                     undoAction:^{
                       [weakSelf undoPinOrEditSiteWithOldAimIndex:oldAimIndex];
                       RecordSnackbarUndoUserAction(/*undo_pin=*/YES);
                     }];
  return PinnedSiteMutationResult::kSuccess;
}

- (PinnedSiteMutationResult)editPinnedSiteForURL:(NSString*)oldURL
                                       withTitle:(NSString*)title
                                             URL:(NSString*)newURL {
  GURL newKeyURL = GetValidUrl(newURL);
  if (newKeyURL.is_empty()) {
    return PinnedSiteMutationResult::kURLInvalid;
  }
  GURL oldKeyURL = GURL(base::SysNSStringToUTF8(oldURL));
  if (oldKeyURL == newKeyURL) {
    // Do not provide the new URL if only the title is changing.
    newKeyURL = GURL();
  }
  if (!_mostVisitedSites->UpdateCustomLink(oldKeyURL, newKeyURL,
                                           base::SysNSStringToUTF16(title))) {
    return PinnedSiteMutationResult::kURLExisted;
  }
  int oldAimIndex = -1;
  if (GetAimButtonRefactorArm() == AimButtonRefactorArm::kAimAsMvt &&
      IsAimZeroStateURL(newKeyURL)) {
    oldAimIndex =
        _prefService->GetInteger(prefs::kIosMostVisitedAiModeTileIndex);
    _prefService->SetInteger(prefs::kIosMostVisitedAiModeTileIndex, -1);
  }
  __weak MostVisitedTilesMediator* weakSelf = self;
  [self
      showSnackbarWithMessage:
          GetNSString(IDS_IOS_CONTENT_SUGGESTIONS_PIN_SITE_SNACKBAR_EDITS_SAVED)
                   undoAction:^{
                     [weakSelf undoPinOrEditSiteWithOldAimIndex:oldAimIndex];
                   }];
  return PinnedSiteMutationResult::kSuccess;
}

- (void)reactivateAIMTile {
  CHECK(IsAimAsMvtDebugReactivateEnabled());
  if (!_aiModeButtonService->IsButtonAvailable()) {
    return;
  }
  if (_prefService->GetInteger(prefs::kIosMostVisitedAiModeTileIndex) >= 0) {
    return;
  }
  if (_lastMostVisitedTiles.has_value()) {
    for (const ntp_tiles::NTPTile& tile : _lastMostVisitedTiles.value()) {
      if (tile.source == TileSource::CUSTOM_LINKS &&
          IsAimZeroStateURL(tile.url)) {
        return;
      }
    }
  }
  _prefService->SetInteger(prefs::kIosMostVisitedAiModeTileIndex, 0);
  if (_lastMostVisitedTiles.has_value()) {
    [self buildMostVisitedItemsFromTiles:_lastMostVisitedTiles.value()];
  }
}

#pragma mark - Private

// Open the URL corresponding to the `item` in a new tab, `incognito` or not.
// Animate the opening of a new tab from `point`.
// The item has to be a Most Visited item.
- (void)openNewTabWithMostVisitedItem:(MostVisitedItem*)item
                            incognito:(BOOL)incognito
                              atIndex:(NSInteger)index
                            fromPoint:(CGPoint)point {
  if (incognito && IsIncognitoModeDisabled(_prefService)) {
    // This should only happen when the policy changes while the option is
    // presented.
    return;
  }
  [self logMostVisitedOpening:item atIndex:index];
  [self openNewTabWithURL:[self navigableURLForItem:item]
                incognito:incognito
              originPoint:point];
}

// Pins or unpins the item to/from the most visited tile, depending on whether
// the item is already pinned or not.
- (void)pinOrUnpinMostVisited:(MostVisitedItem*)item {
  if (GetAimButtonRefactorArm() == AimButtonRefactorArm::kAimAsMvt) {
    if (item.source == TileSource::AI_MODE) {
      int oldAiIndex =
          _prefService->GetInteger(prefs::kIosMostVisitedAiModeTileIndex);
      _prefService->SetInteger(prefs::kIosMostVisitedAiModeTileIndex, -1);
      if (_lastMostVisitedTiles.has_value()) {
        [self buildMostVisitedItemsFromTiles:_lastMostVisitedTiles.value()];
      }
      RecordAimTileUnpinnedUserAction();

      __weak MostVisitedTilesMediator* weakSelf = self;
      [self showSnackbarWithMessage:
                GetNSString(
                    IDS_IOS_CONTENT_SUGGESTIONS_PIN_SITE_SNACKBAR_UNPINNED)
                         undoAction:^{
                           [weakSelf undoUnpinAIMTileWithIndex:oldAiIndex];
                           RecordSnackbarUndoUserAction(/*undo_pin=*/NO);
                         }];
      return;
    }
  }

  GURL url = item.URL;
  __weak MostVisitedTilesMediator* weakSelf = self;
  if (_mostVisitedSites->HasCustomLink(url)) {
    BOOL itemWasBeforeAim = NO;
    int oldAimIndex = -1;
    if (GetAimButtonRefactorArm() == AimButtonRefactorArm::kAimAsMvt) {
      NSUInteger aimIndex = [self indexOfAIMItem];
      itemWasBeforeAim =
          (aimIndex != NSNotFound && item.index < static_cast<int>(aimIndex));
      oldAimIndex =
          _prefService->GetInteger(prefs::kIosMostVisitedAiModeTileIndex);

      if (itemWasBeforeAim && oldAimIndex > 0) {
        _prefService->SetInteger(prefs::kIosMostVisitedAiModeTileIndex,
                                 oldAimIndex - 1);
      }
    }

    // Remove the custom link.
    if (_mostVisitedSites->DeleteCustomLink(url)) {
      [self showSnackbarWithMessage:
                GetNSString(
                    IDS_IOS_CONTENT_SUGGESTIONS_PIN_SITE_SNACKBAR_UNPINNED)
                         undoAction:^{
                           if (GetAimButtonRefactorArm() ==
                               AimButtonRefactorArm::kAimAsMvt) {
                             [weakSelf
                                 undoUnpinSiteWithOldAimIndex:oldAimIndex
                                             itemWasBeforeAim:itemWasBeforeAim];
                           } else {
                             [weakSelf undoLastPinAction];
                             RecordSnackbarUndoUserAction(/*undo_pin=*/NO);
                           }
                         }];
    } else if (GetAimButtonRefactorArm() == AimButtonRefactorArm::kAimAsMvt &&
               itemWasBeforeAim && oldAimIndex > 0) {
      _prefService->SetInteger(prefs::kIosMostVisitedAiModeTileIndex,
                               oldAimIndex);
    }
    return;
  }

  if (!_mostVisitedSites->AddCustomLink(url,
                                        base::SysNSStringToUTF16(item.title))) {
    return;
  }
  int oldAimIndex = -1;
  if (GetAimButtonRefactorArm() == AimButtonRefactorArm::kAimAsMvt &&
      IsAimZeroStateURL(url)) {
    oldAimIndex =
        _prefService->GetInteger(prefs::kIosMostVisitedAiModeTileIndex);
    _prefService->SetInteger(prefs::kIosMostVisitedAiModeTileIndex, -1);
  }
  _engagementTracker->NotifyEvent(
      feature_engagement::events::kIOSPinMVTSiteUsed);
  // Show snackbar message.
  [self showSnackbarWithMessage:
            GetNSString(IDS_IOS_CONTENT_SUGGESTIONS_PIN_SITE_SNACKBAR_PINNED)
                     undoAction:^{
                       [weakSelf undoPinOrEditSiteWithOldAimIndex:oldAimIndex];
                       RecordSnackbarUndoUserAction(/*undo_pin=*/YES);
                     }];
}

// Removes the most visited `item`.
- (void)removeMostVisited:(MostVisitedItem*)item {
  if (GetAimButtonRefactorArm() == AimButtonRefactorArm::kAimAsMvt) {
    if (item.source == TileSource::AI_MODE) {
      [self pinOrUnpinMostVisited:item];
      return;
    }
  }
  [ContentSuggestionsMetricsRecorder recordMostVisitedTileRemoved];
  [self blockMostVisitedURL:item.URL];
  __weak MostVisitedTilesMediator* weakSelf = self;
  [self showSnackbarWithMessage:GetNSString(
                                    IDS_IOS_NEW_TAB_MOST_VISITED_ITEM_REMOVED)
                     undoAction:^{
                       [weakSelf allowMostVisitedURL:item.URL];
                     }];
}

// Opens the modal for user to edit an existing pinned site on the most visited
// tiles.
- (void)openModalToEditPinnedSite:(MostVisitedItem*)item {
  [self.contentSuggestionsHandler showPinnedSiteEditorForItem:item];
}

// Shares `item` anchored at `view`.
- (void)shareMostVisitedItem:(MostVisitedItem*)item fromView:(UIView*)view {
  // Guard against a stale share action firing after the tile view is
  // deallocated, which would pass a nil popover anchor on iPad.
  if (!view) {
    return;
  }
  [self.contentSuggestionsDelegate shareURL:[self navigableURLForItem:item]
                                      title:item.title
                                   fromView:view];
}

- (NSArray<UIAction*>*)actionsForItem:(MostVisitedItem*)item
                             fromView:(UIView*)view {
  // Return no actions if the mediator has been disconnected.
  if (!_prefService) {
    return @[];
  }
  CHECK(self.actionFactory);
  NSMutableArray<UIAction*>* actions = [[NSMutableArray alloc] init];

  CGPoint centerPoint = [view.superview convertPoint:view.center toView:nil];

  __weak MostVisitedTilesMediator* weakSelf = self;
  __weak UIView* weakView = view;
  [actions addObject:[self.actionFactory actionToOpenInNewTabWithBlock:^{
             [weakSelf openNewTabWithMostVisitedItem:item
                                           incognito:NO
                                             atIndex:item.index
                                           fromPoint:centerPoint];
           }]];

  UIAction* incognitoAction =
      [self.actionFactory actionToOpenInNewIncognitoTabWithBlock:^{
        [weakSelf openNewTabWithMostVisitedItem:item
                                      incognito:YES
                                        atIndex:item.index
                                      fromPoint:centerPoint];
      }];

  if (IsIncognitoModeDisabled(_prefService)) {
    // Disable the "Open in Incognito" option if the incognito mode is
    // disabled.
    incognitoAction.attributes = UIMenuElementAttributesDisabled;
  }

  [actions addObject:incognitoAction];

  if (base::ios::IsMultipleScenesSupported()) {
    UIAction* newWindowAction = [self.actionFactory
        actionToOpenInNewWindowWithURL:[self navigableURLForItem:item]
                        activityOrigin:WindowActivityContentSuggestionsOrigin];
    [actions addObject:newWindowAction];
  }

  CrURL* URL = [[CrURL alloc] initWithGURL:[self navigableURLForItem:item]];
  [actions addObject:[self.actionFactory actionToCopyURL:URL]];

  [actions addObject:[self.actionFactory actionToShareWithBlock:^{
             [weakSelf shareMostVisitedItem:item fromView:weakView];
           }]];
  if (item.isPinned) {
    if (GetAimButtonRefactorArm() != AimButtonRefactorArm::kAimAsMvt ||
        item.source != TileSource::AI_MODE) {
      [actions addObject:[self.actionFactory
                             actionToEditPinnedSiteOnMostVisitedTileWithBlock:^{
                               [weakSelf openModalToEditPinnedSite:item];
                             }]];
    }
    [actions addObject:[self.actionFactory
                           actionToUnpinSiteFromMostVisitedTileWithBlock:^{
                             [weakSelf pinOrUnpinMostVisited:item];
                           }]];
  } else {
    [actions addObject:[self.actionFactory
                           actionToPinSiteToMostVisitedTileWithBlock:^{
                             [weakSelf pinOrUnpinMostVisited:item];
                           }]];
    [actions addObject:[self.actionFactory actionToRemoveWithBlock:^{
               [weakSelf removeMostVisited:item];
             }]];
  }

  return actions;
}

// Replaces the Most Visited items currently displayed by the most recent ones.
- (void)useFreshMostVisited {
  base::ListValue oldMostVisitedSites =
      _prefService->GetList(prefs::kIosLatestMostVisitedSites).Clone();
  base::ListValue freshMostVisitedSites;
  for (MostVisitedItem* item in _freshMostVisitedItems) {
    if (GetAimButtonRefactorArm() == AimButtonRefactorArm::kAimAsMvt) {
      if (item.source == TileSource::AI_MODE) {
        continue;
      }
    }
    freshMostVisitedSites.Append(item.URL.spec());
  }

  // Don't check for a change in the Most Visited Sites if the device doesn't
  // have any saved sites to begin with. This will not log for users with no
  // top sites that have a new top site, but the benefit of not logging for
  // new installs outweighs it.
  if (!oldMostVisitedSites.empty()) {
    [self lookForNewMostVisitedSite:freshMostVisitedSites
                oldMostVisitedSites:oldMostVisitedSites];
  }
  _prefService->SetList(prefs::kIosLatestMostVisitedSites,
                        std::move(freshMostVisitedSites));

  _mostVisitedConfig = [[MostVisitedTilesConfig alloc]
      initWithLayoutGuideCenter:_layoutGuideCenter];
  _mostVisitedConfig.imageDataSource = self;
  _mostVisitedConfig.commandHandler = self;
  _mostVisitedConfig.mostVisitedItems = _freshMostVisitedItems;

  [self.consumer setMostVisitedTilesConfig:_mostVisitedConfig];
  [self.contentSuggestionsDelegate contentSuggestionsWasUpdated];
  [self maybeDisplayIPH];
}

// Logs a histogram due to a Most Visited item being opened.
- (void)logMostVisitedOpening:(MostVisitedItem*)item
                      atIndex:(NSInteger)mostVisitedIndex {
  [ContentSuggestionsMetricsRecorder
      recordMostVisitedTileOpened:item
                          atIndex:mostVisitedIndex];
  if (GetAimButtonRefactorArm() == AimButtonRefactorArm::kAimAsMvt) {
    if (item.source == TileSource::AI_MODE) {
      RecordAimTileTappedAtIndex(static_cast<int>(mostVisitedIndex));
      [self.NTPActionsDelegate aimInMostVisitedOpened];
      return;
    }
  }
  [self.NTPActionsDelegate mostVisitedTileOpened];
}

// Opens the `URL` in a new tab `incognito` or not. `originPoint` is the origin
// of the new tab animation if the tab is opened in background, in window
// coordinates.
- (void)openNewTabWithURL:(const GURL&)URL
                incognito:(BOOL)incognito
              originPoint:(CGPoint)originPoint {
  // Open the tab in background if it is non-incognito only.
  UrlLoadParams params = UrlLoadParams::InNewTab(URL);
  params.SetInBackground(!incognito);
  params.in_incognito = incognito;
  params.append_to = OpenPosition::kCurrentTab;
  params.origin_point = originPoint;
  _URLLoadingBrowserAgent->Load(params);
}

- (void)blockMostVisitedURL:(GURL)URL {
  _mostVisitedSites->AddOrRemoveBlockedUrl(URL, true);
  [self useFreshMostVisited];
}

- (void)allowMostVisitedURL:(GURL)URL {
  _mostVisitedSites->AddOrRemoveBlockedUrl(URL, false);
  [self useFreshMostVisited];
}

// Updates `prefs::kIosSyncSegmentsNewTabPageDisplayCount` with the number of
// remaining New Tab Page displays that include synced history in the Most
// Visited Tiles.
- (void)recordMostVisitedTilesDisplayed {
  const int displayCount =
      _prefService->GetInteger(prefs::kIosSyncSegmentsNewTabPageDisplayCount) +
      1;

  _prefService->SetInteger(prefs::kIosSyncSegmentsNewTabPageDisplayCount,
                           displayCount);
}

// Logs a User Action if `freshMostVisitedSites` has at least one site that
// isn't in `oldMostVisitedSites`.
- (void)lookForNewMostVisitedSite:(const base::ListValue&)freshMostVisitedSites
              oldMostVisitedSites:(const base::ListValue&)oldMostVisitedSites {
  for (const auto& freshSiteURLValue : freshMostVisitedSites) {
    BOOL freshSiteInOldList = NO;
    for (const auto& oldSiteURLValue : oldMostVisitedSites) {
      if (freshSiteURLValue.GetString() == oldSiteURLValue.GetString()) {
        freshSiteInOldList = YES;
        break;
      }
    }
    if (!freshSiteInOldList) {
      // Reset impressions since freshness.
      _prefService->SetInteger(
          prefs::kIosMagicStackSegmentationMVTImpressionsSinceFreshness, 0);
      base::RecordAction(
          base::UserMetricsAction("IOSMostVisitedTopSitesChanged"));
      return;
    }
  }
}

// Undo the last action that adds/removes/edits a pinned site.
- (void)undoLastPinAction {
  _mostVisitedSites->UndoCustomLinkAction();
}

// Converts a ntp_tiles::NTPTile `tile` to a MostVisitedItem
// with a `sectionInfo`.
- (MostVisitedItem*)convertNTPTile:(const ntp_tiles::NTPTile&)tile {
  MostVisitedItem* suggestion = [[MostVisitedItem alloc] init];

  suggestion.title = base::SysUTF16ToNSString(tile.title);
  suggestion.URL = tile.url;
  suggestion.source = tile.source;
  suggestion.titleSource = tile.title_source;

  return suggestion;
}

// Display a snackbar with `message` and an "undo" button, invoking `undoAction`
// on tap.
- (void)showSnackbarWithMessage:(NSString*)message
                     undoAction:(ProceduralBlock)undoAction {
  SnackbarMessageAction* action = [[SnackbarMessageAction alloc] init];
  action.handler = undoAction;
  action.title = GetNSString(IDS_NEW_TAB_UNDO_THUMBNAIL_REMOVE);
  TriggerHapticFeedbackForNotification(UINotificationFeedbackTypeSuccess);
  SnackbarMessage* snackbar = [[SnackbarMessage alloc] initWithTitle:message];
  snackbar.action = action;
  [self.snackbarHandler showSnackbarMessage:snackbar];
  _lastSnackbarMessage = message;
}

// Display an in-product help on the first tile of the most visited tiles if
// conditions are met.
- (void)maybeDisplayIPH {
  if (_freshMostVisitedItems.firstObject &&
      _freshMostVisitedItems.firstObject.source != TileSource::TOP_SITES) {
    // The order of the items are pinned sites, most visited sites and popular
    // sites. If this happens, either the user does not have a list of most
    // visited sites, or has already pinned a site.
    return;
  }
  if (!_engagementTracker->WouldTriggerHelpUI(
          feature_engagement::kIPHiOSPinMostVisitedSiteFeature)) {
    // If the in-product help is not eligible as determined by the in-product
    // help view, return directly without consulting history service.
    return;
  }
  id<HelpCommands> helpHandler = self.helpHandler;
  auto presentIPHForRepeatingVisits =
      ^void(history::QueryURLAndVisitsResult result) {
        if (ShouldTriggerIPHForURLVisits(result)) {
          [helpHandler presentInProductHelpWithType:InProductHelpType::
                                                        kPinSiteToMostVisited];
        }
      };
  for (MostVisitedItem* item in _freshMostVisitedItems) {
    if (item.source == TileSource::TOP_SITES) {
      _historyService->GetMostRecentVisitsForGurl(
          item.URL, /*max_visits=*/kRepeatingVisitsToTriggerIPH,
          history::VisitQuery404sPolicy::kInclude404s,
          base::BindOnce(presentIPHForRepeatingVisits),
          &_cancelableTaskTracker);
    }
  }
}

// Returns the navigable URL for a given `item`.
- (GURL)navigableURLForItem:(MostVisitedItem*)item {
  if (GetAimButtonRefactorArm() != AimButtonRefactorArm::kAimAsMvt ||
      item.source != TileSource::AI_MODE) {
    return item.URL;
  }
  return _aiModeButtonService ? _aiModeButtonService->GetUrl() : GURL();
}

// Undo handler for pin or edit actions on custom links.
- (void)undoPinOrEditSiteWithOldAimIndex:(int)oldAimIndex {
  if (!_prefService || !_mostVisitedSites) {
    return;
  }
  if (GetAimButtonRefactorArm() == AimButtonRefactorArm::kAimAsMvt &&
      oldAimIndex >= 0) {
    _prefService->SetInteger(prefs::kIosMostVisitedAiModeTileIndex,
                             oldAimIndex);
  }
  [self undoLastPinAction];
}

// Undo handler for unpin action on the virtual AI Mode tile.
- (void)undoUnpinAIMTileWithIndex:(int)oldIndex {
  CHECK_EQ(GetAimButtonRefactorArm(), AimButtonRefactorArm::kAimAsMvt);
  if (!_prefService || !_mostVisitedSites) {
    return;
  }
  _prefService->SetInteger(prefs::kIosMostVisitedAiModeTileIndex,
                           std::max(0, oldIndex));
  if (_lastMostVisitedTiles.has_value()) {
    [self buildMostVisitedItemsFromTiles:_lastMostVisitedTiles.value()];
  }
  RecordAimTileUndoUnpinUserAction();
}

// Undo handler for unpin action on tiles other than the virtual AI Mode tile.
- (void)undoUnpinSiteWithOldAimIndex:(int)oldAimIndex
                    itemWasBeforeAim:(BOOL)itemWasBeforeAim {
  CHECK_EQ(GetAimButtonRefactorArm(), AimButtonRefactorArm::kAimAsMvt);
  if (!_prefService || !_mostVisitedSites) {
    return;
  }
  if (itemWasBeforeAim && oldAimIndex >= 0) {
    _prefService->SetInteger(prefs::kIosMostVisitedAiModeTileIndex,
                             oldAimIndex);
  }
  [self undoLastPinAction];
  RecordSnackbarUndoUserAction(/*undo_pin=*/NO);
}

// Builds `_freshMostVisitedItems` from `tiles`, inserting the virtual AI Mode
// tile if applicable, updates the consumer, and returns whether the virtual AI
// Mode tile was shown.
- (BOOL)buildMostVisitedItemsFromTiles:(const ntp_tiles::NTPTilesVector&)tiles {
  return [self buildMostVisitedItemsFromTiles:tiles
                           indexToShowAIMTile:[self indexToShowAIMTile:tiles]];
}

// Builds `_freshMostVisitedItems` from `tiles`, inserting the virtual AI Mode
// tile at `indexToShowAIMTile` if non-negative, updates the consumer, and
// returns whether the virtual AI Mode tile was shown.
- (BOOL)buildMostVisitedItemsFromTiles:(const ntp_tiles::NTPTilesVector&)tiles
                    indexToShowAIMTile:(int)indexToShowAIMTile {
  BOOL showAimTile = indexToShowAIMTile >= 0;

  _freshMostVisitedItems = [NSMutableArray array];
  NSUInteger pinnedCount = 0;
  for (const ntp_tiles::NTPTile& tile : tiles) {
    // If the virtual AIM tile is visible, suppress naturally-occurring
    // zero-state AIM URLs in Top Sites.
    if (showAimTile && tile.source != TileSource::CUSTOM_LINKS &&
        IsAimZeroStateURL(tile.url)) {
      continue;
    }

    MostVisitedItem* item = [self convertNTPTile:tile];
    item.commandHandler = self;
    item.incognitoAvailable = _incognitoAvailable;
    item.actionsProvider = self;
    if (tile.source == TileSource::CUSTOM_LINKS) {
      pinnedCount++;
    }
    [_freshMostVisitedItems addObject:item];
  }

  if (GetAimButtonRefactorArm() == AimButtonRefactorArm::kAimAsMvt) {
    if (showAimTile) {
      MostVisitedItem* aimItem = [self createAIMItem];

      // Insert AIM tile among the pinned tiles, clamped to [0, `pinnedCount`].
      NSUInteger targetIndex =
          std::min(static_cast<NSUInteger>(indexToShowAIMTile), pinnedCount);
      if (targetIndex <= _freshMostVisitedItems.count) {
        [_freshMostVisitedItems insertObject:aimItem atIndex:targetIndex];
      } else {
        [_freshMostVisitedItems addObject:aimItem];
      }
    }

    NSUInteger maxTiles =
        static_cast<NSUInteger>(kContentSuggestionsMostVisitedTilesMax);

    if (showAimTile) {
      maxTiles += 1;
    }

    while (_freshMostVisitedItems.count > maxTiles) {
      [_freshMostVisitedItems removeLastObject];
    }
  }

  for (NSUInteger i = 0; i < _freshMostVisitedItems.count; i++) {
    _freshMostVisitedItems[i].index = static_cast<int>(i);
  }

  [self useFreshMostVisited];
  return showAimTile;
}

// Updates AI Mode availability.
- (void)updateAIMAvailability {
  CHECK_EQ(GetAimButtonRefactorArm(), AimButtonRefactorArm::kAimAsMvt);
  if (!_lastMostVisitedTiles.has_value()) {
    return;
  }

  NSUInteger currentAimIndex = [self indexOfAIMItem];
  BOOL wasShowingAimTile = currentAimIndex != NSNotFound;
  int indexToShowAIMTile =
      [self indexToShowAIMTile:_lastMostVisitedTiles.value()];
  BOOL showAimTile = indexToShowAIMTile >= 0;

  if (showAimTile != wasShowingAimTile) {
    [self buildMostVisitedItemsFromTiles:_lastMostVisitedTiles.value()
                      indexToShowAIMTile:indexToShowAIMTile];
    // If the initial tile impression already occurred before AI Mode
    // availability resolved or changed, record the updated entrypoint
    // visibility.
    if (_recordedPageImpression && _aiModeButtonService) {
      _aiModeButtonService->RecordEntrypointShown(showAimTile);
    }
  } else if (showAimTile) {
    MostVisitedItem* currentAimItem = _freshMostVisitedItems[currentAimIndex];
    MostVisitedItem* aimItem = [self createAIMItem];
    NSString* currentTitle = currentAimItem.title;
    NSString* newTitle = aimItem.title;
    UIImage* currentIcon = currentAimItem.attributes.faviconImage;
    UIImage* newIcon = aimItem.attributes.faviconImage;
    BOOL sameTitle =
        currentTitle == newTitle || [currentTitle isEqualToString:newTitle];
    BOOL sameIcon = currentIcon == newIcon || [currentIcon isEqual:newIcon];
    // Skip rebuilding the collection view and re-logging tile impressions when
    // the visible AI Mode tile content did not change.
    if (sameTitle && sameIcon) {
      return;
    }
    aimItem.index = static_cast<int>(currentAimIndex);
    _freshMostVisitedItems[currentAimIndex] = aimItem;
    [self useFreshMostVisited];
  }
}

// Returns the index of the virtual AI Mode tile in `_freshMostVisitedItems`,
// or `NSNotFound` if it is not present.
- (NSUInteger)indexOfAIMItem {
  if (!_freshMostVisitedItems) {
    return NSNotFound;
  }
  return [_freshMostVisitedItems
      indexOfObjectPassingTest:^BOOL(MostVisitedItem* obj, NSUInteger idx,
                                     BOOL* stop) {
        return obj.source == TileSource::AI_MODE;
      }];
}

// Returns the saved index to surface the AIM tile in the Most Visited
// collection. Returns -1 if it should not be shown.
- (int)indexToShowAIMTile:(const ntp_tiles::NTPTilesVector&)tiles {
  if (GetAimButtonRefactorArm() != AimButtonRefactorArm::kAimAsMvt) {
    return -1;
  }

  if (!_aiModeButtonService || !_aiModeButtonService->IsButtonAvailable()) {
    return -1;
  }

  // Check if any incoming pinned tile is a user-pinned AIM zero-state URL.
  for (const ntp_tiles::NTPTile& tile : tiles) {
    if (tile.source == TileSource::CUSTOM_LINKS &&
        IsAimZeroStateURL(tile.url)) {
      // User has a pinned AIM zero-state URL.
      return -1;
    }
  }

  int index = _prefService->GetInteger(prefs::kIosMostVisitedAiModeTileIndex);
  return index >= 0 ? index : -1;
}

// Returns a `MostVisitedItem` configured for a virtual AI Mode Tile.
- (MostVisitedItem*)createAIMItem {
  CHECK_EQ(GetAimButtonRefactorArm(), AimButtonRefactorArm::kAimAsMvt);
  MostVisitedItem* aimItem = [[MostVisitedItem alloc] init];
  aimItem.title = _aiModeButtonService
                      ? _aiModeButtonService->GetTitle()
                      : GetNSString(IDS_IOS_NTP_QUICK_ACTIONS_AIM);
  UIImage* icon = _aiModeButtonService ? _aiModeButtonService->GetIcon() : nil;
  if (icon) {
    FaviconAttributesWithPayload* attributes =
        [FaviconAttributesWithPayload attributesWithImage:icon];
    attributes.iconType = favicon_base::IconType::kFavicon;
    aimItem.attributes = attributes;
  }
  aimItem.source = TileSource::AI_MODE;
  aimItem.titleSource = ntp_tiles::TileTitleSource::INFERRED;
  aimItem.commandHandler = self;
  aimItem.incognitoAvailable = _incognitoAvailable;
  aimItem.actionsProvider = self;
  return aimItem;
}

@end
