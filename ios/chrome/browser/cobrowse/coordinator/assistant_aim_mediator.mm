// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/cobrowse/coordinator/assistant_aim_mediator.h"

#import <algorithm>
#import <optional>
#import <string_view>

#import "base/check.h"
#import "base/functional/bind.h"
#import "base/logging.h"
#import "base/memory/raw_ptr.h"
#import "base/strings/string_number_conversions.h"
#import "base/strings/string_util.h"
#import "base/strings/sys_string_conversions.h"
#import "base/strings/utf_string_conversions.h"
#import "base/timer/timer.h"
#import "base/uuid.h"
#import "components/content_settings/core/browser/host_content_settings_map.h"
#import "components/contextual_tasks/public/contextual_task.h"
#import "components/contextual_tasks/public/contextual_tasks_service.h"
#import "components/contextual_tasks/public/features.h"
#import "components/google/core/common/google_util.h"
#import "components/search_engines/util.h"
#import "components/signin/public/base/consent_level.h"
#import "components/signin/public/identity_manager/account_info.h"
#import "components/signin/public/identity_manager/identity_manager.h"
#import "components/strings/grit/components_strings.h"
#import "ios/chrome/browser/assistant/coordinator/assistant_container_commands.h"
#import "ios/chrome/browser/assistant/ui/assistant_container_detent.h"
#import "ios/chrome/browser/cobrowse/debugger/aim_srp_message_logger.h"
#import "ios/chrome/browser/cobrowse/model/aim_cobrowse_java_script_feature.h"
#import "ios/chrome/browser/cobrowse/model/assistant_aim_tab_helper.h"
#import "ios/chrome/browser/cobrowse/model/cobrowse_browser_agent.h"
#import "ios/chrome/browser/cobrowse/model/cobrowse_context.h"
#import "ios/chrome/browser/cobrowse/shared/metrics/assistant_aim_metrics_constants.h"
#import "ios/chrome/browser/cobrowse/shared/metrics/assistant_aim_metrics_recorder.h"
#import "ios/chrome/browser/cobrowse/ui/assistant_aim_consumer.h"
#import "ios/chrome/browser/cobrowse/ui/assistant_aim_history_item.h"
#import "ios/chrome/browser/cobrowse/ui/assistant_aim_ui_constants.h"
#import "ios/chrome/browser/lens_overlay/model/lens_overlay_url_utils.h"
#import "ios/chrome/browser/net/model/network_change_observer_bridge.h"
#import "ios/chrome/browser/permissions/model/permissions_util.h"
#import "ios/chrome/browser/shared/public/features/features.h"
#import "ios/chrome/browser/shared/public/features/system_flags.h"
#import "ios/chrome/browser/signin/model/authentication_service.h"
#import "ios/chrome/browser/url_loading/model/url_loading_browser_agent.h"
#import "ios/chrome/browser/url_loading/model/url_loading_params.h"
#import "ios/chrome/browser/web/model/blocked_popup_tab_helper.h"
#import "ios/web/public/js_messaging/web_frame.h"
#import "ios/web/public/js_messaging/web_frames_manager_observer_bridge.h"
#import "ios/web/public/navigation/navigation_context.h"
#import "ios/web/public/navigation/navigation_manager.h"
#import "ios/web/public/navigation/referrer.h"
#import "ios/web/public/navigation/web_state_policy_decider_bridge.h"
#import "ios/web/public/permissions/permissions.h"
#import "ios/web/public/web_client.h"
#import "ios/web/public/web_state.h"
#import "ios/web/public/web_state_delegate.h"
#import "ios/web/public/web_state_delegate_bridge.h"
#import "ios/web/public/web_state_observer_bridge.h"
#import "net/base/apple/url_conversions.h"
#import "net/base/network_change_notifier.h"
#import "third_party/lens_server_proto/aim_communication.pb.h"
#import "ui/base/l10n/l10n_util.h"
#import "ui/base/page_transition_types.h"
#import "url/gurl.h"
#import "url/origin.h"

