// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/app_bar/coordinator/app_bar_mediator.h"

#import <array>
#import <memory>
#import <optional>
#import <set>

#import "base/callback_list.h"
#import "base/functional/bind.h"
#import "base/memory/raw_ptr.h"
#import "base/metrics/histogram_functions.h"
#import "base/metrics/user_metrics.h"
#import "base/metrics/user_metrics_action.h"
#import "base/notreached.h"
#import "components/omnibox/browser/aim_eligibility_service.h"
#import "components/policy/core/common/policy_pref_names.h"
#import "components/prefs/ios/pref_observer_bridge.h"
#import "components/prefs/pref_change_registrar.h"
#import "components/search/search.h"
#import "components/signin/public/base/consent_level.h"
#import "components/signin/public/base/signin_metrics.h"
#import "components/signin/public/identity_manager/identity_manager.h"
#import "components/signin/public/identity_manager/objc/identity_manager_observer_bridge.h"
#import "ios/chrome/browser/aim/model/aim_util.h"
#import "ios/chrome/browser/app_bar/ui/app_bar_assistant_button_menu_factory.h"
#import "ios/chrome/browser/app_bar/ui/app_bar_constants.h"
#import "ios/chrome/browser/app_bar/ui/app_bar_consumer.h"
#import "ios/chrome/browser/authentication/ui_bundled/signin/signin_constants.h"
#import "ios/chrome/browser/bubble/model/tab_based_iph_browser_agent.h"
#import "ios/chrome/browser/cobrowse/model/cobrowse_context.h"
#import "ios/chrome/browser/fullscreen/model/fullscreen_browser_agent.h"
#import "ios/chrome/browser/fullscreen/model/fullscreen_browser_agent_observer_bridge.h"
#import "ios/chrome/browser/fullscreen/public/fullscreen_metrics.h"
#import "ios/chrome/browser/fullscreen/ui_bundled/fullscreen_ui_element.h"
#import "ios/chrome/browser/fullscreen/ui_bundled/fullscreen_ui_updater.h"
#import "ios/chrome/browser/intelligence/actor/model/actor_tab_helper.h"
#import "ios/chrome/browser/intelligence/bwg/metrics/gemini_metrics.h"
#import "ios/chrome/browser/intelligence/bwg/model/gemini_browser_agent.h"
#import "ios/chrome/browser/intelligence/bwg/model/gemini_browser_agent_observer_bridge.h"
#import "ios/chrome/browser/intelligence/bwg/model/gemini_service.h"
#import "ios/chrome/browser/intelligence/bwg/model/gemini_service_observer_bridge.h"
#import "ios/chrome/browser/intelligence/bwg/utils/gemini_availability.h"
#import "ios/chrome/browser/intelligence/bwg/utils/gemini_constants.h"
#import "ios/chrome/browser/intelligence/features/features.h"
#import "ios/chrome/browser/intents/model/intents_donation_helper.h"
#import "ios/chrome/browser/lens/ui_bundled/lens_availability.h"
#import "ios/chrome/browser/lens/ui_bundled/lens_entrypoint.h"
#import "ios/chrome/browser/lens_overlay/model/lens_overlay_tab_helper.h"
#import "ios/chrome/browser/lens_overlay/public/lens_overlay_availability_utils.h"
#import "ios/chrome/browser/lens_overlay/public/lens_overlay_entrypoint.h"
#import "ios/chrome/browser/net/model/network_change_observer_bridge.h"
#import "ios/chrome/browser/ntp/model/new_tab_page_tab_helper.h"
#import "ios/chrome/browser/ntp/model/new_tab_page_util.h"
#import "ios/chrome/browser/policy/model/policy_util.h"
#import "ios/chrome/browser/search_engines/model/search_engine_observer_bridge.h"
#import "ios/chrome/browser/shared/coordinator/scene/scene_state.h"
#import "ios/chrome/browser/shared/coordinator/scene/scene_state_observer.h"
#import "ios/chrome/browser/shared/coordinator/scene/state/incognito_state.h"
#import "ios/chrome/browser/shared/coordinator/scene/state/layout_state_passkey.h"
#import "ios/chrome/browser/shared/coordinator/scene/state/lens_overlay_state_notifier.h"
#import "ios/chrome/browser/shared/coordinator/scene/state/scene_layout_state.h"
#import "ios/chrome/browser/shared/coordinator/scene/state/tab_grid_state.h"
#import "ios/chrome/browser/shared/model/application_context/application_context.h"
#import "ios/chrome/browser/shared/model/prefs/pref_names.h"
#import "ios/chrome/browser/shared/model/url/chrome_url_constants.h"
#import "ios/chrome/browser/shared/model/web_state_list/active_web_state_observation_forwarder.h"
#import "ios/chrome/browser/shared/model/web_state_list/tab_group.h"
#import "ios/chrome/browser/shared/model/web_state_list/tab_group_utils.h"
#import "ios/chrome/browser/shared/model/web_state_list/web_state_list.h"
#import "ios/chrome/browser/shared/model/web_state_list/web_state_list_observer_bridge.h"
#import "ios/chrome/browser/shared/public/commands/fullscreen_commands.h"
#import "ios/chrome/browser/shared/public/commands/gemini_commands.h"
#import "ios/chrome/browser/shared/public/commands/lens_overlay_commands.h"
#import "ios/chrome/browser/shared/public/commands/open_new_tab_command.h"
#import "ios/chrome/browser/shared/public/commands/scene_commands.h"
#import "ios/chrome/browser/shared/public/commands/settings_commands.h"
#import "ios/chrome/browser/shared/public/commands/show_signin_command.h"
#import "ios/chrome/browser/shared/public/commands/tab_grid_commands.h"
#import "ios/chrome/browser/shared/public/commands/tab_groups_commands.h"
#import "ios/chrome/browser/shared/public/features/features.h"
#import "ios/chrome/browser/signin/model/authentication_service.h"
#import "ios/chrome/browser/signin/model/authentication_service_observer_bridge.h"
#import "ios/chrome/browser/signin/model/avatar/avatar_provider.h"
#import "ios/chrome/browser/signin/model/constants.h"
#import "ios/chrome/browser/toolbar/ui/buttons/toolbar_button_menu_factory.h"
#import "ios/chrome/browser/toolbar/ui/buttons/toolbar_button_menu_factory_delegate.h"
#import "ios/chrome/browser/url_loading/model/url_loading_browser_agent.h"
#import "ios/chrome/browser/url_loading/model/url_loading_params.h"
#import "ios/chrome/browser/web/model/web_navigation_browser_agent.h"
#import "ios/web/public/web_state.h"
#import "ios/web/public/web_state_observer_bridge.h"
#import "net/base/network_change_notifier.h"
#import "url/gurl.h"

using base::UmaHistogramEnumeration;

namespace layout_state {
class AppBarMediatorPassKeyFactory {
 public:
  static base::PassKey<AppBarMediatorPassKeyFactory> CreateKey() {
    return base::PassKey<AppBarMediatorPassKeyFactory>();
  }
};
}  // namespace layout_state

namespace {

// Assistant button states by decreasing priority: the button shows the first
// eligible one. If none is eligible, the last one is shown, disabled.
constexpr std::array<AppBarAssistantButtonState, 4>
    kAssistantButtonStatesByPriority = {
        AppBarAssistantButtonState::kAsk,
        AppBarAssistantButtonState::kAIM,
        AppBarAssistantButtonState::kLens,
        AppBarAssistantButtonState::kAccount,
};

// Minimum number of entries for the assistant button menu to be shown, as there
// is nothing to choose with a single entry.
constexpr NSUInteger kMinimumAssistantButtonMenuEntryCount = 2;

// Returns the preferred state stored as `pref_value`. Values outside of the
// enum range, e.g. stored by a newer version, are treated as no choice.
AppBarAssistantButtonPreferredState PreferredStateFromPrefValue(
    int pref_value) {
  // Scoped enums have a fixed underlying type, so casting any value is safe.
  AppBarAssistantButtonPreferredState preferred_state =
      static_cast<AppBarAssistantButtonPreferredState>(pref_value);
  switch (preferred_state) {
    case AppBarAssistantButtonPreferredState::kDefault:
    case AppBarAssistantButtonPreferredState::kLens:
    case AppBarAssistantButtonPreferredState::kAsk:
    case AppBarAssistantButtonPreferredState::kAccount:
      return preferred_state;
  }
  return AppBarAssistantButtonPreferredState::kDefault;
}

inline LayoutStateAssistantPassKey PassKey() {
  return layout_state::AppBarMediatorPassKeyFactory::CreateKey();
}

}  // namespace

