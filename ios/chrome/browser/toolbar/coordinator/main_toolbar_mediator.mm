// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/toolbar/coordinator/main_toolbar_mediator.h"

#import <memory>

#import "base/check.h"
#import "base/memory/raw_ptr.h"
#import "base/metrics/histogram_functions.h"
#import "base/scoped_observation.h"
#import "components/omnibox/browser/omnibox_pref_names.h"
#import "components/prefs/pref_service.h"
#import "ios/chrome/browser/find_in_page/model/find_in_page_util.h"
#import "ios/chrome/browser/find_in_page/model/find_tab_helper.h"
#import "ios/chrome/browser/find_in_page/model/find_tab_helper_observer_bridge.h"
#import "ios/chrome/browser/reader_mode/model/reader_mode_browser_agent.h"
#import "ios/chrome/browser/reader_mode/model/reader_mode_browser_agent_observer_bridge.h"
#import "ios/chrome/browser/shared/coordinator/scene/state/browser_layout_state.h"
#import "ios/chrome/browser/shared/model/prefs/pref_backed_boolean.h"
#import "ios/chrome/browser/shared/model/utils/observable_boolean.h"
#import "ios/chrome/browser/shared/model/web_state_list/active_web_state_observation_forwarder.h"
#import "ios/chrome/browser/shared/model/web_state_list/web_state_list.h"
#import "ios/chrome/browser/shared/model/web_state_list/web_state_list_observer_bridge.h"
#import "ios/chrome/browser/shared/ui/util/uikit_ui_util.h"
#import "ios/web/public/web_state.h"
#import "ios/web/public/web_state_observer_bridge.h"

namespace layout_state {
class MainToolbarMediatorPassKeyFactory {
 public:
  static base::PassKey<MainToolbarMediatorPassKeyFactory> CreateKey() {
    return base::PassKey<MainToolbarMediatorPassKeyFactory>();
  }
};
}  // namespace layout_state

namespace {

// Enum for the IOS.Omnibox.SteadyStatePosition histogram.
// Keep in sync with "OmniboxPositionType".
// LINT.IfChange(OmniboxPositionType)
enum class OmniboxPositionType {
  kTop = 0,
  kBottom = 1,
  kMaxValue = kBottom,
};
// LINT.ThenChange(/tools/metrics/histograms/metadata/ios/enums.xml:OmniboxPositionType)

const char kOmniboxSteadyStatePositionAtStartup[] =
    "IOS.Omnibox.SteadyStatePositionAtStartup";

const char kOmniboxSteadyStatePositionAtStartupSelected[] =
    "IOS.Omnibox.SteadyStatePositionAtStartup.Selected";

// Logs the omnibox position at startup.
void LogOmniboxPosition(PrefService* local_state) {
  if (!IsBottomOmniboxAvailable()) {
    return;
  }
  static dispatch_once_t once;
  dispatch_once(&once, ^{
    const bool is_bottom_omnibox =
        local_state->GetBoolean(omnibox::kIsOmniboxInBottomPosition);
    OmniboxPositionType position_type = is_bottom_omnibox
                                            ? OmniboxPositionType::kBottom
                                            : OmniboxPositionType::kTop;
    base::UmaHistogramEnumeration(kOmniboxSteadyStatePositionAtStartup,
                                  position_type);

    if (local_state->GetUserPrefValue(omnibox::kIsOmniboxInBottomPosition)) {
      base::UmaHistogramEnumeration(
          kOmniboxSteadyStatePositionAtStartupSelected, position_type);
    }
  });
}

// Helper function to return the domain passkey used to mutate the layout state.
inline LayoutStateToolbarPassKey PassKey() {
  return layout_state::MainToolbarMediatorPassKeyFactory::CreateKey();
}

}  // namespace

@interface MainToolbarMediator () <BooleanObserver,
                                   BrowserLayoutStateObserver,
                                   CRWWebStateObserver,
                                   FindTabHelperObserving,
                                   ReaderModeBrowserAgentObserving,
                                   WebStateListObserving>
@end