@interface AssistantAIMMediator () <CRWWebFramesManagerObserver,
                                    CRWWebStateDelegate,
                                    CRWWebStateObserver,
                                    CRWWebStatePolicyDecider,
                                    NetworkChangeObserving>
@end

@implementation AssistantAIMMediator {
  std::unique_ptr<web::WebState> _webState;
  std::unique_ptr<web::WebStatePolicyDeciderBridge> _policyDeciderBridge;
  std::unique_ptr<web::WebStateDelegateBridge> _webStateDelegateBridge;
  std::unique_ptr<web::WebStateObserverBridge> _webStateObserverBridge;
  // Bridge to observe network changes and reload the page on reconnect.
  std::unique_ptr<NetworkChangeObserverBridge> _networkChangeObserver;
  raw_ptr<web::WebStateDelegate> _browserWebStateDelegate;
  __weak id<AssistantAIMConsumer> _consumer;
  CobrowseContext* _context;
  id<AssistantContainerCommands> _containerHandler;
  raw_ptr<contextual_tasks::ContextualTasksService> _contextualTasksService;
  raw_ptr<UrlLoadingBrowserAgent> _urlLoader;
  raw_ptr<CobrowseBrowserAgent> _cobrowseBrowserAgent;
  // Bridge to observe WebFramesManager and detect when the main frame becomes
  // available.
  std::unique_ptr<web::WebFramesManagerObserverBridge>
      _webFramesManagerObserverBridge;
  // Periodic timer used to repeat sending the handshake ping until a response
  // is received.
  base::RepeatingTimer _handshakeTimer;
  // The capabilities of the AIM page, if the handshake has completed.
  std::optional<std::vector<lens::FeatureCapability>> _capabilities;
  // Logger for AIM SRP messages.
  AimSRPMessageLogger* _logger;
  // The authentication service.
  raw_ptr<AuthenticationService> _authenticationService;
  // The content settings map used for media permission decisions.
  raw_ptr<HostContentSettingsMap> _hostContentSettingsMap;
  // The identity manager.
  raw_ptr<signin::IdentityManager> _identityManager;
  // Whether dark mode is currently active.
  BOOL _isDarkMode;
  // Whether the last page load failed.
  BOOL _pageLoadFailed;
}

@synthesize consumer = _consumer;

- (instancetype)initWithWebState:(std::unique_ptr<web::WebState>)webState
         browserWebStateDelegate:(web::WebStateDelegate*)browserWebStateDelegate
            cobrowseBrowserAgent:(CobrowseBrowserAgent*)cobrowseBrowserAgent
                containerHandler:
                    (id<AssistantContainerCommands>)containerHandler
          contextualTasksService:
              (contextual_tasks::ContextualTasksService*)contextualTasksService
                       URLLoader:(UrlLoadingBrowserAgent*)URLLoader
           authenticationService:(AuthenticationService*)authenticationService
          hostContentSettingsMap:(HostContentSettingsMap*)hostContentSettingsMap
                 identityManager:(signin::IdentityManager*)identityManager {
  self = [super init];
  if (self) {
    DCHECK(webState);
    DCHECK(!webState->GetDelegate());
    _webState = std::move(webState);
    _browserWebStateDelegate = browserWebStateDelegate;
    _policyDeciderBridge = std::make_unique<web::WebStatePolicyDeciderBridge>(
        _webState.get(), self);
    _webState->SetUserAgentOverride(
        web::GetWebClient()->GetUserAgent(web::UserAgentType::MOBILE) + " " +
        contextual_tasks::GetContextualTasksUserAgentSuffix());
    _webStateObserverBridge =
        std::make_unique<web::WebStateObserverBridge>(self);
    _webState->AddObserver(_webStateObserverBridge.get());
    _webStateDelegateBridge =
        std::make_unique<web::WebStateDelegateBridge>(self);
    _webState->SetDelegate(_webStateDelegateBridge.get());
    _networkChangeObserver =
        std::make_unique<NetworkChangeObserverBridge>(self);
    _cobrowseBrowserAgent = cobrowseBrowserAgent;
    if (_cobrowseBrowserAgent) {
      _context = _cobrowseBrowserAgent->GetCobrowseContext();
    }
    _isDarkMode =
        (UITraitCollection.currentTraitCollection.userInterfaceStyle ==
         UIUserInterfaceStyleDark);
    _containerHandler = containerHandler;
    _contextualTasksService = contextualTasksService;
    _urlLoader = URLLoader;
    _authenticationService = authenticationService;
    CHECK(hostContentSettingsMap);
    CHECK(identityManager);
    _hostContentSettingsMap = hostContentSettingsMap;
    _identityManager = identityManager;

    _webFramesManagerObserverBridge =
        std::make_unique<web::WebFramesManagerObserverBridge>(self);
    AimCobrowseJavaScriptFeature::GetInstance()
        ->GetWebFramesManager(_webState.get())
        ->AddObserver(_webFramesManagerObserverBridge.get());

    __weak __typeof(self) weakSelf = self;
    AssistantAimTabHelper::FromWebState(_webState.get())
        ->SetMessageCallback(
            base::BindRepeating(^(const lens::AimToClientMessage& message) {
              [weakSelf handleWebMessage:message];
            }));

    if (experimental_flags::IsOmniboxDebuggingEnabled()) {
      _logger = [[AimSRPMessageLogger alloc] init];
    }
  }
  return self;
}

