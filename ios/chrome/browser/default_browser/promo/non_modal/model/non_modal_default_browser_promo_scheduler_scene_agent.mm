// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/default_browser/promo/non_modal/model/non_modal_default_browser_promo_scheduler_scene_agent.h"

#import <optional>

#import "base/callback_list.h"
#import "base/check.h"
#import "base/functional/bind.h"
#import "base/memory/raw_ptr.h"
#import "base/notreached.h"
#import "base/scoped_observation.h"
#import "base/timer/timer.h"
#import "components/feature_engagement/public/event_constants.h"
#import "components/feature_engagement/public/feature_constants.h"
#import "components/feature_engagement/public/tracker.h"
#import "components/infobars/core/infobar_manager.h"
#import "ios/chrome/browser/browser_view/model/browser_view_visibility_notifier_browser_agent.h"
#import "ios/chrome/browser/browser_view/public/browser_view_visibility_state.h"
#import "ios/chrome/browser/default_browser/model/features.h"
#import "ios/chrome/browser/default_browser/model/utils.h"
#import "ios/chrome/browser/default_browser/promo/non_modal/model/default_browser_promo_non_modal_infobar_delegate.h"
#import "ios/chrome/browser/default_browser/promo/non_modal/public/default_browser_promo_non_modal_metrics_util.h"
#import "ios/chrome/browser/feature_engagement/model/tracker_factory.h"
#import "ios/chrome/browser/infobars/model/infobar_ios.h"
#import "ios/chrome/browser/infobars/model/infobar_manager_impl.h"
#import "ios/chrome/browser/infobars/model/infobar_type.h"
#import "ios/chrome/browser/overlays/model/public/common/infobars/infobar_overlay_request_config.h"
#import "ios/chrome/browser/overlays/model/public/infobar_banner/infobar_banner_overlay_responses.h"
#import "ios/chrome/browser/overlays/model/public/overlay_callback_manager.h"
#import "ios/chrome/browser/overlays/model/public/overlay_dispatch_callback.h"
#import "ios/chrome/browser/overlays/model/public/overlay_presenter.h"
#import "ios/chrome/browser/overlays/model/public/overlay_presenter_observer_bridge.h"
#import "ios/chrome/browser/overlays/model/public/overlay_request.h"
#import "ios/chrome/browser/overlays/model/public/overlay_response.h"
#import "ios/chrome/browser/shared/coordinator/scene/scene_state.h"
#import "ios/chrome/browser/shared/coordinator/scene/state/incognito_state.h"
#import "ios/chrome/browser/shared/coordinator/scene/state/tab_grid_state.h"
#import "ios/chrome/browser/shared/model/browser/browser_observer_bridge.h"
#import "ios/chrome/browser/shared/model/browser/browser_provider_interface.h"
#import "ios/chrome/browser/shared/model/profile/profile_ios.h"
#import "ios/chrome/browser/shared/model/web_state_list/active_web_state_observation_forwarder.h"
#import "ios/chrome/browser/shared/model/web_state_list/web_state_list.h"
#import "ios/chrome/browser/shared/model/web_state_list/web_state_list_observer_bridge.h"
#import "ios/chrome/browser/shared/public/commands/command_dispatcher.h"
#import "ios/chrome/browser/shared/public/commands/picture_in_picture_commands.h"
#import "ios/chrome/browser/shared/public/commands/scene_commands.h"
#import "ios/chrome/browser/shared/public/features/features.h"
#import "ios/web/public/web_state.h"
#import "ios/web/public/web_state_observer_bridge.h"

