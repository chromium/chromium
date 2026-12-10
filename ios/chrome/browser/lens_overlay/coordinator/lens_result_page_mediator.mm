// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/lens_overlay/coordinator/lens_result_page_mediator.h"

#import <memory>
#import <string>
#import <string_view>

#import "base/functional/bind.h"
#import "base/memory/raw_ptr.h"
#import "base/strings/string_util.h"
#import "base/strings/sys_string_conversions.h"
#import "components/lens/lens_url_utils.h"
#import "ios/chrome/browser/context_menu/ui_bundled/context_menu_configuration_provider.h"
#import "ios/chrome/browser/lens_overlay/coordinator/lens_overlay_tab_change_audience.h"
#import "ios/chrome/browser/lens_overlay/coordinator/lens_result_page_mediator_delegate.h"
#import "ios/chrome/browser/lens_overlay/model/lens_overlay_url_utils.h"
#import "ios/chrome/browser/lens_overlay/public/lens_overlay_availability.h"
#import "ios/chrome/browser/lens_overlay/ui/lens_overlay_error_handler.h"
#import "ios/chrome/browser/lens_overlay/ui/lens_result_page_consumer.h"
#import "ios/chrome/browser/shared/model/profile/profile_ios.h"
#import "ios/chrome/browser/shared/model/web_state_list/web_state_list.h"
#import "ios/chrome/browser/shared/public/commands/open_new_tab_command.h"
#import "ios/chrome/browser/shared/public/commands/scene_commands.h"
#import "ios/chrome/browser/shared/public/commands/snackbar_commands.h"
#import "ios/chrome/browser/shared/public/features/features.h"
#import "ios/chrome/browser/shared/public/snackbar/snackbar_message.h"
#import "ios/chrome/browser/shared/public/snackbar/snackbar_message_action.h"
#import "ios/chrome/browser/tabs/model/tab_helper_util.h"
#import "ios/chrome/browser/web/model/blocked_popup_tab_helper.h"
#import "ios/chrome/browser/web/model/web_navigation_util.h"
#import "ios/chrome/grit/ios_strings.h"
#import "ios/web/public/navigation/navigation_context.h"
#import "ios/web/public/navigation/navigation_manager.h"
#import "ios/web/public/navigation/web_state_policy_decider.h"
#import "ios/web/public/navigation/web_state_policy_decider_bridge.h"
#import "ios/web/public/ui/context_menu_params.h"
#import "ios/web/public/ui/crw_web_view_proxy.h"
#import "ios/web/public/ui/crw_web_view_scroll_view_proxy.h"
#import "ios/web/public/web_state.h"
#import "ios/web/public/web_state_delegate.h"
#import "ios/web/public/web_state_delegate_bridge.h"
#import "ios/web/public/web_state_observer_bridge.h"
#import "net/base/apple/url_conversions.h"
#import "net/base/url_util.h"
#import "ui/base/l10n/l10n_util_mac.h"
#import "ui/base/mojom/window_open_disposition.mojom-shared.h"
#import "url/gurl.h"

