// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/location_bar/ui_bundled/location_bar_mediator.h"

#import "base/check.h"
#import "base/memory/ptr_util.h"
#import "base/memory/raw_ptr.h"
#import "components/feature_engagement/public/event_constants.h"
#import "components/feature_engagement/public/tracker.h"
#import "components/omnibox/common/omnibox_features.h"
#import "components/strings/grit/components_strings.h"
#import "ios/chrome/browser/feature_engagement/model/tracker_factory.h"
#import "ios/chrome/browser/fullscreen/model/fullscreen_browser_agent_observer_bridge.h"
#import "ios/chrome/browser/intelligence/bwg/metrics/gemini_metrics.h"
#import "ios/chrome/browser/intelligence/bwg/model/gemini_service.h"
#import "ios/chrome/browser/intelligence/bwg/model/gemini_service_factory.h"
#import "ios/chrome/browser/intelligence/bwg/model/gemini_tab_helper.h"
#import "ios/chrome/browser/intelligence/bwg/utils/gemini_availability.h"
#import "ios/chrome/browser/intelligence/bwg/utils/gemini_constants.h"
#import "ios/chrome/browser/intelligence/features/features.h"
#import "ios/chrome/browser/lens_overlay/public/lens_overlay_availability.h"
#import "ios/chrome/browser/lens_overlay/public/lens_overlay_availability_utils.h"
#import "ios/chrome/browser/lens_overlay/public/lens_overlay_entrypoint.h"
#import "ios/chrome/browser/location_bar/ui_bundled/location_bar_consumer.h"
#import "ios/chrome/browser/ntp/model/new_tab_page_util.h"
#import "ios/chrome/browser/omnibox/model/placeholder_service/placeholder_service.h"
#import "ios/chrome/browser/omnibox/model/placeholder_service/placeholder_service_observer_bridge.h"
#import "ios/chrome/browser/omnibox/public/omnibox_util.h"
#import "ios/chrome/browser/search_engines/model/search_engine_observer_bridge.h"
#import "ios/chrome/browser/search_engines/model/search_engines_util.h"
#import "ios/chrome/browser/shared/coordinator/scene/state/browser_layout_state.h"
#import "ios/chrome/browser/shared/coordinator/scene/state/scene_layout_state.h"
#import "ios/chrome/browser/shared/model/pasteboard/pasteboard_service.h"
#import "ios/chrome/browser/shared/model/prefs/pref_names.h"
#import "ios/chrome/browser/shared/model/profile/profile_ios.h"
#import "ios/chrome/browser/shared/model/web_state_list/web_state_list.h"
#import "ios/chrome/browser/shared/model/web_state_list/web_state_list_observer_bridge.h"
#import "ios/chrome/browser/shared/public/features/features.h"
#import "ios/chrome/browser/shared/ui/util/uikit_ui_util.h"
#import "ios/chrome/browser/url_loading/model/url_loading_browser_agent.h"
#import "ios/chrome/browser/url_loading/model/url_loading_params.h"
#import "ios/chrome/common/NSString+Chromium.h"
#import "ios/chrome/grit/ios_strings.h"
#import "ios/chrome/grit/ios_theme_resources.h"
#import "ios/web/public/navigation/navigation_item.h"
#import "ios/web/public/navigation/navigation_manager.h"
#import "ios/web/public/web_state.h"
#import "skia/ext/skia_utils_ios.h"
#import "ui/base/device_form_factor.h"
#import "ui/base/l10n/l10n_util.h"

@interface LocationBarMediator () <PlaceholderServiceObserving,
                                   SearchEngineObserving,
                                   WebStateListObserving>

// Whether the current default search engine supports search by image.
@property(nonatomic, assign) BOOL searchEngineSupportsSearchByImage;

// Whether the current default search engine supports Lens.
@property(nonatomic, assign) BOOL searchEngineSupportsLens;

@end

@implementation LocationBarMediator {
  std::unique_ptr<SearchEngineObserverBridge> _searchEngineObserver;
  std::unique_ptr<WebStateListObserverBridge> _webStateListObserver;
  std::unique_ptr<PlaceholderServiceObserverBridge> _placeholderServiceObserver;
  BOOL _isIncognito;
  raw_ptr<UrlLoadingBrowserAgent> _URLLoadingBrowserAgent;
  NSHashTable<id<FullscreenUIElement>>* _fullscreenUIElements;
  raw_ptr<AimEligibilityService> _aimEligibilityService;
  // AIM eligibility subscription.
  base::CallbackListSubscription _aimEligibilitySubscription;
  raw_ptr<TemplateURLService> _templateURLService;
  raw_ptr<PlaceholderService> _placeholderService;
  raw_ptr<WebStateList> _webStateList;
  // Service used for pasteboard writes; cleared in `-disconnect`.
  raw_ptr<PasteboardService> _pasteboardService;
}