namespace {

// Default time interval to wait to show the promo after loading a webpage.
// This should allow any initial overlays to be presented first.
constexpr base::TimeDelta kShowPromoWebpageLoadWaitTime = base::Seconds(3);

// Default time interval to wait to show the promo after the share action is
// completed.
constexpr base::TimeDelta kShowPromoPostShareWaitTime = base::Seconds(1);

NonModalPromoTriggerType MetricTypeForPromoReason(
    NonModalDefaultBrowserPromoReason reason) {
  switch (reason) {
    case NonModalDefaultBrowserPromoReason::PromoReasonNone:
      return NonModalPromoTriggerType::kUnknown;
    case NonModalDefaultBrowserPromoReason::PromoReasonOmniboxPaste:
      return NonModalPromoTriggerType::kPastedLink;
    case NonModalDefaultBrowserPromoReason::PromoReasonAppSwitcher:
      return NonModalPromoTriggerType::kGrowthKitOpen;
    case NonModalDefaultBrowserPromoReason::PromoReasonShare:
      return NonModalPromoTriggerType::kShare;

    default:
      NOTREACHED();
  }
}

// Returns whether `infobar` is the promo infobar.
bool IsPromoInfobar(infobars::InfoBar* infobar) {
  return infobar->delegate()->GetIdentifier() ==
         infobars::InfoBarDelegate::
             DEFAULT_BROWSER_NON_MODAL_PROMO_INFOBAR_DELEGATE_IOS;
}

// Returns whether `request` is the banner request of the promo infobar.
bool IsPromoInfobarRequest(OverlayRequest* request) {
  InfobarOverlayRequestConfig* config =
      request->GetConfig<InfobarOverlayRequestConfig>();
  return config && config->infobar() && IsPromoInfobar(config->infobar());
}

// Observes the InfoBarManager of the WebState showing the promo. Banners are
// presented one at a time, so another banner added to that WebState would wait
// behind the promo; the promo is dismissed instead.
class PromoInfoBarManagerObserver : public infobars::InfoBarManager::Observer {
 public:
  PromoInfoBarManagerObserver(infobars::InfoBarManager* manager,
                              base::RepeatingClosure banner_added_callback)
      : banner_added_callback_(std::move(banner_added_callback)) {
    observation_.Observe(manager);
  }

  // infobars::InfoBarManager::Observer:
  void OnInfoBarAdded(infobars::InfoBar* infobar) override {
    if (IsPromoInfobar(infobar) ||
        static_cast<InfoBarIOS*>(infobar)->skip_banner()) {
      return;
    }
    // Running the callback may delete `this`, so members must not be accessed
    // afterwards.
    base::RepeatingClosure callback = banner_added_callback_;
    callback.Run();
  }

  void OnManagerWillBeDestroyed(infobars::InfoBarManager* manager) override {
    observation_.Reset();
  }

 private:
  base::RepeatingClosure banner_added_callback_;
  base::ScopedObservation<infobars::InfoBarManager,
                          infobars::InfoBarManager::Observer>
      observation_{this};
};

}  // namespace

@interface NonModalDefaultBrowserPromoSchedulerSceneAgent () <
    BrowserObserving,
    CRWWebStateObserver,
    IncognitoStateObserver,
    OverlayPresenterObserving,
    WebStateListObserving> {
  std::unique_ptr<WebStateListObserverBridge> _webStateListObserver;
  std::unique_ptr<web::WebStateObserverBridge> _webStateObserver;
  std::unique_ptr<ActiveWebStateObservationForwarder> _forwarder;
  std::unique_ptr<OverlayPresenterObserverBridge> _overlayObserver;
  // Observe the browser the web state list is tied to to deregister any
  // observers before the browser is destroyed.
  std::unique_ptr<BrowserObserverBridge> _browserObserver;

  // Timer for showing the promo after page load.
  std::unique_ptr<base::OneShotTimer> _showPromoTimer;

  // The infobar backing the promo banner, if it is showing.
  raw_ptr<InfoBarIOS> _promoInfobar;
  // Observer of the InfoBarManager owning `_promoInfobar`.
  std::unique_ptr<PromoInfoBarManagerObserver> _promoInfobarManagerObserver;

  // Subscription observing browser view visibility changes to cancel or dismiss
  // the promo when the browser view leaves the hierarchy.
  base::CallbackListSubscription _browserViewVisibilitySubscription;
  // Latest reported visibility state of the browser view, if known.
  std::optional<BrowserViewVisibilityState> _browserViewVisibilityState;

  NSInteger _userInteractionWithNonModalPromoCount;

  // Whether `webStateToListenTo` may switch once to a newly inserted active
  // `WebState` for the current `PromoReasonAppSwitcher` flow. Only the first
  // insertion or activation after entering the app can be the opened link's
  // tab, so this is reset to `NO` on that change, on entering Incognito (the
  // link opened outside the observed `WebStateList`), and whenever
  // `webStateToListenTo` is reassigned (see `-setWebStateToListenTo:`).
  BOOL _canRetargetToInsertedWebState;
}