namespace {

// Value of the Lens surface query parameter for the Lens overlay.
constexpr std::string_view kLensOverlaySurfaceValue = "4";

BOOL URLIsFlights(const GURL& URL) {
  std::string_view path = URL.path();
  BOOL pathIsFlights = path.rfind("/travel/flights", 0) == 0;

  return lens::IsGoogleHostURL(URL) && pathIsFlights;
}

BOOL URLIsFinance(const GURL& URL) {
  std::string_view path = URL.path();
  BOOL pathIsFinance = path.rfind("/finance", 0) == 0;

  return lens::IsGoogleHostURL(URL) && pathIsFinance;
}

BOOL URLIsShopping(const GURL& URL) {
  std::string_view query = URL.query();
  BOOL queryMatchesShoppingParam = query.find("udm=28") != std::string::npos;

  return lens::IsGoogleHostURL(URL) && queryMatchesShoppingParam;
}

BOOL URLHasLensRequestQueryParam(const GURL& URL) {
  std::string request_id;
  return net::GetValueForKeyInQuery(URL, lens::kLensRequestQueryParameter,
                                    &request_id);
}

/// Whether `url` has the Lens surface query parameter of the Lens overlay.
bool HasLensOverlaySurfaceQueryParam(const GURL& url) {
  std::string lens_surface;
  return net::GetValueForKeyInQuery(url, lens::kLensSurfaceQueryParameter,
                                    &lens_surface) &&
         lens_surface == kLensOverlaySurfaceValue;
}

/// Whether the Lens HTTP headers can be attached to a request to `url`. They
/// are only meant for Google, over a secure connection.
bool CanAttachLensHeadersToURL(const GURL& url) {
  return url.SchemeIsCryptographic() && lens::IsGoogleHostURL(url);
}

/// Currently some websites don't render properly in the bottom sheet. Filter
/// them out explicitly.
GURL URLByRemovingLensSurfaceParamIfNecessary(const GURL& URL) {
  // If not a finance or flights URL, do nothing
  if (URLIsFinance(URL) || URLIsFlights(URL) || URLIsShopping(URL) ||
      (lens::IsLensAIMSRP(URL) &&
       !base::FeatureList::IsEnabled(kLensLoadAIMInLensResultPage))) {
    return net::AppendOrReplaceQueryParameter(URL, "lns_surface", std::nullopt);
  }

  return GURL(URL);
}

/// Returns whether the navigation is allowed inside of the result page, and the
/// rewritten URL when applicable. For example, for some websites we temporarily
/// want to open them in a new tab, and override one of the URL params, while a
/// server-side fix is pending.
std::pair<BOOL, std::optional<GURL>> IsValidURLToOpenInResultsPage(
    const GURL& originalURL) {
  GURL URL = URLByRemovingLensSurfaceParamIfNecessary(originalURL);
  if (!lens::IsGoogleHostURL(URL)) {
    return std::pair(NO, std::nullopt);
  }

  if (URLHasLensRequestQueryParam(URL)) {
    return std::pair(YES, URL);
  }

  return std::pair(HasLensOverlaySurfaceQueryParam(URL), URL);
}

/// Detect special URL that requests the bottom sheet resize.
BOOL IsMinimizeBottomSheetURL(const GURL& URL) {
  if (!URL.SchemeIs("ae-action")) {
    return NO;
  }
  std::string_view host = URL.host();
  return base::EqualsCaseInsensitiveASCII(host, "resultpanel-header-show");
}

/// Detect special URL that requests the bottom sheet resize.
BOOL IsMaximizeBottomSheetURL(const GURL& URL) {
  if (!URL.SchemeIs("ae-action")) {
    return NO;
  }
  std::string_view host = URL.host();
  return base::EqualsCaseInsensitiveASCII(host, "resultpanel-header-hide");
}

// Detect if the AIM overlay is displayed based on the fragment.
BOOL IsAIMOverlayShownUrl(const GURL& URL) {
  if (!(lens::IsGoogleHostURL(URL) && URLHasLensRequestQueryParam(URL))) {
    return NO;
  }

  return URL.ref().find("aimos=1") != std::string::npos;
}

// Maps `value` of the closed interval [`in_min`, `in_max`] to
// [`out_min`, `out_max`].
float IntervalMap(float value,
                  float in_min,
                  float in_max,
                  float out_min,
                  float out_max) {
  CHECK_GE(value, in_min);
  CHECK_LE(value, in_max);
  return out_min + (value - in_min) * (out_max - out_min) / (in_max - in_min);
}

// Value of the progress bar when lens request is delayed because of low
// network.
const CGFloat kProgressBarLensRequestPendingNetwork = 0.5f;

// Value of the progress bar when lens request starts.
const CGFloat kProgressBarLensRequestStarted = 0.15f;

// Value of the progress bar when a response is received.
const CGFloat kProgressBarLensResponseReceived = 0.40f;

// Value of an empty progress bar.
const CGFloat kProgressBarEmpty = 0.0f;

// Value of a full progress bar.
const CGFloat kProgressBarFull = 1.0f;

// Query parameter for dark mode.
inline constexpr char kDarkModeParameterKey[] = "cs";
inline constexpr char kDarkModeParameterLightValue[] = "0";
inline constexpr char kDarkModeParameterDarkValue[] = "1";

}  // namespace

@interface LensResultPageMediator () <CRWWebStateDelegate,
                                      CRWWebStateObserver,
                                      CRWWebStatePolicyDecider,
                                      UIGestureRecognizerDelegate>
@end

