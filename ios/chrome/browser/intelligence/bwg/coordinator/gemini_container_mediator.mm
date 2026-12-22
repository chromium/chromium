// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/intelligence/bwg/coordinator/gemini_container_mediator.h"

#import <CoreLocation/CoreLocation.h>

#import <algorithm>
#import <memory>
#import <optional>
#import <utility>

#import "base/cancelable_callback.h"
#import "base/check.h"
#import "base/functional/bind.h"
#import "base/functional/callback.h"
#import "base/location.h"
#import "base/memory/raw_ptr.h"
#import "base/strings/sys_string_conversions.h"
#import "base/time/time.h"
#import "base/timer/timer.h"
#import "components/feature_engagement/public/event_constants.h"
#import "components/feature_engagement/public/feature_constants.h"
#import "components/feature_engagement/public/tracker.h"
#import "components/prefs/ios/pref_observer_bridge.h"
#import "components/prefs/pref_change_registrar.h"
#import "components/prefs/pref_service.h"
#import "components/signin/public/base/consent_level.h"
#import "components/signin/public/identity_manager/identity_manager.h"
#import "components/signin/public/identity_manager/objc/identity_manager_observer_bridge.h"
#import "ios/chrome/browser/assistant/coordinator/assistant_container_commands.h"
#import "ios/chrome/browser/assistant/ui/assistant_container_detent.h"
#import "ios/chrome/browser/assistant/ui/assistant_container_view_controller.h"
#import "ios/chrome/browser/feature_engagement/model/tracker_factory.h"
#import "ios/chrome/browser/fullscreen/public/fullscreen_metrics.h"
#import "ios/chrome/browser/geolocation/model/geolocation_manager.h"
#import "ios/chrome/browser/intelligence/actor/ui/actuation_worklog_view_data.h"
#import "ios/chrome/browser/intelligence/bwg/coordinator/gemini_actor_task_store.h"
#import "ios/chrome/browser/intelligence/bwg/coordinator/gemini_actor_task_store_manager.h"
#import "ios/chrome/browser/intelligence/bwg/coordinator/gemini_container_header_manager.h"
#import "ios/chrome/browser/intelligence/bwg/coordinator/gemini_container_mediator_delegate.h"
#import "ios/chrome/browser/intelligence/bwg/coordinator/gemini_container_mediator_event_handler.h"
#import "ios/chrome/browser/intelligence/bwg/coordinator/gemini_container_snackbar_manager.h"
#import "ios/chrome/browser/intelligence/bwg/coordinator/gemini_container_ui_state_manager.h"
#import "ios/chrome/browser/intelligence/bwg/metrics/gemini_metrics.h"
#import "ios/chrome/browser/intelligence/bwg/metrics/gemini_session_metrics_manager.h"
#import "ios/chrome/browser/intelligence/bwg/model/gemini_configuration.h"
#import "ios/chrome/browser/intelligence/bwg/model/gemini_gateway_manager.h"
#import "ios/chrome/browser/intelligence/bwg/model/gemini_page_context.h"
#import "ios/chrome/browser/intelligence/bwg/model/gemini_service.h"
#import "ios/chrome/browser/intelligence/bwg/model/gemini_service_factory.h"
#import "ios/chrome/browser/intelligence/bwg/model/gemini_session_handler.h"
#import "ios/chrome/browser/intelligence/bwg/model/gemini_shared_tabs_manager.h"
#import "ios/chrome/browser/intelligence/bwg/model/gemini_tab_helper.h"
#import "ios/chrome/browser/intelligence/bwg/model/gemini_tab_helper_observer.h"
#import "ios/chrome/browser/intelligence/bwg/model/gemini_tab_picker_handler.h"
#import "ios/chrome/browser/intelligence/bwg/utils/gemini_constants.h"
#import "ios/chrome/browser/intelligence/bwg/utils/gemini_feature_availability.h"
#import "ios/chrome/browser/intelligence/bwg/utils/gemini_live_utils.h"
#import "ios/chrome/browser/intelligence/bwg/utils/gemini_prefs.h"
#import "ios/chrome/browser/intelligence/features/features.h"
#import "ios/chrome/browser/intelligence/zero_state_suggestions/ui/gemini_zero_state_consumer.h"
#import "ios/chrome/browser/intelligence/zero_state_suggestions/zero_state_suggestions_service.h"
#import "ios/chrome/browser/ntp/model/new_tab_page_util.h"
#import "ios/chrome/browser/shared/coordinator/scene/scene_state.h"
#import "ios/chrome/browser/shared/coordinator/scene/state/incognito_state.h"
#import "ios/chrome/browser/shared/coordinator/scene/state/lens_overlay_state_notifier.h"
#import "ios/chrome/browser/shared/coordinator/scene/state/tab_grid_state.h"
#import "ios/chrome/browser/shared/model/application_context/application_context.h"
#import "ios/chrome/browser/shared/model/browser/browser.h"
#import "ios/chrome/browser/shared/model/prefs/pref_names.h"
#import "ios/chrome/browser/shared/model/profile/profile_ios.h"
#import "ios/chrome/browser/shared/model/web_state_list/web_state_list.h"
#import "ios/chrome/browser/shared/model/web_state_list/web_state_list_observer.h"
#import "ios/chrome/browser/shared/public/commands/fullscreen_commands.h"
#import "ios/chrome/browser/shared/public/commands/gemini_commands.h"
#import "ios/chrome/browser/shared/public/commands/snackbar_commands.h"
#import "ios/chrome/browser/shared/public/snackbar/snackbar_message.h"
#import "ios/chrome/browser/signin/model/authentication_service.h"
#import "ios/chrome/browser/signin/model/identity_manager_factory.h"
#import "ios/chrome/grit/ios_strings.h"
#import "ios/public/provider/chrome/browser/bwg/bwg_gateway_protocol.h"
#import "ios/public/provider/chrome/browser/bwg/gemini_api.h"
#import "ui/base/l10n/l10n_util.h"

using enum AssistantContainerDetent;
using ios::provider::GeminiClientMode;
using ios::provider::GeminiDormantReason;
using ios::provider::GeminiErrorCode;
using ios::provider::GeminiLocationPermissionState;
using ios::provider::GeminiViewMode;
using ios::provider::GeminiViewState;

@interface GeminiContainerMediator () <GeminiActorTaskStoreDelegate,
                                       GeminiActorTaskStoreManagerObserver,
                                       GeminiContainerUIStateManagerDelegate,
                                       IdentityManagerObserving,
                                       IncognitoStateObserver,
                                       LensOverlayStateNotifierObserver,
                                       PrefObserverDelegate,
                                       TabGridStateObserving>

// Called when the active `WebState` changes.
- (void)onActiveWebStateChanged:(web::WebState*)oldActive
                      newActive:(web::WebState*)newActive;

// Called when a new tab page is inserted and activated.
- (void)onNewTabPageInserted;

// Called when the page context for `webState` is updated.
- (void)onPageContextUpdated:(web::WebState*)webState;

// Called when the page content sharing preference changes.
- (void)onPageContentPrefChanged;

// Called when the `WebStateList` is destroyed.
- (void)onWebStateListDestroyed;

@end