// Time when a promo was shown on screen, used for metrics only.
@property(nonatomic) base::TimeTicks promoShownTime;

// WebState that the triggering event occurred in.
@property(nonatomic, assign) web::WebState* webStateToListenTo;

// Whether or not the promo is currently showing.
@property(nonatomic, assign) BOOL promoIsShowing;

// The web state list used to listen to page load and
// WebState change events.
@property(nonatomic, assign) WebStateList* webStateList;

// The overlay presenter used to prevent the
// promo from showing over an overlay.
@property(nonatomic, assign) OverlayPresenter* overlayPresenter;

// The trigger reason for the in-progress promo flow.
@property(nonatomic, assign)
    NonModalDefaultBrowserPromoReason currentPromoReason;

// The tracker for feature engagement.
@property(nonatomic, readonly) feature_engagement::Tracker* tracker;

// The browser that this scheduler uses to listen to events, such as page loads
// and overlay events
@property(nonatomic, assign) Browser* browser;

@end

@implementation NonModalDefaultBrowserPromoSchedulerSceneAgent {
  raw_ptr<web::WebState> _webStateToListenTo;
  raw_ptr<WebStateList> _webStateList;
  raw_ptr<OverlayPresenter> _overlayPresenter;
  raw_ptr<Browser> _browser;
}

- (instancetype)init {
  if ((self = [super init])) {
    _webStateListObserver = std::make_unique<WebStateListObserverBridge>(self);
    _webStateObserver = std::make_unique<web::WebStateObserverBridge>(self);
    _overlayObserver = std::make_unique<OverlayPresenterObserverBridge>(self);
  }
  return self;
}

- (void)dealloc {
  self.browser = nullptr;
}

- (void)logUserPastedInOmnibox {
  if (self.currentPromoReason !=
      NonModalDefaultBrowserPromoReason::PromoReasonNone) {
    return;
  }

  self.currentPromoReason =
      NonModalDefaultBrowserPromoReason::PromoReasonOmniboxPaste;

  if (![self promoCanBeDisplayed]) {
    self.currentPromoReason =
        NonModalDefaultBrowserPromoReason::PromoReasonNone;
    return;
  }

  // This assumes that the currently active webstate is the one that the paste
  // occurred in.
  web::WebState* activeWebState = self.webStateList->GetActiveWebState();
  // There should always be an active web state when pasting in the omnibox.
  if (!activeWebState) {
    self.currentPromoReason =
        NonModalDefaultBrowserPromoReason::PromoReasonNone;
    return;
  }

  // Store the pasted web state, so when that web state's page load finishes,
  // the promo can be shown.
  self.webStateToListenTo = activeWebState;
}

- (void)logUserFinishedActivityFlow {
  if (self.currentPromoReason !=
      NonModalDefaultBrowserPromoReason::PromoReasonNone) {
    return;
  }

  self.currentPromoReason = NonModalDefaultBrowserPromoReason::PromoReasonShare;

  if (![self promoCanBeDisplayed]) {
    self.currentPromoReason =
        NonModalDefaultBrowserPromoReason::PromoReasonNone;
    return;
  }

  [self startShowPromoTimer];
}

- (void)logUserEnteredAppViaFirstPartyScheme {
  if (self.currentPromoReason !=
      NonModalDefaultBrowserPromoReason::PromoReasonNone) {
    return;
  }

  self.currentPromoReason =
      NonModalDefaultBrowserPromoReason::PromoReasonAppSwitcher;

  if (![self promoCanBeDisplayed]) {
    self.currentPromoReason =
        NonModalDefaultBrowserPromoReason::PromoReasonNone;
    return;
  }

  // Store the current `WebState` (and allow retargeting once if the link opens
  // in a new active `WebState`), so when that `WebState`'s page load finishes,
  // the promo can be shown.
  self.webStateToListenTo = self.webStateList->GetActiveWebState();
  _canRetargetToInsertedWebState = YES;
}