@interface AppBarMediator () <AuthenticationServiceObserving,
                              CRWWebStateObserver,
                              GeminiBrowserAgentObserving,
                              GeminiServiceObserving,
                              IdentityManagerObserving,
                              IncognitoStateObserver,
                              LensOverlayStateNotifierObserver,
                              NetworkChangeObserving,
                              PrefObserverDelegate,
                              SceneStateObserver,
                              SearchEngineObserving,
                              TabGridStateObserving,
                              ToolbarButtonMenuFactoryDelegate,
                              WebStateListObserving>

// The web state list currently observed by this mediator.
@property(nonatomic, assign) WebStateList* currentWebStateList;

// Override Lens availability for testing.
@property(nonatomic, assign) BOOL overrideLensAvailabilityForTesting;

// The TabGroup currently visible.
@property(nonatomic, assign) const TabGroup* currentTabGroup;

@end

@implementation AppBarMediator {
  std::unique_ptr<web::WebStateObserverBridge> _webStateObserver;
  std::unique_ptr<ActiveWebStateObservationForwarder>
      _activeWebStateObservationForwarder;
  std::unique_ptr<WebStateListObserverBridge> _observerBridge;
  raw_ptr<WebStateList> _regularWebStateList;
  raw_ptr<WebStateList> _incognitoWebStateList;
  raw_ptr<FullscreenController> _regularFullscreenController;
  std::unique_ptr<FullscreenUIUpdater> _regularFullscreenUIUpdater;
  raw_ptr<FullscreenController> _incognitoFullscreenController;
  std::unique_ptr<FullscreenUIUpdater> _incognitoFullscreenUIUpdater;
  raw_ptr<FullscreenBrowserAgent> _regularFullscreenBrowserAgent;
  std::unique_ptr<FullscreenBrowserAgentObserverBridge>
      _regularFullscreenObserver;
  raw_ptr<FullscreenBrowserAgent> _incognitoFullscreenBrowserAgent;
  std::unique_ptr<FullscreenBrowserAgentObserverBridge>
      _incognitoFullscreenObserver;
  raw_ptr<WebNavigationBrowserAgent> _regularNavigationBrowserAgent;
  raw_ptr<WebNavigationBrowserAgent> _incognitoNavigationBrowserAgent;
  base::CallbackListSubscription _activeWebStateControlSubscription;
  raw_ptr<TabBasedIPHBrowserAgent> _regularTabBasedIPHAgent;
  raw_ptr<TabBasedIPHBrowserAgent> _incognitoTabBasedIPHAgent;
  raw_ptr<PrefService> _prefService;
  raw_ptr<AuthenticationService> _authenticationService;
  std::unique_ptr<AuthenticationServiceObserverBridge>
      _authServiceObserverBridge;
  raw_ptr<signin::IdentityManager> _identityManager;
  std::unique_ptr<signin::IdentityManagerObserverBridge>
      _identityManagerObserver;
  raw_ptr<GeminiService> _geminiService;
  std::unique_ptr<GeminiServiceObserverBridge> _geminiServiceObserver;
  raw_ptr<GeminiBrowserAgent> _geminiBrowserAgent;
  std::unique_ptr<GeminiBrowserAgentObserverBridge> _geminiObserver;
  raw_ptr<UrlLoadingBrowserAgent> _URLLoader;
  raw_ptr<TemplateURLService> _templateURLService;
  // Observer for the TemplateURLService.
  std::unique_ptr<SearchEngineObserverBridge> _searchEngineObserver;
  TabGridPage _currentPage;
  TabGridState* _tabGridState;
  IncognitoState* _incognitoState;
  LensOverlayStateNotifier* _lensOverlayState;
  ToolbarButtonMenuFactory* _regularButtonMenuFactory;
  ToolbarButtonMenuFactory* _incognitoButtonMenuFactory;
  AppBarAssistantButtonMenuFactory* _assistantButtonMenuFactory;
  std::unique_ptr<PrefChangeRegistrar> _prefChangeRegistrar;
  std::unique_ptr<PrefObserverBridge> _prefObserverBridge;
  BOOL _initialAssistantButtonStateRecorded;
  raw_ptr<AimEligibilityService> _AIMEligibilityService;
  base::CallbackListSubscription _aimEligibilitySubscription;
  std::unique_ptr<NetworkChangeObserverBridge> _networkChangeObserver;
  raw_ptr<ProfileIOS> _profile;
}

- (instancetype)
           initWithRegularWebStateList:(WebStateList*)regularWebStateList
                 incognitoWebStateList:(WebStateList*)incognitoWebStateList
           regularFullscreenController:
               (FullscreenController*)regularFullscreenController
         incognitoFullscreenController:
             (FullscreenController*)incognitoFullscreenController
         regularFullscreenBrowserAgent:
             (FullscreenBrowserAgent*)regularFullscreenBrowserAgent
       incognitoFullscreenBrowserAgent:
           (FullscreenBrowserAgent*)incognitoFullscreenBrowserAgent
      regularWebNavigationBrowserAgent:
          (WebNavigationBrowserAgent*)regularNavigationBrowserAgent
    incognitoWebNavigationBrowserAgent:
        (WebNavigationBrowserAgent*)incognitoNavigationBrowserAgent
               regularTabBasedIPHAgent:
                   (TabBasedIPHBrowserAgent*)regularTabBasedIPHAgent
             incognitoTabBasedIPHAgent:
                 (TabBasedIPHBrowserAgent*)incognitoTabBasedIPHAgent
                  regularActionFactory:
                      (BrowserActionFactory*)regularActionFactory
                incognitoActionFactory:
                    (BrowserActionFactory*)incognitoActionFactory
                               profile:(ProfileIOS*)profile
                           prefService:(PrefService*)prefService
                    templateURLService:(TemplateURLService*)templateURLService
                 authenticationService:
                     (AuthenticationService*)authenticationService
                       identityManager:(signin::IdentityManager*)identityManager
                         geminiService:(GeminiService*)geminiService
                    geminiBrowserAgent:(GeminiBrowserAgent*)geminiBrowserAgent
                 aimEligibilityService:
                     (AimEligibilityService*)aimEligibilityService
                             URLLoader:(UrlLoadingBrowserAgent*)URLLoader
                          tabGridState:(TabGridState*)tabGridState
                        incognitoState:(IncognitoState*)incognitoState
              lensOverlayStateNotifier:
                  (LensOverlayStateNotifier*)lensOverlayStateNotifier {
  self = [super init];
  if (self) {
    _regularWebStateList = regularWebStateList;
    _incognitoWebStateList = incognitoWebStateList;
    _observerBridge = std::make_unique<WebStateListObserverBridge>(self);

    _regularFullscreenController = regularFullscreenController;
    _incognitoFullscreenController = incognitoFullscreenController;

    _regularFullscreenBrowserAgent = regularFullscreenBrowserAgent;
    _incognitoFullscreenBrowserAgent = incognitoFullscreenBrowserAgent;

    if (IsFiveButtonAppBarLayoutEnabled()) {
      _webStateObserver = std::make_unique<web::WebStateObserverBridge>(self);
      _regularNavigationBrowserAgent = regularNavigationBrowserAgent;
      _incognitoNavigationBrowserAgent = incognitoNavigationBrowserAgent;
      _regularTabBasedIPHAgent = regularTabBasedIPHAgent;
      _incognitoTabBasedIPHAgent = incognitoTabBasedIPHAgent;
    }

    _URLLoader = URLLoader;
    _profile = profile;
    _prefService = prefService;
    _templateURLService = templateURLService;
    if (!IsAppBarDisableLongPressEnabled()) {
      _searchEngineObserver = std::make_unique<SearchEngineObserverBridge>(
          self, _templateURLService);
    }

    CHECK(authenticationService);
    _authenticationService = authenticationService;
    _authServiceObserverBridge =
        std::make_unique<AuthenticationServiceObserverBridge>(
            _authenticationService, self);
    _identityManager = identityManager;
    if (_identityManager) {
      _identityManagerObserver =
          std::make_unique<signin::IdentityManagerObserverBridge>(
              _identityManager, self);
    }

    _geminiService = geminiService;
    if (_geminiService) {
      _geminiServiceObserver =
          std::make_unique<GeminiServiceObserverBridge>(self, _geminiService);
    }
    _geminiBrowserAgent = geminiBrowserAgent;
    if (_geminiBrowserAgent) {
      _geminiObserver = std::make_unique<GeminiBrowserAgentObserverBridge>(
          self, _geminiBrowserAgent);
    }
    _AIMEligibilityService = aimEligibilityService;
    __weak __typeof(self) weakSelf = self;
    if (_AIMEligibilityService) {
      _aimEligibilitySubscription =
          _AIMEligibilityService->RegisterEligibilityChangedCallback(
              base::BindRepeating(^{
                [weakSelf updateAssistantButton];
              }));
    }

    _networkChangeObserver =
        std::make_unique<NetworkChangeObserverBridge>(self);

    _tabGridState = tabGridState;
    [_tabGridState addObserver:self];

    _incognitoState = incognitoState;
    [_incognitoState addObserver:self];

    _lensOverlayState = lensOverlayStateNotifier;
    [_lensOverlayState addObserver:self];

    _regularButtonMenuFactory = [[ToolbarButtonMenuFactory alloc]
        initForAppBarWithIncognito:NO
                      webStateList:_regularWebStateList
                     actionFactory:regularActionFactory
                templateURLService:_templateURLService
                      tabGridState:_tabGridState];
    _regularButtonMenuFactory.delegate = self;

    _incognitoButtonMenuFactory = [[ToolbarButtonMenuFactory alloc]
        initForAppBarWithIncognito:YES
                      webStateList:_incognitoWebStateList
                     actionFactory:incognitoActionFactory
                templateURLService:_templateURLService
                      tabGridState:_tabGridState];
    _incognitoButtonMenuFactory.delegate = self;

    if (!IsAppBarDisableLongPressEnabled()) {
      _assistantButtonMenuFactory =
          [[AppBarAssistantButtonMenuFactory alloc] init];
      _assistantButtonMenuFactory.mutator = self;
    }

    CHECK(_prefService);
    _prefChangeRegistrar = std::make_unique<PrefChangeRegistrar>();
    _prefChangeRegistrar->Init(_prefService);
    _prefObserverBridge = std::make_unique<PrefObserverBridge>(self);
    _prefObserverBridge->ObserveChangesForPreference(
        policy::policy_prefs::kIncognitoModeAvailability,
        _prefChangeRegistrar.get());
    _prefObserverBridge->ObserveChangesForPreference(
        prefs::kAppBarAssistantButtonPreferredState,
        _prefChangeRegistrar.get());

    if (_tabGridState.tabGridVisible) {
      [self updateForTabGridPage:_tabGridState.currentPage];
    } else {
      [self updateForIncognitoVisible:_incognitoState.incognitoContentVisible];
    }
  }
  return self;
}