- (NSArray<AimSRPDebuggerEvent*>*)debugEvents {
  return _logger.events;
}

- (GURL)loadedURL {
  return _webState ? _webState->GetLastCommittedURL() : GURL();
}

- (void)loadDebugURL:(const GURL&)url {
  if (!experimental_flags::IsOmniboxDebuggingEnabled()) {
    return;
  }
  [self loadURL:url];
}

- (void)setConsumer:(id<AssistantAIMConsumer>)consumer {
  if (_consumer == consumer) {
    return;
  }
  _consumer = consumer;
  if (_consumer && _webState) {
    [_consumer setWebStateView:_webState->GetView()];
    [self loadAIMURL];
  }
}
- (void)updateContext {
  if (_cobrowseBrowserAgent) {
    CobrowseContext* newContext = _cobrowseBrowserAgent->GetCobrowseContext();
    if (newContext && ![_context isEqual:newContext]) {
      BOOL urlChanged = (!_context || newContext.url != _context.url);
      _context = newContext;
      if (urlChanged && _context.url.is_valid()) {
        [self loadAIMURL];
      }
    }
  }
}

- (void)disconnect {
  _networkChangeObserver.reset();
  _policyDeciderBridge.reset();
  _handshakeTimer.Stop();
  if (_webFramesManagerObserverBridge) {
    AimCobrowseJavaScriptFeature::GetInstance()
        ->GetWebFramesManager(_webState.get())
        ->RemoveObserver(_webFramesManagerObserverBridge.get());
    _webFramesManagerObserverBridge.reset();
  }
  if (_webState) {
    _webState->RemoveObserver(_webStateObserverBridge.get());
  }
  _webState.reset();
  _browserWebStateDelegate = nullptr;
  _urlLoader = nullptr;
  _context = nil;
  _cobrowseBrowserAgent = nullptr;
  _capabilities = std::nullopt;
  _logger = nil;
  _authenticationService = nullptr;
  _hostContentSettingsMap = nullptr;
  _identityManager = nullptr;
}

- (void)endSession {
  if (_cobrowseBrowserAgent) {
    _cobrowseBrowserAgent->SetSessionActive(false);
  }
}

#pragma mark - CRWWebStatePolicyDecider