- (void)logTabGridEntered {
  [self cancelShowPromoTimer];
  [self dismissPromo];
}

- (void)logPopupMenuEntered {
  [self cancelShowPromoTimer];
  [self dismissPromo];
}

#pragma mark - Private

// Resets the promo flow state once the promo is gone.
- (void)resetPromoState {
  self.currentPromoReason = NonModalDefaultBrowserPromoReason::PromoReasonNone;
  self.webStateToListenTo = nullptr;
  self.promoIsShowing = NO;
}

// Handles the user performing the promo action.
- (void)logUserPerformedPromoAction {
  if (self.promoShownTime.is_null()) {
    return;
  }
  [self logPromoAction:self.currentPromoReason
        promoShownTime:self.promoShownTime];
  self.promoShownTime = base::TimeTicks();
}

// Handles the user manually dismissing the promo.
- (void)logUserDismissedPromo {
  if (self.promoShownTime.is_null()) {
    return;
  }
  [self logPromoUserDismiss:self.currentPromoReason
             promoShownTime:self.promoShownTime];
  self.promoShownTime = base::TimeTicks();
}

// Dismisses the promo, if it is showing, without recording a user interaction
// or a timeout.
- (void)dismissPromo {
  self.promoShownTime = base::TimeTicks();
  [self removePromoInfobar];
}

- (bool)promoCanBeDisplayed {
  if (IsChromeLikelyDefaultBrowser()) {
    return false;
  }

  return self.tracker && self.tracker->WouldTriggerHelpUI(
                             GetFeatureForPromoReason(self.currentPromoReason));
}

// Adds the promo infobar to the active WebState, which presents the promo
// banner. Returns whether the infobar was added.
- (BOOL)addPromoInfobar {
  web::WebState* activeWebState =
      self.webStateList ? self.webStateList->GetActiveWebState() : nullptr;
  if (!activeWebState) {
    return NO;
  }
  InfoBarManagerImpl* infobarManager =
      InfoBarManagerImpl::FromWebState(activeWebState);
  if (!infobarManager) {
    return NO;
  }

  __weak __typeof(self) weakSelf = self;
  auto delegate = std::make_unique<DefaultBrowserPromoNonModalInfoBarDelegate>(
      self.currentPromoReason, base::BindOnce(^{
        [weakSelf logUserPerformedPromoAction];
      }),
      base::BindOnce(^{
        [weakSelf promoInfobarDestroyed];
      }));
  // If the infobar can't be added, it is destroyed right away, which resets the
  // promo state through `-promoInfobarDestroyed`.
  infobars::InfoBar* infobar =
      infobarManager->AddInfoBar(std::make_unique<InfoBarIOS>(
          InfobarType::kInfobarTypeConfirm, std::move(delegate)));
  if (!infobar) {
    return NO;
  }
  _promoInfobar = static_cast<InfoBarIOS*>(infobar);
  _promoInfobarManagerObserver = std::make_unique<PromoInfoBarManagerObserver>(
      infobarManager, base::BindRepeating(^{
        [weakSelf dismissPromo];
      }));
  return YES;
}

// Removes the promo infobar, if any, which dismisses the promo banner.
- (void)removePromoInfobar {
  InfoBarIOS* infobar = _promoInfobar.get();
  _promoInfobar = nullptr;
  _promoInfobarManagerObserver = nullptr;
  // iOS infobars are deleted synchronously when removed, so the infobar always
  // has an owner while `_promoInfobar` points to it.
  if (infobar) {
    CHECK(infobar->owner());
    infobar->owner()->RemoveInfoBar(infobar);
  }
}

// Called when the promo infobar is destroyed, whatever the reason.
- (void)promoInfobarDestroyed {
  _promoInfobar = nullptr;
  _promoInfobarManagerObserver = nullptr;
  if (!self.promoShownTime.is_null()) {
    // Neither the user nor the scheduler dismissed the promo, so the banner
    // timed out.
    [self logPromoTimeout:self.currentPromoReason
           promoShownTime:self.promoShownTime];
    self.promoShownTime = base::TimeTicks();
  }
  if (self.tracker && self.currentPromoReason !=
                          NonModalDefaultBrowserPromoReason::PromoReasonNone) {
    self.tracker->Dismissed(GetFeatureForPromoReason(self.currentPromoReason));
  }
  [self resetPromoState];
}