@implementation LensResultPageMediator {
  /// WebState for lens results.
  std::unique_ptr<web::WebState> _webState;
  /// WebState delegate from the browser.
  raw_ptr<web::WebStateDelegate> _browserWebStateDelegate;
  /// Web state policy decider.
  std::unique_ptr<web::WebStatePolicyDeciderBridge> _policyDeciderBridge;
  /// Whether the browser is off the record.
  BOOL _isIncognito;
  /// Web state delegate.
  std::unique_ptr<web::WebStateDelegateBridge> _webStateDelegateBridge;
  /// Bridges C++ WebStateObserver methods to this mediator.
  std::unique_ptr<web::WebStateObserverBridge> _webStateObserverBridge;
  /// Whether the inflight request was initiated by Lens.
  BOOL _isInflightRequestLensInitiated;
  /// WebStateList of the presenting browser.
  base::WeakPtr<WebStateList> _webStateList;
  /// Whether the interface is in dark mode.
  BOOL _isDarkMode;
  /// The last committed progress to the loading bar.
  float _lastCommittedProgress;
  /// Most recent loaded HTTP headers.
  NSDictionary<NSString*, NSString*>* _latestHttpHeaders;
  /// Whether the AIM overlay is currently displayed.
  BOOL _isAIMOverlayShown;
}

- (instancetype)
     initWithWebStateParams:(const web::WebState::CreateParams&)params
    browserWebStateDelegate:(web::WebStateDelegate*)browserWebStateDelegate
               webStateList:(WebStateList*)webStateList
                isIncognito:(BOOL)isIncognito {
  self = [super init];
  if (self) {
    _browserWebStateDelegate = browserWebStateDelegate;
    _webStateDelegateBridge =
        std::make_unique<web::WebStateDelegateBridge>(self);
    _webStateObserverBridge =
        std::make_unique<web::WebStateObserverBridge>(self);
    [self attachWebState:web::WebState::Create(params)];
    _isIncognito = isIncognito;
    if (webStateList) {
      _webStateList = webStateList->AsWeakPtr();
    }
  }
  return self;
}

- (void)setConsumer:(id<LensResultPageConsumer>)consumer {
  _consumer = consumer;
  CHECK(_webState);
  _webState->SetWebUsageEnabled(true);
  // Mark hidden until the first page has finished loading, preventing a
  // momentary display of the web view's white background.
  [_consumer setWebViewHidden:YES];
  [_consumer setWebView:_webState->GetView()];
}

- (void)setDelegate:(id<LensResultPageMediatorDelegate>)delegate {
  _delegate = delegate;
  if (_webState) {
    [self.delegate lensResultPageDidChangeActiveWebState:_webState.get()];
  }
}

- (void)disconnect {
  if (_webState) {
    [self detachWebState];
  }
  _webStateObserverBridge.reset();
  _webStateDelegateBridge.reset();
  _browserWebStateDelegate = nullptr;
}

#pragma mark - LensResultPageMutator

- (void)setIsDarkMode:(BOOL)isDarkMode {
  BOOL darkModeChanged = _isDarkMode != isDarkMode;

  _isDarkMode = isDarkMode;

  if (!_webState) {
    return;
  }

  GURL latestLoadedURL = _webState->GetLastCommittedURL();
  BOOL latestURLValid = latestLoadedURL.is_valid();
  if (darkModeChanged && latestURLValid) {
    // The web view is hidden until the page fully loads to prevent a brief
    // flash of mixed dark and light UI elements.
    [_consumer setWebViewHidden:YES];
    [self loadResultsURL:latestLoadedURL httpHeaders:_latestHttpHeaders];
  }
}

#pragma mark - LensOverlayResultConsumer

- (void)loadResultsURL:(GURL)URL
           httpHeaders:(NSDictionary<NSString*, NSString*>*)httpHeaders {
  CHECK(_webState);

  // Add light/dark mode query parameter.
  URL = net::AppendOrReplaceQueryParameter(
      URL, kDarkModeParameterKey,
      _isDarkMode ? kDarkModeParameterDarkValue : kDarkModeParameterLightValue);

  _isInflightRequestLensInitiated = YES;
  [_consumer setLoadingProgress:kProgressBarLensResponseReceived];

  web::NavigationManager::WebLoadParams webParams =
      web::NavigationManager::WebLoadParams(URL);

  // Keep track of the latest non-nil headers.
  if (httpHeaders) {
    _latestHttpHeaders = [httpHeaders copy];
  }
  NSMutableDictionary<NSString*, NSString*>* headers =
      [web_navigation_util::VariationHeadersForURL(URL, _isIncognito)
          mutableCopy];
  if (_latestHttpHeaders && CanAttachLensHeadersToURL(URL)) {
    // Add latest HTTP headers last, because they have precedence.
    [headers addEntriesFromDictionary:_latestHttpHeaders];
  }
  webParams.extra_headers = headers;

  _webState->GetNavigationManager()->LoadURLWithParams(webParams);
}