- (void)shouldAllowRequest:(NSURLRequest*)request
               requestInfo:(web::WebStatePolicyDecider::RequestInfo)requestInfo
           decisionHandler:(PolicyDecisionHandler)decisionHandler {
  GURL URL = net::GURLWithNSURL(request.URL);

  // 1. Allow main-frame navigation to Google/AIM domains.
  if (IsAimOrZeroStateURL(URL)) {
    decisionHandler(web::WebStatePolicyDecider::PolicyDecision::Allow());
    return;
  }

  // 2. Allow Google redirection to authorized search or home page paths.
  if (lens::IsGoogleRedirection(URL, requestInfo)) {
    if (google_util::IsGoogleSearchUrl(URL) ||
        google_util::IsGoogleHomePageUrl(URL)) {
      decisionHandler(web::WebStatePolicyDecider::PolicyDecision::Allow());
      return;
    }
  }

  // 3. Block renderer-initiated third-party main-frame navigations and open in
  // the main browser instead.
  if (requestInfo.target_frame_is_main) {
    decisionHandler(web::WebStatePolicyDecider::PolicyDecision::Cancel());
    // Only replay valid HTTP or HTTPS URLs in the main browser.
    if (URL.is_valid() && URL.SchemeIsHTTPOrHTTPS()) {
      [self openURLInNewTab:URL userInitiated:requestInfo.is_user_initiated];
    }
  } else {
    decisionHandler(web::WebStatePolicyDecider::PolicyDecision::Allow());
  }
}

#pragma mark - CRWWebStateDelegate

- (web::WebState*)webState:(web::WebState*)webState
    createNewWebStateForURL:(const GURL&)URL
                  openerURL:(const GURL&)openerURL
            initiatedByUser:(BOOL)initiatedByUser {
  if (!URL.is_valid() || !URL.SchemeIsHTTPOrHTTPS()) {
    return nullptr;
  }

  // Check if requested web state is a popup and block it if necessary.
  if (!initiatedByUser) {
    BlockedPopupTabHelper* helper =
        webState ? BlockedPopupTabHelper::FromWebState(webState) : nullptr;
    if (!helper || helper->ShouldBlockPopup(openerURL)) {
      // The standalone Co-browse WebState does not present infobar overlays, so
      // drop blocked popups directly without invoking `HandlePopup()`.
      return nullptr;
    }
  }

  [self openURLInNewTab:URL userInitiated:initiatedByUser];

  return nullptr;
}

- (void)loadIfNecessary {
  if (_webState && _webState->GetNavigationManager()) {
    _webState->GetNavigationManager()->LoadIfNecessary();
  }
}

- (void)webState:(web::WebState*)webState
    handlePermissions:(NSArray<NSNumber*>*)permissions
            forOrigin:(const url::Origin&)origin
      decisionHandler:(web::WebStatePermissionDecisionHandler)decisionHandler {
  CHECK(decisionHandler);
  if (!_webState || webState != _webState.get()) {
    decisionHandler(web::PermissionDecisionDeny);
    return;
  }

  // Supervised users can be denied access to the camera or the microphone by
  // their parent, in which case no prompt is shown, as for tabs.
  if (IsMicOrCameraAccessSubjectToParentalControls(
          _identityManager, _hostContentSettingsMap, permissions)) {
    decisionHandler(web::PermissionDecisionDeny);
    return;
  }

  // Deny requests that don't come from the committed document, e.g. while an
  // initial navigation hasn't committed yet.
  const GURL committedURL = webState->GetLastCommittedURL();
  if (!url::Origin::Create(committedURL).IsSameOriginWith(origin)) {
    decisionHandler(web::PermissionDecisionDeny);
    return;
  }

  if (IsDomainLevelSitePermissionsEnabled()) {
    std::optional<web::PermissionDecision> decision =
        DetermineDomainLevelDecision(_hostContentSettingsMap, committedURL,
                                     permissions);
    if (decision) {
      decisionHandler(*decision);
      return;
    }
  }

  // Other requests keep using the default prompt instead of being forwarded to
  // `_browserWebStateDelegate`: its permissions dialog is presented by the
  // browser's overlay presenter, which only presents the dialogs of the active
  // `WebState` of the `WebStateList`, and this `WebState` is not in it.
  decisionHandler(web::PermissionDecisionShowDefaultPrompt);
}

- (void)webState:(web::WebState*)webState
    didRequestProxyAuthForProtectionSpace:(NSURLProtectionSpace*)protectionSpace
                       proposedCredential:(NSURLCredential*)proposedCredential
                          failureResponse:(NSURLResponse*)failureResponse
                        completionHandler:(void (^)(NSString* username,
                                                    NSString* password,
                                                    NSError* error))handler
    API_AVAILABLE(ios(18.1)) {
  if (!handler) {
    return;
  }
  if (!_browserWebStateDelegate) {
    handler(nil, nil, nil);
    return;
  }
  _browserWebStateDelegate->OnProxyAuthChallenge(
      webState, protectionSpace, proposedCredential, failureResponse,
      base::BindOnce(handler));
}