// Records that the promo banner was presented to the user.
- (void)recordPromoShown {
  [self logPromoAppear:self.currentPromoReason];
  self.promoShownTime = base::TimeTicks::Now();
  LogToFETDefaultBrowserPromoShown(self.tracker);
}

// Records the user-initiated dismissals of the promo banner shown for
// `request`.
- (void)observeUserDismissalForRequest:(OverlayRequest*)request {
  __weak __typeof(self) weakSelf = self;
  request->GetCallbackManager()->AddDispatchCallback(OverlayDispatchCallback(
      base::BindRepeating(^(OverlayResponse* response) {
        [weakSelf logUserDismissedPromo];
      }),
      InfobarBannerUserInitiatedDismissalResponse::ResponseSupport()));
}

// Handles browser view visibility changes.
- (void)browserViewVisibilityDidChange:(BrowserViewVisibilityState)state {
  _browserViewVisibilityState = state;
  // The banner can only be seen on the browser view, e.g. not in the tab grid.
  if (state == BrowserViewVisibilityState::kNotInViewHierarchy) {
    [self cancelShowPromoTimer];
    [self dismissPromo];
  }
}

- (void)onEnteringBackground:
            (NonModalDefaultBrowserPromoReason)currentPromoReason
               promoWasShown:(bool)promoWasShown {
  if (currentPromoReason !=
          NonModalDefaultBrowserPromoReason::PromoReasonNone &&
      !promoWasShown) {
    LogNonModalPromoAction(NonModalPromoAction::kBackgroundCancel,
                           MetricTypeForPromoReason(currentPromoReason),
                           _userInteractionWithNonModalPromoCount);
  }
  [self cancelShowPromoTimer];
  [self dismissPromo];
}

- (void)logPromoAppear:(NonModalDefaultBrowserPromoReason)currentPromoReason {
  LogNonModalPromoAction(NonModalPromoAction::kAppear,
                         MetricTypeForPromoReason(currentPromoReason),
                         _userInteractionWithNonModalPromoCount);
}

- (void)logPromoAction:(NonModalDefaultBrowserPromoReason)currentPromoReason
        promoShownTime:(base::TimeTicks)promoShownTime {
  RecordDefaultBrowserPromoLastAction(
      IOSDefaultBrowserPromoAction::kActionButton,
      IOSDefaultBrowserPromoSurface::kNonModal);
  LogNonModalPromoAction(NonModalPromoAction::kAccepted,
                         MetricTypeForPromoReason(currentPromoReason),
                         _userInteractionWithNonModalPromoCount);
  LogNonModalTimeOnScreen(promoShownTime);
  LogUserInteractionWithNonModalPromo(_userInteractionWithNonModalPromoCount);

  id<PictureInPictureCommands> PIPHandler = HandlerForProtocol(
      self.browser->GetCommandDispatcher(), PictureInPictureCommands);
  OpenIOSDefaultBrowserSettingsPage(/*force_default_apps_if_available=*/false,
                                    /*ui_application_to_use=*/nil, PIPHandler);
}

- (void)logPromoUserDismiss:
            (NonModalDefaultBrowserPromoReason)currentPromoReason
             promoShownTime:(base::TimeTicks)promoShownTime {
  RecordDefaultBrowserPromoLastAction(IOSDefaultBrowserPromoAction::kDismiss);
  LogNonModalPromoAction(NonModalPromoAction::kDismiss,
                         MetricTypeForPromoReason(currentPromoReason),
                         _userInteractionWithNonModalPromoCount);
  LogNonModalTimeOnScreen(promoShownTime);
  LogUserInteractionWithNonModalPromo(_userInteractionWithNonModalPromoCount);
}