namespace {

// Maximum time to wait for full page context generation before presenting the
// container when the invocation auto-submits its prompt.
constexpr base::TimeDelta kAutoSubmitPageContextTimeout = base::Seconds(2);
// Minimum zero-state medium detent height, as a ratio of the large detent
// height. This is a Gemini zero-state requirement, independent of the
// container's own default medium detent.
constexpr CGFloat kMinZeroStateDetentHeightRatio = 0.5;

// Returns whether a page context in computation `state` can be shared with
// Gemini.
bool IsPageContextComputationEligible(
    ios::provider::GeminiPageContextComputationState state) {
  return state == ios::provider::GeminiPageContextComputationState::kSuccess ||
         state == ios::provider::GeminiPageContextComputationState::kPending;
}

// Returns whether `startup_state` requests auto-submitting a non-empty prompt.
bool IsAutoSubmitStartupState(GeminiStartupState* startup_state) {
  return startup_state.shouldAutoSubmit &&
         startup_state.prepopulatedPrompt.length > 0;
}

// Returns whether Chrome has OS-level location authorization.
bool IsOSLocationAuthorized(CLAuthorizationStatus status) {
  switch (status) {
    case kCLAuthorizationStatusAuthorizedAlways:
    case kCLAuthorizationStatusAuthorizedWhenInUse:
      return true;
    case kCLAuthorizationStatusNotDetermined:
    case kCLAuthorizationStatusRestricted:
    case kCLAuthorizationStatusDenied:
      return false;
  }
  // `CLAuthorizationStatus` is an OS-provided enum (and may also come from a
  // persisted cache); fail closed for any unrecognized runtime value.
  return false;
}

// Resolves the Gemini location permission state from Chrome's OS location
// authorization and the Gemini precise location preference. `pref_service`
// must be non-null.
GeminiLocationPermissionState ResolveLocationPermissionState(
    PrefService* pref_service) {
  CHECK(pref_service);
  if (!IsOSLocationAuthorized(
          [GeolocationManager sharedInstance].authorizationStatus)) {
    // There is no dedicated state for the Gemini preference being on while OS
    // permission is not granted; returning `kBWGAndOSDisabled` prevents the
    // SDK from prompting for or using device location.
    return GeminiLocationPermissionState::kBWGAndOSDisabled;
  }

  // When `IsGeminiPreciseLocationEnabled()` is off, the Gemini-level toggle is
  // not shown in settings, so follow Chrome's OS location authorization.
  if (IsGeminiPreciseLocationEnabled() &&
      !pref_service->GetBoolean(prefs::kIOSBWGPreciseLocationSetting)) {
    return GeminiLocationPermissionState::kBWGDisabled;
  }

  return GeminiLocationPermissionState::kFullyGranted;
}

// Internal C++ observer for `WebStateList` active `WebState` changes.
class GeminiContainerMediatorWebStateListObserver
    : public WebStateListObserver {
 public:
  explicit GeminiContainerMediatorWebStateListObserver(
      GeminiContainerMediator* mediator)
      : mediator_(mediator) {}

  ~GeminiContainerMediatorWebStateListObserver() override = default;

  // WebStateListObserver:
  void WebStateListDidChange(WebStateList* web_state_list,
                             const WebStateListChange& change,
                             const WebStateListStatus& status) override {
    if (status.active_web_state_change()) {
      [mediator_ onActiveWebStateChanged:status.old_active_web_state
                               newActive:status.new_active_web_state];
      if (change.type() == WebStateListChange::Type::kInsert &&
          IsVisibleURLNewTabPage(status.new_active_web_state)) {
        [mediator_ onNewTabPageInserted];
      }
    }
  }

  void WebStateListDestroyed(WebStateList* web_state_list) override {
    web_state_list->RemoveObserver(this);
    [mediator_ onWebStateListDestroyed];
  }

 private:
  __weak GeminiContainerMediator* mediator_ = nil;
};

// Internal C++ observer for `GeminiTabHelper` events.
class GeminiContainerMediatorTabHelperObserver
    : public GeminiTabHelperObserver {
 public:
  explicit GeminiContainerMediatorTabHelperObserver(
      GeminiContainerMediator* mediator)
      : mediator_(mediator) {}

  ~GeminiContainerMediatorTabHelperObserver() override = default;

  // GeminiTabHelperObserver:
  void OnPageContextUpdated(web::WebState* web_state) override {
    [mediator_ onPageContextUpdated:web_state];
  }

  void OnGeminiTabHelperDestroyed(GeminiTabHelper* tab_helper) override {
    tab_helper->RemoveObserver(this);
  }

 private:
  __weak GeminiContainerMediator* mediator_ = nil;
};

}  // namespace

@implementation GeminiContainerMediator {
  // WebStateList for the browser.
  raw_ptr<WebStateList> _webStateList;
  // Profile for the browser.
  raw_ptr<ProfileIOS> _profile;
  // Creates the stores of the Gemini actor tasks.
  GeminiActorTaskStoreManager* _taskStoreManager;
  // Authentication service used to retrieve the primary identity.
  raw_ptr<AuthenticationService> _authService;
  // Incognito state for the browser's scene.
  __weak IncognitoState* _incognitoState;
  // Observer bridge for `IdentityManager` events.
  std::unique_ptr<signin::IdentityManagerObserverBridge>
      _identityManagerObserverBridge;
  // Registrar for tracking user preference changes.
  std::unique_ptr<PrefChangeRegistrar> _prefChangeRegistrar;
  // Observer bridge for preference changes.
  std::unique_ptr<PrefObserverBridge> _prefObserverBridge;
  // Manager for shared tabs in a Gemini session.
  raw_ptr<GeminiSharedTabsManager> _sharedTabsManager;
  // Manager for tracking and recording Gemini session metrics.
  GeminiSessionMetricsManager* _sessionMetricsManager;
  // Track if we have triggered feature engagement for Gemini Live IPH or New
  // Badge.
  BOOL _hasTriggeredGeminiLiveIPH;
  BOOL _hasTriggeredGeminiLiveNewBadge;
  // Whether the "What can Gemini do" suggestion was shown during the current
  // Gemini session. Its feature engagement trigger event is recorded once when
  // the session ends, so the suggestion stays visible for the whole session.
  BOOL _hasShownWhatCanGeminiDoSuggestion;
  // State manager for container UI state transitions.
  GeminiContainerUIStateManager* _stateManager;
  // Observer for `WebStateList` active `WebState` changes.
  std::unique_ptr<GeminiContainerMediatorWebStateListObserver>
      _webStateListObserver;
  // Observer for `GeminiTabHelper` events.
  std::unique_ptr<GeminiContainerMediatorTabHelperObserver> _tabHelperObserver;
  // Tab grid state observed to minimize the container when entering the tab
  // grid.
  TabGridState* _tabGridState;
  // Lens overlay state notifier observed to dismiss the container when Lens
  // Overlay prepares.
  LensOverlayStateNotifier* _lensOverlayStateNotifier;
  // Incremented whenever the zero-state suggestions are updated, so that
  // results from superseded fetches are dropped.
  // TODO(crbug.com/582737077): Remove and cancel in-flight fetch instead
  NSUInteger _zeroStateSuggestionsRequestID;
  // Whether the last page context propagated for the active tab can't be
  // shared with Gemini (e.g. protected page). Updated on every page context
  // propagation, including partial ones on navigation and tab switches.
  BOOL _activePageContextIneligible;
  // Pending container presentation waiting for full page context generation
  // before auto-submitting its prompt.
  base::CancelableRepeatingCallback<void(GeminiPageContext*)>
      _pendingPresentation;
  // Timer bounding how long `_pendingPresentation` waits for full page context.
  base::OneShotTimer _pendingPresentationTimer;
  // Full page context generated during `prepareForPresentation` to seed the
  // initial UI state when `didPresentContainer` is called.
  GeminiPageContext* _initialPageContext;
  // Last large detent height reported by the assistant container, or a
  // non-positive value until it is computed. This is used to calculate the
  // medium detent height in zero state.
  NSInteger _lastLargeDetentHeight;
  // Last UI state applied to the currently presented assistant container, or
  // `std::nullopt` before initial setup or after dismissal.
  std::optional<GeminiContainerUIState> _lastAppliedUIState;
}

- (instancetype)
          initWithBrowser:(Browser*)browser
             actorService:(actor::ActorService*)actorService
    authenticationService:(AuthenticationService*)authService
             eventHandler:(GeminiContainerMediatorEventHandler*)eventHandler
        sharedTabsManager:(GeminiSharedTabsManager*)sharedTabsManager
    sessionMetricsManager:(GeminiSessionMetricsManager*)sessionMetricsManager {
  self = [super init];
  if (self) {
    _eventHandler = eventHandler;
    _sharedTabsManager = sharedTabsManager;
    _sessionMetricsManager = sessionMetricsManager;
    _authService = authService;
    if (browser) {
      _webStateList = browser->GetWebStateList();
      _profile = browser->GetProfile();
      _tabGridState = browser->GetSceneState().tabGridState;
      _lensOverlayStateNotifier =
          browser->GetSceneState().lensOverlayStateNotifier;
      _incognitoState = browser->GetSceneState().incognitoState;
    }
    _taskStoreManager =
        [[GeminiActorTaskStoreManager alloc] initWithActorService:actorService];
    [_taskStoreManager addObserver:self];
    _gatewayManager = [[GeminiGatewayManager alloc] initWithBrowser:browser
                                                  viewStateDelegate:self];
    _gatewayManager.tabPickerHandler.sharedTabsManager = sharedTabsManager;
    _stateManager = [[GeminiContainerUIStateManager alloc] init];
    _stateManager.delegate = self;
  }
  return self;
}

#pragma mark - Property Getters and Setters

- (id<BWGGatewayProtocol>)gateway {
  return _gatewayManager.gateway;
}