- (void)closeWebState:(web::WebState*)webState {
  // Delegates closing so the coordinator disconnects and dismisses the sheet,
  // even when inactive. May synchronously release `self` and `webState`.
  [self.delegate
           assistantAIMMediator:self
      didRequestCloseWithReason:AssistantAimDismissalReason::kWebStateClosed];
}

#pragma mark - Private helpers

// Opens `URL` in a new regular tab as a renderer-initiated link navigation
// with an empty referrer so the AIM query URL is not leaked, records the link
// click when `userInitiated` is YES, and minimizes or closes the assistant.
- (void)openURLInNewTab:(const GURL&)URL userInitiated:(BOOL)userInitiated {
  if (!_urlLoader) {
    return;
  }
  if (userInitiated) {
    [self.metricsRecorder recordLinkClicked];
  }
  // Capture `URLLoader` and build `params` locally before terminating or
  // minimizing so ephemeral dismissal is attributed to `kSheetLinkClick` rather
  // than a tab change; ephemeral termination synchronously stops the
  // coordinator and calls `-disconnect`, which clears `_urlLoader` and resets
  // `_webState`.
  UrlLoadingBrowserAgent* URLLoader = _urlLoader;
  // Cobrowse is not supported in incognito, so new tabs are always opened in
  // regular mode.
  UrlLoadParams params = UrlLoadParams::InNewTab(URL);
  params.web_params.is_renderer_initiated = true;
  params.web_params.transition_type = ui::PAGE_TRANSITION_LINK;
  params.web_params.referrer = web::Referrer();
  params.user_initiated = userInitiated;
  if (IsEphemeralBottomSheetEnabled()) {
    if (_cobrowseBrowserAgent) {
      _cobrowseBrowserAgent->TerminateSession(
          AssistantAimDismissalReason::kSheetLinkClick);
    }
  } else {
    [_containerHandler
        animateAssistantContainerToDetent:AssistantContainerDetent::kMinimized
                                 duration:kSheetDetentAnimationDuration
                                    curve:UIViewAnimationCurveEaseInOut];
  }
  URLLoader->Load(params);
}

// Loads the URL defined in the cobrowse context.
- (void)loadAIMURL {
  if (!_context || !_context.url.is_valid()) {
    return;
  }
  GURL baseContextURL = _context.url;
  GURL urlWithTheme = net::AppendOrReplaceQueryParameter(
      baseContextURL, "cs", _isDarkMode ? "1" : "0");
  web::NavigationManager::WebLoadParams params(urlWithTheme);
  // Clear the failure flag synchronously, as WebKit calls
  // `webState:didStartNavigation:` asynchronously. Otherwise, a network
  // reconnection in between would trigger a redundant reload.
  _pageLoadFailed = NO;
  _webState->GetNavigationManager()->LoadURLWithParams(params);
}

// Fetches history items.
- (void)fetchHistoryItemsWithCompletion:
    (void (^)(const std::vector<AssistantAIMHistoryItem>&))completion {
  if (!_contextualTasksService) {
    if (completion) {
      completion({});
    }
    return;
  }

  _contextualTasksService->GetTasks(base::BindOnce(^(
      std::vector<contextual_tasks::ContextualTask> tasks) {
    std::sort(tasks.begin(), tasks.end(), [](const auto& a, const auto& b) {
      auto thread_a = a.GetThread();
      auto thread_b = b.GetThread();
      base::Time time_a = thread_a ? thread_a->last_turn_time : base::Time();
      base::Time time_b = thread_b ? thread_b->last_turn_time : base::Time();
      return time_a > time_b;
    });
    std::vector<AssistantAIMHistoryItem> items;
    for (const auto& task : tasks) {
      AssistantAIMHistoryItem item;
      item.task_id = task.GetTaskId().AsLowercaseString();
      item.title = task.GetTitle();
      items.push_back(item);
    }
    if (completion) {
      completion(items);
    }
  }));
}