- (void)logPromoTimeout:(NonModalDefaultBrowserPromoReason)currentPromoReason
         promoShownTime:(base::TimeTicks)promoShownTime {
  LogNonModalPromoAction(NonModalPromoAction::kTimeout,
                         MetricTypeForPromoReason(currentPromoReason),
                         _userInteractionWithNonModalPromoCount);
  LogNonModalTimeOnScreen(promoShownTime);
  LogUserInteractionWithNonModalPromo(_userInteractionWithNonModalPromoCount);
}

#pragma mark - Accessors

- (Browser*)browser {
  return _browser.get();
}

- (void)setBrowser:(Browser*)browser {
  if (_browser) {
    [self cancelShowPromoTimer];
    // The promo infobar belongs to a WebState of the browser being removed.
    [self dismissPromo];
    _browserViewVisibilitySubscription = {};
    _browserViewVisibilityState.reset();
    _browserObserver = nullptr;
    self.webStateList = nullptr;
    self.overlayPresenter = nullptr;
  }

  _browser = browser;

  if (_browser) {
    _browserObserver = std::make_unique<BrowserObserverBridge>(_browser, self);
    self.webStateList = _browser->GetWebStateList();
    self.overlayPresenter = OverlayPresenter::FromBrowser(
        _browser, OverlayModality::kInfobarBanner);
    if (BrowserViewVisibilityNotifierBrowserAgent* visibilityNotifier =
            BrowserViewVisibilityNotifierBrowserAgent::FromBrowser(_browser)) {
      __weak __typeof(self) weakSelf = self;
      _browserViewVisibilitySubscription =
          visibilityNotifier->RegisterBrowserVisibilityStateChangedCallback(
              base::BindRepeating(^(BrowserViewVisibilityState currentState,
                                    BrowserViewVisibilityState previousState) {
                [weakSelf browserViewVisibilityDidChange:currentState];
              }));
    }
  }
}

- (web::WebState*)webStateToListenTo {
  return _webStateToListenTo.get();
}

- (void)setWebStateToListenTo:(web::WebState*)webStateToListenTo {
  _webStateToListenTo = webStateToListenTo;
  // Any (re)assignment, including retargeting and clearing, disarms
  // retargeting; only `-logUserEnteredAppViaFirstPartyScheme` re-arms it.
  _canRetargetToInsertedWebState = NO;
}

- (WebStateList*)webStateList {
  return _webStateList.get();
}

- (void)setWebStateList:(WebStateList*)webStateList {
  if (_webStateList) {
    _webStateList->RemoveObserver(_webStateListObserver.get());
    _forwarder = nullptr;
  }
  _webStateList = webStateList;
  if (_webStateList) {
    _webStateList->AddObserver(_webStateListObserver.get());
    _forwarder = std::make_unique<ActiveWebStateObservationForwarder>(
        _webStateList, _webStateObserver.get());
  }
}

- (OverlayPresenter*)overlayPresenter {
  return _overlayPresenter.get();
}

- (void)setOverlayPresenter:(OverlayPresenter*)overlayPresenter {
  if (_overlayPresenter) {
    _overlayPresenter->RemoveObserver(_overlayObserver.get());
  }

  _overlayPresenter = overlayPresenter;

  if (_overlayPresenter) {
    _overlayPresenter->AddObserver(_overlayObserver.get());
  }
}

- (feature_engagement::Tracker*)tracker {
  if (!_browser) {
    return nullptr;
  }

  return feature_engagement::TrackerFactory::GetForProfile(
      _browser->GetProfile());
}

#pragma mark - WebStateListObserving