- (void)handleSearchRequestStarted {
  _lastCommittedProgress = kProgressBarLensRequestStarted;
  [_consumer setLoadingProgress:kProgressBarLensRequestStarted];
}

- (void)handleSearchRequestErrored {
  _lastCommittedProgress = kProgressBarFull;
  [_consumer setLoadingProgress:kProgressBarFull];
  [self.errorHandler showNoInternetAlert];
}

- (void)handleSlowRequestHasStarted {
  [_consumer setLoadingProgress:kProgressBarLensRequestPendingNetwork];
}

#pragma mark - CRWWebStatePolicyDecider

- (void)shouldAllowRequest:(NSURLRequest*)request
               requestInfo:(web::WebStatePolicyDecider::RequestInfo)requestInfo
           decisionHandler:(PolicyDecisionHandler)decisionHandler {
  GURL URL = net::GURLWithNSURL(request.URL);
  std::pair<BOOL, std::optional<GURL>> allowURL =
      IsValidURLToOpenInResultsPage(URL);
  URL = allowURL.second.value_or(URL);

  if (requestInfo.target_frame_is_main && !allowURL.first) {
    // Allow redirection from google host, search request from some countries
    // use redirection. crbug.com/397536947
    if (lens::IsGoogleRedirection(URL, requestInfo)) {
      decisionHandler(web::WebStatePolicyDecider::PolicyDecision::Allow());
      return;
    }

    decisionHandler(web::WebStatePolicyDecider::PolicyDecision::Cancel());

    // Minimize bottom sheet URLs are still delivered but are not handled in a
    // special way anymore. Refrain from adding them to the navigation stack.
    if (URL.IsAboutBlank() || IsMinimizeBottomSheetURL(URL)) {
      return;
    }

    if (IsMaximizeBottomSheetURL(URL)) {
      [self.bottomSheetCommands requestMaximizeBottomSheet];
      return;
    }

    if (!URL.SchemeIsHTTPOrHTTPS()) {
      return;
    }

    [self.delegate lensResultPageOpenURLInNewTabRequested:URL];
    [self.delegate
         lensResultPageMediator:self
        didOpenNewTabFromSource:lens::LensOverlayNewTabSource::kWebNavigation];
  } else if (requestInfo.target_frame_is_main && lens::IsLensAIMSRP(URL) &&
             !base::FeatureList::IsEnabled(kLensLoadAIMInLensResultPage)) {
    decisionHandler(web::WebStatePolicyDecider::PolicyDecision::Cancel());

    // AIM SRP requires lns_surface, but we can't use Chromnient's (4), so use
    // CHROME_SEARCH.
    URL = net::AppendOrReplaceQueryParameter(URL, "lns_surface", "45");
    [self.delegate lensResultPageOpenURLInNewTabRequested:URL];
    [self.delegate
         lensResultPageMediator:self
        didOpenNewTabFromSource:lens::LensOverlayNewTabSource::kExploreBarTab];
  } else if (requestInfo.target_frame_is_main &&
             CanAttachLensHeadersToURL(URL) &&
             [self shouldAddHeaders:request]) {
    // Only attach headers for navigation clicks targeting main frame.
    [self loadResultsURL:URL httpHeaders:_latestHttpHeaders];
    decisionHandler(web::WebStatePolicyDecider::PolicyDecision::Cancel());
  } else {
    decisionHandler(web::WebStatePolicyDecider::PolicyDecision::Allow());
  }
}

- (BOOL)shouldAddHeaders:(NSURLRequest*)request {
  if (_latestHttpHeaders == nil) {
    return false;
  }

  NSDictionary<NSString*, NSString*>* allHeaders = request.allHTTPHeaderFields;
  for (NSString* key in _latestHttpHeaders) {
    if ([allHeaders objectForKey:key] == nil) {
      return true;
    }
  }
  return false;
}

#pragma mark - CRWWebStateObserver