#pragma mark - Public Methods

- (GeminiConfiguration*)
    createGeminiConfigurationForActiveWebState:(GeminiStartupState*)startupState
                                   pageContext:(GeminiPageContext*)pageContext {
  if (startupState) {
    _startupState = startupState;
  }

  GeminiTabHelper* geminiTabHelper = [self activeTabHelper];
  if (!geminiTabHelper) {
    return nil;
  }

  GeminiPageContext* initialPageContext =
      pageContext ? pageContext : geminiTabHelper->GetPartialPageContext();
  [self applyUserPrefsToPageContext:initialPageContext];
  // Seed the eligibility before the initial zero-state fetch, which runs before
  // the first page context propagation.
  _activePageContextIneligible = !IsPageContextComputationEligible(
      initialPageContext.geminiPageContextComputationState);

  return [self createGeminiConfigurationWithTabHelper:geminiTabHelper
                                          pageContext:initialPageContext
                                         startupState:startupState];
}

- (BOOL)shouldShowSuggestionChipsForEntryPoint:
    (gemini::EntryPoint)entryPoint {
  if ([GeminiContainerUIStateManager
          shouldSuppressSuggestionChipsForEntryPoint:entryPoint]) {
    return NO;
  }

  GeminiTabHelper* geminiTabHelper = [self activeTabHelper];
  return geminiTabHelper && geminiTabHelper->ShouldShowSuggestionChips();
}

- (void)fetchZeroStateSuggestions {
  if (!self.zeroStateConsumer ||
      !_stateManager.currentUIState.zeroStateVisible) {
    return;
  }

  GeminiTabHelper* geminiTabHelper = [self activeTabHelper];
  BOOL pageContextDetached =
      ios::provider::GetCurrentPageContextAttachmentState() ==
      ios::provider::GeminiPageContextAttachmentState::kDetached;
  if (_stateManager.zeroStateSuggestionChipsSuppressed || !geminiTabHelper ||
      pageContextDetached || _activePageContextIneligible ||
      ![self isPageContextEligibleForTabHelper:geminiTabHelper] ||
      !geminiTabHelper->ShouldShowSuggestionChips()) {
    [self setZeroStateSuggestions:@[]];
    return;
  }

  // Set the suggestions to nil to show empty buttons while fetching them.
  [self setZeroStateSuggestions:nil];

  NSUInteger requestID = _zeroStateSuggestionsRequestID;
  __weak __typeof(self) weakSelf = self;
  geminiTabHelper->FetchZeroStateSuggestions(
      base::BindOnce(^(NSArray<ZeroStateSuggestion*>* suggestions) {
        [weakSelf onZeroStateSuggestionsFetched:suggestions
                                      requestID:requestID];
      }));
}

- (BOOL)shouldBlockQuerySubmissionWhileLoadingForEntryPoint:
    (gemini::EntryPoint)entryPoint {
  return entryPoint == gemini::EntryPoint::AppSwitcherAISummarization &&
         IsAppSwitcherAISummarizationEnabled();
}

- (BOOL)shouldShowPageLoadingSnackbarOnOpeningInvocationForEntryPoint:
    (gemini::EntryPoint)entryPoint {
  return entryPoint == gemini::EntryPoint::AppSwitcherAISummarization &&
         IsAppSwitcherAISummarizationEnabled();
}

- (void)prepareForPresentation {
  [self cancelPendingPresentation];
  // Attach before the early return so non-auto-submit launches also observe
  // account changes while waiting on cross-window dismissal.
  [self attachIdentityManagerObserver];

  if (!IsAutoSubmitStartupState(self.startupState)) {
    [self notifyReadyForPresentationWithPageContext:nil];
    return;
  }

  GeminiTabHelper* tabHelper = [self activeTabHelper];
  if (!tabHelper) {
    // Cannot present if there is no active WebState or tab helper.
    return;
  }
  [self attachWebStateListObserver];
  __weak __typeof(self) weakSelf = self;
  _pendingPresentation.Reset(base::BindRepeating(
      [](__typeof(self) strongSelf, GeminiPageContext* pageContext) {
        [strongSelf notifyReadyForPresentationWithPageContext:pageContext];
      },
      weakSelf));
  _pendingPresentationTimer.Start(
      FROM_HERE, kAutoSubmitPageContextTimeout,
      base::BindOnce(_pendingPresentation.callback(), nil));
  tabHelper->GeneratePageContext(_pendingPresentation.callback());
}

- (void)didPresentContainer {
  [_tabGridState addObserver:self];
  [_lensOverlayStateNotifier addObserver:self];
  [self updateSharedTabsForActiveWebState];
  [self setupInitialUIState];
  // Request full page context generation, which will update the container once
  // it's available. Skipped when the container is invoked with an already
  // generated `_initialPageContext`, since a regeneration right after the
  // invocation would race the auto-submitted prompt.
  if (!_initialPageContext) {
    [self requestActivePageContextGeneration];
  }
  _initialPageContext = nil;
  [self onFloatyInvoked];
}

- (void)onFloatyInvoked {
  [self attachObservers];
}

- (void)onFloatyDismiss {
  if (IsIOSGeminiBottomSheetMigrationEnabled()) {
    [_sessionMetricsManager sessionDismissed];
  }
  [_gatewayManager.sessionHandler recordSessionDismissed];

  feature_engagement::Tracker* tracker =
      _profile ? feature_engagement::TrackerFactory::GetForProfile(_profile)
               : nullptr;
  if (tracker) {
    if (_hasTriggeredGeminiLiveIPH) {
      tracker->Dismissed(feature_engagement::kIPHiOSGeminiLiveIPHFeature);
      _hasTriggeredGeminiLiveIPH = NO;
    }
    if (_hasTriggeredGeminiLiveNewBadge) {
      tracker->Dismissed(feature_engagement::kIPHiOSGeminiLiveNewBadgeFeature);
      _hasTriggeredGeminiLiveNewBadge = NO;
    }
    if (_hasShownWhatCanGeminiDoSuggestion) {
      tracker->NotifyEvent(
          feature_engagement::events::kIOSGeminiWhatCanGeminiDoTriggered);
    }
  }
  _hasShownWhatCanGeminiDoSuggestion = NO;

  [self cancelPageContextGeneration];
  _lastAppliedUIState = std::nullopt;
  [_stateManager reset];
  [self.snackbarManager reset];
  [self detachObservers];
  gemini::UpdateGeminiLiveIconVisibility(_profile, /*in_live_mode=*/false);
  ios::provider::ResetGemini();
}

- (void)setConsumer:(id<GeminiContainerConsumer>)consumer {
  CHECK(IsIOSGeminiBottomSheetMigrationEnabled());
  _consumer = consumer;
}

- (void)disconnect {
  [self cancelPendingPresentation];
  _initialPageContext = nil;
  [self onFloatyDismiss];

  [_taskStoreManager removeObserver:self];
  [_taskStoreManager disconnect];
  _taskStoreManager = nil;
  [_tabGridState removeObserver:self];
  _tabGridState = nil;
  [_lensOverlayStateNotifier removeObserver:self];
  _lensOverlayStateNotifier = nil;

  self.zeroStateConsumer = nil;
  _startupState = nil;
  _eventHandler = nullptr;
  _containerHandler = nil;
  _geminiHandler = nil;
  _sharedTabsManager = nullptr;
  _sessionMetricsManager = nil;
  self.fullscreenHandler = nil;
  self.snackbarHandler = nil;
  self.headerManager = nil;
  self.snackbarManager = nil;
  _consumer = nil;
  _webStateList = nullptr;
  _prefObserverBridge.reset();
  _prefChangeRegistrar.reset();
  _profile = nullptr;
  _authService = nullptr;
  _incognitoState = nil;
  [_gatewayManager disconnect];
  _gatewayManager = nil;
  [_stateManager reset];
  _stateManager.delegate = nil;
}

