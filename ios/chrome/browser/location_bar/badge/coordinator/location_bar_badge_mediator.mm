// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/location_bar/badge/coordinator/location_bar_badge_mediator.h"

#import "base/check.h"
#import "base/check_op.h"
#import "base/memory/raw_ptr.h"
#import "base/memory/weak_ptr.h"
#import "base/strings/sys_string_conversions.h"
#import "base/time/time.h"
#import "base/timer/timer.h"
#import "components/feature_engagement/public/event_constants.h"
#import "components/feature_engagement/public/feature_constants.h"
#import "components/feature_engagement/public/feature_list.h"
#import "components/feature_engagement/public/tracker.h"
#import "components/prefs/pref_service.h"
#import "ios/chrome/browser/contextual_panel/model/active_contextual_panel_tab_helper_observation_forwarder.h"
#import "ios/chrome/browser/contextual_panel/model/contextual_panel_item_configuration.h"
#import "ios/chrome/browser/contextual_panel/model/contextual_panel_item_type.h"
#import "ios/chrome/browser/contextual_panel/model/contextual_panel_tab_helper.h"
#import "ios/chrome/browser/contextual_panel/model/contextual_panel_tab_helper_observer_bridge.h"
#import "ios/chrome/browser/infobars/model/infobar_badge_tab_helper.h"
#import "ios/chrome/browser/infobars/model/infobar_badge_tab_helper_observer_bridge.h"
#import "ios/chrome/browser/intelligence/bwg/model/gemini_browser_agent.h"
#import "ios/chrome/browser/intelligence/bwg/model/gemini_service.h"
#import "ios/chrome/browser/intelligence/bwg/model/gemini_tab_helper.h"
#import "ios/chrome/browser/intelligence/bwg/utils/gemini_availability.h"
#import "ios/chrome/browser/intelligence/bwg/utils/gemini_constants.h"
#import "ios/chrome/browser/intelligence/contextual_cueing/contextual_cueing_tab_helper.h"
#import "ios/chrome/browser/intelligence/features/features.h"
#import "ios/chrome/browser/location_bar/badge/coordinator/location_bar_badge_mediator_delegate.h"
#import "ios/chrome/browser/location_bar/badge/metrics/location_bar_badge_metrics.h"
#import "ios/chrome/browser/location_bar/badge/model/badge_type.h"
#import "ios/chrome/browser/location_bar/badge/model/location_bar_badge_configuration.h"
#import "ios/chrome/browser/location_bar/badge/model/location_bar_badge_util.h"
#import "ios/chrome/browser/location_bar/badge/ui/location_bar_badge_constants.h"
#import "ios/chrome/browser/location_bar/badge/ui/location_bar_badge_consumer.h"
#import "ios/chrome/browser/location_bar/ui_bundled/location_bar_metrics.h"
#import "ios/chrome/browser/shared/model/prefs/pref_names.h"
#import "ios/chrome/browser/shared/model/profile/profile_ios.h"
#import "ios/chrome/browser/shared/model/web_state_list/web_state_list.h"
#import "ios/chrome/browser/shared/model/web_state_list/web_state_list_observer_bridge.h"
#import "ios/chrome/browser/shared/public/commands/contextual_panel_entrypoint_iph_commands.h"
#import "ios/chrome/browser/shared/public/commands/contextual_sheet_commands.h"
#import "ios/chrome/browser/shared/public/commands/custom_leading_view_type.h"
#import "ios/chrome/browser/shared/public/commands/gemini_commands.h"
#import "ios/chrome/browser/shared/public/features/features.h"
#import "ios/chrome/browser/shared/ui/symbols/symbols.h"
#import "ios/chrome/grit/ios_strings.h"
#import "ios/web/public/navigation/navigation_context.h"
#import "ios/web/public/web_state.h"
#import "ios/web/public/web_state_observer_bridge.h"
#import "ui/base/l10n/l10n_util_mac.h"

namespace {

// Time to start transition in seconds.
constexpr base::TimeDelta kStartExpandTransitionTime = base::Seconds(2);
// Time to start the collapse transition in seconds.
constexpr base::TimeDelta kStartCollapseTransitionTime = base::Seconds(5);

// Sets the suppression flag for the contextual panel entrypoint on `web_state`
// if it is non-null and not being destroyed.
void PreventContextualPanelEntryPoint(web::WebState* web_state, bool prevent) {
  if (!web_state || web_state->IsBeingDestroyed()) {
    return;
  }
  GeminiTabHelper* tab_helper = GeminiTabHelper::FromWebState(web_state);
  if (tab_helper) {
    tab_helper->SetPreventContextualPanelEntryPoint(prevent);
  }
}

}  // anonymous namespace

@interface LocationBarBadgeMediator () <ContextualPanelTabHelperObserving,
                                        CRWWebStateObserver,
                                        InfobarBadgeTabHelperObserving,
                                        WebStateListObserving>
@end