- (void)setConsumer:
    (id<AppBarConsumer, FullscreenUIElement, FullscreenBrowserAgentObserving>)
        consumer {
  if (consumer == _consumer) {
    return;
  }
  _regularFullscreenUIUpdater.reset();
  _incognitoFullscreenUIUpdater.reset();
  _regularFullscreenObserver.reset();
  _incognitoFullscreenObserver.reset();
  _consumer = consumer;
  if (!_consumer) {
    return;
  }
  if (IsFullscreenRefactoringEnabled()) {
    _regularFullscreenObserver =
        std::make_unique<FullscreenBrowserAgentObserverBridge>(
            _consumer, _regularFullscreenBrowserAgent);
    if (_incognitoFullscreenBrowserAgent) {
      _incognitoFullscreenObserver =
          std::make_unique<FullscreenBrowserAgentObserverBridge>(
              _consumer, _incognitoFullscreenBrowserAgent);
    }
  } else {
    _regularFullscreenUIUpdater = std::make_unique<FullscreenUIUpdater>(
        _regularFullscreenController, _consumer);
    if (_incognitoFullscreenController) {
      _incognitoFullscreenUIUpdater = std::make_unique<FullscreenUIUpdater>(
          _incognitoFullscreenController, _consumer);
    }
  }
  [self updateConsumer];
}

- (void)setIncognitoWebStateList:(WebStateList*)incognitoWebStateList {
  _incognitoWebStateList = incognitoWebStateList;
  _incognitoButtonMenuFactory = nil;
  if (_tabGridState.tabGridVisible &&
      _currentPage == TabGridPageIncognitoTabs) {
    self.currentWebStateList = _incognitoWebStateList;
  } else if (_incognitoState.incognitoContentVisible) {
    self.currentWebStateList = _incognitoWebStateList;
  }
}

- (void)setIncognitoFullscreenController:
    (FullscreenController*)fullscreenController {
  _incognitoFullscreenUIUpdater.reset();
  _incognitoFullscreenController = fullscreenController;
  if (_incognitoFullscreenController && _consumer) {
    _incognitoFullscreenUIUpdater = std::make_unique<FullscreenUIUpdater>(
        _incognitoFullscreenController, _consumer);
  }
}

- (void)setIncognitoFullscreenBrowserAgent:
    (FullscreenBrowserAgent*)fullscreenBrowserAgent {
  _incognitoFullscreenObserver.reset();
  _incognitoFullscreenBrowserAgent = fullscreenBrowserAgent;
  if (_incognitoFullscreenBrowserAgent && _consumer) {
    _incognitoFullscreenObserver =
        std::make_unique<FullscreenBrowserAgentObserverBridge>(
            _consumer, _incognitoFullscreenBrowserAgent);
  }
}

- (void)setIncognitoNavigationBrowserAgent:
    (WebNavigationBrowserAgent*)navigationBrowserAgent {
  CHECK(IsFiveButtonAppBarLayoutEnabled(), base::NotFatalUntil::M163);
  if (navigationBrowserAgent == _incognitoNavigationBrowserAgent) {
    return;
  }
  _incognitoNavigationBrowserAgent = navigationBrowserAgent;
  [self updateConsumer];
}

- (void)setIncognitoTabBasedIPHBrowserAgent:
    (TabBasedIPHBrowserAgent*)iphBrowserAgent {
  CHECK(IsFiveButtonAppBarLayoutEnabled(), base::NotFatalUntil::M163);
  _incognitoTabBasedIPHAgent = iphBrowserAgent;
}

- (void)setIncognitoActionFactory:
    (BrowserActionFactory*)incognitoActionFactory {
  if (incognitoActionFactory) {
    _incognitoButtonMenuFactory = [[ToolbarButtonMenuFactory alloc]
        initForAppBarWithIncognito:YES
                      webStateList:_incognitoWebStateList
                     actionFactory:incognitoActionFactory
                templateURLService:_templateURLService
                      tabGridState:_tabGridState];
    _incognitoButtonMenuFactory.delegate = self;
  } else {
    _incognitoButtonMenuFactory = nil;
  }
  [self updateConsumer];
}

- (void)setSceneState:(SceneState*)sceneState {
  if (_sceneState == sceneState) {
    return;
  }
  [_sceneState removeObserver:self];
  _sceneState = sceneState;
  [_sceneState addObserver:self];
  if (_sceneState.UIEnabled) {
    [self updateConsumer];
  }
}

- (void)disconnect {
  self.consumer = nil;
  [_sceneState removeObserver:self];
  _sceneState = nil;
  _regularButtonMenuFactory = nil;
  _incognitoButtonMenuFactory = nil;
  _assistantButtonMenuFactory = nil;
  self.currentTabGroup = nullptr;
  if (self.currentWebStateList) {
    self.currentWebStateList->RemoveObserver(_observerBridge.get());
    self.currentWebStateList = nullptr;
  }
  _regularFullscreenUIUpdater.reset();
  _incognitoFullscreenUIUpdater.reset();
  _regularFullscreenObserver.reset();
  _incognitoFullscreenObserver.reset();
  _regularFullscreenController = nullptr;
  _incognitoFullscreenController = nullptr;
  _regularFullscreenBrowserAgent = nullptr;
  _incognitoFullscreenBrowserAgent = nullptr;
  _regularFullscreenHandler = nil;
  _incognitoFullscreenHandler = nil;
  if (IsFiveButtonAppBarLayoutEnabled()) {
    _activeWebStateControlSubscription = {};
    _regularNavigationBrowserAgent = nullptr;
    _incognitoNavigationBrowserAgent = nullptr;
    _regularTabBasedIPHAgent = nullptr;
    _incognitoTabBasedIPHAgent = nullptr;
    _activeWebStateObservationForwarder.reset();
    _webStateObserver.reset();
  }
  _lensOverlayHandler = nil;
  [_tabGridState removeObserver:self];
  [_incognitoState removeObserver:self];
  [_lensOverlayState removeObserver:self];
  _observerBridge.reset();
  _regularWebStateList = nullptr;
  _incognitoWebStateList = nullptr;
  _profile = nullptr;
  _prefService = nullptr;
  _prefChangeRegistrar.reset();
  _prefObserverBridge.reset();
  _searchEngineObserver.reset();
  _templateURLService = nullptr;
  _authServiceObserverBridge.reset();
  _authenticationService = nullptr;
  _geminiService = nullptr;
  _geminiServiceObserver.reset();
  _geminiBrowserAgent = nullptr;
  _geminiObserver.reset();
  _URLLoader = nullptr;
  _aimEligibilitySubscription = {};
  _AIMEligibilityService = nullptr;
  _networkChangeObserver.reset();
  _incognitoState = nil;
  _tabGridState = nil;
  _lensOverlayState = nil;
  _identityManagerObserver.reset();
  _identityManager = nullptr;
}

