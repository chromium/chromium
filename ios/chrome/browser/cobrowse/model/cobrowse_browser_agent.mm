// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/cobrowse/model/cobrowse_browser_agent.h"

#import <string_view>

#import "base/functional/bind.h"
#import "base/memory/raw_ptr.h"
#import "base/metrics/histogram_functions.h"
#import "base/strings/sys_string_conversions.h"
#import "base/values.h"
#import "components/contextual_search/pref_names.h"
#import "components/omnibox/browser/aim_eligibility_service.h"
#import "components/prefs/pref_service.h"
#import "components/prefs/scoped_user_pref_update.h"
#import "components/search_engines/util.h"
#import "ios/chrome/browser/aim/model/ios_chrome_aim_eligibility_service_factory.h"
#import "ios/chrome/browser/cobrowse/model/cobrowse_context.h"
#import "ios/chrome/browser/cobrowse/model/cobrowse_util.h"
#import "ios/chrome/browser/cobrowse/shared/metrics/assistant_aim_metrics_constants.h"
#import "ios/chrome/browser/shared/coordinator/scene/scene_state.h"
#import "ios/chrome/browser/shared/coordinator/scene/state/tab_grid_state.h"
#import "ios/chrome/browser/shared/model/browser/browser.h"
#import "ios/chrome/browser/shared/model/prefs/pref_names.h"
#import "ios/chrome/browser/shared/model/profile/profile_ios.h"
#import "ios/chrome/browser/shared/model/web_state_list/web_state_list.h"
#import "ios/chrome/browser/shared/public/commands/command_dispatcher.h"
#import "ios/chrome/browser/shared/public/commands/scene_commands.h"
#import "ios/chrome/browser/shared/public/features/features.h"
#import "ios/chrome/browser/start_surface/ui_bundled/start_surface_util.h"
#import "ios/web/public/navigation/navigation_item.h"
#import "ios/web/public/navigation/navigation_manager.h"
#import "ios/web/public/web_state.h"
#import "net/base/url_util.h"

namespace {

// Query parameter and preference dictionary keys for the Cobrowse session.
constexpr std::string_view kQueryParam = "q";
constexpr std::string_view kServerIDParam = "mtid";
constexpr std::string_view kTurnIDParam = "mstk";

// Returns a dictionary containing the conversation query (`q`) and identifiers
// (`mtid` and `mstk`) extracted from `context`.
base::DictValue BuildSessionPrefDict(CobrowseContext* context) {
  base::DictValue session_dict;
  if (!context) {
    return session_dict;
  }
  if (context.searchQuery.length > 0) {
    session_dict.Set(kQueryParam, base::SysNSStringToUTF8(context.searchQuery));
  }
  if (context.serverID.length > 0) {
    session_dict.Set(kServerIDParam, base::SysNSStringToUTF8(context.serverID));
  }
  if (context.turnID.length > 0) {
    session_dict.Set(kTurnIDParam, base::SysNSStringToUTF8(context.turnID));
  }
  return session_dict;
}

// Maximum window after an automatic ephemeral dismissal during which reopening
// the bottom sheet is logged to `TimeToReopenAfterAutoDismissal`.
constexpr base::TimeDelta kReopenAfterAutoDismissalWindow = base::Minutes(3);

}  // namespace

// Observes `SceneState` and `TabGridState` transitions to terminate cobrowse
// when returning to the foreground after the Start Surface inactivity timeout,
// or when entering the Tab Grid in ephemeral mode.
@interface CobrowseSceneStateObserver
    : NSObject <SceneStateObserver, TabGridStateObserving>
- (instancetype)initWithBrowserAgent:(CobrowseBrowserAgent*)browserAgent;
@end

@implementation CobrowseSceneStateObserver {
  raw_ptr<CobrowseBrowserAgent> _browserAgent;
}

- (instancetype)initWithBrowserAgent:(CobrowseBrowserAgent*)browserAgent {
  self = [super init];
  if (self) {
    _browserAgent = browserAgent;
  }
  return self;
}

#pragma mark - SceneStateObserver