@implementation LocationBarBadgeMediator {
  // Timer keeping track of when badge transitions to a promo.
  std::unique_ptr<base::OneShotTimer> _promoStartTimer;
  // Timer keeping track of when to return to the default badge state after
  // a promo was shown.
  std::unique_ptr<base::OneShotTimer> _promoEndTimer;
  // The WebStateList for the Browser this mediator is in.
  raw_ptr<WebStateList> _webStateList;
  // The observer for the WebStateList.
  std::unique_ptr<WebStateListObserverBridge> _webStateListObserver;
  // The active WebState.
  raw_ptr<web::WebState> _activeWebState;
  // The observer for the WebState.
  std::unique_ptr<web::WebStateObserverBridge> _webStateObserver;
  // Tracker for feature events.
  raw_ptr<feature_engagement::Tracker> _tracker;
  // Pref service.
  raw_ptr<PrefService> _prefService;
  // Gemini service
  raw_ptr<GeminiService> _geminiService;
  // Gemini browser agent. Stored as a `base::WeakPtr` because `BrowserUserData`
  // is destroyed before `~WebStateList` (potentially before `-disconnect`).
  base::WeakPtr<GeminiBrowserAgent> _geminiBrowserAgent;
  // Bridge for the InfobarBadgeTabHelper observation.
  std::unique_ptr<InfobarBadgeTabHelperObserverBridge>
      _infobarBadgeObserverBridge;
  std::unique_ptr<base::ScopedObservation<InfobarBadgeTabHelper,
                                          InfobarBadgeTabHelperObserverBridge>>
      _infobarBadgeObservation;
  // Whether there currently are any Infobar badges being shown.
  BOOL _infobarBadgesCurrentlyShown;
  // Bridge for the ContextualPanelTabHelper observation.
  std::unique_ptr<ContextualPanelTabHelperObserverBridge>
      _contextualPanelObserverBridge;
  // Forwarder to always be observing the active ContextualPanelTabHelper.
  std::unique_ptr<ActiveContextualPanelTabHelperObservationForwarder>
      _activeContextualPanelObservationForwarder;
  // Boolean to track whether the FET promo is being displayed.
  BOOL _isFETPromoShowing;
  // Whether the current badge is expanded as a chip.
  BOOL _isChipExpanded;
  // The current badge configuration being displayed or processed.
  LocationBarBadgeConfiguration* _currentBadgeConfig;
}

- (instancetype)initWithWebStateList:(WebStateList*)webStateList
                             tracker:(feature_engagement::Tracker*)tracker
                         prefService:(PrefService*)prefService
                       geminiService:(GeminiService*)geminiService
                  geminiBrowserAgent:(GeminiBrowserAgent*)geminiBrowserAgent {
  self = [super init];
  if (self) {
    _webStateList = webStateList;
    _webStateListObserver = std::make_unique<WebStateListObserverBridge>(self);
    _webStateList->AddObserver(_webStateListObserver.get());
    _webStateObserver = std::make_unique<web::WebStateObserverBridge>(self);
    _activeWebState = _webStateList->GetActiveWebState();
    if (_activeWebState) {
      _activeWebState->AddObserver(_webStateObserver.get());
    }
    if (IsLocationBarBadgeMigrationEnabled()) {
      // Setup InfobarBadgeTabHelper observation.
      _infobarBadgeObserverBridge =
          std::make_unique<InfobarBadgeTabHelperObserverBridge>(self);
      _infobarBadgeObservation = std::make_unique<base::ScopedObservation<
          InfobarBadgeTabHelper, InfobarBadgeTabHelperObserverBridge>>(
          _infobarBadgeObserverBridge.get());

      [self observeActiveInfobarBadgeTabHelper];

      // Set up active ContextualPanelTabHelper observation.
      _contextualPanelObserverBridge =
          std::make_unique<ContextualPanelTabHelperObserverBridge>(self);
      _activeContextualPanelObservationForwarder =
          std::make_unique<ActiveContextualPanelTabHelperObservationForwarder>(
              webStateList, _contextualPanelObserverBridge.get());
    }

    _tracker = tracker;
    _prefService = prefService;
    _geminiService = geminiService;
    _geminiBrowserAgent =
        geminiBrowserAgent ? geminiBrowserAgent->AsWeakPtr() : nullptr;
  }
  return self;
}

- (void)disconnect {
  // Dismiss active Feature Engagement Tracker state and clear contextual panel
  // suppression on the active tab before clearing `_webStateList` and
  // `_tracker`.
  [self cleanUpGeminiCue];
  if (_activeWebState) {
    _activeWebState->RemoveObserver(_webStateObserver.get());
    _activeWebState = nullptr;
  }
  if (_webStateList) {
    _webStateList->RemoveObserver(_webStateListObserver.get());
    _webStateList = nullptr;
  }

  _infobarBadgeObservation.reset();
  _infobarBadgeObserverBridge.reset();
  _activeContextualPanelObservationForwarder.reset();
  _contextualPanelObserverBridge.reset();

  _promoStartTimer = nullptr;
  _promoEndTimer = nullptr;
  _isChipExpanded = NO;
  _currentBadgeConfig = nil;
  _tracker = nullptr;
  _prefService = nullptr;
  _geminiService = nullptr;
  _geminiBrowserAgent = nullptr;
}

#pragma mark - WebStateListObserving

- (void)didChangeWebStateList:(WebStateList*)webStateList
                       change:(const WebStateListChange&)change
                       status:(const WebStateListStatus&)status {
  CHECK_EQ(_webStateList, webStateList);
  // Return early if the active web state is the same as before the change.
  if (!status.active_web_state_change()) {
    return;
  }

  if (_infobarBadgeObservation) {
    // De-register observer bridge for the old WebState's InfobarBadgeTabHelper.
    _infobarBadgeObservation->Reset();
  }

  if (status.old_active_web_state) {
    [self updateOldActiveWebstate:status.old_active_web_state];
  }

  [self resetTimersAndUIStateAnimated:NO];
  // Dismiss Feature Engagement Tracker state and clear outgoing contextual
  // panel suppression on the old tab before `updateActiveWebState:` checks
  // `_isFETPromoShowing`.
  [self cleanUpGeminiCueForWebState:status.old_active_web_state];

  // Return early if no new webstates are active.
  if (!status.new_active_web_state) {
    [self hideCurrentBadge];
    if (_activeWebState) {
      _activeWebState->RemoveObserver(_webStateObserver.get());
      _activeWebState = nullptr;
    }
    return;
  }

  if (_currentBadgeConfig) {
    [self hideCurrentBadge];
  }
  [self updateActiveWebState:status.new_active_web_state];
}