- (void)updateWithStartupState:(GeminiStartupState*)startupState {
  if (!startupState) {
    return;
  }
  _startupState = startupState;
  gemini::EntryPoint entryPoint = startupState.entryPoint;

  // TODO(crbug.com/590866607): Revisit updating entry-point suggestion chip
  // suppression on `_stateManager` right before fetching zero-state
  // suggestions.
  [_stateManager updateSuggestionChipsSuppressionForEntryPoint:entryPoint];
  [self fetchZeroStateSuggestions];

  [self updateSharedTabsForActiveWebState];

  if (startupState.imageAttachment) {
    ios::provider::AttachImage(startupState.imageAttachment);
  }

  [self updateFloatyWithPartialPageContext];

  if (startupState.prepopulatedPrompt) {
    ios::provider::UpdatePromptAction(entryPoint,
                                      startupState.prepopulatedPrompt,
                                      startupState.shouldAutoSubmit);
  }

  ios::provider::SetShouldShowSuggestionChips(
      [self shouldShowSuggestionChipsForEntryPoint:entryPoint]);

  ios::provider::SetBlockQuerySubmissionWhileLoading(
      [self shouldBlockQuerySubmissionWhileLoadingForEntryPoint:entryPoint]);

  const bool isBottomSheetMigrationEnabled =
      IsIOSGeminiBottomSheetMigrationEnabled();
  ios::provider::SetShowPageLoadingSnackbarOnOpeningInvocation(
      isBottomSheetMigrationEnabled
          ? false
          : [self shouldShowPageLoadingSnackbarOnOpeningInvocationForEntryPoint:
                      entryPoint]);

  if (isBottomSheetMigrationEnabled) {
    [self exitFullscreen];
    // Expanding the container might cause queued snackbars to be displayed, so
    // call `showSnackbarsForStartupState:` first to drop already queued
    // snackbars and enqueue snackbars for the new invocation before expanding
    // the container. Runs after `exitFullscreen` so `SnackbarCoordinator`
    // computes the bottom offset against the non-fullscreen toolbar.
    [self.snackbarManager showSnackbarsForStartupState:startupState];
    if (!IsAutoSubmitStartupState(startupState)) {
      // Assumes it's minimized.
      [_containerHandler animateAssistantContainerToDetent:kMedium];
    }
  } else if (startupState.isMismatchedAccount &&
             IsAppSwitcherAISummarizationEnabled()) {
    ios::provider::ShowAccountSnackbar();
  }

  [self requestActivePageContextGeneration];
}

#pragma mark - IdentityManagerObserving

- (void)primaryAccountDidChange:
    (const signin::PrimaryAccountChangeEvent&)event {
  if (event.GetEventTypeFor(signin::ConsentLevel::kSignin) !=
      signin::PrimaryAccountChangeEvent::Type::kNone) {
    [self forceDismiss];
  }
}

- (void)identityManagerDidShutdown:(signin::IdentityManager*)identityManager {
  _identityManagerObserverBridge.reset();
  [self forceDismiss];
}

#pragma mark - IncognitoStateObserver

- (void)willEnterIncognitoForState:(IncognitoState*)incognitoState {
  [self forceDismiss];
}

#pragma mark - GeminiActorTaskStoreDelegate

- (void)actorTaskStoreDidStartUserTakeover:(GeminiActorTaskStore*)store {
  if (!_stateManager.currentUIState.actuating) {
    return;
  }
  // The user takes over to act on the page, which the container covers. Its
  // minimized header still offers to give the task back.
  [self.containerHandler
      animateAssistantContainerToDetent:AssistantContainerDetent::kMinimized];
}

#pragma mark - GeminiActorTaskStoreManagerObserver

- (void)actorTaskStoreManager:(GeminiActorTaskStoreManager*)manager
               didCreateStore:(GeminiActorTaskStore*)store {
  // Actuation must be active before the worklog starts, otherwise its initial
  // height updates are ignored by `containerDidChangeActuationHeight:`.
  [self setActuationActive:YES];
  store.delegate = self;
  [self.delegate geminiContainerMediator:self
      didStartActuationTaskWithDataSource:store
                            actionHandler:store];
}

- (void)actorTaskStoreManager:(GeminiActorTaskStoreManager*)manager
           didDisconnectStore:(GeminiActorTaskStore*)store {
  // Deactivate first so the worklog reset doesn't override the restored
  // minimized detent height.
  [self setActuationActive:NO];
  [self.delegate geminiContainerMediatorDidStopActuationTask:self];
}

#pragma mark - AssistantContainerDelegate

- (void)assistantContainerDidUpdateDetentHeights:
    (AssistantContainerViewController*)container {
  // The large detent height changes with the container size (e.g. rotation),
  // so re-apply the no-suggestions minimum.
  NSInteger largeDetentHeight = [container heightForDetent:kLarge];
  if (largeDetentHeight != _lastLargeDetentHeight) {
    _lastLargeDetentHeight = largeDetentHeight;
    [self updateZeroStateMediumDetentHeight];
  }

  if (_stateManager.currentUIState.actuating) {
    return;
  }

  NSInteger collapsedHeight = [container heightForDetent:kMinimized];
  NSInteger extendedHeight = [container heightForDetent:kMedium];

  if (collapsedHeight > 0 && extendedHeight > 0) {
    ios::provider::UpdateDetentHeights(collapsedHeight, extendedHeight);
  }
}

- (void)assistantContainer:(AssistantContainerViewController*)container
           didChangeDetent:(AssistantContainerDetent)newDetent {
  // Ignore layout-driven detent callbacks before `didPresentContainer`
  // initializes the view mode.
  if (_stateManager.viewMode == GeminiViewMode::kUnknown) {
    return;
  }

  BOOL minimized = (newDetent == kMinimized);
  if (_stateManager.currentUIState.detent == kMinimized && !minimized) {
    [self requestActivePageContextGeneration];
  }

  [_stateManager updateDetent:newDetent];
  [_sessionMetricsManager didChangeDetent:newDetent];
  [self.snackbarManager setContainerExpanded:!minimized];

  // TODO(crbug.com/574081190): Move setHasPadding to didChangeUIState
  [self.consumer setHasPadding:!minimized];

  if (_stateManager.currentUIState.actuating) {
    [self.containerHandler setAssistantContainerGrabberHidden:NO animated:YES];
  } else if ([_stateManager shouldBeDismissed]) {
    [self.geminiHandler dismissGeminiFlowWithCompletion:nil];
  }
  GeminiContainerUIState currentUIState = _stateManager.currentUIState;
  [self.headerManager updateForUIState:currentUIState];
  [self updateWorklogDisplayModeForUIState:currentUIState];
}

- (void)assistantContainerDidRequestDismissal:
    (AssistantContainerViewController*)container {
  if (_stateManager.currentUIState.actuating) {
    return;
  }
  [self.geminiHandler dismissGeminiFlowWithCompletion:nil];
}

#pragma mark - GeminiViewStateDelegate

- (void)didSwitchToViewState:(GeminiViewState)viewState {
  // Skip Gemini view state updates to avoid double metrics logs as for
  // Gemini Bottom Sheet migration we record the corresponding metrics on detent
  // change.
  if (IsIOSGeminiBottomSheetMigrationEnabled()) {
    return;
  }

  if (_eventHandler) {
    _eventHandler->OnViewStateChanged(viewState);
    _eventHandler->SetLastShownViewState(viewState);
  }
}

- (void)didUpdateProcessingStatus:(GeminiClientMode)processingStatus
                        sessionID:(NSString*)sessionID
                   conversationID:(NSString*)conversationID {
  [self didUpdateProcessingStatus:processingStatus
                    dormantReason:GeminiDormantReason::kUnknown
                            error:nil
                        errorCode:GeminiErrorCode::kNone
                        sessionID:sessionID
                   conversationID:conversationID];
}

- (void)didUpdateProcessingStatus:(GeminiClientMode)processingStatus
                    dormantReason:(GeminiDormantReason)dormantReason
                            error:(NSError*)error
                        errorCode:(GeminiErrorCode)errorCode
                        sessionID:(NSString*)sessionID
                   conversationID:(NSString*)conversationID {
  // Only deduplicate processing status updates when the view mode hasn't
  // changed, ensuring mode-switch status updates (e.g., an immediate `kDormant`
  // failure upon entering Live) are forwarded even if `processingStatus`
  // matches the previous mode's status. `lastProcessingStatusUpdateViewMode` is
  // updated inside `transitionToProcessingStatus:error:` rather than in
  // `didSwitchToMode:` so the mode change remains detectable until the next
  // status update arrives.
  if (_stateManager.processingStatus == processingStatus &&
      _stateManager.lastProcessingStatusUpdateViewMode ==
          _stateManager.viewMode) {
    return;
  }

  if (_eventHandler) {
    _eventHandler->OnProcessingStatusChanged(processingStatus, dormantReason);
  }

  [_stateManager transitionToProcessingStatus:processingStatus error:error];

  if (IsIOSGeminiBottomSheetMigrationEnabled() &&
      [_stateManager isInGeminiLiveMode] &&
      processingStatus == GeminiClientMode::kDormant) {
    // Always switch to chat mode when receiving dormant status while in Live
    // mode, even if `dormantReason` is `kUnknown`.
    [self handleLiveDormantReason:dormantReason];
  }

  [self updatePageContextForLiveProcessingStatus:processingStatus];
}