// Loads a history thread with the given task ID.
- (void)loadHistoryThreadWithTaskId:(NSString*)taskId {
  if (!_contextualTasksService) {
    return;
  }

  base::Uuid uuid = base::Uuid::ParseLowercase(base::SysNSStringToUTF8(taskId));
  if (!uuid.is_valid()) {
    return;
  }
  NSString* localeIdentifier = [NSLocale currentLocale].localeIdentifier;
  std::string locale = base::SysNSStringToUTF8(localeIdentifier);
  base::ReplaceChars(locale, "_", "-", &locale);

  __weak AssistantAIMMediator* weakSelf = self;

  _contextualTasksService->GetThreadUrlFromTaskId(
      uuid, locale,
      omnibox::ChromeAimEntryPoint::IOS_CHROME_OMNIBOX_SEARCH_ENTRY_POINT,
      base::BindOnce(^(GURL url) {
        if (url.is_valid()) {
          [weakSelf didGetSelectedThreadURL:url];
        }
      }));
}

// Updates and loads the context URL.
- (void)didGetSelectedThreadURL:(GURL)url {
  _context = [[CobrowseContext alloc] initWithURL:url];
  if (_cobrowseBrowserAgent) {
    _cobrowseBrowserAgent->SetCobrowseContext(_context);
  }
  [self loadAIMURL];
}

#pragma mark - ComposeboxURLLoader

// Sends the query message to the page via the JavaScriptFeature.
- (void)prepareLoadWithClientToAimMessage:
    (const lens::ClientToAimMessage&)message {
  if (!_webState || !message.has_submit_query()) {
    return;
  }

  if (experimental_flags::IsOmniboxDebuggingEnabled()) {
    [_logger logClientToAimMessage:message];
  }

  [self.consumer displayThread];

  // Execute the script in the page via the JavaScriptFeature.
  AimCobrowseJavaScriptFeature::GetInstance()->SendNativeToWeb(_webState.get(),
                                                               message);

  [self.delegate assistantAIMMediatorDidLoadQuery:self];
}

- (void)loadURLParams:(const UrlLoadParams&)URLLoadParams {
  // NO-OP
}

#pragma mark - AssistantAIMMutator

- (void)didTapHistory {
  // History is bound to the account, so there is nothing to fetch when the
  // user is signed out.
  if (!_authenticationService ||
      !_authenticationService->HasPrimaryIdentity()) {
    [self.consumer displayHistoryWithItems:{} signedIn:NO];
    return;
  }

  __weak AssistantAIMMediator* weakSelf = self;
  [self fetchHistoryItemsWithCompletion:^(
            const std::vector<AssistantAIMHistoryItem>& items) {
    [weakSelf.consumer displayHistoryWithItems:items signedIn:YES];
  }];
}

- (void)didSelectHistoryTaskWithId:(NSString*)taskId {
  [self loadHistoryThreadWithTaskId:taskId];
}

- (void)didTapStartNewThread {
  _context = [CobrowseContext defaultContext];
  if (_cobrowseBrowserAgent) {
    _cobrowseBrowserAgent->SetCobrowseContext(_context);
  }

  NSString* greeting = l10n_util::GetNSString(
      IDS_AI_MODE_FRIENDLY_ZERO_STATE_TITLE_WITHOUT_NAME);

  if (_identityManager) {
    const AccountInfo accountInfo = _identityManager->FindExtendedAccountInfo(
        _identityManager->GetPrimaryAccountInfo(signin::ConsentLevel::kSignin));
    if (std::optional<std::string_view> givenName =
            accountInfo.GetGivenName()) {
      std::u16string userName = base::UTF8ToUTF16(*givenName);
      std::u16string message = l10n_util::GetStringFUTF16(
          IDS_AI_MODE_FRIENDLY_ZERO_STATE_TITLE, {userName});
      greeting = base::SysUTF16ToNSString(message);
    }
  }

  [self.consumer setGreetingMessage:greeting];
  [self loadAIMURL];
  [self.delegate assistantAIMMediatorDidStartNewThread:self];
}