- (void)sceneState:(SceneState*)sceneState
    transitionedToActivationLevel:(SceneActivationLevel)level {
  if (level == SceneActivationLevelBackground) {
    _browserAgent->RecordEphemeralPreservedEvent(
        AssistantAimEphemeralPreservedEvent::kAppBackgrounded);
    return;
  }
  if (level >= SceneActivationLevelForegroundActive) {
    // If the scene returns to foreground after the Start Surface timeout has
    // elapsed, terminate the active cobrowse session so it is not restored with
    // stale context.
    if (ShouldShowStartSurfaceForSceneState(sceneState)) {
      _browserAgent->TerminateSession(
          AssistantAimDismissalReason::kStartSurfaceTimeout);
    }
  }
}

#pragma mark - TabGridStateObserving

- (void)willEnterTabGrid {
  if (IsEphemeralBottomSheetEnabled() && _browserAgent->IsSessionActive()) {
    _browserAgent->TerminateSession(AssistantAimDismissalReason::kTabGrid);
  }
}

@end

CobrowseBrowserAgent::CobrowseBrowserAgent(Browser* browser)
    : BrowserUserData<CobrowseBrowserAgent>(browser) {
  CHECK(IsAimCobrowseEnabled());
  StartObserving(browser);
  if (WebStateList* web_state_list = browser_->GetWebStateList()) {
    web_state_list_observation_.Observe(web_state_list);
  }

  AimEligibilityService* aim_eligibility_service =
      IOSChromeAimEligibilityServiceFactory::GetForProfile(
          browser_->GetProfile());
  if (aim_eligibility_service) {
    eligibility_subscription_ =
        aim_eligibility_service->RegisterEligibilityChangedCallback(
            base::BindRepeating(&CobrowseBrowserAgent::OnEligibilityChanged,
                                base::Unretained(this)));
  }

  PrefService* pref_service = browser_->GetProfile()->GetPrefs();
  if (pref_service) {
    pref_change_registrar_.Init(pref_service);
    pref_change_registrar_.Add(
        contextual_search::kSearchContentSharingSettings,
        base::BindRepeating(&CobrowseBrowserAgent::OnEligibilityChanged,
                            base::Unretained(this)));
  }

  SceneState* scene_state = browser_->GetSceneState();
  if (scene_state) {
    scene_state_observer_ =
        [[CobrowseSceneStateObserver alloc] initWithBrowserAgent:this];
    [scene_state addObserver:scene_state_observer_];
    [scene_state.tabGridState addObserver:scene_state_observer_];
  }

  if (IsEphemeralBottomSheetEnabled() || !scene_state ||
      scene_state.sceneSessionID.empty()) {
    return;
  }

  // Check if the Start Surface should be shown on cold start. If the inactivity
  // timeout threshold has elapsed since last backgrounding, discard any saved
  // session pref to avoid restoring a stale cobrowse session.
  if (ShouldShowStartSurfaceForSceneState(scene_state)) {
    TerminateSession(AssistantAimDismissalReason::kStartSurfaceTimeout);
    return;
  }

  const auto& map = browser_->GetProfile()->GetPrefs()->GetDict(
      prefs::kCobrowseSessionActiveMap);
  const base::DictValue* session_dict =
      map.FindDict(scene_state.sceneSessionID);
  if (!session_dict) {
    is_session_active_ = false;
    return;
  }

  const std::string* server_id = session_dict->FindString(kServerIDParam);
  const std::string* turn_id = session_dict->FindString(kTurnIDParam);
  if (!server_id || server_id->empty() || !turn_id || turn_id->empty()) {
    is_session_active_ = false;
    return;
  }

  is_session_active_ = true;

  if (!IsAimCobrowseEligible(browser_->GetProfile())) {
    SetSessionActive(false);
    return;
  }

  CobrowseContext* default_context = [CobrowseContext defaultContext];
  GURL url = default_context.url;
  // Attach the query, thread ID, and the most recent turn ID to the URL. A
  // query parameter needs to be present for continued threads and populates
  // the assistant header title.
  const std::string* query = session_dict->FindString(kQueryParam);
  url =
      net::AppendOrReplaceQueryParameter(url, kQueryParam, query ? *query : "");
  url = net::AppendOrReplaceQueryParameter(url, kTurnIDParam, *turn_id);
  url = net::AppendOrReplaceQueryParameter(url, kServerIDParam, *server_id);
  context_ = [[CobrowseContext alloc] initWithURL:url];
  context_.entrypoint = AssistantAimEntrypoint::kSessionRestore;
}

CobrowseBrowserAgent::~CobrowseBrowserAgent() {
  web_state_list_observation_.Reset();
  StopObserving();
  SceneState* scene_state = browser_->GetSceneState();
  if (scene_state && scene_state_observer_) {
    [scene_state removeObserver:scene_state_observer_];
    [scene_state.tabGridState removeObserver:scene_state_observer_];
    scene_state_observer_ = nil;
  }
}