@implementation MainToolbarMediator {
  PrefBackedBoolean* _bottomOmniboxPref;
  __weak BrowserLayoutState* _browserLayoutState;
  // The browser's `WebStateList`, non-null until `-disconnect`.
  raw_ptr<WebStateList> _webStateList;
  // Bridge and forwarder for events of the active `WebState`.
  std::unique_ptr<web::WebStateObserverBridge> _webStateObserverBridge;
  std::unique_ptr<ActiveWebStateObservationForwarder>
      _activeWebStateObservationForwarder;
  // Bridge and scoped observation for active tab changes in `_webStateList`.
  std::unique_ptr<WebStateListObserverBridge> _webStateListObserver;
  std::unique_ptr<base::ScopedObservation<WebStateList, WebStateListObserver>>
      _webStateListObservation;
  // Bridge and scoped observation for the active tab's `FindTabHelper`.
  std::unique_ptr<FindTabHelperObserverBridge> _findTabHelperObserver;
  std::unique_ptr<
      base::ScopedObservation<FindTabHelper, FindTabHelper::Observer>>
      _findTabHelperObservation;
  // Bridge and scoped observation for `ReaderModeBrowserAgent` to re-attach
  // `_findTabHelperObservation` across Reader Mode transitions (created only
  // when a browser agent is provided).
  std::unique_ptr<ReaderModeBrowserAgentObserverBridge> _readerModeObserver;
  std::unique_ptr<base::ScopedObservation<ReaderModeBrowserAgent,
                                          ReaderModeBrowserAgent::Observer>>
      _readerModeObservation;
}

- (instancetype)initWithPrefService:(PrefService*)prefService
                 browserLayoutState:(BrowserLayoutState*)browserLayoutState
                       webStateList:(WebStateList*)webStateList
             readerModeBrowserAgent:
                 (ReaderModeBrowserAgent*)readerModeBrowserAgent {
  self = [super init];
  if (self) {
    CHECK(prefService);
    CHECK(browserLayoutState);
    CHECK(webStateList);
    _browserLayoutState = browserLayoutState;
    [_browserLayoutState addObserver:self];
    _bottomOmniboxPref = [[PrefBackedBoolean alloc]
        initWithPrefService:prefService
                   prefName:omnibox::kIsOmniboxInBottomPosition];
    [_bottomOmniboxPref setObserver:self];
    _webStateList = webStateList;

    // Log the initial startup metrics.
    LogOmniboxPosition(prefService);

    _webStateListObserver = std::make_unique<WebStateListObserverBridge>(self);
    _webStateListObservation = std::make_unique<
        base::ScopedObservation<WebStateList, WebStateListObserver>>(
        _webStateListObserver.get());
    _webStateListObservation->Observe(_webStateList);

    _webStateObserverBridge =
        std::make_unique<web::WebStateObserverBridge>(self);
    _activeWebStateObservationForwarder =
        std::make_unique<ActiveWebStateObservationForwarder>(
            _webStateList, _webStateObserverBridge.get());

    _findTabHelperObserver =
        std::make_unique<FindTabHelperObserverBridge>(self);
    _findTabHelperObservation = std::make_unique<
        base::ScopedObservation<FindTabHelper, FindTabHelper::Observer>>(
        _findTabHelperObserver.get());
    [self observeFindTabHelper:GetFindTabHelperForTab(
                                   _webStateList->GetActiveWebState())];

    if (readerModeBrowserAgent) {
      _readerModeObserver =
          std::make_unique<ReaderModeBrowserAgentObserverBridge>(self);
      _readerModeObservation = std::make_unique<base::ScopedObservation<
          ReaderModeBrowserAgent, ReaderModeBrowserAgent::Observer>>(
          _readerModeObserver.get());
      _readerModeObservation->Observe(readerModeBrowserAgent);
    }

    // Set the initial toolbar position.
    [self updateToolbarPosition];
  }
  return self;
}

- (void)disconnect {
  _activeWebStateObservationForwarder.reset();
  _webStateObserverBridge.reset();
  _readerModeObservation.reset();
  _readerModeObserver.reset();
  _findTabHelperObservation.reset();
  _findTabHelperObserver.reset();
  _webStateListObservation.reset();
  _webStateListObserver.reset();
  _webStateList = nullptr;
  [_browserLayoutState removeObserver:self];
  [_bottomOmniboxPref stop];
  _bottomOmniboxPref = nil;
  _browserLayoutState = nil;
}

#pragma mark - BooleanObserver

- (void)booleanDidChange:(id<ObservableBoolean>)observableBoolean {
  if (observableBoolean == _bottomOmniboxPref) {
    [self updateToolbarPosition];
  }
}

#pragma mark - BrowserLayoutStateObserver