- (void)webState:(web::WebState*)webState didLoadPageWithSuccess:(BOOL)success {
  [_consumer setWebViewHidden:NO];
  [self.delegate lensResultPageWebStateShown];

  UIView* webView = webState->GetView();

  UISwipeGestureRecognizer* downHorizontalRecognizer =
      [[UISwipeGestureRecognizer alloc]
          initWithTarget:self
                  action:@selector(didSwipeOnWebView:)];
  downHorizontalRecognizer.direction = UISwipeGestureRecognizerDirectionDown;

  UISwipeGestureRecognizer* upHorizontalRecognizer =
      [[UISwipeGestureRecognizer alloc]
          initWithTarget:self
                  action:@selector(didSwipeOnWebView:)];
  upHorizontalRecognizer.direction = UISwipeGestureRecognizerDirectionUp;

  NSArray<UIGestureRecognizer*>* swipeRecognizers =
      @[ downHorizontalRecognizer, upHorizontalRecognizer ];

  for (UIGestureRecognizer* swipeRecognizer in swipeRecognizers) {
    swipeRecognizer.enabled = YES;
    swipeRecognizer.delegate = self;
    swipeRecognizer.cancelsTouchesInView = NO;
    [webView addGestureRecognizer:swipeRecognizer];
  }
}

- (void)webState:(web::WebState*)webState
    didStartNavigation:(web::NavigationContext*)navigationContext {
  BOOL isSameDocument = navigationContext->IsSameDocument();
  if (!isSameDocument) {
    // Reset progress for new page.
    _lastCommittedProgress = 0;
  }

  // Check for overlay status.
  GURL URL = navigationContext->GetUrl();
  if (IsAIMOverlayShownUrl(URL)) {
    _isAIMOverlayShown = YES;
    [self.bottomSheetCommands requestMaximizeBottomSheet];
    [self.bottomSheetCommands hideSearchBar];
  } else if (_isAIMOverlayShown) {
    _isAIMOverlayShown = NO;
    [self.bottomSheetCommands showSearchBar];
  }
}

- (void)webState:(web::WebState*)webState
    didFinishNavigation:(web::NavigationContext*)navigationContext {
  _isInflightRequestLensInitiated = NO;
}

- (void)webState:(web::WebState*)webState
    didChangeLoadingProgress:(double)webStateProgress {
  float progress = webStateProgress;

  // If the current navigation is the direct product of a Lens Overlay search,
  // then the progress from before the search should be factored in, and the
  // webState loading progress should be adjusted to reflect the remaining
  // portion of the overall progress.
  if (_isInflightRequestLensInitiated) {
    progress =
        IntervalMap(webStateProgress, kProgressBarEmpty, kProgressBarFull,
                    kProgressBarLensResponseReceived, kProgressBarFull);
  }

  if (progress <= _lastCommittedProgress) {
    return;
  }

  _lastCommittedProgress = progress;
  [_consumer setLoadingProgress:progress];
}

#pragma mark - CRWWebStateDelegate

- (void)webState:(web::WebState*)webState
    contextMenuConfigurationForParams:(const web::ContextMenuParams&)params
                    completionHandler:(void (^)(UIContextMenuConfiguration*))
                                          completionHandler {
  UIContextMenuConfiguration* configuration =
      [self.contextMenuProvider contextMenuConfigurationForWebState:webState
                                                             params:params];
  completionHandler(configuration);
}

- (void)webState:(web::WebState*)webState
    contextMenuWillCommitWithAnimator:
        (id<UIContextMenuInteractionCommitAnimating>)animator {
  GURL URLToLoad = [self.contextMenuProvider URLToLoad];
  if (!URLToLoad.is_valid()) {
    return;
  }
  if (_webState) {
    web::Referrer referrer(_webState->GetLastCommittedURL(),
                           web::ReferrerPolicyDefault);
    _webState->OpenURL(web::WebState::OpenURLParams(
        URLToLoad, referrer, ui::mojom::WindowOpenDisposition::kCurrentTab,
        ui::PAGE_TRANSITION_LINK, false));
  }
}

- (UIView*)webViewContainerForWebState:(web::WebState*)webState {
  if (CGRectIsEmpty(self.webViewContainer.frame)) {
    return nil;
  }
  return self.webViewContainer;
}

- (void)closeWebState:(web::WebState*)webState {
  [self.delegate lensResultPageWebStateDestroyed];
}