CobrowseContext* CobrowseBrowserAgent::GetCobrowseContext() {
  return context_;
}

bool CobrowseBrowserAgent::ShouldAcceptContextUpdate(
    CobrowseContext* context) const {
  // Nil/invalid contexts are always accepted (wipes the session).
  if (!context || !context.url.is_valid()) {
    return true;
  }

  // Reject contexts that are not AIM URLs.
  if (!IsAimOrZeroStateURL(context.url)) {
    return false;
  }

  // Allow contexts that have an explicit text query, or lack a query entirely.
  // Only reject if the query is explicitly empty (e.g. `q=&`).
  if (!context.searchQuery || context.searchQuery.length > 0) {
    return true;
  }

  // Allow contexts that have attached items in memory.
  if (context.attachedTabItems.count > 0) {
    return true;
  }

  // Reject buggy fallback navigations (e.g., tapping a chip incorrectly resets
  // the URL to an empty query). This bug is identified if the new context has
  // an empty query and no attachments, but the current context had a valid
  // query.
  if ((!context.searchQuery || context.searchQuery.length == 0) &&
      context.attachedTabItems.count == 0 && context_ &&
      context_.searchQuery.length > 0) {
    return false;
  }

  // Allow contexts that contain valid server session tokens.
  if (context.hasServerSessionTokens) {
    return true;
  }

  // Reject all other empty queries without attachments or tokens.
  return false;
}

void CobrowseBrowserAgent::SetCobrowseContext(CobrowseContext* context) {
  if (!ShouldAcceptContextUpdate(context)) {
    return;
  }

  if (!context) {
    // Clearing context signals session teardown (e.g., confirmed close button
    // or container dismissal); reset preserved-event deduplication for the
    // next session without disturbing close-snackbar Undo pause/resume.
    recorded_preserved_events_.Clear();
  }

  if (context_ == context || [context_ isEqual:context]) {
    return;
  }

  context_ = context;

  if (!is_session_active_ || IsEphemeralBottomSheetEnabled()) {
    return;
  }

  SceneState* scene_state = browser_->GetSceneState();
  if (!scene_state || scene_state.sceneSessionID.empty()) {
    return;
  }

  ScopedDictPrefUpdate update(browser_->GetProfile()->GetPrefs(),
                              prefs::kCobrowseSessionActiveMap);
  update->Set(scene_state.sceneSessionID, BuildSessionPrefDict(context_));
  browser_->GetProfile()->GetPrefs()->CommitPendingWrite();
}

void CobrowseBrowserAgent::SetUIStateProvider(UIStateProvider* provider) {
  ui_state_provider_ = provider;
  if (!provider) {
    // The coordinator detaches its UI state provider when stopping, marking
    // the end of the session even if `SetSessionActive(false)` was not paired
    // with `TerminateSession()` (e.g., replacing an active session).
    recorded_preserved_events_.Clear();
  }
}

#pragma mark - CobrowseTabHelper::Delegate

bool CobrowseBrowserAgent::CanShowAssistantForWebState(
    web::WebState* web_state) {
  if (!IsAimCobrowseEligible(browser_->GetProfile())) {
    return false;
  }
  // A WebState is loaded when it becomes the active WebState while the Tab
  // Grid is visible, which triggers DidStartNavigation. To avoid UI conflicts
  // or crashes, do not show the assistant if the Tab Grid is currently
  // displayed. Also check if the Start Surface is visible.
  if (ShouldHideAssistantForWebState(web_state)) {
    return false;
  }

  if (IsSessionActive()) {
    return true;
  }

  if (!base::FeatureList::IsEnabled(kEnableCobrowseOnAimSrpTap)) {
    return false;
  }

  WebStateList* web_state_list = browser_->GetWebStateList();
  const int index = web_state_list->GetIndexOfWebState(web_state);
  CHECK_NE(index, WebStateList::kInvalidIndex);

  web::WebState* opener = web_state_list->GetOpenerOfWebStateAt(index).opener;
  return opener && opener->IsRealized() &&
         IsAimURL(opener->GetLastCommittedURL());
}