- (void)geminiLiveUserDidTapLiveButton {
  if (_eventHandler) {
    _eventHandler->OnLiveButtonTapped();
  }
}

- (void)geminiLiveUserDidPressStopButton {
  if (_eventHandler) {
    _eventHandler->OnGeminiLiveUserDidPressStopButton();
  }
}

- (void)geminiLiveUserDidBargeIn {
  if (_eventHandler) {
    _eventHandler->OnGeminiLiveUserDidBargeIn();
  }
}

- (void)didSwitchToMode:(GeminiViewMode)mode {
  if (_stateManager.viewMode == mode) {
    return;
  }

  // In the legacy flow, the initial invocation transitions from `kUnknown` to
  // `kFloaty`, which isn't an actual mode switch, so don't notify the event
  // handler.
  BOOL isInitialInvocation =
      (_stateManager.viewMode == GeminiViewMode::kUnknown &&
       mode == GeminiViewMode::kFloaty);
  if (_eventHandler && !isInitialInvocation) {
    _eventHandler->OnModeChanged(mode);
  }

  [_stateManager transitionToMode:mode];
  gemini::UpdateGeminiLiveIconVisibility(_profile,
                                         [_stateManager isInGeminiLiveMode]);
}

- (void)geminiUIDidAppear {
  if (_eventHandler) {
    _eventHandler->OnGeminiUIDidAppear();
  }
}

- (void)didTapNewChatButton {
  if (!IsIOSGeminiBottomSheetMigrationEnabled()) {
    return;
  }

  // Update `_stateManager` before fetching so zero state is visible and
  // entry-point suggestion chip suppression is cleared first.
  [_stateManager handleNewChat];
  [self fetchZeroStateSuggestions];
}

- (void)responseCancelledWithReason:(GeminiCancelType)reason {
  if (!IsIOSGeminiBottomSheetMigrationEnabled()) {
    return;
  }

  [_stateManager handleResponseCancellationWithReason:reason];
}

- (void)didTapResponseReadyViewButton {
  if (!IsIOSGeminiBottomSheetMigrationEnabled()) {
    return;
  }
  [self.containerHandler
      animateAssistantContainerToDetent:AssistantContainerDetent::kMedium];
}

- (void)didFinishLoadingConversationWithID:(NSString*)conversationID
                                     error:(NSError*)error {
  [_stateManager didFinishLoadingConversationWithID:conversationID error:error];
  // Loading failures fall back to zero state in `_stateManager`, so fetch
  // suggestions that were skipped while loading the previous conversation.
  if (error) {
    [self fetchZeroStateSuggestions];
  }
}

- (void)inputPlateDidChangePageContextAttachment:(BOOL)isAttached {
  [self updateZeroStateMediumDetentHeight];
}

- (void)inputPlateDidChangeNanoBananaAttachment:(BOOL)isSelected {
  [self updateZeroStateMediumDetentHeight];
}

- (void)didPresentDiscoveryBannerWithType:
            (ios::provider::GeminiDiscoveryBannerType)bannerType
                           conversationID:(NSString*)conversationID {
  if (bannerType !=
      ios::provider::GeminiDiscoveryBannerType::kPersonalization) {
    return;
  }
  [_stateManager handlePersonalizationNoticeVisibilityChanged:YES];
  [self setZeroStateSuggestions:@[]];
}

- (void)didDismissDiscoveryBannerWithType:
            (ios::provider::GeminiDiscoveryBannerType)bannerType
                           conversationID:(NSString*)conversationID {
  if (bannerType !=
          ios::provider::GeminiDiscoveryBannerType::kPersonalization ||
      !_stateManager.zeroStateSuggestionChipsSuppressed) {
    return;
  }
  [_stateManager handlePersonalizationNoticeVisibilityChanged:NO];
  [self fetchZeroStateSuggestions];
}

- (void)didRequestToDetachTabWithID:(NSString*)tabID {
  if (_sharedTabsManager) {
    _sharedTabsManager->DetachTabWithID(tabID);
  }
}

- (void)didAttachTabWithID:(NSString*)tabID {
  if (_sharedTabsManager) {
    _sharedTabsManager->UpdateLocalTabAttachmentState(
        tabID, ios::provider::GeminiPageContextAttachmentState::kAttached);
  }
  if ([self isActiveTabID:tabID]) {
    [self fetchZeroStateSuggestions];
  }
}

- (void)didDetachTabWithID:(NSString*)tabID {
  if (_sharedTabsManager) {
    _sharedTabsManager->UpdateLocalTabAttachmentState(
        tabID, ios::provider::GeminiPageContextAttachmentState::kDetached);
  }
  if ([self isActiveTabID:tabID]) {
    [self setZeroStateSuggestions:@[]];
  }
}

- (NSUInteger)attachedTabsCount {
  return _sharedTabsManager ? _sharedTabsManager->SharedTabsCount() : 0;
}

- (BOOL)isMultiTabUsed {
  return _sharedTabsManager &&
         _sharedTabsManager->GetInactiveSharedTabs().count > 0;
}

- (void)setActuationActive:(BOOL)actuationActive {
  [_stateManager handleActuationStateChanged:actuationActive];
}

#pragma mark - GeminiZeroStateMutator

- (void)geminiZeroStateViewController:
            (GeminiZeroStateViewController*)viewController
                  didSelectSuggestion:(ZeroStateSuggestion*)suggestion {
  if (!suggestion.query.length) {
    return;
  }
  ios::provider::UpdatePromptAction(suggestion.type, suggestion.query, YES);
}

- (void)didTapZeroStateCloseButton {
  [self.geminiHandler dismissGeminiFlowWithCompletion:nil];
}

- (NSString*)userFirstName {
  id<SystemIdentity> identity =
      _authService ? _authService->GetPrimaryIdentity() : nil;
  return identity.userGivenName;
}

- (void)zeroStateContentSizeDidChange {
  [self updateZeroStateMediumDetentHeight];
}

#pragma mark - Private

- (void)applyUserPrefsToPageContext:(GeminiPageContext*)geminiPageContext {
  PrefService* prefService = _profile->GetPrefs();
  if (!prefService->GetBoolean(prefs::kIOSBWGPageContentSetting)) {
    geminiPageContext.geminiPageContextAttachmentState =
        ios::provider::GeminiPageContextAttachmentState::kUserDisabled;
  } else {
    // If page context is not disabled by the user, page context is always
    // available and should be attached. Note page context is only partially
    // available (e.g. title, url, favicon) while
    // `GeminiPageContextComputationState` is pending.
    geminiPageContext.geminiPageContextAttachmentState =
        ios::provider::GeminiPageContextAttachmentState::kAttached;
  }
}