- (web::WebState*)webState:(web::WebState*)webState
    createNewWebStateForURL:(const GURL&)URL
                  openerURL:(const GURL&)openerURL
            initiatedByUser:(BOOL)initiatedByUser {
  // Check if requested web state is a popup and block it if necessary.
  if (!initiatedByUser) {
    auto* helper = BlockedPopupTabHelper::FromWebState(webState);
    if (helper->ShouldBlockPopup(openerURL)) {
      // It's possible for a page to inject a popup into a window created via
      // window.open before its initial load is committed.  Rather than relying
      // on the last committed or pending NavigationItem's referrer policy, just
      // use ReferrerPolicyDefault.
      // TODO(crbug.com/41317904): Update this to a more appropriate referrer
      // policy once referrer policies are correctly recorded in
      // NavigationItems.
      web::Referrer referrer(openerURL, web::ReferrerPolicyDefault);
      helper->HandlePopup(URL, referrer);
      return nullptr;
    }
  }

  if (!URL.SchemeIsHTTPOrHTTPS()) {
    return nullptr;
  }

  // Open the URL in a new tab.
  [self.delegate lensResultPageOpenURLInNewTabRequested:URL];
  [self.delegate
       lensResultPageMediator:self
      didOpenNewTabFromSource:lens::LensOverlayNewTabSource::kWebNavigation];

  return nullptr;
}

#pragma mark CRWWebStateDelegate with _browserWebStateDelegate

- (web::WebState*)webState:(web::WebState*)webState
         openURLWithParams:(const web::WebState::OpenURLParams&)params {
  switch (params.disposition) {
    case ui::mojom::WindowOpenDisposition::kNewForegroundTab:
    case ui::mojom::WindowOpenDisposition::kNewBackgroundTab:
    case ui::mojom::WindowOpenDisposition::kNewPopup: {
      // `webState` is standalone and not part of any `WebStateList`, so
      // `_browserWebStateDelegate->OpenURLFromWebState` cannot be used to open
      // a new tab (it expects `webState` to be present in the `WebStateList` as
      // the opener). Ask the delegate to open the URL in a new tab instead.
      if (!params.url.SchemeIsHTTPOrHTTPS()) {
        return nullptr;
      }
      [self.delegate lensResultPageOpenURLInNewTabRequested:params.url];
      [self.delegate lensResultPageMediator:self
                    didOpenNewTabFromSource:lens::LensOverlayNewTabSource::
                                                kWebNavigation];
      return nullptr;
    }
    default:
      return _browserWebStateDelegate->OpenURLFromWebState(webState, params);
  }
}

- (web::JavaScriptDialogPresenter*)javaScriptDialogPresenterForWebState:
    (web::WebState*)webState {
  return _browserWebStateDelegate->GetJavaScriptDialogPresenter(webState);
}

- (void)webState:(web::WebState*)webState
    handlePermissions:(NSArray<NSNumber*>*)permissions
            forOrigin:(const url::Origin&)origin
      decisionHandler:(web::WebStatePermissionDecisionHandler)decisionHandler {
  _browserWebStateDelegate->HandlePermissionsDecisionRequest(
      webState, permissions, origin, decisionHandler);
}

- (void)webState:(web::WebState*)webState
    didRequestHTTPAuthForProtectionSpace:(NSURLProtectionSpace*)protectionSpace
                      proposedCredential:(NSURLCredential*)proposedCredential
                       completionHandler:(void (^)(NSString* username,
                                                   NSString* password))handler {
  _browserWebStateDelegate->OnAuthRequired(
      webState, protectionSpace, proposedCredential, base::BindOnce(handler));
}

- (void)webState:(web::WebState*)webState
    didRequestClientCertAuthForProtectionSpace:
        (NSURLProtectionSpace*)protectionSpace
                             completionHandler:
                                 (void (^)(SecIdentityRef))handler {
  _browserWebStateDelegate->OnAuthRequired(webState, protectionSpace,
                                           base::BindOnce(handler));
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
  _browserWebStateDelegate->OnProxyAuthChallenge(
      webState, protectionSpace, proposedCredential, failureResponse,
      base::BindOnce(handler));
}

// This API can be used to show custom input views in the web view.
- (id<CRWResponderInputView>)webStateInputViewProvider:
    (web::WebState*)webState {
  return _browserWebStateDelegate->GetResponderInputView(webState);
}