void CobrowseBrowserAgent::ConfigureAssistantContextForWebState(
    web::WebState* web_state) {
  WebStateList* web_state_list = browser_->GetWebStateList();
  const int index = web_state_list->GetIndexOfWebState(web_state);
  if (index == WebStateList::kInvalidIndex) {
    return;
  }
  web::WebState* opener = web_state_list->GetOpenerOfWebStateAt(index).opener;
  if (opener) {
    GURL opener_url = opener->GetLastCommittedURL();
    if (IsAimOrZeroStateURL(opener_url)) {
      CobrowseContext* new_context =
          [[CobrowseContext alloc] initWithURL:opener_url];

      // If the opener's current URL is empty (e.g., q=& without attachments),
      // it will be rejected. This happens due to a bug when opening a chip with
      // multiple links: the URL is incorrectly reset to an empty one. In this
      // case, it is filtered out and traverse the history to keep the parent's
      // actual contextual URL.
      if (!ShouldAcceptContextUpdate(new_context)) {
        web::NavigationManager* nav_manager = opener->GetNavigationManager();
        int last_index = nav_manager->GetLastCommittedItemIndex();
        if (last_index > 0) {
          web::NavigationItem* prev_item =
              nav_manager->GetItemAtIndex(last_index - 1);
          if (prev_item) {
            CobrowseContext* prev_context =
                [[CobrowseContext alloc] initWithURL:prev_item->GetURL()];
            if (ShouldAcceptContextUpdate(prev_context)) {
              new_context = prev_context;
            }
          }
        }
      }

      new_context.entrypoint = AssistantAimEntrypoint::kAimSrpLinkTap;
      SetCobrowseContext(new_context);
    }
  }
}

bool CobrowseBrowserAgent::IsSessionActive() {
  return is_session_active_;
}

void CobrowseBrowserAgent::SetSessionActive(bool active) {
  if (is_session_active_ == active) {
    return;
  }
  is_session_active_ = active;

  if (active && last_auto_dismissal_.has_value()) {
    const base::TimeDelta elapsed =
        base::TimeTicks::Now() - last_auto_dismissal_->timestamp;
    if (elapsed <= kReopenAfterAutoDismissalWindow) {
      base::UmaHistogramMediumTimes(
          kAssistantAimTimeToReopenAfterAutoDismissalHistogram, elapsed);
      base::UmaHistogramMediumTimes(last_auto_dismissal_->reopen_histogram,
                                    elapsed);
    }
    last_auto_dismissal_.reset();
  }
  SceneState* scene_state = browser_->GetSceneState();
  if (!scene_state || scene_state.sceneSessionID.empty() ||
      (active && IsEphemeralBottomSheetEnabled())) {
    return;
  }

  ScopedDictPrefUpdate update(browser_->GetProfile()->GetPrefs(),
                              prefs::kCobrowseSessionActiveMap);
  if (!active) {
    update->Remove(scene_state.sceneSessionID);
    browser_->GetProfile()->GetPrefs()->CommitPendingWrite();
    return;
  }

  update->Set(scene_state.sceneSessionID, BuildSessionPrefDict(context_));
  browser_->GetProfile()->GetPrefs()->CommitPendingWrite();
}

void CobrowseBrowserAgent::TerminateSession(
    AssistantAimDismissalReason reason) {
  if (std::optional<std::string_view> reopen_histogram =
          is_session_active_
              ? AssistantAimReopenHistogramForDismissalReason(reason)
              : std::nullopt;
      reopen_histogram.has_value()) {
    last_auto_dismissal_ = AutoDismissal{
        .timestamp = base::TimeTicks::Now(),
        .reopen_histogram = *reopen_histogram,
    };
  } else {
    // Clear any stale auto-dismissal state on non-automatic or inactive
    // termination (e.g., `kEligibilityRevoked` or `kStartSurfaceTimeout`).
    last_auto_dismissal_.reset();
  }

  if (is_session_active_) {
    CommandDispatcher* dispatcher = browser_->GetCommandDispatcher();
    if ([dispatcher dispatchingForProtocol:@protocol(SceneCommands)]) {
      id<SceneCommands> scene_commands_handler =
          HandlerForProtocol(dispatcher, SceneCommands);
      [scene_commands_handler closeAssistantWithReason:reason];
    }
  }

  SetSessionActive(false);
  context_ = nil;
  recorded_preserved_events_.Clear();

  SceneState* scene_state = browser_->GetSceneState();
  if (scene_state && !scene_state.sceneSessionID.empty()) {
    ScopedDictPrefUpdate update(browser_->GetProfile()->GetPrefs(),
                                prefs::kCobrowseSessionActiveMap);
    update->Remove(scene_state.sceneSessionID);
    browser_->GetProfile()->GetPrefs()->CommitPendingWrite();
  }
}