- (void)didChangeWebStateList:(WebStateList*)webStateList
                       change:(const WebStateListChange&)change
                       status:(const WebStateListStatus&)status {
  switch (change.type()) {
    case WebStateListChange::Type::kStatusOnly:
      // The activation is handled after this switch statement.
      break;
    case WebStateListChange::Type::kDetach:
      // Do nothing when a WebState is detached.
      break;
    case WebStateListChange::Type::kMove:
      // Do nothing when a WebState is moved.
      break;
    case WebStateListChange::Type::kReplace:
      // Do nothing when a WebState is replaced.
      break;
    case WebStateListChange::Type::kInsert: {
      // For the external link open, the opened link can open in a new
      // `WebState`. Assume that is the case if a new `WebState` is inserted and
      // activated when the previously active `WebState` is the one that was
      // active when the link was opened. Observers are notified after the
      // activation, so compare against `status.old_active_web_state`.
      if (_canRetargetToInsertedWebState &&
          self.currentPromoReason ==
              NonModalDefaultBrowserPromoReason::PromoReasonAppSwitcher &&
          status.old_active_web_state == self.webStateToListenTo &&
          status.active_web_state_change()) {
        // `-setWebStateToListenTo:` also resets
        // `_canRetargetToInsertedWebState`, so this retargets at most once.
        self.webStateToListenTo = status.new_active_web_state;
      }
      break;
    }
    case WebStateListChange::Type::kGroupCreate:
      // Do nothing when a group is created.
      break;
    case WebStateListChange::Type::kGroupVisualDataUpdate:
      // Do nothing when a tab group's visual data are updated.
      break;
    case WebStateListChange::Type::kGroupMove:
      // Do nothing when a tab group is moved.
      break;
    case WebStateListChange::Type::kGroupDelete:
      // Do nothing when a group is deleted.
      break;
  }

  // Only the first insertion or activation after entering the app can be the
  // opened link's tab, so later ones must not retarget.
  if (change.type() == WebStateListChange::Type::kInsert ||
      status.active_web_state_change()) {
    _canRetargetToInsertedWebState = NO;
  }

  if (status.active_web_state_change()) {
    if (status.new_active_web_state != self.webStateToListenTo) {
      [self cancelShowPromoTimer];
    }
    // The promo banner belongs to the previously active WebState, so it is
    // removed. It is recorded as a timeout, like when the promo stayed over the
    // new tab until it timed out.
    if (self.promoIsShowing) {
      [self removePromoInfobar];
    }
  }
}

#pragma mark - IncognitoStateObserver

- (void)willEnterIncognitoForState:(IncognitoState*)incognitoState {
  // The link opened in Incognito, outside the observed `WebStateList`, so a
  // later insertion in the main `WebStateList` is unrelated to it.
  _canRetargetToInsertedWebState = NO;
}

#pragma mark - CRWWebStateObserver

- (void)webState:(web::WebState*)webState didLoadPageWithSuccess:(BOOL)success {
  if (success && webState == self.webStateToListenTo) {
    self.webStateToListenTo = nil;
    [self startShowPromoTimer];
  }
}

#pragma mark - OverlayPresenterObserving

- (void)overlayPresenter:(OverlayPresenter*)presenter
    willShowOverlayForRequest:(OverlayRequest*)request
          initialPresentation:(BOOL)initialPresentation {
  if (IsPromoInfobarRequest(request)) {
    if (initialPresentation) {
      [self observeUserDismissalForRequest:request];
      [self recordPromoShown];
    }
    return;
  }
  [self cancelShowPromoTimer];
  [self dismissPromo];
}

- (void)overlayPresenterDestroyed:(OverlayPresenter*)presenter {
  self.overlayPresenter = nullptr;
}

#pragma mark - SceneStateObserver

- (void)sceneState:(SceneState*)sceneState
    transitionedToActivationLevel:(SceneActivationLevel)level {
  if (level <= SceneActivationLevelBackground) {
    [self onEnteringBackground:self.currentPromoReason
                 promoWasShown:!self.promoShownTime.is_null()];
  }
}

- (void)sceneStateDidDisableUI:(SceneState*)sceneState {
  [sceneState.incognitoState removeObserver:self];
  self.browser = nullptr;
}

- (void)sceneStateDidEnableUI:(SceneState*)sceneState {
  self.browser = self.sceneState.browserProviderInterface.mainBrowser;
  CHECK(self.browser);
  [sceneState.incognitoState addObserver:self];
}

#pragma mark - BrowserObserving

- (void)browserDestroyed:(Browser*)browser {
  self.browser = nullptr;
}

#pragma mark - Timer Management