#pragma mark - Properties

- (BOOL)isIncognitoActive {
  if (_tabGridState.tabGridVisible) {
    TabGridPage page = _tabGridState.currentPage == TabGridPageTabGroups
                           ? _tabGridState.originPage
                           : _tabGridState.currentPage;
    return page == TabGridPageIncognitoTabs;
  }
  return _incognitoState.incognitoContentVisible;
}

#pragma mark - PrefObserverDelegate

- (void)onPreferenceChanged:(const std::string&)preferenceName {
  if (preferenceName == policy::policy_prefs::kIncognitoModeAvailability) {
    [self updateConsumer];
  } else if (preferenceName == prefs::kAppBarAssistantButtonPreferredState) {
    [self updateAssistantButton];
  }
}

#pragma mark - CRWWebStateObserver

- (void)webState:(web::WebState*)webState didLoadPageWithSuccess:(BOOL)success {
  if (!IsFiveButtonAppBarLayoutEnabled()) {
    // Navigation buttons are not in the App Bar.
    return;
  }
  [self updateConsumer];
}

- (void)webStateDidStopLoading:(web::WebState*)webState {
  if (!IsFiveButtonAppBarLayoutEnabled()) {
    // Navigation buttons are not in the App Bar.
    return;
  }
  [self updateConsumer];
}

- (void)webStateDidChangeBackForwardState:(web::WebState*)webState {
  if (!IsFiveButtonAppBarLayoutEnabled()) {
    // Navigation buttons are not in the App Bar.
    return;
  }
  [self updateConsumer];
}

- (void)webStateRealized:(web::WebState*)webState {
  [self updateActiveWebStateControlObservation];
  if (IsFiveButtonAppBarLayoutEnabled()) {
    [self updateConsumer];
  }
}

#pragma mark - WebStateListObserving

- (void)didChangeWebStateList:(WebStateList*)webStateList
                       change:(const WebStateListChange&)change
                       status:(const WebStateListStatus&)status {
  if (change.type() == WebStateListChange::Type::kGroupDelete) {
    const WebStateListChangeGroupDelete& deletion =
        change.As<WebStateListChangeGroupDelete>();
    if (deletion.deleted_group() == self.currentTabGroup) {
      self.currentTabGroup = nullptr;
    }
  }

  if (webStateList->IsBatchInProgress()) {
    return;
  }

  if (status.active_web_state_change()) {
    if (!_tabGridState.tabGridVisible) {
      self.currentTabGroup = GetGroupForActiveWebState(webStateList);
    }
    [self updateActiveWebStateControlObservation];
  }

  [self updateConsumer];
}

- (void)webStateListBatchOperationEnded:(WebStateList*)webStateList {
  if (!_tabGridState.tabGridVisible) {
    self.currentTabGroup = GetGroupForActiveWebState(webStateList);
  }
  [self updateActiveWebStateControlObservation];
  [self updateConsumer];
}

#pragma mark - SceneStateObserver

- (void)sceneStateDidEnableUI:(SceneState*)sceneState {
  [self updateConsumer];
}

#pragma mark - IncognitoStateObserver

- (void)willEnterIncognitoForState:(IncognitoState*)incognitoState {
  if (_tabGridState.tabGridVisible) {
    return;
  }
  [self updateButtonsForCurrentTabGridPage];
  [self updateForIncognitoVisible:YES];
}

- (void)willExitIncognitoForState:(IncognitoState*)incognitoState {
  if (_tabGridState.tabGridVisible) {
    return;
  }
  [self updateButtonsForCurrentTabGridPage];
  [self updateForIncognitoVisible:NO];
}

- (void)didUpdateAuthenticationRequirementForState:
    (IncognitoState*)incognitoState {
  CHECK_EQ(incognitoState, _incognitoState);
  [self updateButtonsForCurrentTabGridPage];
}

- (void)didUpdateIncognitoLockStateForState:(IncognitoState*)incognitoState {
  [self didUpdateAuthenticationRequirementForState:incognitoState];
}

#pragma mark - TabGridStateObserving

- (void)willEnterTabGrid {
  [self updateForTabGridPage:_tabGridState.currentPage];
  self.currentTabGroup = _tabGridState.visibleTabGroup;

  if (IsFullscreenRefactoringEnabled()) {
    id<FullscreenCommands> fullscreenHandler =
        _incognitoState.incognitoContentVisible
            ? self.incognitoFullscreenHandler
            : self.regularFullscreenHandler;
    [fullscreenHandler
        exitFullscreenWithTrigger:FullscreenModeTransitionTrigger::kForcedByCode
                         animated:YES];
  } else {
    FullscreenController* fullscreenController =
        _incognitoState.incognitoContentVisible ? _incognitoFullscreenController
                                                : _regularFullscreenController;

    if (fullscreenController && fullscreenController->GetProgress() < 1.0) {
      fullscreenController->ExitFullscreen(
          FullscreenModeTransitionTrigger::kForcedByCode);
    }
  }
  [self updateConsumer];
}

- (void)willExitTabGrid {
  // When opening the first incognito tab from the empty incognito grid,
  // `tabGridVisible` transitions to NO before `incognitoContentVisible`
  // becomes YES. Skip updating here so the App Bar does not briefly switch back
  // to regular mode and exhibit a state flicker before
  // `willEnterIncognitoForState:` fires immediately afterward.
  BOOL exitingIncognitoGridWithNewTab =
      self.currentWebStateList &&
      self.currentWebStateList == _incognitoWebStateList &&
      _tabGridState.currentPage == TabGridPageIncognitoTabs &&
      !_incognitoState.incognitoContentVisible &&
      !self.currentWebStateList->empty();

  if (exitingIncognitoGridWithNewTab) {
    return;
  }

  self.currentTabGroup = GetGroupForActiveWebState(self.currentWebStateList);
  [self updateForIncognitoVisible:_incognitoState.incognitoContentVisible];
}

- (void)willChangePageTo:(TabGridPage)page {
  _currentPage = page;
  if (!_tabGridState.tabGridVisible) {
    return;
  }
  [self updateForTabGridPage:page];
}

- (void)willShowTabGroup:(const TabGroup*)group {
  if (!_tabGridState.tabGridVisible) {
    return;
  }
  self.currentTabGroup = group;
}

- (void)willHideTabGroup {
  if (!_tabGridState.tabGridVisible) {
    return;
  }
  self.currentTabGroup = nullptr;
  [self updateForTabGridPage:_tabGridState.currentPage];
}

- (void)tabGridStateModeDidChange:(TabGridState*)tabGridState {
  CHECK_EQ(tabGridState, _tabGridState);
  if (tabGridState.mode == TabGridMode::kSelection ||
      tabGridState.mode == TabGridMode::kSearch) {
    [self.consumer setButtonsEnabled:NO];
  } else {
    [self updateButtonsForCurrentTabGridPage];
  }
}

#pragma mark - SearchEngineObserving

- (void)searchEngineChanged {
  if (![self isUIEnabled] || IsAppBarDisableLongPressEnabled()) {
    return;
  }
  BOOL incognito = self.currentWebStateList == _incognitoWebStateList;
  ToolbarButtonMenuFactory* buttonMenuFactory =
      incognito ? _incognitoButtonMenuFactory : _regularButtonMenuFactory;

  // Update the long press menu actions to replace lens with QR scanner or vice
  // versa, based on the new default search engine.
  [self.consumer setMenu:[buttonMenuFactory menuForNewTabButton]
           forButtonType:AppBarButtonType::AppBarButtonTypeNewTab];
}

#pragma mark - AppBarMutator