- (void)didTapOnMinimizedHeader {
  [_containerHandler
      animateAssistantContainerToDetent:AssistantContainerDetent::kLarge
                               duration:kSheetDetentAnimationDuration
                                  curve:UIViewAnimationCurveEaseInOut];

  [_delegate assistantAIMMediatorDidFocusFromMinimized:self];
}

- (void)updateDarkModeState:(BOOL)isDarkMode {
  if (_isDarkMode == isDarkMode) {
    return;
  }
  _isDarkMode = isDarkMode;
  [self loadAIMURL];
}

#pragma mark - CRWWebFramesManagerObserver

- (void)webFramesManager:(web::WebFramesManager*)webFramesManager
    frameBecameAvailable:(web::WebFrame*)webFrame {
  if (webFrame->IsMainFrame()) {
    // Stop the handshake timer if the user navigated away from an AIM page.
    const GURL URL = _webState->GetLastCommittedURL();
    if (!IsAimOrZeroStateURL(URL)) {
      _handshakeTimer.Stop();
      _capabilities = std::nullopt;
      return;
    }
    // Initiate the web-to-native handshake if it has not been established yet.
    AssistantAimTabHelper* tabHelper =
        AssistantAimTabHelper::FromWebState(_webState.get());
    if (tabHelper && !tabHelper->IsHandshakeReceived()) {
      _capabilities = std::nullopt;
      if (!_handshakeTimer.IsRunning()) {
        __weak __typeof(self) weakSelf = self;
        _handshakeTimer.Start(FROM_HERE, base::Seconds(1),
                              base::BindRepeating(^{
                                [weakSelf sendHandshakePing];
                              }));
        [self sendHandshakePing];  // Send immediately
      }
    }
  }
}

#pragma mark - Private

- (void)loadURL:(const GURL&)url {
  if (!_webState) {
    return;
  }
  web::NavigationManager::WebLoadParams params(url);
  _webState->GetNavigationManager()->LoadURLWithParams(params);
}

- (void)sendHandshakePing {
  if (!_webState) {
    _handshakeTimer.Stop();
    return;
  }

  // Do not send a handshake ping if the user is no longer on an AIM page.
  const GURL URL = _webState->GetLastCommittedURL();
  if (!IsAimOrZeroStateURL(URL)) {
    _handshakeTimer.Stop();
    return;
  }

  lens::ClientToAimMessage handshake_ping;
  handshake_ping.mutable_handshake_ping()->add_capabilities(
      lens::FeatureCapability::DEFAULT);

  if (experimental_flags::IsOmniboxDebuggingEnabled()) {
    [_logger logClientToAimMessage:handshake_ping];
  }

  AimCobrowseJavaScriptFeature::GetInstance()->SendNativeToWeb(_webState.get(),
                                                               handshake_ping);
}