void CobrowseBrowserAgent::RecordEphemeralPreservedEvent(
    AssistantAimEphemeralPreservedEvent event) {
  if (!IsEphemeralBottomSheetEnabled() || !is_session_active_ ||
      recorded_preserved_events_.Has(event)) {
    return;
  }
  recorded_preserved_events_.Put(event);
  base::UmaHistogramEnumeration(kAssistantAimEphemeralPreservedEventHistogram,
                                event);
}

void CobrowseBrowserAgent::OnEligibilityChanged() {
  if (!IsAimCobrowseEligible(browser_->GetProfile())) {
    TerminateSession(AssistantAimDismissalReason::kEligibilityRevoked);
  }
}

bool CobrowseBrowserAgent::ShouldHideAssistantForWebState(
    web::WebState* web_state) {
  if (ui_state_provider_ &&
      ui_state_provider_->IsAssistantHiddenByUIState(web_state)) {
    return true;
  }
  return false;
}

bool CobrowseBrowserAgent::IsWebStateActive(web::WebState* web_state) {
  if (!browser_ || !browser_->GetWebStateList()) {
    return false;
  }
  return browser_->GetWebStateList()->GetActiveWebState() == web_state;
}

#pragma mark - TabsDependencyInstaller

void CobrowseBrowserAgent::OnWebStateInserted(web::WebState* web_state) {
  CobrowseTabHelper* tab_helper = CobrowseTabHelper::FromWebState(web_state);
  if (tab_helper) {
    tab_helper->SetDelegate(this);
    tab_helper->SetSceneCommandsHandler(
        HandlerForProtocol(browser_->GetCommandDispatcher(), SceneCommands));
  }
}

void CobrowseBrowserAgent::OnWebStateRemoved(web::WebState* web_state) {
  CobrowseTabHelper* tab_helper = CobrowseTabHelper::FromWebState(web_state);
  if (tab_helper) {
    tab_helper->SetDelegate(nullptr);
    tab_helper->SetSceneCommandsHandler(nil);
  }
}

void CobrowseBrowserAgent::OnWebStateDeleted(web::WebState* web_state) {
  // Nothing to do.
}

void CobrowseBrowserAgent::OnActiveWebStateChanged(web::WebState* old_active,
                                                   web::WebState* new_active) {
  // Handled in `WebStateListDidChange` so the dismissal reason can distinguish
  // tab switches, new tabs, and closed tabs.
}

#pragma mark - WebStateListObserver

void CobrowseBrowserAgent::WebStateListDidChange(
    WebStateList* web_state_list,
    const WebStateListChange& change,
    const WebStateListStatus& status) {
  // Ignore background tab mutations (e.g., opening a tab in the background or
  // background tab sync updates); only dismiss when the active tab changes.
  if (!status.active_web_state_change() || !IsEphemeralBottomSheetEnabled() ||
      !is_session_active_) {
    return;
  }

  AssistantAimDismissalReason reason = AssistantAimDismissalReason::kTabSwitch;
  switch (change.type()) {
    case WebStateListChange::Type::kInsert:
      reason = AssistantAimDismissalReason::kNewTab;
      break;
    case WebStateListChange::Type::kDetach:
      reason = change.As<WebStateListChangeDetach>().is_closing()
                   ? AssistantAimDismissalReason::kTabClosed
                   : AssistantAimDismissalReason::kTabSwitch;
      break;
    case WebStateListChange::Type::kReplace:
      // Replacing the active WebState (e.g., prerender activation) represents
      // an in-tab navigation.
      reason = AssistantAimDismissalReason::kWebpageNavigation;
      break;
    case WebStateListChange::Type::kStatusOnly:
    case WebStateListChange::Type::kMove:
    case WebStateListChange::Type::kGroupCreate:
    case WebStateListChange::Type::kGroupVisualDataUpdate:
    case WebStateListChange::Type::kGroupMove:
    case WebStateListChange::Type::kGroupDelete:
      reason = AssistantAimDismissalReason::kTabSwitch;
      break;
  }
  TerminateSession(reason);
}

void CobrowseBrowserAgent::WebStateListDestroyed(WebStateList* web_state_list) {
  web_state_list_observation_.Reset();
}