- (instancetype)initWithURLLoadingBrowsingAgent:
                    (UrlLoadingBrowserAgent*)URLLoadingBrowserAgent
                          aimEligibilityService:
                              (AimEligibilityService*)aimEligibilityService
                              pasteboardService:
                                  (PasteboardService*)pasteboardService
                                    isIncognito:(BOOL)isIncognito {
  CHECK(pasteboardService);
  self = [super init];
  if (self) {
    _active = YES;
    _searchEngineSupportsSearchByImage = NO;
    _searchEngineSupportsLens = NO;
    _URLLoadingBrowserAgent = URLLoadingBrowserAgent;
    _pasteboardService = pasteboardService;
    _isIncognito = isIncognito;
    _webStateListObserver = std::make_unique<WebStateListObserverBridge>(self);
    _fullscreenUIElements = [NSHashTable weakObjectsHashTable];
    _aimEligibilityService = aimEligibilityService;
    if (_aimEligibilityService) {
      __weak __typeof(self) weakSelf = self;
      _aimEligibilitySubscription =
          _aimEligibilityService->RegisterEligibilityChangedCallback(
              base::BindRepeating(^(void) {
                [weakSelf updateAIMAvailability];
              }));
    }
  }
  return self;
}

- (void)disconnect {
  if (_webStateList) {
    _webStateList->RemoveObserver(_webStateListObserver.get());
    _webStateList = nullptr;
  }
  _aimEligibilitySubscription = {};
  _aimEligibilityService = nullptr;
  _webStateListObserver = nullptr;
  _searchEngineObserver = nullptr;
  _templateURLService = nullptr;
  _pasteboardService = nullptr;
  self.placeholderService = nullptr;

  _fullscreenUIElements = nil;
}

- (void)addFullscreenUIElement:(id<FullscreenUIElement>)element {
  [_fullscreenUIElements addObject:element];
}

#pragma mark - FullscreenBrowserAgentObserving

- (void)fullscreenWillUpdateState:(FullscreenBrowserAgent*)agent {
  CGFloat progress = 0;
  if (IsChromeNextIaEnabled()) {
    if (!self.active) {
      return;
    }

    progress =
        self.topPosition ? agent->top_progress() : agent->bottom_progress();
  } else {
    CHECK(self.browserLayoutState);
    BOOL isBottomOmnibox =
        self.browserLayoutState.toolbarPosition == ToolbarPosition::kBottom;
    progress =
        isBottomOmnibox ? agent->bottom_progress() : agent->top_progress();
  }

  for (id<FullscreenUIElement> element in _fullscreenUIElements) {
    [element updateForFullscreenProgress:progress];
  }
}

- (void)dealloc {
  [self disconnect];
}

#pragma mark - SearchEngineObserving

- (void)searchEngineChanged {
  self.searchEngineSupportsSearchByImage =
      search_engines::SupportsSearchByImage(self.templateURLService);
  self.searchEngineSupportsLens =
      search_engines::SupportsSearchImageWithLens(self.templateURLService);
}

#pragma mark - Getters

- (TemplateURLService*)templateURLService {
  return _templateURLService.get();
}

- (PlaceholderService*)placeholderService {
  return _placeholderService.get();
}

- (WebStateList*)webStateList {
  return _webStateList.get();
}

#pragma mark - Setters

- (void)setActive:(BOOL)active {
  if (_active == active) {
    return;
  }
  _active = active;
  if (IsLocationBarPerformanceImprovementsEnabled() && _active) {
    [self updatePlaceholderType];
  }
}

- (void)setConsumer:(id<LocationBarConsumer>)consumer {
  _consumer = consumer;

  if (!_consumer) {
    return;
  }

  [consumer setSearchByImageEnabled:self.searchEngineSupportsSearchByImage];
  [consumer setLensImageEnabled:self.searchEngineSupportsLens];
  [self updatePlaceholderType];
  [self searchEngineChanged];
  [self placeholderTextUpdated];
  [self placeholderImageUpdated];
}

- (void)setTemplateURLService:(TemplateURLService*)templateURLService {
  _templateURLService = templateURLService;
  if (templateURLService) {
    self.searchEngineSupportsSearchByImage =
        search_engines::SupportsSearchByImage(templateURLService);
    _searchEngineObserver =
        std::make_unique<SearchEngineObserverBridge>(self, templateURLService);
  } else {
    self.searchEngineSupportsSearchByImage = NO;
    _searchEngineObserver.reset();
  }
}