- (void)createNewTabFromView:(UIView*)sender {
  if (_tabGridState.tabGridVisible) {
    switch (_tabGridState.currentPage) {
      case TabGridPageRegularTabs:
      case TabGridPageTabGroups:
        // This is an intentional fallthrough. Tabs created while on the tab
        // group page of the tab grid should be non-incognito.
        [self openNewTabInTabGridInIncognito:NO];
        return;
      case TabGridPageIncognitoTabs:
        [self openNewTabInTabGridInIncognito:YES];
        return;
    }
  } else {
    CGPoint center = [sender.superview convertPoint:sender.center toView:nil];
    OpenNewTabCommand* command = [OpenNewTabCommand
        commandWithIncognito:_incognitoState.incognitoContentVisible
                 originPoint:center];
    [self.sceneHandler openURLInNewTab:command];

    [IntentDonationHelper donateIntent:IntentType::kOpenNewTab];
  }
}

- (void)createNewTabGroupFromView:(UIView*)sender {
  // Create an empty Tab Group.
  [self createNewTabGroupWithTabs:{}];
}

- (void)assistantButtonTappedWithState:(AppBarAssistantButtonState)state
                              fromView:(UIView*)sender {
  UmaHistogramEnumeration(kAppBarAssistantButtonTappedHistogram, state);
  switch (state) {
    case AppBarAssistantButtonState::kAsk: {
      if ([self isIncognitoActive]) {
        [self.delegate appBarMediatorDidTapAssistantInIncognito];
        break;
      }
      if (_geminiBrowserAgent && _geminiBrowserAgent->is_floaty_invoked()) {
        [self.geminiHandler dismissGeminiFlowWithCompletion:nil];
      } else {
        [self.geminiHandler
            startGeminiEntryFlowWithStartupState:
                [[GeminiStartupState alloc]
                    initWithEntryPoint:gemini::EntryPoint::AppBar]
                              baseViewController:self.baseViewController
                        showSnackbarOnCompletion:YES
                                      completion:nil];
      }
      break;
    }
    case AppBarAssistantButtonState::kAIM: {
      OpenAppBarAimInCurrentTab(_templateURLService, _URLLoader,
                                _incognitoState.incognitoContentVisible);
      break;
    }
    case AppBarAssistantButtonState::kLens: {
      [self.lensOverlayHandler
          createAndShowLensUI:YES
                   entrypoint:LensOverlayEntrypoint::kAppBar
                   completion:nil];
      break;
    }
    case AppBarAssistantButtonState::kAccount:
      // The tap is handled asynchronously, so sign-in could have been disabled
      // between when the button was configured and when the user tapped it.
      if (!_authenticationService->SigninEnabled()) {
        return;
      }
      if (_authenticationService->HasPrimaryIdentity()) {
        [self.delegate showAccountMenu:sender];
      } else {
        [self.delegate showSignin:sender];
      }
      break;
  }
}

- (void)setPreferredAssistantButtonState:
    (AppBarAssistantButtonPreferredState)preferredState {
  if (!_prefService) {
    return;
  }
  _prefService->SetInteger(prefs::kAppBarAssistantButtonPreferredState,
                           static_cast<int>(preferredState));
  [self recordAssistantButtonStateSelection:preferredState];
}

- (void)navigateBack {
  CHECK(IsFiveButtonAppBarLayoutEnabled(), base::NotFatalUntil::M163);
  WebNavigationBrowserAgent* navigationBrowserAgent =
      [self currentNavigationBrowserAgent];
  if (!navigationBrowserAgent || !navigationBrowserAgent->CanGoBack()) {
    return;
  }
  navigationBrowserAgent->GoBack();

  TabBasedIPHBrowserAgent* tabBasedIPHAgent =
      self.currentWebStateList == _incognitoWebStateList
          ? _incognitoTabBasedIPHAgent
          : _regularTabBasedIPHAgent;
  if (tabBasedIPHAgent) {
    tabBasedIPHAgent->NotifyBackForwardButtonTap();
  }
}

- (void)navigateForward {
  CHECK(IsFiveButtonAppBarLayoutEnabled(), base::NotFatalUntil::M163);
  WebNavigationBrowserAgent* navigationBrowserAgent =
      [self currentNavigationBrowserAgent];
  if (!navigationBrowserAgent || !navigationBrowserAgent->CanGoForward()) {
    return;
  }
  navigationBrowserAgent->GoForward();

  TabBasedIPHBrowserAgent* tabBasedIPHAgent =
      self.currentWebStateList == _incognitoWebStateList
          ? _incognitoTabBasedIPHAgent
          : _regularTabBasedIPHAgent;
  if (tabBasedIPHAgent) {
    tabBasedIPHAgent->NotifyBackForwardButtonTap();
  }
}

#pragma mark - ToolbarButtonMenuFactoryDelegate

- (void)addNewTabInCurrentTabGroup {
  if (!self.currentTabGroup) {
    return;
  }

  [self.tabGridHandler prepareToExitTabGrid];
  if ([self addNewTabInGroup:self.currentTabGroup
                   incognito:_incognitoState.incognitoContentVisible]) {
    [self.tabGridHandler exitTabGrid];
  }
}

- (void)navigateToPageForItem:(web::NavigationItem*)item {
  if (!IsFiveButtonAppBarLayoutEnabled()) {
    // App bar does not have web navigation functionality in its button menus.
    return;
  }
  web::WebState* activeWebState = [self activeWebState];
  if (!activeWebState) {
    return;
  }
  // The history menu navigates through `NavigationManager` directly, so block
  // it explicitly while an actor controls `activeWebState`.
  if (ActorTabHelper::IsActorControlled(activeWebState)) {
    return;
  }

  int index = activeWebState->GetNavigationManager()->GetIndexOfItem(item);
  DCHECK_NE(index, -1);
  activeWebState->GetNavigationManager()->GoToIndex(index);
}

#pragma mark - AuthenticationServiceObserving

- (void)onServiceStatusChanged {
  [self updateAssistantButton];
}

#pragma mark - GeminiBrowserAgentObserverBridge

- (void)geminiFloatyInvokedChanged:(BOOL)isInvoked {
  [self updateAssistantButton];
  // After migration layout state will be updated from assistant container.
  if (!IsIOSGeminiBottomSheetMigrationEnabled()) {
    [self.layoutState setGeminiFloatyInvoked:isInvoked passKey:PassKey()];
  }

  if (IsFullscreenRefactoringEnabled()) {
    if (_regularFullscreenBrowserAgent) {
      _regularFullscreenBrowserAgent->InvalidateInsetRange();
    }
    if (_incognitoFullscreenBrowserAgent) {
      _incognitoFullscreenBrowserAgent->InvalidateInsetRange();
    }
  } else {
    if (_regularFullscreenController) {
      _regularFullscreenController->ExitFullscreen();
    }
    if (_incognitoFullscreenController) {
      _incognitoFullscreenController->ExitFullscreen();
    }
  }
}

- (void)geminiAvailabilityChanged:(BOOL)available {
  [self updateAssistantButton];
}

#pragma mark - LensOverlayStateNotifierObserver

- (void)lensOverlayDidPrepare:
    (LensOverlayStateNotifier*)lensOverlayStateNotifier {
  [self updateAssistantButton];
}

- (void)lensOverlayWillAppear:
    (LensOverlayStateNotifier*)lensOverlayStateNotifier {
  [self updateAssistantButton];
}

- (void)lensOverlayWillDisappear:
    (LensOverlayStateNotifier*)lensOverlayStateNotifier {
  [self updateAssistantButton];
}

- (void)lensOverlayDidDisappear:
    (LensOverlayStateNotifier*)lensOverlayStateNotifier {
  [self updateAssistantButton];
}

- (void)lensOverlayDidReadjustPresentation:
    (LensOverlayStateNotifier*)lensOverlayStateNotifier {
  [self updateAssistantButton];
}

#pragma mark - GeminiServiceObserving

- (void)geminiEligibilityDidChange {
  [self updateAssistantButton];
}

#pragma mark - NetworkChangeObserving

- (void)onNetworkChanged:(net::NetworkChangeNotifier::ConnectionType)type {
  [self updateAssistantButton];
}

#pragma mark - Properties

- (void)setCurrentWebStateList:(WebStateList*)currentWebStateList {
  if (_currentWebStateList) {
    _currentWebStateList->RemoveObserver(_observerBridge.get());
    if (IsFiveButtonAppBarLayoutEnabled()) {
      _activeWebStateControlSubscription = {};
      _activeWebStateObservationForwarder.reset();
    }
  }

  if (currentWebStateList != _currentWebStateList) {
    self.currentTabGroup = _tabGridState.visibleTabGroup
                               ? GetGroupForActiveWebState(currentWebStateList)
                               : nullptr;
    _currentWebStateList = currentWebStateList;
  }

  if (_currentWebStateList) {
    _currentWebStateList->AddObserver(_observerBridge.get());
    if (IsFiveButtonAppBarLayoutEnabled()) {
      _activeWebStateObservationForwarder =
          std::make_unique<ActiveWebStateObservationForwarder>(
              _currentWebStateList, _webStateObserver.get());
      [self updateActiveWebStateControlObservation];
    }
  }
  [self updateConsumer];
}