- (void)browserLayoutState:(BrowserLayoutState*)layoutState
    didChangeTabStripVisibility:(BOOL)tabStripVisible {
  [self updateToolbarPosition];
}

#pragma mark - CRWWebStateObserver

- (void)webStateWasShown:(web::WebState*)webState {
  [self.delegate updateToolbar];
}

- (void)webState:(web::WebState*)webState
    didStartNavigation:(web::NavigationContext*)navigation {
  [self.delegate updateToolbar];
}

- (void)webState:(web::WebState*)webState
    didFinishNavigation:(web::NavigationContext*)navigation {
  [self.delegate updateToolbar];
}

- (void)webState:(web::WebState*)webState didLoadPageWithSuccess:(BOOL)success {
  [self.delegate updateToolbar];
}

#pragma mark - WebStateListObserving

- (void)didChangeWebStateList:(WebStateList*)webStateList
                       change:(const WebStateListChange&)change
                       status:(const WebStateListStatus&)status {
  if (status.active_web_state_change() && status.new_active_web_state) {
    [self.delegate updateToolbar];
  }
  if (webStateList->IsBatchInProgress()) {
    return;
  }
  if (status.active_web_state_change()) {
    [self updateActiveTabFindObservation];
  }
}

- (void)webStateListBatchOperationEnded:(WebStateList*)webStateList {
  [self updateActiveTabFindObservation];
}

#pragma mark - FindTabHelperObserving

- (void)findTabHelper:(FindTabHelper*)helper
    didChangeFindUIActive:(BOOL)active {
  [self updateToolbarPosition];
}

- (void)findTabHelperDestroyed:(FindTabHelper*)helper {
  _findTabHelperObservation->Reset();
  [self updateToolbarPosition];
}

#pragma mark - ReaderModeBrowserAgentObserving

- (void)readerModeBrowserAgent:(ReaderModeBrowserAgent*)agent
            didShowModeContent:(BOOL)animated {
  [self updateActiveTabFindObservation];
}

- (void)readerModeBrowserAgent:(ReaderModeBrowserAgent*)agent
            didHideModeContent:(BOOL)animated {
  // Reader Mode notifies observers before clearing its `WebState`, so observe
  // the active tab's own `FindTabHelper` directly instead of calling
  // `GetFindTabHelperForTab`.
  web::WebState* activeWebState = _webStateList->GetActiveWebState();
  FindTabHelper* tabFindHelper =
      activeWebState ? FindTabHelper::FromWebState(activeWebState) : nullptr;
  [self observeFindTabHelper:tabFindHelper];
  [self updateToolbarPosition];
}

- (void)readerModeBrowserAgentDestroyed:(ReaderModeBrowserAgent*)agent {
  _readerModeObservation->Reset();
}

#pragma mark - Private

// Re-attaches the `FindTabHelper` observation to the active tab (or its Reader
// Mode `WebState`) and updates the toolbar position.
- (void)updateActiveTabFindObservation {
  [self observeFindTabHelper:GetFindTabHelperForTab(
                                 _webStateList->GetActiveWebState())];
  [self updateToolbarPosition];
}

// Re-attaches the `FindTabHelper` observation to `helper`.
- (void)observeFindTabHelper:(FindTabHelper*)helper {
  _findTabHelperObservation->Reset();
  if (helper) {
    _findTabHelperObservation->Observe(helper);
  }
}

// Updates the toolbar position in the browser layout state.
- (void)updateToolbarPosition {
  // TODO(crbug.com/580850056): Once the legacy toolbar is removed, unify
  // toolbar position observation in BrowserLayoutState.
  // While Find in Page is active, move the omnibox to the top toolbar so the
  // collapsed origin remains visible above the page without depending on the
  // keyboard or Find navigator bar's frame.
  FindTabHelper* activeFindHelper = _findTabHelperObservation->GetSource();
  BOOL findUIActive = activeFindHelper && activeFindHelper->IsFindUIActive();
  BOOL isBottom = [self isBottomOmniboxPrefEnabled] &&
                  !_browserLayoutState.tabStripVisible && !findUIActive;
  [_browserLayoutState setToolbarPosition:isBottom ? ToolbarPosition::kBottom
                                                   : ToolbarPosition::kTop
                                  passKey:PassKey()];
}

// Returns whether the bottom omnibox preference is enabled.
- (BOOL)isBottomOmniboxPrefEnabled {
  return IsBottomOmniboxAvailable() && _bottomOmniboxPref.value;
}

@end