- (void)webStateListDestroyed:(WebStateList*)webStateList {
  CHECK_EQ(_webStateList, webStateList);
  [self disconnect];
}

#pragma mark - CRWWebStateObserver

- (void)webState:(web::WebState*)webState
    didStartNavigation:(web::NavigationContext*)navigationContext {
  // Do not modify badge state if the navigation is on the same document.
  if (!navigationContext->IsSameDocument()) {
    _promoStartTimer = nullptr;
    _promoEndTimer = nullptr;
    _isChipExpanded = NO;
    if (_currentBadgeConfig &&
        _currentBadgeConfig.badgeType ==
            LocationBarBadgeType::kGeminiServerContextualCueChip) {
      contextual_cueing::ContextualCueingTabHelper* tabHelper =
          [self activeContextualCueingTabHelper];
      if (tabHelper) {
        tabHelper->RecordCueTimedOut();
      }
    }
    [self hideCurrentBadge];
    [self cleanUpGeminiCue];
  }
}

- (void)webStateDestroyed:(web::WebState*)webState {
  CHECK_EQ(_activeWebState, webState);
  _activeWebState->RemoveObserver(_webStateObserver.get());
  if (_infobarBadgeObservation) {
    _infobarBadgeObservation->Reset();
  }
  _activeWebState = nullptr;
  [self resetTimersAndUIStateAnimated:NO];
  [self ensureFETFeatureIsDismissed];
  [self hideCurrentBadge];
}

#pragma mark - InfobarBadgeTabHelperObserving

- (void)infobarBadgesUpdated:(InfobarBadgeTabHelper*)tabHelper {
  // Return early if there is no active `WebState` or the notification doesn't
  // come from its tab helper.
  web::WebState* activeWebState = [self activeWebState];
  if (!activeWebState ||
      tabHelper != InfobarBadgeTabHelper::FromWebState(activeWebState)) {
    return;
  }

  size_t badgesCount = tabHelper->GetInfobarBadgesCount();

  BOOL infobarBadgesCurrentlyShown = badgesCount > 0;

  // Disable contextual panel separator when the Page Action Menu is enabled to
  // prevent conflicts.
  if (IsPageActionMenuEnabled()) {
    infobarBadgesCurrentlyShown = NO;
  }

  if (_infobarBadgesCurrentlyShown == infobarBadgesCurrentlyShown) {
    return;
  }
  _infobarBadgesCurrentlyShown = infobarBadgesCurrentlyShown;

  if (_infobarBadgesCurrentlyShown) {
    [self dismissIPHAnimated:YES];
  }

  [self.consumer setInfobarBadgesCurrentlyShown:_infobarBadgesCurrentlyShown];
}

#pragma mark - ContextualPanelTabHelperObserving

- (void)contextualPanel:(ContextualPanelTabHelper*)tabHelper
             hasNewData:
                 (std::vector<base::WeakPtr<ContextualPanelItemConfiguration>>)
                     item_configurations {
  [self activeTabHasNewData:item_configurations.empty()
                                ? nullptr
                                : item_configurations[0].get()];
}

- (void)contextualPanelTabHelperDestroyed:(ContextualPanelTabHelper*)tabHelper {
  [self activeTabHasNewData:nullptr];
}

- (void)contextualPanelOpened:(ContextualPanelTabHelper*)tabHelper {
  [self.consumer transitionToContextualPanelOpenedState:YES];
}

- (void)contextualPanelClosed:(ContextualPanelTabHelper*)tabHelper {
  [self.consumer transitionToContextualPanelOpenedState:NO];
}

#pragma mark - LocationBarBadgeCommands

- (void)updateBadgeConfig:(LocationBarBadgeConfiguration*)config {
  RecordLocationBarBadgeUpdate(config.badgeType);
  // If another badge update is sent while an initial badge is still displayed,
  // ignore the update.
  if ([self.consumer isBadgeVisible] ||
      ![self shouldShowBadge:config.badgeType]) {
    // TODO(crbug.com/574559217): Store badge updates in consumer instead of
    // ignoring the update.
    return;
  }

  [self resetTimersAndUIStateAnimated:NO];
  _currentBadgeConfig = config;
  [self.consumer setBadgeConfig:config];
  [self.consumer collapseBadgeContainer];
  [self.consumer showBadge];
  [self badgeShown:config.badgeType];

  if ([self shouldShowIPH:config.badgeType]) {
    [self startIPHTimer:config];
    return;
  }

  // If there's badge text, attempt to show a chip.
  if (config.badgeText) {
    [self startPromoTimer:config];
  }
}

- (void)updateColorForIPH {
  [self.consumer highlightBadge:YES];
}

- (void)markDisplayedBadgeAsUnread:(BOOL)unread {
  [self.consumer showUnreadBadge:unread];
}

- (void)setBadgeCustomLeadingViewType:(CustomLeadingViewType)type {
  // No-op.
}

- (void)hideBadgeForType:(LocationBarBadgeType)type {
  if (_currentBadgeConfig && _currentBadgeConfig.badgeType == type) {
    [self resetTimersAndUIStateAnimated:YES];
    [self hideCurrentBadge];
    if (IsGeminiChipBadgeType(type)) {
      [self cleanUpGeminiCue];
    }
  }
}

#pragma mark - LocationBarBadgeMutator

- (void)dismissIPHAnimated:(BOOL)animated {
  [_entrypointHelpHandler dismissContextualPanelEntrypointIPH:animated];
  [self.consumer highlightBadge:NO];
}