- (void)setPlaceholderService:(PlaceholderService*)placeholderService {
  _placeholderService = placeholderService;

  if (!placeholderService) {
    _placeholderServiceObserver.reset();
    return;
  }

  _placeholderServiceObserver =
      std::make_unique<PlaceholderServiceObserverBridge>(self,
                                                         placeholderService);
  [self placeholderTextUpdated];
  [self placeholderImageUpdated];
}

- (void)setSearchEngineSupportsSearchByImage:
    (BOOL)searchEngineSupportsSearchByImage {
  BOOL supportChanged =
      _searchEngineSupportsSearchByImage != searchEngineSupportsSearchByImage;
  _searchEngineSupportsSearchByImage = searchEngineSupportsSearchByImage;
  if (supportChanged) {
    [self.consumer setSearchByImageEnabled:searchEngineSupportsSearchByImage];
  }
}

- (void)setSearchEngineSupportsLens:(BOOL)searchEngineSupportsLens {
  BOOL supportChanged = _searchEngineSupportsLens != searchEngineSupportsLens;
  _searchEngineSupportsLens = searchEngineSupportsLens;
  if (supportChanged) {
    [self.consumer setLensImageEnabled:searchEngineSupportsLens];
    [self updatePlaceholderType];
  }
}

- (void)setWebStateList:(WebStateList*)webStateList {
  if (_webStateList) {
    _webStateList->RemoveObserver(_webStateListObserver.get());
  }

  _webStateList = webStateList;

  if (_webStateList) {
    _webStateList->AddObserver(_webStateListObserver.get());
  }
}

- (void)locationUpdated {
  [self updatePlaceholderType];
}

#pragma mark - WebStateListObserving

- (void)didChangeWebStateList:(WebStateList*)webStateList
                       change:(const WebStateListChange&)change
                       status:(const WebStateListStatus&)status {
  DCHECK_EQ(_webStateList.get(), webStateList);
  if (IsLocationBarPerformanceImprovementsEnabled() && !self.active) {
    return;
  }
  if (status.active_web_state_change()) {
    [self.consumer defocusOmnibox];
  }
}

#pragma mark - LocationBarMutator

- (void)loadQuery:(NSString*)query {
  _URLLoadingBrowserAgent->LoadURLForQuery(query);
}

- (void)copyURL {
  if (!_pasteboardService) {
    return;
  }
  web::WebState* webState = [self activeWebState];
  if (!webState) {
    return;
  }
  _pasteboardService->StoreURL(webState->GetVisibleURL());
}

#pragma mark - PlaceholderServiceObserving

- (void)placeholderTextUpdated {
  NSString* placeholderText = @"";
  if (self.placeholderService) {
    placeholderText = self.placeholderService->GetCurrentPlaceholderText();
  }
  [self.consumer setPlaceholderText:placeholderText];
}

- (void)placeholderImageUpdated {
  __weak __typeof(self) weakSelf = self;
  if (self.placeholderService) {
    self.placeholderService->FetchDefaultSearchEngineIcon(
        PlaceholderService::IconSize::k16pt,
        base::BindRepeating(^(UIImage* image) {
          [weakSelf.consumer setPlaceholderDefaultSearchEngineIcon:image];
        }));
  }
}

#pragma mark - Private

// Called when AIM availability is updated.
- (void)updateAIMAvailability {
  [self updatePlaceholderType];
}

// Whether to show the plus button in NTP.
- (BOOL)shouldShowPlusButton {
  if (!_aimEligibilityService) {
    return NO;
  }

  web::WebState* webState = [self activeWebState];
  if (!webState) {
    return NO;
  }

  ProfileIOS* profile =
      ProfileIOS::FromBrowserState(webState->GetBrowserState());
  if (profile->IsOffTheRecord()) {
    return NO;
  }

  BOOL allowedOnDevice = IsPlusButtonInFakeboxEnabled();
  BOOL fuseboxEligible = _aimEligibilityService->IsFuseboxEligible();
  return fuseboxEligible && allowedOnDevice;
}

/// Returns whether the Lens overlay is currently available for the web state.
- (BOOL)isLensOverlayAvailable {
  if (IsChromeNextIaEnabled()) {
    return NO;
  }

  if (IsPageActionMenuEnabled() && IsDirectBWGEntryPoint()) {
    return NO;
  }

  web::WebState* webState = [self activeWebState];
  if (webState) {
    ProfileIOS* profile =
        ProfileIOS::FromBrowserState(webState->GetBrowserState());
    return IsLensOverlayAllowedByPolicy(profile->GetPrefs());
  }
  return NO;
}