- (GeminiConfiguration*)
    createGeminiConfigurationWithTabHelper:(GeminiTabHelper*)geminiTabHelper
                               pageContext:(GeminiPageContext*)pageContext
                              startupState:(GeminiStartupState*)startupState {
  GeminiConfiguration* config = [[GeminiConfiguration alloc] init];
  config.authService = _authService;
  config.singleSignOnService =
      GetApplicationContext()->GetSingleSignOnService();
  config.gateway = self.gateway;
  config.gateway.sessionHandler.isFirstSession = startupState.isFirstSession;
  config.imageAttachment = startupState.imageAttachment;

  config.clientID = base::SysUTF8ToNSString(geminiTabHelper->GetClientId());
  std::optional<std::string> maybeServerId =
      gemini::GetConversationId(_profile->GetPrefs());
  config.serverID =
      maybeServerId ? base::SysUTF8ToNSString(*maybeServerId) : nil;
  config.shouldAnimatePresentation = YES;
  config.lastInteractionURLDifferent =
      geminiTabHelper->IsLastInteractionUrlDifferent();
  const bool isBottomSheetMigrationEnabled =
      IsIOSGeminiBottomSheetMigrationEnabled();
  config.shouldShowSuggestionChips =
      [self shouldShowSuggestionChipsForEntryPoint:startupState.entryPoint] &&
      !isBottomSheetMigrationEnabled;
  if (!isBottomSheetMigrationEnabled && IsAppSwitcherAISummarizationEnabled() &&
      startupState.isMismatchedAccount) {
    config.shouldShowAccountSnackbar = YES;
  }
  config.contextualCueChipLabel = startupState.prepopulatedPrompt;
  config.shouldAutoSubmit = startupState.shouldAutoSubmit;
  config.entryPoint = startupState.entryPoint;
  config.blockQuerySubmissionWhileLoading =
      [self shouldBlockQuerySubmissionWhileLoadingForEntryPoint:
          startupState.entryPoint];
  RecordBlockQuerySubmissionWhileLoading(
      config.blockQuerySubmissionWhileLoading);
  BOOL shouldShowPageLoadingSnackbar =
      [self shouldShowPageLoadingSnackbarOnOpeningInvocationForEntryPoint:
                startupState.entryPoint];
  config.showPageLoadingSnackbarOnOpeningInvocation =
      isBottomSheetMigrationEnabled ? NO : shouldShowPageLoadingSnackbar;
  RecordShowPageLoadingSnackbarOnOpeningInvocation(
      shouldShowPageLoadingSnackbar);
  config.imageRemixIPHShouldShow =
      startupState.entryPoint == gemini::EntryPoint::ImageRemixIPH;

  feature_engagement::Tracker* tracker =
      feature_engagement::TrackerFactory::GetForProfile(_profile);
  // Only trigger and show the IPH/new badge if Gemini Live is available for
  // the current user.
  if (tracker && gemini::IsFeatureAvailable(gemini::Feature::kLive, _profile) &&
      !IsGeminiLiveIPHDisabled()) {
    config.shouldShowGeminiLiveTooltip = tracker->ShouldTriggerHelpUI(
        feature_engagement::kIPHiOSGeminiLiveIPHFeature);
    config.shouldShowGeminiLiveNewBadge = tracker->ShouldTriggerHelpUI(
        feature_engagement::kIPHiOSGeminiLiveNewBadgeFeature);
    _hasTriggeredGeminiLiveIPH = config.shouldShowGeminiLiveTooltip;
    _hasTriggeredGeminiLiveNewBadge = config.shouldShowGeminiLiveNewBadge;
  } else {
    config.shouldShowGeminiLiveTooltip = NO;
    config.shouldShowGeminiLiveNewBadge = NO;
  }
  // TODO(crbug.com/516087005): Remove once ios_internal migrates to
  // `shouldShowGeminiLiveTooltip`.
  config.shouldShowGeminiLiveIPH = config.shouldShowGeminiLiveTooltip;
  config.geminiLiveIPHText = l10n_util::GetNSString(IDS_IOS_GEMINI_LIVE_IPH);

  config.geminiLocationPermissionState =
      ResolveLocationPermissionState(_profile->GetPrefs());
  config.pageContext = pageContext;
  GeminiService* geminiService = GeminiServiceFactory::GetForProfile(_profile);
  config.needsAccountCapabilityRestriction =
      geminiService && geminiService->HasGeminiInChromeCapability() &&
      !geminiService->HasModelExecutionCapability();

  return config;
}

#pragma mark - GeminiContainerUIStateManagerDelegate

- (void)didChangeUIState:(GeminiContainerUIState)containerUIState {
  // Update the header before `resetAssistantContainerConfiguration` so
  // `actuationMinimizedDetentHeight` is measured with the new actuation header
  // configurations, and before `setActuationActive:` reports the medium detent
  // height so the container clamps medium against the new minimum.
  [self.headerManager updateForUIState:containerUIState];

  BOOL shouldResetContainerConfiguration =
      !_lastAppliedUIState.has_value() ||
      _lastAppliedUIState->actuating != containerUIState.actuating ||
      (_lastAppliedUIState->zeroStateVisible &&
       !containerUIState.zeroStateVisible);
  // Reset the assistant container configuration on initial setup, when
  // actuation changes, or when leaving zero state.
  if (shouldResetContainerConfiguration) {
    [self resetAssistantContainerConfiguration];
  }
  _lastAppliedUIState = containerUIState;

  id<GeminiContainerConsumer> consumer = self.consumer;
  id<AssistantContainerCommands> containerHandler = self.containerHandler;
  [consumer updateZeroStateVisibility:containerUIState.zeroStateVisible];
  [consumer setHasPadding:(containerUIState.detent !=
                           AssistantContainerDetent::kMinimized)];
  [self updateWorklogDisplayModeForUIState:containerUIState];
  [consumer setActuationActive:containerUIState.actuating];

  // Update the zero state medium detent height after UI updates that may change
  // the content height (including restoring layout constraints when leaving
  // actuation).
  if (containerUIState.zeroStateVisible) {
    [self updateZeroStateMediumDetentHeight];
  }

  if (containerUIState.detent != AssistantContainerDetent::kMinimized) {
    [self exitFullscreen];
  }

  [containerHandler animateAssistantContainerToDetent:containerUIState.detent];
  [containerHandler
      setAssistantContainerGrabberHidden:!containerUIState.hasGrabber
                                animated:YES];
  ios::provider::SetShouldShowInputPlate(containerUIState.InputPlateVisible());
  ios::provider::SetShouldShowHeader(containerUIState.HeaderVisible());
}

#pragma mark - GeminiContainerMutator

- (void)containerKeyboardDidShowWithDuration:(NSTimeInterval)duration
                                       curve:(UIViewAnimationCurve)curve {
  [self.containerHandler
      animateAssistantContainerToDetent:AssistantContainerDetent::kLarge
                               duration:duration
                                  curve:curve];
}

- (void)keyboardDidHide {
  [self updateZeroStateMediumDetentHeight];
  [self returnActuationToCompactWorklog];
}

- (void)containerDidChangeActuationHeight:(CGFloat)height {
  if (!_stateManager.currentUIState.actuating) {
    return;
  }

  // TODO(crbug.com/572022005): Add containerHandler to
  // GeminiContainerViewController
  [self.containerHandler
      setAssistantContainerMediumDetentHeight:static_cast<NSInteger>(
                                                  ceil(height))];
  if (_stateManager.currentUIState.detent == kMedium) {
    [self.containerHandler animateAssistantContainerToDetent:kMedium];
  }
}

- (void)containerDidTriggerHeaderItemWithIdentifier:(NSString*)identifier {
  [self.headerManager didTriggerHeaderItemWithIdentifier:identifier];
}

#pragma mark - TabGridStateObserving

- (void)willEnterTabGrid {
  [self.containerHandler
      animateAssistantContainerToDetent:AssistantContainerDetent::kMinimized];
}

#pragma mark - LensOverlayStateNotifierObserver

- (void)lensOverlayDidPrepare:
    (LensOverlayStateNotifier*)lensOverlayStateNotifier {
  [self.geminiHandler dismissGeminiFlowWithCompletion:nil];
}

#pragma mark - PrefObserverDelegate

- (void)onPreferenceChanged:(const std::string&)preferenceName {
  if (preferenceName == prefs::kIOSBWGPageContentSetting) {
    [self onPageContentPrefChanged];
  }
}

#pragma mark - Private

// Exits fullscreen mode.
- (void)exitFullscreen {
  [self.fullscreenHandler
      exitFullscreenWithTrigger:FullscreenModeTransitionTrigger::kForcedByCode
                       animated:YES];
}

// Updates the zero-state consumer with fetched `suggestions` and adapts the
// medium detent height of the assistant container. Results of superseded
// requests are dropped so they don't re-show hidden suggestions.
- (void)onZeroStateSuggestionsFetched:
            (NSArray<ZeroStateSuggestion*>*)suggestions
                            requestID:(NSUInteger)requestID {
  if (requestID != _zeroStateSuggestionsRequestID) {
    return;
  }
  [self setZeroStateSuggestions:suggestions];
}

// Forwards `suggestions` to the zero-state consumer, drops any in-flight fetch
// result and adapts the medium detent height of the assistant container.
- (void)setZeroStateSuggestions:(NSArray<ZeroStateSuggestion*>*)suggestions {
  if (!self.zeroStateConsumer) {
    return;
  }
  ++_zeroStateSuggestionsRequestID;
  [self.zeroStateConsumer setZeroStateSuggestions:suggestions];
  [self updateZeroStateMediumDetentHeight];

  for (ZeroStateSuggestion* suggestion in suggestions) {
    if (suggestion.type == gemini::InputType::kWhatCanGeminiDo) {
      _hasShownWhatCanGeminiDoSuggestion = YES;
      break;
    }
  }
}