- (void)badgeTapped:(LocationBarBadgeConfiguration*)badgeConfig {
  if (!badgeConfig || _currentBadgeConfig != badgeConfig) {
    return;
  }

  // Cancel any pending transition timers since user interacted with the badge.
  [self resetTimersAndUIStateAnimated:YES];

  switch (badgeConfig.badgeType) {
    case LocationBarBadgeType::kGeminiContextualCueChip:
    case LocationBarBadgeType::kGeminiServerContextualCueChip:
      [self geminiChipTapped:badgeConfig.badgeType];
      break;
    case LocationBarBadgeType::kContextualPanelEntryPointSample:
    case LocationBarBadgeType::kReaderMode:
      [self contextualPanelEntrypointBadgeTapped];
      break;
    default:
      break;
  }
}

- (void)setLocationBarLabelCenteredBetweenContent:(BOOL)centered {
  [self.delegate setLocationBarLabelCenteredBetweenContent:self
                                                  centered:centered];
}

- (void)handleBadgeContainerCollapse:(LocationBarBadgeType)badgeType {
  // Ignore delayed collapse completion callbacks from prior tabs or
  // cross-document navigations so they do not disrupt newly active badge
  // state.
  if (!_isChipExpanded || !_currentBadgeConfig ||
      _currentBadgeConfig.badgeType != badgeType) {
    return;
  }
  _isChipExpanded = NO;

  switch (badgeType) {
    case LocationBarBadgeType::kGeminiServerContextualCueChip: {
      contextual_cueing::ContextualCueingTabHelper* tabHelper =
          [self activeContextualCueingTabHelper];
      if (tabHelper) {
        // The chip collapses into its badge, which stays in the location bar
        // and can still be tapped, so the cue presentation continues.
        tabHelper->OnCueChipCollapsed();
      }
      [[fallthrough]];
    }
    case LocationBarBadgeType::kGeminiContextualCueChip:
      // Shared cleanup of the Feature Engagement Tracker promo and of the
      // contextual panel entrypoint suppression.
      [self cleanUpGeminiCue];
      break;
    default:
      break;
  }

  if (_currentBadgeConfig.shouldHideBadgeAfterChipCollapse) {
    _currentBadgeConfig = nil;
  }
}

#pragma mark - Private

// Returns the active `WebState`, or `nullptr` when disconnected, empty, or
// being destroyed.
- (web::WebState*)activeWebState {
  web::WebState* activeWebState =
      _webStateList ? _webStateList->GetActiveWebState() : nullptr;
  if (!activeWebState || activeWebState->IsBeingDestroyed()) {
    return nullptr;
  }
  return activeWebState;
}

// Observes the `InfobarBadgeTabHelper` of the active `WebState`, replacing any
// existing observation.
- (void)observeActiveInfobarBadgeTabHelper {
  CHECK(_infobarBadgeObservation);
  _infobarBadgeObservation->Reset();
  web::WebState* activeWebState = [self activeWebState];
  if (!activeWebState) {
    return;
  }
  InfobarBadgeTabHelper* infobarBadgeTabHelper =
      InfobarBadgeTabHelper::FromWebState(activeWebState);
  if (!infobarBadgeTabHelper) {
    return;
  }
  _infobarBadgeObservation->Observe(infobarBadgeTabHelper);
}

// Returns the `ContextualPanelTabHelper` for the active `WebState`, or
// `nullptr` when disconnected, empty, destroying, or unattached.
- (ContextualPanelTabHelper*)activeContextualPanelTabHelper {
  web::WebState* activeWebState = [self activeWebState];
  if (!activeWebState) {
    return nullptr;
  }
  return ContextualPanelTabHelper::FromWebState(activeWebState);
}

// Returns the `ContextualCueingTabHelper` for the active `WebState`, or
// `nullptr` when disconnected, empty, destroying, or unattached.
- (contextual_cueing::ContextualCueingTabHelper*)
    activeContextualCueingTabHelper {
  web::WebState* activeWebState = [self activeWebState];
  if (!activeWebState) {
    return nullptr;
  }
  return contextual_cueing::ContextualCueingTabHelper::FromWebState(
      activeWebState);
}

// Clears the active badge configuration and hides the consumer badge.
- (void)hideCurrentBadge {
  _currentBadgeConfig = nil;
  [self.consumer hideBadge];
}

// Dismisses any active Feature Engagement Tracker promo and clears contextual
// panel suppression on `webState`.
- (void)cleanUpGeminiCueForWebState:(web::WebState*)webState {
  [self ensureFETFeatureIsDismissed];
  PreventContextualPanelEntryPoint(webState, /*prevent=*/false);
}

// Dismisses any active Feature Engagement Tracker promo and clears contextual
// panel suppression on the active `WebState`.
- (void)cleanUpGeminiCue {
  [self cleanUpGeminiCueForWebState:[self activeWebState]];
}

// Starts Gemini from a tapped Gemini chip of `badgeType`, then hides the chip.
- (void)geminiChipTapped:(LocationBarBadgeType)badgeType {
  CHECK(IsGeminiChipBadgeType(badgeType));
  if (![self activeWebState]) {
    [self ensureFETFeatureIsDismissed];
    [self hideCurrentBadge];
    return;
  }
  // Cleaned up before starting Gemini so the entry flow does not see a stale
  // promo or a suppressed contextual panel entrypoint.
  [self cleanUpGeminiCue];
  if (badgeType == LocationBarBadgeType::kGeminiServerContextualCueChip) {
    contextual_cueing::ContextualCueingTabHelper* tabHelper =
        [self activeContextualCueingTabHelper];
    GeminiStartupState* state = [[GeminiStartupState alloc]
        initWithEntryPoint:gemini::EntryPoint::ContextualCueChip];
    state.prepopulatedPrompt =
        tabHelper ? tabHelper->GetContextualCuePrompt() : nil;
    state.shouldAutoSubmit = NO;
    [self.delegate locationBarBadgeMediator:self
        startGeminiEntryFlowWithStartupState:state];
    if (tabHelper) {
      tabHelper->RecordCueClicked();
    }
  } else {
    GeminiStartupState* state = [[GeminiStartupState alloc]
        initWithEntryPoint:gemini::EntryPoint::OmniboxChip];
    state.shouldAutoSubmit = NO;
    [self.delegate locationBarBadgeMediator:self
        startGeminiEntryFlowWithStartupState:state];
    _tracker->NotifyEvent(
        feature_engagement::events::kIOSGeminiContextualCueChipUsed);
  }

  _currentBadgeConfig = nil;
  // Ensure badge is hidden after the user interacts with it.
  if ([self.consumer isBadgeVisible]) {
    [self.consumer hideBadge];
  }
}