/// Returns whether the AI Hub is currently available for the web state.
- (BOOL)isAIHubAvailable {
  if (!IsPageActionMenuEnabled()) {
    return NO;
  }

  web::WebState* webState = [self activeWebState];
  if (!webState) {
    return NO;
  }

  // When the stable entrypoint is enabled, the page action menu badge is always
  //  available. User state (signed-out, ineligible) is handled dynamically in
  //  the menu.
  if (IsPageActionMenuAuthFlowEnabled()) {
    if (_isIncognito) {
      return NO;
    }
    if (IsDirectBWGEntryPoint()) {
      // Direct entry point retains existing Gemini-gated behavior.
      return [self isGeminiEligibleForActiveWebState];
    }
    return YES;
  }

  ProfileIOS* profile =
      ProfileIOS::FromBrowserState(webState->GetBrowserState());
  GeminiService* geminiService = GeminiServiceFactory::GetForProfile(profile);
  if (!geminiService) {
    return NO;
  }

  if (IsDirectBWGEntryPoint()) {
    return gemini::IsGeminiAvailable(gemini::EntryPoint::AIHub, profile,
                                     webState)
        .enabled;
  }

  return geminiService->IsProfileEligibleForGemini();
}

/// Returns whether Gemini is eligible for the current active web state.
- (BOOL)isGeminiEligibleForActiveWebState {
  web::WebState* webState = [self activeWebState];
  if (!webState) {
    return NO;
  }
  ProfileIOS* profile =
      ProfileIOS::FromBrowserState(webState->GetBrowserState());
  return gemini::IsGeminiAvailable(gemini::EntryPoint::AIHub, profile, webState)
      .enabled;
}

/// Updates the placeholder.
- (void)updatePlaceholderType {
  if (IsLocationBarPerformanceImprovementsEnabled() && !self.active) {
    return;
  }
  if ([self isCurrentPageNTP]) {
    if ([self shouldShowPlusButton]) {
      [self.consumer
          setPlaceholderType:LocationBarPlaceholderType::kPlusButton];
    } else {
      [self.consumer setPlaceholderType:LocationBarPlaceholderType::
                                            kDefaultSearchEngineIcon];
    }
    return;
  } else {
    [self.consumer setPlaceholderType:LocationBarPlaceholderType::kNone];
    // No early return here; allow Lens Overlay to override the placeholder if
    // necessary.
  }

  if ([self isAIHubAvailable] && !IsChromeNextIaEnabled()) {
    // Behind the stable entrypoint flag, skip the expensive per-navigation
    // Gemini eligibility check. The short-circuit ensures
    // GeminiIneligibilityForProfile() is never called when the flag is on.
    if (IsPageActionMenuAuthFlowEnabled() ||
        [self isGeminiEligibleForActiveWebState]) {
      web::WebState* webState = [self activeWebState];
      if (webState) {
        ProfileIOS* profile =
            ProfileIOS::FromBrowserState(webState->GetBrowserState());
        PrefService* prefs = profile->GetPrefs();
        if (!prefs->GetBoolean(prefs::kAIHubEligibilityTriggered)) {
          prefs->SetBoolean(prefs::kAIHubEligibilityTriggered, true);
          feature_engagement::TrackerFactory::GetForProfile(profile)
              ->NotifyEvent(feature_engagement::events::kIOSGeminiEligiblity);
        }
      }
    }
    [self.consumer
        setPlaceholderType:LocationBarPlaceholderType::kPageActionMenu];
    return;
  }
  if (![self isLensOverlayAvailable]) {
    return;
  }
  if ([self isLensOverlayEntrypointAvailable]) {
    [self.consumer setPlaceholderType:LocationBarPlaceholderType::kLensOverlay];
  } else {
    [self.consumer setPlaceholderType:LocationBarPlaceholderType::kNone];
  }
}

/// Whether the lens overlay entrypoint should be available.
- (BOOL)isLensOverlayEntrypointAvailable {
  web::WebState* webState = [self activeWebState];
  ProfileIOS* profile =
      webState ? ProfileIOS::FromBrowserState(webState->GetBrowserState())
               : nullptr;
  const PrefService* prefs = profile ? profile->GetPrefs() : nullptr;

  return IsLensOverlayEntrypointAvailable(LensOverlayEntrypoint::kLocationBar,
                                          prefs, self.templateURLService,
                                          webState);
}

- (BOOL)isCurrentPageNTP {
  return IsVisibleURLNewTabPage([self activeWebState]);
}

- (web::WebState*)activeWebState {
  if (!_webStateList) {
    return nil;
  }

  return _webStateList->GetActiveWebState();
}

@end