// Returns whether the page context of `tabHelper` can be attached: the user
// allows sharing page content and the page is eligible for Gemini.
- (BOOL)isPageContextEligibleForTabHelper:(GeminiTabHelper*)tabHelper {
  return _profile->GetPrefs()->GetBoolean(prefs::kIOSBWGPageContentSetting) &&
         tabHelper->IsGeminiChatAvailableForWebState();
}

// Returns whether `tabID` identifies the active tab. In multi-tab mode, other
// tabs can be attached or detached without affecting the active page context.
- (BOOL)isActiveTabID:(NSString*)tabID {
  GeminiTabHelper* tabHelper = [self activeTabHelper];
  return tabHelper && [tabID isEqualToString:base::SysUTF8ToNSString(
                                                 tabHelper->GetClientId())];
}

// Updates the medium detent height of the assistant container to match the
// consumer's content height when in zero state. The minimum height is equal
// to half of the full detent height
- (void)updateZeroStateMediumDetentHeight {
  if (!_stateManager.currentUIState.zeroStateVisible ||
      !IsIOSGeminiBottomSheetMigrationEnabled()) {
    return;
  }
  CGFloat contentHeight = [self.consumer contentHeight];
  if (contentHeight > 0) {
    // TODO(crbug.com/588419256): Make this calculation in the assistant
    // container
    NSInteger height =
        ceil(std::max(contentHeight,
                      _lastLargeDetentHeight * kMinZeroStateDetentHeightRatio));
    [self.containerHandler setAssistantContainerMediumDetentHeight:height];
  }
}

// Brings the container expanded during actuation back to the medium detent,
// which fits the compact worklog, so that the worklog does not stay expanded
// over the page once the keyboard hides, e.g. after the user answered a
// clarification.
- (void)returnActuationToCompactWorklog {
  const GeminiContainerUIState containerUIState = _stateManager.currentUIState;
  if (!containerUIState.actuating || containerUIState.detent != kLarge) {
    return;
  }
  [self.containerHandler animateAssistantContainerToDetent:kMedium];
}

// Forwards the worklog presentation for `state` to the consumer. Non-actuating
// states are ignored since the worklog is hidden and its mode is re-sent on
// entering actuation.
- (void)updateWorklogDisplayModeForUIState:
    (const GeminiContainerUIState&)state {
  std::optional<ActuationWorklogDisplayMode> mode = state.WorklogDisplayMode();
  if (!mode) {
    return;
  }
  [self.consumer setWorklogDisplayMode:*mode];
}

// Forces the Gemini UI to be dismissed immediately.
- (void)forceDismiss {
  if (IsIOSGeminiBottomSheetMigrationEnabled()) {
    [self cancelPendingPresentation];
    [self.geminiHandler forceDismissGeminiFlow];
    return;
  }
  if (_eventHandler) {
    _eventHandler->ForceDismissFloaty();
  }
}

// Stores `pageContext` for initial UI setup, exits fullscreen, and notifies the
// delegate that the mediator is ready for the container to be presented.
- (void)notifyReadyForPresentationWithPageContext:
    (GeminiPageContext*)pageContext {
  // Stop the fallback timer if `GeneratePageContext` finished first, and
  // invalidate `_pendingPresentation` so neither a late completion after
  // timeout nor subsequent invocations of the repeating callback can trigger a
  // duplicate presentation.
  [self cancelPendingPresentation];
  _initialPageContext = pageContext;
  [self exitFullscreen];
  [self.delegate geminiContainerMediatorReadyForPresentation:self];
}

// Cancels any pending auto-submit presentation.
- (void)cancelPendingPresentation {
  _pendingPresentationTimer.Stop();
  _pendingPresentation.Cancel();
}

// Resets assistant container configuration (dimming and detent heights) for
// the current UI state. Called on initial presentation or when transitioning
// between actuation, zero state, and regular chat states.
- (void)resetAssistantContainerConfiguration {
  id<AssistantContainerCommands> containerHandler = self.containerHandler;
  if (_stateManager.currentUIState.actuating) {
    [containerHandler setAssistantContainerLargestUndimmedDetent:kMedium];
    [containerHandler setAssistantContainerMinimizedDetentHeight:
                          ceil([self.consumer actuationMinimizedDetentHeight])];
    return;
  }

  [containerHandler setAssistantContainerLargestUndimmedDetent:kMinimized];
  [containerHandler setAssistantContainerMinimizedDetentHeight:
                        kAssistantContainerMinimizedDetentHeight];
  // While actuating, the medium detent height is owned by
  // `containerDidChangeActuationHeight:`. Reset it when not actuating before
  // the new state applies its own height (if any).
  [containerHandler setAssistantContainerMediumDetentHeight:std::nullopt];
}

// Sets up the initial UI state for the container.
- (void)setupInitialUIState {
  GeminiStartupState* startupState = self.startupState;
  GeminiConfiguration* config =
      [self createGeminiConfigurationForActiveWebState:startupState
                                           pageContext:_initialPageContext];
  if (!config) {
    return;
  }

  // Update page-context state and enqueue startup snackbars before
  // `_stateManager` setup below triggers container expansion
  // (`didChangeDetent:` -> `setContainerExpanded:YES`), so any queued "Page is
  // loading" snackbar is ready to present as the container expands.
  BOOL isPageContextPending =
      config.pageContext &&
      config.pageContext.geminiPageContextComputationState ==
          ios::provider::GeminiPageContextComputationState::kPending;
  [self.snackbarManager setPageContextPending:isPageContextPending];
  [self.snackbarManager showSnackbarsForStartupState:startupState];

  UIViewController* geminiViewController =
      ios::provider::GetFloatyViewControllerWithConfiguration(config);
  [self.consumer setGeminiViewController:geminiViewController];

  if (startupState) {
    [_stateManager
        updateSuggestionChipsSuppressionForEntryPoint:startupState.entryPoint];
  }

  if (IsIOSGeminiBottomSheetMigrationEnabled()) {
    BOOL isAutoSubmit = IsAutoSubmitStartupState(startupState);
    [_sessionMetricsManager
        setInitialDetent:isAutoSubmit ? kMinimized : kMedium];
    if (isAutoSubmit) {
      [_stateManager setupInitialUIStateForAutoSubmit];
    } else {
      [_stateManager
          setupInitialUIStateWithConversation:config.serverID.length > 0];
    }
  } else {
    [_stateManager
        setupInitialUIStateWithConversation:config.serverID.length > 0];
  }

  [self fetchZeroStateSuggestions];

  if (_stateManager.shouldFocusInputPlateOnInitialInvocation) {
    ios::provider::FocusInputPlate();
  }
}

- (GeminiTabHelper*)activeTabHelper {
  web::WebState* activeWebState =
      _webStateList ? _webStateList->GetActiveWebState() : nullptr;
  return activeWebState ? GeminiTabHelper::FromWebState(activeWebState)
                        : nullptr;
}

#pragma mark - Page Context

// Updates `page_context`'s computation and attachment states based on active
// page eligibility and user preferences.
- (void)updatePageContextState:(GeminiPageContext*)pageContext {
  GeminiTabHelper* tabHelper = [self activeTabHelper];
  bool isEligible = tabHelper && tabHelper->IsGeminiChatAvailableForWebState();

  // Handle programmatic blocking/detachment for ineligible or hidden pages.
  if (!isEligible) {
    pageContext.geminiPageContextComputationState =
        ios::provider::GeminiPageContextComputationState::kBlocked;
    pageContext.geminiPageContextAttachmentState =
        ios::provider::GetCurrentPageContextAttachmentState();
    pageContext.uniquePageContext = nullptr;
    return;
  }

  // Apply user settings.
  [self applyUserPrefsToPageContext:pageContext];

  // Persists manual detachment across navigations. If the user explicitly
  // detached the context via the paperclip UI, respect that choice over the
  // default attached state.
  if (pageContext.geminiPageContextAttachmentState ==
          ios::provider::GeminiPageContextAttachmentState::kAttached &&
      ios::provider::GetCurrentPageContextAttachmentState() ==
          ios::provider::GeminiPageContextAttachmentState::kDetached) {
    pageContext.geminiPageContextAttachmentState =
        ios::provider::GeminiPageContextAttachmentState::kDetached;
  }
}

- (void)cancelPageContextGeneration {
  GeminiTabHelper* tabHelper = [self activeTabHelper];
  if (tabHelper) {
    tabHelper->CancelPageContextGeneration();
  }
}