// Sets the suppression flag for the contextual panel entrypoint on the
// active `WebState`.
- (void)preventContextualPanelEntryPoint:(BOOL)prevent {
  PreventContextualPanelEntryPoint([self activeWebState], prevent);
}

// Dismisses the Feature Engagement Tracker feature. Safe to call
// multiple times as a cleanup function since Dismissed() only clears active
// in-memory tracking states without side effects.
- (void)ensureFETFeatureIsDismissed {
  if (_isFETPromoShowing) {
    if (!IsAskGeminiChipIgnoreCriteriaEnabled()) {
      _tracker->Dismissed(feature_engagement::kIPHiOSGeminiContextualCueChip);
    }
    _isFETPromoShowing = NO;
  }
}

// Starts the promo timer.
- (void)startPromoTimer:(LocationBarBadgeConfiguration*)badgeConfig {
  __weak LocationBarBadgeMediator* weakSelf = self;
  _promoStartTimer = std::make_unique<base::OneShotTimer>();
  _promoStartTimer->Start(FROM_HERE, kStartExpandTransitionTime,
                          base::BindOnce(^{
                            [weakSelf setupAndExpandChip:badgeConfig];
                          }));
}

// Timer to end the promo.
- (void)startEndPromoTimer {
  __weak LocationBarBadgeMediator* weakSelf = self;
  _promoEndTimer = std::make_unique<base::OneShotTimer>();
  _promoEndTimer->Start(FROM_HERE, kStartCollapseTransitionTime,
                        base::BindOnce(^{
                          [weakSelf cleanupAndTransitionToDefaultBadgeState];
                        }));
}

// Starts the promo timer for an IPH.
- (void)startIPHTimer:(LocationBarBadgeConfiguration*)badgeConfig {
  __weak LocationBarBadgeMediator* weakSelf = self;
  _promoStartTimer = std::make_unique<base::OneShotTimer>();
  _promoStartTimer->Start(FROM_HERE, kStartExpandTransitionTime,
                          base::BindOnce(^{
                            [weakSelf setupAndShowIPH:badgeConfig];
                          }));
}

// Transforms the badge into a chip and starts the timers to transition back to
// the default badge state.
- (void)setupAndExpandChip:(LocationBarBadgeConfiguration*)badgeConfig {
  if (![self shouldShowChip:badgeConfig] || ![self.delegate canShowChip:self]) {
    // Enable fullscreen in case it was disabled when trying to show the IPH.
    [self.delegate enableFullscreen];
    return;
  }

  [self.delegate disableFullscreen];
  [self.consumer expandBadgeContainer];
  _isChipExpanded = YES;
  [self chipShown:badgeConfig.badgeType];
  [self startEndPromoTimer];
  _promoStartTimer = nullptr;
}

// Shows the IPH related to the `badgeConfig`.
- (void)setupAndShowIPH:(LocationBarBadgeConfiguration*)badgeConfig {
  [self.delegate disableFullscreen];
  [self showIPH:badgeConfig];
}

// Shows a IPH with `badgeType`.
- (void)showIPH:(LocationBarBadgeConfiguration*)badgeConfig {
  LocationBarBadgeType badgeType = badgeConfig.badgeType;
  switch (badgeType) {
    case LocationBarBadgeType::kContextualPanelEntryPointSample:
    case LocationBarBadgeType::kReaderMode: {
      // Special case for first entrypoint appearances where an IPH is shown
      // instead of the large entrypoint. If showing the IPH fails, will
      // fallback to showing the large entrypoint.
      if (![self shouldShowIPH:badgeConfig.badgeType]) {
        [self setupAndExpandChip:badgeConfig];
        return;
      }

      // `shouldShowIPH:` above verified both the tab helper and its config.
      ContextualPanelTabHelper* contextualPanelTabHelper =
          [self activeContextualPanelTabHelper];
      CHECK(contextualPanelTabHelper);
      ContextualPanelItemConfiguration* config =
          contextualPanelTabHelper->GetFirstCachedConfig().get();
      CHECK(config);
      NSString* text = base::SysUTF8ToNSString(config->entrypoint_message);

      // Try to show the entrypoint's IPH and capture the result.
      BOOL success = [self attemptShowingEntrypointIPHWithText:text
                                                        config:config];

      // Show the large entrypoint if showing the IPH was not successful.
      if (!success) {
        [self setupAndExpandChip:badgeConfig];
        return;
      }

      [self.consumer highlightBadge:YES];

      std::optional<ContextualPanelTabHelper::EntrypointMetricsData>&
          metricsData = contextualPanelTabHelper->GetMetricsData();
      if (metricsData) {
        metricsData->iphWasShown = true;
      }

      contextualPanelTabHelper->SetLoudMomentEntrypointShown(true);
      // IPH was shown, so fire loud display metrics.
      [LocationBarBadgeMetrics
          logLoudDisplayContextualPanelEntrypointMetrics:metricsData];
      break;
    }
    case LocationBarBadgeType::kNone:
      break;
    default:
      break;
  }
  [self startEndPromoTimer];
}