// Start the timer to show a promo. `self.currentPromoReason` must be set to
// the reason for this promo flow and must not be `PromoReasonNone`.
- (void)startShowPromoTimer {
  DCHECK(self.currentPromoReason !=
         NonModalDefaultBrowserPromoReason::PromoReasonNone);

  if (![self promoCanBeDisplayed]) {
    self.currentPromoReason =
        NonModalDefaultBrowserPromoReason::PromoReasonNone;
    self.webStateToListenTo = nullptr;
    return;
  }

  if (self.promoIsShowing || _showPromoTimer) {
    return;
  }

  base::TimeDelta promoTimeInterval;
  switch (self.currentPromoReason) {
    case NonModalDefaultBrowserPromoReason::PromoReasonNone:
      NOTREACHED();
    case NonModalDefaultBrowserPromoReason::PromoReasonOmniboxPaste:
      promoTimeInterval = kShowPromoWebpageLoadWaitTime;
      break;
    case NonModalDefaultBrowserPromoReason::PromoReasonAppSwitcher:
      promoTimeInterval = kShowPromoWebpageLoadWaitTime;
      break;
    case NonModalDefaultBrowserPromoReason::PromoReasonShare:
      promoTimeInterval = kShowPromoPostShareWaitTime;
      break;
  }

  __weak __typeof(self) weakSelf = self;
  _showPromoTimer = std::make_unique<base::OneShotTimer>();
  _showPromoTimer->Start(FROM_HERE, promoTimeInterval, base::BindOnce(^{
                           [weakSelf showPromoTimerFinished];
                         }));
}

- (void)cancelShowPromoTimer {
  // Only reset the reason and web state to listen to if there is no promo
  // showing.
  if (!self.promoIsShowing) {
    self.currentPromoReason =
        NonModalDefaultBrowserPromoReason::PromoReasonNone;
    self.webStateToListenTo = nullptr;
  }
  _showPromoTimer = nullptr;
}

- (void)showPromoTimerFinished {
  // If the promo can't be shown, clear the pending state. Otherwise, the fired
  // `_showPromoTimer` and the stale `currentPromoReason` would block all future
  // triggers until the next tab switch or backgrounding.
  if (![self promoCanBeDisplayed] || self.promoIsShowing) {
    [self cancelShowPromoTimer];
    return;
  }

  // Don't queue the promo behind another banner that is already presented, and
  // only display when the browser view is on screen.
  if ((self.overlayPresenter && self.overlayPresenter->IsShowingOverlayUI()) ||
      self.sceneState.tabGridState.tabGridVisible ||
      _browserViewVisibilityState ==
          BrowserViewVisibilityState::kNotInViewHierarchy) {
    [self cancelShowPromoTimer];
    return;
  }

  // Record the impression before calling ShouldTriggerHelpUI, as it will
  // increase the impression count.
  _userInteractionWithNonModalPromoCount = [self nonModalPromoInteractionCount];

  if (!self.tracker->ShouldTriggerHelpUI(
          GetFeatureForPromoReason(self.currentPromoReason))) {
    [self cancelShowPromoTimer];
    return;
  }

  _showPromoTimer = nullptr;
  self.promoIsShowing = YES;
  // The promo is recorded as shown when its banner is presented, in
  // `-overlayPresenter:willShowOverlayForRequest:initialPresentation:`.
  if (![self addPromoInfobar] && self.promoIsShowing) {
    // The infobar couldn't be created. A rejected infobar is destroyed right
    // away, which already cleaned up the promo state.
    [self promoInfobarDestroyed];
  }
}

- (int)nonModalPromoInteractionCount {
  // This method can only be called if the tracker is not null.
  CHECK(self.tracker);

  unsigned int interactions = 0;
  std::vector<std::pair<feature_engagement::EventConfig, int>> events =
      self.tracker->ListEvents(
          GetFeatureForPromoReason(self.currentPromoReason));
  for (const auto& event : events) {
    if (event.first.name ==
        GetFeatureEventNameForPromoReason(self.currentPromoReason)) {
      // Take the maximum interaction count across all matching events to ensure
      // we have the most accurate count regardless of time window
      interactions =
          std::max(interactions, static_cast<unsigned int>(event.second));
    }
  }
  return interactions;
}

@end