- (void)setCurrentTabGroup:(const TabGroup*)currentTabGroup {
  if (_currentTabGroup == currentTabGroup) {
    return;
  }
  _currentTabGroup = currentTabGroup;
  [self updateConsumer];
}

#pragma mark - Private

// Returns YES if the scene UI is enabled (or if no SceneState is attached).
- (BOOL)isUIEnabled {
  return !_sceneState || _sceneState.UIEnabled;
}

// Updates the consumer with the current state of the web state list.
- (void)updateConsumer {
  if (!self.consumer || !self.currentWebStateList || ![self isUIEnabled]) {
    return;
  }

  web::WebState* activeWebState = self.currentWebStateList->GetActiveWebState();
  BOOL isNtp = activeWebState && IsVisibleURLNewTabPage(activeWebState);
  BOOL isStartSurface = NO;
  if (isNtp) {
    NewTabPageTabHelper* NTPHelper =
        NewTabPageTabHelper::FromWebState(activeWebState);
    isStartSurface = NTPHelper && NTPHelper->ShouldShowStartSurface();
  }
  [self.consumer setNTPVisible:isNtp isStartSurface:isStartSurface];

  NSUInteger tabCount;

  // Determine the tab count to display in the tab grid button.
  if (self.currentTabGroup) {
    tabCount = static_cast<NSUInteger>(self.currentTabGroup->range().count());
  } else {
    tabCount = static_cast<NSUInteger>(self.currentWebStateList->count());
  }

  BOOL incognito = self.currentWebStateList == _incognitoWebStateList;
  BOOL isTabGroupsPageVisible =
      _tabGridState.currentPage == TabGridPageTabGroups;
  BOOL isTabGroupVisible = self.currentTabGroup != nullptr;

  [self updateButtonMenusForActiveWebState:activeWebState
                                 incognito:incognito
                    isTabGroupsPageVisible:isTabGroupsPageVisible
                         isTabGroupVisible:isTabGroupVisible];

  [self.consumer updateTabCount:tabCount];
  [self.consumer setTabGridVisible:_tabGridState.tabGridVisible];
  [self.consumer setTabGroupsPageVisible:isTabGroupsPageVisible];
  [self.consumer setTabGroupVisible:isTabGroupVisible];
  [self.consumer
      setInTabGroup:GetGroupForActiveWebState(self.currentWebStateList)];
  BOOL actorControlled = !_tabGridState.tabGridVisible && !incognito &&
                         ActorTabHelper::IsActorControlled(activeWebState);
  [self.consumer setActorControlled:actorControlled];
  if (IsFiveButtonAppBarLayoutEnabled()) {
    WebNavigationBrowserAgent* navigationBrowserAgent =
        [self currentNavigationBrowserAgent];
    BOOL canNavigateBack = navigationBrowserAgent &&
                           navigationBrowserAgent->CanGoBack(activeWebState);
    BOOL canNavigateForward =
        navigationBrowserAgent &&
        navigationBrowserAgent->CanGoForward(activeWebState);
    [self.consumer setCanNavigateBack:canNavigateBack
                              forward:canNavigateForward];
  }
  [self updateAssistantButton];
  [self updateButtonsForCurrentTabGridPage];
}

// Subscribes to actor control state changes on the active WebState.
- (void)updateActiveWebStateControlObservation {
  if (!IsFiveButtonAppBarLayoutEnabled()) {
    return;
  }
  __weak __typeof(self) weakSelf = self;
  _activeWebStateControlSubscription = ActorTabHelper::ObserveControlState(
      [self activeWebState], base::BindRepeating(^{
        [weakSelf updateConsumer];
      }));
}

// Updates the button menus on the consumer.
- (void)updateButtonMenusForActiveWebState:(web::WebState*)activeWebState
                                 incognito:(BOOL)incognito
                    isTabGroupsPageVisible:(BOOL)isTabGroupsPageVisible
                         isTabGroupVisible:(BOOL)isTabGroupVisible {
  ToolbarButtonMenuFactory* buttonMenuFactory =
      incognito ? _incognitoButtonMenuFactory : _regularButtonMenuFactory;

  if (IsAppBarDisableLongPressEnabled()) {
    if (isTabGroupsPageVisible ||
        (_tabGridState.tabGridVisible && isTabGroupVisible)) {
      [self.consumer setMenu:[buttonMenuFactory menuForNewTabButton]
               forButtonType:AppBarButtonTypeNewTab];
    }
    return;
  }

  if (IsFiveButtonAppBarLayoutEnabled()) {
    if (activeWebState && activeWebState->IsRealized()) {
      web::NavigationManager* navigationManager =
          activeWebState->GetNavigationManager();
      [self.consumer
                setMenu:[buttonMenuFactory
                            menuForNavigationButton:navigationManager
                                                        ->GetBackwardItems()]
          forButtonType:AppBarButtonTypeBack];
      [self.consumer
                setMenu:[buttonMenuFactory
                            menuForNavigationButton:navigationManager
                                                        ->GetForwardItems()]
          forButtonType:AppBarButtonTypeForward];
    }
  }

  [self.consumer setMenu:[buttonMenuFactory menuForNewTabButton]
           forButtonType:AppBarButtonTypeNewTab];
  [self.consumer setMenu:[buttonMenuFactory menuForTabGridButton]
           forButtonType:AppBarButtonTypeTabGrid];
}

// Updates for entering tab grid `page`.
- (void)updateForTabGridPage:(TabGridPage)page {
  _currentPage = page;
  switch (page) {
    case TabGridPageIncognitoTabs:
      self.currentWebStateList = _incognitoWebStateList;
      break;
    case TabGridPageRegularTabs:
      self.currentWebStateList = _regularWebStateList;
      break;
    case TabGridPageTabGroups:
      CHECK_NE(TabGridPageTabGroups, _tabGridState.originPage);
      [self updateForTabGridPage:_tabGridState.originPage];
      break;
  }
  [self updateButtonsForCurrentTabGridPage];
  [self updateAssistantButton];
}

// Updates the buttons in the tab grid.
- (void)updateButtonsForCurrentTabGridPage {
  if (![self isUIEnabled]) {
    return;
  }
  TabGridPage page = _currentPage == TabGridPageTabGroups
                         ? _tabGridState.originPage
                         : _currentPage;
  BOOL isIncognitoPage = page == TabGridPageIncognitoTabs;
  BOOL enableButtons =
      IsAddNewTabAllowedByPolicy(_prefService, isIncognitoPage);
  BOOL isIncognitoContentVisible =
      (!_tabGridState.tabGridVisible &&
       _incognitoState.incognitoContentVisible) ||
      (_tabGridState.tabGridVisible && isIncognitoPage);
  if (isIncognitoContentVisible) {
    enableButtons = enableButtons && !_incognitoState.authenticationRequired;
  }
  [self.consumer setButtonsEnabled:enableButtons];
  [self.consumer setIncognito:isIncognitoContentVisible];
}

// Returns YES if Gemini is eligible to be shown in the App Bar.
- (BOOL)isGeminiEligible {
  web::WebState* activeWebState =
      self.currentWebStateList ? self.currentWebStateList->GetActiveWebState()
                               : nullptr;
  return gemini::IsGeminiAvailable(gemini::EntryPoint::AppBar, _profile,
                                   activeWebState, _authenticationService,
                                   _prefService)
      .visible;
}

// Returns YES if AIM is eligible to be shown in the App Bar.
- (BOOL)isAimEligible {
  return _AIMEligibilityService && _AIMEligibilityService->IsAimEligible();
}

// Returns YES if the AIM eligibility check is pending.
- (BOOL)isAimCheckPending {
  if (!_AIMEligibilityService) {
    return NO;
  }
  if (!_AIMEligibilityService->IsAimLocallyEligible()) {
    return NO;
  }
  if (!_AIMEligibilityService->IsServerEligibilityEnabled()) {
    return NO;
  }
  if (net::NetworkChangeNotifier::IsOffline()) {
    return NO;
  }
  return _AIMEligibilityService->GetMostRecentResponseSource() ==
         AimEligibilityService::EligibilityResponseSource::kDefault;
}