// Changes the UI to the default badge state.
- (void)cleanupAndTransitionToDefaultBadgeState {
  [self dismissIPHAnimated:YES];
  [self.consumer collapseBadgeContainer];
  [self.delegate enableFullscreen];
  _promoEndTimer = nullptr;
}

// Cancels pending timers, clears expanded-chip state, dismisses any showing
// IPH, and removes any active fullscreen disabler.
- (void)resetTimersAndUIStateAnimated:(BOOL)animated {
  _promoStartTimer = nullptr;
  _promoEndTimer = nullptr;
  _isChipExpanded = NO;
  [self dismissIPHAnimated:animated];
  [self cleanupAndTransitionToDefaultBadgeState];
}

// Update `_activeWebState` to ensure the active WebState is observed.
- (void)updateActiveWebState:(web::WebState*)webState {
  if (_activeWebState) {
    _activeWebState->RemoveObserver(_webStateObserver.get());
  }

  _activeWebState = webState;
  _activeWebState->AddObserver(_webStateObserver.get());

  if (!IsLocationBarBadgeMigrationEnabled()) {
    return;
  }

  [self observeActiveInfobarBadgeTabHelper];

  ContextualPanelTabHelper* contextualPanelTabHelper =
      [self activeContextualPanelTabHelper];
  // In some cases (e.g. tests), an OTR web state (without a
  // ContextualPanelTabHelper) can be added to the web state list being
  // observed, even though this mediator is only created for non-OTR browsers.
  // Just in case, make sure there actually is a ContextualPanelTabHelper.
  if (!contextualPanelTabHelper) {
    [self hideCurrentBadge];
    return;
  }
  [self activeTabHasNewData:contextualPanelTabHelper->GetFirstCachedConfig()
                                .get()];
}

// Update old active WebState.
- (void)updateOldActiveWebstate:(web::WebState*)webState {
  if (!IsLocationBarBadgeMigrationEnabled()) {
    return;
  }

  // Update old active web state's visible time for ContextualPanelEntrypoint.
  ContextualPanelTabHelper* contextualPanelTabHelper =
      ContextualPanelTabHelper::FromWebState(webState);
  if (!contextualPanelTabHelper) {
    return;
  }
  std::optional<ContextualPanelTabHelper::EntrypointMetricsData>& metricsData =
      contextualPanelTabHelper->GetMetricsData();
  if (metricsData && metricsData->appearance_time) {
    metricsData->time_visible +=
        base::Time::Now() - metricsData->appearance_time.value();
    metricsData->appearance_time = std::nullopt;
  }
}

// Checks Feature Engagement Tracker criteria for a given `badgeType`. Returns
// `NO` when there is no active `WebState`; by default, returns `YES` as badges
// should show given no other criteria.
- (BOOL)shouldShowBadge:(LocationBarBadgeType)badgeType {
  if (![self activeWebState]) {
    return NO;
  }
  switch (badgeType) {
    case LocationBarBadgeType::kGeminiContextualCueChip:
      if (![self shouldShowGeminiContextualBadge]) {
        return NO;
      }
      [[fallthrough]];
    case LocationBarBadgeType::kGeminiServerContextualCueChip:
      if (!self.active) {
        return NO;
      }
      // `ContextualCueingTabHelper` already decided to show
      // `kGeminiServerContextualCueChip`.
      [self preventContextualPanelEntryPoint:YES];
      return YES;
    case LocationBarBadgeType::kNone:
      return NO;
    default:
      return YES;
  }
}

// Whether a chip with `badgeType` should show. Only use before the chip
// shows as this function can lead to `ShouldTriggerHelpUI` calls which are
// properly handled. FET dismiss calls are handled as long as the chip is shown.
- (BOOL)shouldShowChip:(LocationBarBadgeConfiguration*)badgeConfig {
  if (!badgeConfig.badgeText) {
    return NO;
  }

  LocationBarBadgeType badgeType = badgeConfig.badgeType;
  switch (badgeType) {
    case LocationBarBadgeType::kContextualPanelEntryPointSample:
    case LocationBarBadgeType::kReaderMode: {
      ContextualPanelTabHelper* contextualPanelTabHelper =
          [self activeContextualPanelTabHelper];
      return contextualPanelTabHelper &&
             [self canShowLargeEntrypointWithConfig:contextualPanelTabHelper
                                                        ->GetFirstCachedConfig()
                                                        .get()];
    }
    case LocationBarBadgeType::kNone:
      return NO;
    default:
      return YES;
  }
}

// Whether an IPH with `badgeType` should show.
- (BOOL)shouldShowIPH:(LocationBarBadgeType)badgeType {
  switch (badgeType) {
    case LocationBarBadgeType::kContextualPanelEntryPointSample:
    case LocationBarBadgeType::kReaderMode: {
      ContextualPanelTabHelper* contextualPanelTabHelper =
          [self activeContextualPanelTabHelper];
      return contextualPanelTabHelper &&
             [self canShowEntrypointIPHWithConfig:contextualPanelTabHelper
                                                      ->GetFirstCachedConfig()
                                                      .get()];
    }
    default:
      return NO;
  }
}

// Handles additional logic for `badgeType` when badge is shown.
- (void)badgeShown:(LocationBarBadgeType)badgeType {
  switch (badgeType) {
    case LocationBarBadgeType::kContextualPanelEntryPointSample:
    case LocationBarBadgeType::kReaderMode: {
      ContextualPanelTabHelper* contextualPanelTabHelper =
          [self activeContextualPanelTabHelper];
      if (!contextualPanelTabHelper) {
        break;
      }
      std::optional<ContextualPanelTabHelper::EntrypointMetricsData>&
          metricsData = contextualPanelTabHelper->GetMetricsData();
      [LocationBarBadgeMetrics
          logFirstDisplayContextualPanelEntrypointMetrics:metricsData];
      break;
    }
    default:
      break;
  }
  RecordLocationBarBadgeShown(badgeType);
}