- (void)requestActivePageContextGeneration {
  GeminiTabHelper* tabHelper = [self activeTabHelper];
  if (!tabHelper) {
    return;
  }

  __weak __typeof(self) weakSelf = self;
  tabHelper->GeneratePageContext(
      base::BindRepeating(^(GeminiPageContext* activePageContext) {
        [weakSelf propagatePageContext:activePageContext];
      }));

  // Show page attachment UI chip every time full page context generation is
  // requested.
  ios::provider::RequestUIChange(
      ios::provider::GeminiUIElementType::kContextAttachment);
}

- (void)propagatePageContext:(GeminiPageContext*)pageContext {
  [self updatePageContextState:pageContext];
  [self.snackbarManager
      setPageContextPending:
          (pageContext.geminiPageContextComputationState ==
           ios::provider::GeminiPageContextComputationState::kPending)];
  if (_sharedTabsManager) {
    _sharedTabsManager->SaveActivePageContextToSharedTabs(pageContext);
  }

  ios::provider::UpdateActivePageContext(
      pageContext,
      _sharedTabsManager ? _sharedTabsManager->GetInactiveSharedTabs() : nil);

  // Some pages are only known to be ineligible once their page context is
  // computed (e.g. protected pages). Suggestions are refetched only when the
  // page becomes eligible again, rather than on every page context update.
  BOOL wasIneligible = _activePageContextIneligible;
  _activePageContextIneligible = !IsPageContextComputationEligible(
      pageContext.geminiPageContextComputationState);
  if (_activePageContextIneligible) {
    [self setZeroStateSuggestions:@[]];
  } else if (wasIneligible) {
    [self fetchZeroStateSuggestions];
  }
}

- (void)updateFloatyWithPartialPageContext {
  GeminiTabHelper* tabHelper = [self activeTabHelper];
  if (!tabHelper) {
    return;
  }

  GeminiPageContext* activePageContext = tabHelper->GetPartialPageContext();
  [self propagatePageContext:activePageContext];
}

// Updates shared tabs for the currently active web state.
- (void)updateSharedTabsForActiveWebState {
  web::WebState* activeWebState =
      _webStateList ? _webStateList->GetActiveWebState() : nullptr;
  if (activeWebState && _sharedTabsManager) {
    _sharedTabsManager->UpdateSharedTabsForActiveWebState(activeWebState);
  }
}

- (void)onActiveWebStateChanged:(web::WebState*)oldActive
                      newActive:(web::WebState*)newActive {
  if (!_pendingPresentation.IsCancelled()) {
    // Drop any pending presentation tied to `oldActive` so an auto-submitted
    // prompt isn't sent against a newly activated tab.
    [self cancelPendingPresentation];
    [self.geminiHandler dismissGeminiFlowWithCompletion:nil];
    return;
  }
  if (oldActive && oldActive != newActive) {
    // Drop any deferred "Page is loading" snackbar for `oldActive` when
    // switching tabs or closing the last tab.
    [self.snackbarManager setPageContextPending:NO];
    if (newActive) {
      [_sessionMetricsManager activeTabSwitched];
    }
  }
  if (oldActive) {
    GeminiTabHelper* oldTabHelper = GeminiTabHelper::FromWebState(oldActive);
    if (oldTabHelper && _tabHelperObserver) {
      oldTabHelper->RemoveObserver(_tabHelperObserver.get());
    }
  }

  if (newActive) {
    if (_sharedTabsManager) {
      _sharedTabsManager->UpdateSharedTabsForActiveWebState(newActive);
    }
    GeminiTabHelper* newTabHelper = GeminiTabHelper::FromWebState(newActive);
    if (newTabHelper && _tabHelperObserver) {
      newTabHelper->AddObserver(_tabHelperObserver.get());
      [self onPageContextUpdated:newActive];
    }
    [self fetchZeroStateSuggestions];
  }
}

- (void)onNewTabPageInserted {
  // Minimize the container when opening a new tab page so the newly created
  // tab is not obstructed by an expanded bottom sheet.
  [self.containerHandler
      animateAssistantContainerToDetent:AssistantContainerDetent::kMinimized];
}

- (void)onPageContextUpdated:(web::WebState*)webState {
  // Update page context for Gemini Live only when the user is not speaking,
  // as when they start wording their query, the page context should be locked
  // in. Since we don't get a signal for user speaking, `kTranscribing` is used
  // as a proxy.
  if ([_stateManager isInGeminiLiveMode] &&
      _stateManager.processingStatus == GeminiClientMode::kTranscribing) {
    return;
  }

  // Make sure the given web_state is the active web state.
  web::WebState* activeWebState =
      _webStateList ? _webStateList->GetActiveWebState() : nullptr;
  if (!activeWebState || activeWebState != webState) {
    return;
  }

  [self updateFloatyWithPartialPageContext];
}

- (void)onPageContentPrefChanged {
  // Update page context for Gemini Live only when the user is not speaking.
  if ([_stateManager isInGeminiLiveMode] &&
      _stateManager.processingStatus == GeminiClientMode::kTranscribing) {
    return;
  }

  [self updateFloatyWithPartialPageContext];
  [self fetchZeroStateSuggestions];
}

- (void)onWebStateListDestroyed {
  _webStateList = nullptr;
}

- (void)attachWebStateListObserver {
  if (!_webStateList || _webStateListObserver) {
    return;
  }
  _webStateListObserver =
      std::make_unique<GeminiContainerMediatorWebStateListObserver>(self);
  _webStateList->AddObserver(_webStateListObserver.get());
}

- (void)attachIdentityManagerObserver {
  signin::IdentityManager* identityManager =
      _profile ? IdentityManagerFactory::GetForProfile(_profile) : nullptr;
  if (identityManager && !_identityManagerObserverBridge) {
    _identityManagerObserverBridge =
        std::make_unique<signin::IdentityManagerObserverBridge>(identityManager,
                                                                self);
  }
}

- (void)attachObservers {
  if (!_webStateList || _tabHelperObserver) {
    return;
  }
  [self attachWebStateListObserver];
  _tabHelperObserver =
      std::make_unique<GeminiContainerMediatorTabHelperObserver>(self);
  if (GeminiTabHelper* activeTabHelper = [self activeTabHelper]) {
    activeTabHelper->AddObserver(_tabHelperObserver.get());
  }
  [_incognitoState addObserver:self];
  [self attachIdentityManagerObserver];
  if (_profile && !_prefChangeRegistrar) {
    _prefChangeRegistrar = std::make_unique<PrefChangeRegistrar>();
    _prefChangeRegistrar->Init(_profile->GetPrefs());
    _prefObserverBridge = std::make_unique<PrefObserverBridge>(self);
    _prefObserverBridge->ObserveChangesForPreference(
        prefs::kIOSBWGPageContentSetting, _prefChangeRegistrar.get());
  }
}

- (void)detachObservers {
  GeminiTabHelper* activeTabHelper = [self activeTabHelper];
  if (activeTabHelper && _tabHelperObserver) {
    activeTabHelper->RemoveObserver(_tabHelperObserver.get());
  }
  if (_webStateList && _webStateListObserver) {
    _webStateList->RemoveObserver(_webStateListObserver.get());
  }
  _tabHelperObserver.reset();
  _webStateListObserver.reset();
  [_incognitoState removeObserver:self];
  _identityManagerObserverBridge.reset();
  _prefObserverBridge.reset();
  _prefChangeRegistrar.reset();
}

#pragma mark - Gemini Live

// Handles a dormant status event for an active Live session.
- (void)handleLiveDormantReason:(GeminiDormantReason)dormantReason {
  [self exitFullscreen];
  ios::provider::SwitchToMode(GeminiViewMode::kFloaty, /*animated=*/true);

  std::optional<int> messageID =
      gemini::GetLiveDormantSnackbarMessageId(dormantReason);
  if (messageID.has_value() && self.snackbarHandler) {
    SnackbarMessage* message = [[SnackbarMessage alloc]
        initWithTitle:l10n_util::GetNSString(*messageID)];
    [self.snackbarHandler showSnackbarMessage:message];
  }
}

// Updates page context for Gemini Live based on `processingStatus` changes.
- (void)updatePageContextForLiveProcessingStatus:
    (GeminiClientMode)processingStatus {
  if (![_stateManager isInGeminiLiveMode]) {
    return;
  }

  switch (processingStatus) {
    case GeminiClientMode::kTranscribing:
      [self requestActivePageContextGeneration];
      break;
    case GeminiClientMode::kResponding:
      // Update partial page context (i.e., live sharing context label) when
      // transitioning out of the transcribing (i.e., speaking) state.
      [self updateFloatyWithPartialPageContext];
      break;
    default:
      break;
  }
}

@end