// Returns YES if Lens is eligible to be shown in the App Bar.
- (BOOL)isLensEligible {
  if (_overrideLensAvailabilityForTesting) {
    return YES;
  }

  return IsLensOverlayEntrypointAvailable(LensOverlayEntrypoint::kAppBar,
                                          _prefService, _templateURLService,
                                          [self activeWebState]);
}

// Returns YES if the Lens entry point can be used, which requires an active
// tab on top of being eligible.
- (BOOL)isLensEnabled {
  if (_overrideLensAvailabilityForTesting) {
    return YES;
  }

  return IsLensOverlayEntrypointEnabled(LensOverlayEntrypoint::kAppBar,
                                        _prefService, _templateURLService,
                                        [self activeWebState]);
}

// Returns the active web state of the current web state list, or `nullptr` if
// there is none.
- (web::WebState*)activeWebState {
  if (!self.currentWebStateList) {
    return nullptr;
  }
  return self.currentWebStateList->GetActiveWebState();
}

// Returns the `WebNavigationBrowserAgent` for `currentWebStateList`, or
// `nullptr` if no web state list is active.
- (WebNavigationBrowserAgent*)currentNavigationBrowserAgent {
  if (!self.currentWebStateList) {
    return nullptr;
  }
  return self.currentWebStateList == _incognitoWebStateList
             ? _incognitoNavigationBrowserAgent
             : _regularNavigationBrowserAgent;
}

// Returns whether the account entry point can be used: the user is either
// signed in or allowed to sign in.
- (BOOL)isAccountEligible {
  if (!_authenticationService) {
    return NO;
  }
  return _authenticationService->HasPrimaryIdentity() ||
         _authenticationService->SigninEnabled();
}

// Returns whether the Lens overlay is currently visible.
- (BOOL)isLensOverlayVisible {
  if (!self.currentWebStateList) {
    return NO;
  }
  web::WebState* activeWebState = self.currentWebStateList->GetActiveWebState();

  if (!activeWebState) {
    return NO;
  }

  LensOverlayTabHelper* lensOverlayTabHelper =
      LensOverlayTabHelper::FromWebState(activeWebState);
  return lensOverlayTabHelper &&
         lensOverlayTabHelper->IsLensOverlayInvokedOnCurrentNavigationItem();
}

// Returns the avatar image for the primary identity, or nil if not signed in
// or if the avatar is not available.
- (UIImage*)avatarForPrimaryIdentity {
  id<SystemIdentity> identity = _authenticationService->GetPrimaryIdentity();
  ApplicationContext* context = GetApplicationContext();
  signin::AvatarProvider* avatarProvider =
      context ? context->GetIdentityAvatarProvider() : nullptr;
  if (avatarProvider && identity) {
    return avatarProvider->GetIdentityAvatar(identity,
                                             IdentityAvatarSize::TableViewIcon);
  }
  return nil;
}

// Applies the assistant button state to the consumer, configuring its
// enabled, highlighted, and avatar properties based on the state.
- (void)applyAssistantButtonState:(AppBarAssistantButtonState)state {
  BOOL highlighted = NO;
  BOOL enabled = YES;
  UIImage* avatar = nil;
  BOOL incognitoActive = [self isIncognitoActive];
  switch (state) {
    case AppBarAssistantButtonState::kAsk:
      highlighted =
          _geminiBrowserAgent && _geminiBrowserAgent->is_floaty_invoked();
      break;
    case AppBarAssistantButtonState::kAccount:
      if (_authenticationService && !_authenticationService->SigninEnabled()) {
        enabled = NO;
      }
      if (!incognitoActive) {
        avatar = [self avatarForPrimaryIdentity];
      }
      break;
    case AppBarAssistantButtonState::kAIM:
      if (_tabGridState.tabGridVisible) {
        enabled = NO;
      }
      break;
    case AppBarAssistantButtonState::kLens:
      if (_tabGridState.tabGridVisible || ![self isLensEnabled]) {
        enabled = NO;
      }
      break;
  }

  if ([self isLensOverlayVisible]) {
    enabled = NO;
  }

  BOOL signedIn = _authenticationService->HasPrimaryIdentity();
  if (state == AppBarAssistantButtonState::kAccount) {
    enabled = signedIn || _authenticationService->SigninEnabled();
  }

  if (incognitoActive && state != AppBarAssistantButtonState::kAsk) {
    enabled = NO;
  }
  [self.consumer setAssistantButtonState:state
                             highlighted:highlighted
                                 enabled:enabled
                                  avatar:avatar
                                signedIn:signedIn];
}

// Updates the assistant button state based on eligibility and applies it to the
// consumer, along with the menu letting the user choose the entry point.
- (void)updateAssistantButton {
  if (!self.consumer || ![self isUIEnabled]) {
    return;
  }
  AppBarAssistantButtonState state = [self currentAssistantButtonState];
  [self recordAssistantButtonStateOnLoad:state];
  [self applyAssistantButtonState:state];
  if (!IsAppBarDisableLongPressEnabled()) {
    [self.consumer setMenu:[self assistantButtonMenuForDisplayedState:state]
             forButtonType:AppBarButtonTypeAssistant];
  }
}

// Returns the state shown by the assistant button: the state chosen by the user
// if it is eligible, otherwise the default state. The choice isn't cleared when
// it isn't eligible, so that it is shown again once it becomes eligible.
- (AppBarAssistantButtonState)currentAssistantButtonState {
  std::optional<AppBarAssistantButtonState> chosenState =
      [self userChosenAssistantButtonState];
  if (IsAppBarAssistantCustomizationEnabled() && chosenState &&
      *chosenState != AppBarAssistantButtonState::kAsk &&
      [self isAssistantButtonStateEligible:*chosenState]) {
    return *chosenState;
  }
  return [self defaultAssistantButtonState];
}

// Returns the state shown by the assistant button without any user choice: the
// first eligible state of `kAssistantButtonStatesByPriority`.
- (AppBarAssistantButtonState)defaultAssistantButtonState {
  for (AppBarAssistantButtonState state : kAssistantButtonStatesByPriority) {
    if ([self isAssistantButtonStateEligible:state]) {
      return state;
    }
  }
  return AppBarAssistantButtonState::kAccount;
}

// Returns whether the entry point of `state` can be shown by the assistant
// button.
- (BOOL)isAssistantButtonStateEligible:(AppBarAssistantButtonState)state {
  switch (state) {
    case AppBarAssistantButtonState::kAsk:
      return [self isGeminiEligible];
    case AppBarAssistantButtonState::kAIM:
      return [self isAimEligible];
    case AppBarAssistantButtonState::kLens:
      return [self isLensEligible];
    case AppBarAssistantButtonState::kAccount:
      return [self isAccountEligible];
  }
}

// Returns the assistant button state stored as chosen by the user, which is
// `kDefault` if the user didn't choose any.
- (AppBarAssistantButtonPreferredState)preferredAssistantButtonState {
  if (!_prefService) {
    return AppBarAssistantButtonPreferredState::kDefault;
  }
  return PreferredStateFromPrefValue(
      _prefService->GetInteger(prefs::kAppBarAssistantButtonPreferredState));
}

// Returns the assistant button state chosen by the user, or `std::nullopt` if
// the user didn't choose any.
- (std::optional<AppBarAssistantButtonState>)userChosenAssistantButtonState {
  return AssistantButtonStateFromPreferredState(
      [self preferredAssistantButtonState]);
}

// Returns the menu letting the user choose the entry point shown by the
// assistant button, or `nil` if there is nothing to choose. Only the available
// entries are shown, and the one matching `displayedState`, the state shown by
// the assistant button, is checked, even if the user chose another one.
- (UIMenu*)assistantButtonMenuForDisplayedState:
    (AppBarAssistantButtonState)displayedState {
  if ([self isIncognitoActive] || !IsAppBarAssistantCustomizationEnabled() ||
      IsAppBarDisableLongPressEnabled()) {
    return nil;
  }
  // If Gemini is available, AI Mode is not shown in the menu. Otherwise, AI
  // Mode is shown when eligible so the menu entry matches what is displayed on
  // the button.
  BOOL showAskGemini = [self isGeminiEligible];
  BOOL showAIM = !showAskGemini && [self isAimEligible];
  BOOL showLens = [self isLensEligible];
  BOOL showAccount = [self isAccountEligible];
  NSUInteger entryCount = (showAskGemini ? 1 : 0) + (showAIM ? 1 : 0) +
                          (showLens ? 1 : 0) + (showAccount ? 1 : 0);
  if (entryCount < kMinimumAssistantButtonMenuEntryCount) {
    return nil;
  }
  return [_assistantButtonMenuFactory menuWithCheckedState:displayedState
                                             showAskGemini:showAskGemini
                                                   showAIM:showAIM
                                                  showLens:showLens
                                               showAccount:showAccount];
}