// Handles additional logic for `badgeType` when the chip is shown.
- (void)chipShown:(LocationBarBadgeType)badgeType {
  switch (badgeType) {
    case LocationBarBadgeType::kContextualPanelEntryPointSample:
    case LocationBarBadgeType::kReaderMode: {
      ContextualPanelTabHelper* contextualPanelTabHelper =
          [self activeContextualPanelTabHelper];
      if (!contextualPanelTabHelper) {
        break;
      }
      std::optional<ContextualPanelTabHelper::EntrypointMetricsData>&
          metricsData = contextualPanelTabHelper->GetMetricsData();
      if (metricsData) {
        metricsData->largeEntrypointWasShown = true;
      }
      contextualPanelTabHelper->SetLoudMomentEntrypointShown(true);
      [LocationBarBadgeMetrics
          logLoudDisplayContextualPanelEntrypointMetrics:metricsData];
      break;
    }
    case LocationBarBadgeType::kGeminiContextualCueChip:
      _prefService->SetTime(prefs::kLastGeminiContextualChipDisplayedTimestamp,
                            base::Time::Now());
      break;
    default:
      break;
  }
}

// Whether to show Gemini contextual badge before it transforms into a chip.
// Checks if the page is eligible for Gemini, a user has consented, and checks
// if two hours has passed since the last chip display.
- (BOOL)shouldShowGeminiContextualBadge {
  if (IsChromeNextIaEnabled() && !self.active) {
    return NO;
  }
  if (_geminiBrowserAgent && _geminiBrowserAgent->is_floaty_invoked()) {
    return NO;
  }
  ProfileIOS* profile =
      _activeWebState
          ? ProfileIOS::FromBrowserState(_activeWebState->GetBrowserState())
          : nullptr;
  BOOL isPageEligible =
      gemini::IsGeminiAvailable(gemini::EntryPoint::DirectOmniboxBadge, profile,
                                _activeWebState)
          .enabled;
  BOOL isConsentEligible = _prefService->GetBoolean(prefs::kIOSBwgConsent);

  // Checks if an eligible amount of time has passed since the last chip
  // display.
  base::Time lastDisplayedChipTime =
      _prefService->GetTime(prefs::kLastGeminiContextualChipDisplayedTimestamp);
  base::TimeDelta timeSinceLastShown =
      base::Time::Now() - lastDisplayedChipTime;
  BOOL eligibleTimeWindow =
      timeSinceLastShown >= base::Hours(kGeminiContextualCueChipSlidingWindow);

  // If the promo is being displayed, do not allow the chip to show.
  if (_isFETPromoShowing) {
    return NO;
  }

  if (IsAskGeminiChipIgnoreCriteriaEnabled()) {
    return YES;
  }

  if (!(isPageEligible && isConsentEligible && eligibleTimeWindow)) {
    return NO;
  }

  BOOL shouldTrigger = _tracker->ShouldTriggerHelpUI(
      feature_engagement::kIPHiOSGeminiContextualCueChip);
  if (shouldTrigger) {
    _isFETPromoShowing = YES;
  }
  return shouldTrigger;
}

#pragma mark - Private ContextualPanelEntrypoint

// Updates the entrypoint state whenever the active tab changes or new data is
// provided.
- (void)activeTabHasNewData:(ContextualPanelItemConfiguration*)config {
  if (_isFETPromoShowing) {
    return;
  }

  // Prevents entrypoint updates from showing while Gemini prevents them, and
  // preserves an already-displayed Gemini contextual cue chip.
  if (IsPageActionMenuEnabled()) {
    if (web::WebState* activeWebState = [self activeWebState]) {
      GeminiTabHelper* geminiTabHelper =
          GeminiTabHelper::FromWebState(activeWebState);
      if (geminiTabHelper &&
          geminiTabHelper->ShouldPreventContextualPanelEntryPoint()) {
        if (!_currentBadgeConfig ||
            !IsGeminiChipBadgeType(_currentBadgeConfig.badgeType)) {
          [self resetTimersAndUIStateAnimated:NO];
          [self hideCurrentBadge];
        }
        return;
      }
    }
  }

  [self resetTimersAndUIStateAnimated:NO];

  if (!config) {
    [self hideCurrentBadge];
    return;
  }

  ContextualPanelTabHelper* contextualPanelTabHelper =
      [self activeContextualPanelTabHelper];
  if (!contextualPanelTabHelper) {
    [self hideCurrentBadge];
    return;
  }

  std::optional<ContextualPanelTabHelper::EntrypointMetricsData>& metricsData =
      contextualPanelTabHelper->GetMetricsData();

  if (!metricsData) {
    ContextualPanelTabHelper::EntrypointMetricsData metricData;
    metricData.entrypoint_item_type = config->item_type;
    contextualPanelTabHelper->SetMetricsData(metricData);
  } else if (!metricsData->appearance_time) {
    metricsData->appearance_time = base::Time::Now();
  }

  LocationBarBadgeConfiguration* badgeConfig =
      [self createConfigFromContextualPanelEntrypointConfig:config];
  [self updateBadgeConfig:badgeConfig];
  [self.consumer setContextualPanelItemType:config->item_type];
  [self.consumer
      transitionToContextualPanelOpenedState:
          contextualPanelTabHelper->IsContextualPanelCurrentlyOpened()];
}