#pragma mark - ContextMenuConfigurationProviderDelegate

- (void)contextMenuConfigurationProvider:
            (ContextMenuConfigurationProvider*)configurationProvider
        didOpenNewTabInBackgroundWithURL:(GURL)URL {
  SnackbarMessage* snackbarMessage = [[SnackbarMessage alloc]
      initWithTitle:l10n_util::GetNSString(
                        IDS_IOS_LENS_OVERLAY_NEW_TAB_MESSAGE)];
  SnackbarMessageAction* action = [[SnackbarMessageAction alloc] init];
  __weak __typeof__(self) weakSelf = self;
  action.handler = ^() {
    [weakSelf activateWebStateWithURL:URL];
  };
  action.title = l10n_util::GetNSString(IDS_IOS_LENS_OVERLAY_GO_TO_NEW_TAB);
  action.accessibilityLabel =
      l10n_util::GetNSString(IDS_IOS_LENS_OVERLAY_GO_TO_NEW_TAB);
  snackbarMessage.action = action;
  [self.snackbarHandler showSnackbarMessage:snackbarMessage bottomOffset:0];
  [self.delegate
       lensResultPageMediator:self
      didOpenNewTabFromSource:lens::LensOverlayNewTabSource::kContextMenu];
}

#pragma mark - LensWebProvider

- (web::WebState*)webState {
  if (!_webState) {
    return nullptr;
  }
  return _webState.get();
}

#pragma mark - Private

/// Detaches and returns the current web state.
- (std::unique_ptr<web::WebState>)detachWebState {
  CHECK(_webState);
  _policyDeciderBridge.reset();
  _webState->RemoveObserver(_webStateObserverBridge.get());
  _webState->SetDelegate(nullptr);
  return std::move(_webState);
}

/// Attaches `webState` to the mediator.
- (void)attachWebState:(std::unique_ptr<web::WebState>)webState {
  /// Detach the current web state before attaching a new one.
  CHECK(!_webState);
  CHECK(!_policyDeciderBridge);
  _webState = std::move(webState);
  _webState->SetDelegate(_webStateDelegateBridge.get());
  _webState->AddObserver(_webStateObserverBridge.get());
  _policyDeciderBridge =
      std::make_unique<web::WebStatePolicyDeciderBridge>(_webState.get(), self);
  AttachTabHelpers(_webState.get(), TabHelperFilter::kLensOverlay);
  id<CRWWebViewProxy> webViewProxy = _webState->GetWebViewProxy();
  webViewProxy.allowsBackForwardNavigationGestures = NO;
  // Allow the scrollView to cover the safe area.
  webViewProxy.scrollViewProxy.clipsToBounds = NO;

  if (self.consumer) {
    _webState->SetWebUsageEnabled(true);
    [self.consumer setWebView:_webState->GetView()];
  }
  [self.delegate lensResultPageDidChangeActiveWebState:_webState.get()];
}

/// Activates the web state with the given `URL`.
- (void)activateWebStateWithURL:(GURL)URL {
  if (_webState &&
      IsLensOverlaySameTabNavigationEnabled(
          ProfileIOS::FromBrowserState(_webState->GetBrowserState())
              ->GetPrefs())) {
    [_tabChangeAudience backgroundTabWillBecomeActive];
  }

  if (WebStateList* webStateList = _webStateList.get()) {
    int index = webStateList->GetIndexOfWebStateWithURL(URL);
    if (index != WebStateList::kInvalidIndex) {
      webStateList->ActivateWebStateAt(index);
    }
  }
}

- (void)didSwipeOnWebView:(UISwipeGestureRecognizer*)recognizer {
  [self.delegate
      lensResultPageWebViewDidSwipeWithDirection:recognizer.direction];
}

#pragma mark - CRWWebStateObserver

- (void)webStateDestroyed:(web::WebState*)webState {
  if (_webState) {
    _webState->RemoveObserver(_webStateObserverBridge.get());
    _webStateObserverBridge.reset();
  }

  [self.delegate lensResultPageWebStateDestroyed];
}

#pragma mark - UIGestureRecognizerDelegate

- (BOOL)gestureRecognizer:(UIGestureRecognizer*)gestureRecognizer
    shouldRecognizeSimultaneouslyWithGestureRecognizer:
        (UIGestureRecognizer*)otherGestureRecognizer {
  return YES;
}

@end