// Records the assistant button state and the user preference metrics on load.
- (void)recordAssistantButtonStateOnLoad:(AppBarAssistantButtonState)state {
  if (_initialAssistantButtonStateRecorded) {
    return;
  }
  // The policy check is only performed for signed-in users.
  BOOL geminiCheckPending = IsPageActionMenuEnabled() && _geminiService &&
                            _authenticationService &&
                            _authenticationService->HasPrimaryIdentity() &&
                            _geminiService->IsWorkspacePolicyCheckPending();
  if (geminiCheckPending) {
    return;
  }

  // If Gemini is chosen, AIM eligibility cannot change the result since Gemini
  // takes precedence. Otherwise, wait if AIM eligibility is still pending.
  if (state != AppBarAssistantButtonState::kAsk && [self isAimCheckPending]) {
    return;
  }

  _initialAssistantButtonStateRecorded = YES;
  UmaHistogramEnumeration(kAppBarAssistantButtonStateOnLoadHistogram, state);

  if (IsAppBarAssistantCustomizationEnabled()) {
    // Records the assistant button state chosen by the user and, if the user
    // chose one, the state that the assistant button would show without this
    // choice.
    AppBarAssistantButtonPreferredState preferredState =
        [self preferredAssistantButtonState];
    UmaHistogramEnumeration(kAppBarAssistantButtonPreferredStateOnLoadHistogram,
                            preferredState);
    if (preferredState != AppBarAssistantButtonPreferredState::kDefault) {
      UmaHistogramEnumeration(kAppBarAssistantButtonDefaultStateOnLoadHistogram,
                              [self defaultAssistantButtonState]);
    }
  }
}

// Records the user action of selecting `preferredState` in the assistant button
// menu. `base::UserMetricsAction` requires string literals, so that the action
// names can be extracted from the code.
- (void)recordAssistantButtonStateSelection:
    (AppBarAssistantButtonPreferredState)preferredState {
  switch (preferredState) {
    case AppBarAssistantButtonPreferredState::kAsk:
      base::RecordAction(base::UserMetricsAction(
          "MobileToolbarAssistantCustomizationAskGeminiSelected"));
      break;
    case AppBarAssistantButtonPreferredState::kLens:
      base::RecordAction(base::UserMetricsAction(
          "MobileToolbarAssistantCustomizationLensSelected"));
      break;
    case AppBarAssistantButtonPreferredState::kAccount:
      base::RecordAction(base::UserMetricsAction(
          "MobileToolbarAssistantCustomizationAccountSelected"));
      break;
    case AppBarAssistantButtonPreferredState::kDefault:
      // Resetting the choice isn't an entry of the assistant button menu.
      break;
  }
}

// Updates for `incognito` being visible.
- (void)updateForIncognitoVisible:(BOOL)incognitoVisible {
  _currentPage =
      incognitoVisible ? TabGridPageIncognitoTabs : TabGridPageRegularTabs;
  if (incognitoVisible) {
    self.currentWebStateList = _incognitoWebStateList;
  } else {
    self.currentWebStateList = _regularWebStateList;
  }
}

// Opens a new tab in the TabGrid in `incognito`.
- (void)openNewTabInTabGridInIncognito:(BOOL)incognito {
  CHECK(_tabGridState.tabGridVisible);

  // Ignore the tap if the current page is disabled for some reason, by policy
  // for instance. This is to avoid situations where the tap action from an
  // enabled page can make it to a disabled page by releasing the
  // button press after switching to the disabled page (b/273416844 is an
  // example).
  if (!IsAddNewTabAllowedByPolicy(_prefService, incognito)) {
    return;
  }

  if (_tabGridState.visibleTabGroup) {
    id<TabGroupsCommands> tabGroupsHandler =
        incognito ? self.incognitoTabGroupsCommands
                  : self.regularTabGroupsCommands;
    [tabGroupsHandler hideTabGroup];
  }

  [self.tabGridHandler prepareToExitTabGrid];
  base::RecordAction(base::UserMetricsAction("MobileTabNewTab"));
  // Shows the tab only if has been created.
  if ([self addNewTabIncognito:incognito]) {
    [self.tabGridHandler exitTabGrid];
    if (incognito) {
      base::RecordAction(
          base::UserMetricsAction("MobileTabGridCreateIncognitoTab"));
    } else {
      base::RecordAction(
          base::UserMetricsAction("MobileTabGridCreateRegularTab"));
    }
  } else {
    if (incognito) {
      base::RecordAction(
          base::UserMetricsAction("MobileTabGridFailedCreateIncognitoTab"));
    } else {
      base::RecordAction(
          base::UserMetricsAction("MobileTabGridFailedCreateRegularTab"));
    }
  }
}

// Adds a new tab in `incognito` and returns its success.
- (BOOL)addNewTabIncognito:(BOOL)incognito {
  WebStateList* webStateList =
      incognito ? _incognitoWebStateList : _regularWebStateList;
  int webStateListCount = webStateList->count();

  // There are some circumstances where a new tab insertion can be erroniously
  // triggered while another web state list mutation is happening. To ensure
  // those bugs don't become crashes, check that the web state list is OK to
  // mutate.
  if (webStateList->IsMutating()) {
    // Shouldn't have happened!
    NOTREACHED(base::NotFatalUntil::M154) << "Reentrant web state insertion!";
    return false;
  }

  CHECK(_URLLoader);

  UrlLoadParams params = UrlLoadParams::InNewTab(GURL(kChromeUINewTabURL));
  params.from_chrome = YES;
  params.in_incognito = incognito;
  params.append_to = OpenPosition::kLastTab;
  params.switch_mode_if_needed = true;
  _URLLoader->Load(params);

  return webStateListCount != webStateList->count();
}

// Triggers the creation of a New Tab Group with 'identifiers'.
- (void)createNewTabGroupWithTabs:(std::set<web::WebStateID>)identifiers {
  // While in the tab grid, the App Bar can only create new Tab Groups from the
  // Tab Groups page in the grid.
  CHECK(!_tabGridState.tabGridVisible ||
        _tabGridState.currentPage == TabGridPageTabGroups);
  CHECK(self.regularTabGroupsCommands);
  CHECK(self.incognitoTabGroupsCommands);

  // If the current tab is incognito and visible, then a new Tab Group being
  // created should be incognito. If the current tab is incognito, but not
  // visible (the Tab Grid is visible), then a Tab Group is being created from
  // the Tab Groups page so the new group should be non-incognito.
  BOOL isCurrentTabIncognitoAndVisible =
      self.currentWebStateList == _incognitoWebStateList &&
      !_tabGridState.tabGridVisible;

  id<TabGroupsCommands> tabGroupsHandler = isCurrentTabIncognitoAndVisible
                                               ? self.incognitoTabGroupsCommands
                                               : self.regularTabGroupsCommands;

  // Create a new Tab Group.
  base::RecordAction(base::UserMetricsAction("MobileTabGridCreateTabGroup"));
  if (identifiers.empty()) {
    // Create an empty Tab Group.
    [tabGroupsHandler showTabGroupCreationWithoutTabs];
  } else {
    // Create a Tab Group with 'identifiers'.
    [tabGroupsHandler showTabGroupCreationForTabs:identifiers];
  }
}

// Adds a new tab in `group` and returns its success.
- (BOOL)addNewTabInGroup:(const TabGroup*)group incognito:(BOOL)incognito {
  CHECK(group);
  WebStateList* webStateList =
      incognito ? _incognitoWebStateList : _regularWebStateList;
  int webStateListCount = webStateList->count();

  GURL URL(kChromeUINewTabURL);
  UrlLoadParams params = UrlLoadParams::InNewTab(URL);
  params.from_chrome = YES;
  params.in_incognito = incognito;
  params.load_in_group = true;
  params.tab_group = group->GetWeakPtr();
  _URLLoader->Load(params);

  [self updateConsumer];
  return webStateListCount != webStateList->count();
}

#pragma mark - IdentityManagerObserving

- (void)primaryAccountDidChange:
    (const signin::PrimaryAccountChangeEvent&)event {
  [self updateAssistantButton];
}

- (void)extendedAccountInfoDidUpdate:(const AccountInfo&)info {
  [self updateAssistantButton];
}

@end