// Whether to show the Contextual Panel Entrypoint IPH given a `config`.
- (BOOL)canShowEntrypointIPHWithConfig:
    (ContextualPanelItemConfiguration*)config {
  return [self canShowLoudEntrypointMoment] && config &&
         config->CanShowEntrypointIPH() &&
         _tracker->WouldTriggerHelpUI(*config->iph_feature);
}

// Whether to show a loud contextual panel entrypoint moment.
- (BOOL)canShowLoudEntrypointMoment {
  ContextualPanelTabHelper* contextualPanelTabHelper =
      [self activeContextualPanelTabHelper];
  return contextualPanelTabHelper && !_infobarBadgesCurrentlyShown &&
         !contextualPanelTabHelper->IsContextualPanelCurrentlyOpened() &&
         !contextualPanelTabHelper->WasLoudMomentEntrypointShown() &&
         !contextualPanelTabHelper->WasLoudMomentEntrypointCanceled() &&
         [self.delegate canShowChip:self];
}

// Creates a `LocationBarBadgeConfiguration` from
// a `ContextualPanelItemConfiguration`.
- (LocationBarBadgeConfiguration*)
    createConfigFromContextualPanelEntrypointConfig:
        (ContextualPanelItemConfiguration*)config {
  if (!config) {
    return nil;
  }

  LocationBarBadgeType badgeType;
  switch (config->item_type) {
    case ContextualPanelItemType::SamplePanelItem:
      badgeType = LocationBarBadgeType::kContextualPanelEntryPointSample;
      break;
    case ContextualPanelItemType::ReaderModeItem:
      badgeType = LocationBarBadgeType::kReaderMode;
      break;
  }

  RecordLocationBarBadgeUpdate(badgeType);
  // TODO(crbug.com/574559217): Store Contextual Panel Entrypoint badges
  // instead of preventing them.
  if ([self.consumer isBadgeVisible]) {
    return nil;
  }

  NSString* accessibilityLabel =
      base::SysUTF8ToNSString(config->accessibility_label);

  UIImage* image =
      SymbolWithPointSize(config->entrypoint_symbol, kBadgeSymbolPointSize);

  LocationBarBadgeConfiguration* badgeConfig =
      [[LocationBarBadgeConfiguration alloc]
           initWithBadgeType:badgeType
          accessibilityLabel:accessibilityLabel
                  badgeImage:image];
  badgeConfig.badgeText = base::SysUTF8ToNSString(config->entrypoint_message);

  if (config->accessibility_hint.size() > 0) {
    badgeConfig.accessibilityHint =
        base::SysUTF8ToNSString(config->accessibility_hint);
  }
  return badgeConfig;
}

// Tries to show the entrypoint's IPH with the config text, and returns whether
// it was shown successfully. Also passes the current config's entrypoint FET
// feature, which controls whether the IPH can be shown.
- (BOOL)attemptShowingEntrypointIPHWithText:(NSString*)text
                                     config:(ContextualPanelItemConfiguration*)
                                                config {
  BOOL isBottomOmnibox = [self.delegate isBottomOmniboxActive];

  CGPoint anchorPoint =
      [self.delegate helpAnchorUsingBottomOmnibox:isBottomOmnibox];

  BOOL shown = [_entrypointHelpHandler
      showContextualPanelEntrypointIPHWithConfig:config
                                     anchorPoint:anchorPoint
                                 isBottomOmnibox:isBottomOmnibox];

  return shown;
}

// Whether a large contextual panel entrypoint moment can show.
- (BOOL)canShowLargeEntrypointWithConfig:
    (ContextualPanelItemConfiguration*)config {
  return [self canShowLoudEntrypointMoment] && config &&
         config->CanShowLargeEntrypoint();
}

- (void)contextualPanelEntrypointBadgeTapped {
  ContextualPanelTabHelper* contextualPanelTabHelper =
      [self activeContextualPanelTabHelper];
  if (!contextualPanelTabHelper) {
    [self hideCurrentBadge];
    return;
  }
  ContextualPanelItemConfiguration* config =
      contextualPanelTabHelper->GetFirstCachedConfig().get();
  std::optional<ContextualPanelTabHelper::EntrypointMetricsData>& metricsData =
      contextualPanelTabHelper->GetMetricsData();

  if (contextualPanelTabHelper->IsContextualPanelCurrentlyOpened()) {
    [LocationBarBadgeMetrics
        logContextualPanelEntrypointDismissMetrics:metricsData];
    [_contextualSheetHandler closeContextualSheet];
  } else {
    [LocationBarBadgeMetrics
        logFirstTapMetricsContextualPanelEntrypointMetrics:metricsData];
    if (!config || !config->entrypoint_custom_action) {
      // The contextual panel should not be opened if there is a primary item
      // with a custom action.
      [_contextualSheetHandler openContextualSheet];
    }
  }

  if (config && config->entrypoint_custom_action) {
    // Regardless of whether the contextual panel is opened or closed, if the
    // primary item has a custom action, then it should be triggered when upon
    // being tapped.
    config->entrypoint_custom_action.Run();
  }

  if (!config || config->iph_entrypoint_used_event_name.empty()) {
    return;
  }
  _tracker->NotifyEvent(config->iph_entrypoint_used_event_name);
}

- (void)cancelContextualPanelEntrypointLoudMoment {
  _promoStartTimer = nullptr;
  // Leave `_isChipExpanded` set so `-handleBadgeContainerCollapse:` finishes
  // cleaning up any expanded Ask Gemini cue once the collapse completes.
  [self cleanupAndTransitionToDefaultBadgeState];
  ContextualPanelTabHelper* contextualPanelTabHelper =
      [self activeContextualPanelTabHelper];
  if (!contextualPanelTabHelper) {
    return;
  }
  contextualPanelTabHelper->SetLoudMomentEntrypointCanceled(true);
}

@end