- (void)handleWebMessage:(const lens::AimToClientMessage&)message {
  if (experimental_flags::IsOmniboxDebuggingEnabled()) {
    [_logger logAimToClientMessage:message];
  }

  if (message.has_handshake_response()) {
    _handshakeTimer.Stop();
    // Store the server capabilities.
    std::vector<lens::FeatureCapability> feature_capabilities;
    for (int capability : message.handshake_response().capabilities()) {
      feature_capabilities.push_back(
          static_cast<lens::FeatureCapability>(capability));
    }
    _capabilities = std::move(feature_capabilities);

    if (VLOG_IS_ON(1)) {
      std::vector<std::string> capability_names;
      for (lens::FeatureCapability capability : *_capabilities) {
        capability_names.push_back(
            std::string(lens::FeatureCapability_Name(capability)));
      }
      VLOG(1) << "AimCobrowse: Received HandshakeResponse with capabilities: ["
              << base::JoinString(capability_names, ", ") << "]";
    }
  } else if (message.has_hide_input()) {
    VLOG(1) << "AimCobrowse: Received HideInput";
  } else if (message.has_restore_input()) {
    VLOG(1) << "AimCobrowse: Received RestoreInput";
  } else if (message.has_enter_basic_mode()) {
    VLOG(1) << "AimCobrowse: Received EnterBasicMode";
    [_consumer setInputPlateForceHidden:YES];
  } else if (message.has_exit_basic_mode()) {
    VLOG(1) << "AimCobrowse: Received ExitBasicMode";
    [_consumer setInputPlateForceHidden:NO];
  } else if (message.has_update_thread_context_library()) {
    VLOG(1) << "AimCobrowse: Received UpdateThreadContextLibrary";
  } else if (message.has_notify_zero_state_rendered()) {
    VLOG(1) << "AimCobrowse: Received NotifyZeroStateRendered";
  } else if (message.has_set_chrome_desktop_input_plate_configuration()) {
    VLOG(1) << "AimCobrowse: Received SetChromeDesktopInputPlateConfiguration";
  } else if (message.has_inject_input()) {
    VLOG(1) << "AimCobrowse: Received InjectInput";
  } else if (message.has_remove_injected_input()) {
    VLOG(1) << "AimCobrowse: Received RemoveInjectedInput";
  } else if (message.has_unlock_input()) {
    VLOG(1) << "AimCobrowse: Received UnlockInput";
  } else if (message.has_lock_input()) {
    VLOG(1) << "AimCobrowse: Received LockInput";
  } else if (message.has_open_link_in_side_panel_mode()) {
    VLOG(1) << "AimCobrowse: Received OpenLinkInSidePanelMode";
    // Some anchor links arrive as client messages and require an explicit
    // action to open.
    GURL target_url(message.open_link_in_side_panel_mode().url());
    // Only accept valid URLs that are HTTP or HTTPS.
    if (target_url.is_valid() && target_url.SchemeIsHTTPOrHTTPS()) {
      [self loadURL:target_url];
    }
  }
}

- (BOOL)supportsCapability:(lens::FeatureCapability)capability {
  if (!_capabilities.has_value()) {
    return NO;
  }
  return std::find(_capabilities->begin(), _capabilities->end(), capability) !=
         _capabilities->end();
}

- (const std::optional<std::vector<lens::FeatureCapability>>&)capabilities {
  return _capabilities;
}

#pragma mark - NetworkChangeObserving

// Reloads the page if the network reconnected after a failed page load.
- (void)onNetworkChanged:(net::NetworkChangeNotifier::ConnectionType)type {
  if (type == net::NetworkChangeNotifier::ConnectionType::CONNECTION_NONE ||
      !_pageLoadFailed || !_webState) {
    return;
  }
  _pageLoadFailed = NO;
  [self loadAIMURL];
}

#pragma mark - CRWWebStateObserver

- (void)webState:(web::WebState*)webState
    didStartNavigation:(web::NavigationContext*)navigationContext {
  // Reset `_pageLoadFailed` when a new non-error document navigation starts so
  // that a network reconnection while this navigation is in-flight does not
  // trigger a redundant reload.
  if (!navigationContext->IsSameDocument() && !navigationContext->GetError()) {
    _pageLoadFailed = NO;
  }
}

- (void)webState:(web::WebState*)webState
    didFinishNavigation:(web::NavigationContext*)navigationContext {
  GURL url = webState->GetVisibleURL();
  CobrowseContext* context = [[CobrowseContext alloc] initWithURL:url];

  if (IsAimOrZeroStateURL(url)) {
    _context = context;
    if (_cobrowseBrowserAgent) {
      _cobrowseBrowserAgent->SetCobrowseContext(_context);
    }
  }

  if (context.searchQuery) {
    [_consumer setHeaderTitle:context.searchQuery];
  } else {
    [_consumer setHeaderTitle:@""];
  }
}

- (void)webState:(web::WebState*)webState didLoadPageWithSuccess:(BOOL)success {
  _pageLoadFailed = !success;
}

- (void)webStateDestroyed:(web::WebState*)webState {
  if (_webState) {
    _webState->RemoveObserver(_webStateObserverBridge.get());
    _webState.reset();
  }
  _webStateObserverBridge.reset();
  _networkChangeObserver.reset();
}

@end
