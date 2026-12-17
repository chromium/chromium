// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_COBROWSE_MODEL_COBROWSE_BROWSER_AGENT_H_
#define IOS_CHROME_BROWSER_COBROWSE_MODEL_COBROWSE_BROWSER_AGENT_H_

#import <optional>
#import <string_view>

#import "base/callback_list.h"
#import "base/containers/enum_set.h"
#import "base/scoped_observation.h"
#import "base/time/time.h"
#import "components/prefs/pref_change_registrar.h"
#import "ios/chrome/browser/cobrowse/model/cobrowse_tab_helper.h"
#import "ios/chrome/browser/cobrowse/shared/metrics/assistant_aim_metrics_constants.h"
#import "ios/chrome/browser/shared/model/browser/browser_user_data.h"
#import "ios/chrome/browser/shared/model/web_state_list/web_state_list_observer.h"
#import "ios/chrome/browser/tabs/model/tabs_dependency_installer.h"

class WebStateList;

@class CobrowseContext;
@class CobrowseSceneStateObserver;

// Browser agent that manages the CobrowseTabHelper delegate.
class CobrowseBrowserAgent : public BrowserUserData<CobrowseBrowserAgent>,
                             public CobrowseTabHelper::Delegate,
                             public TabsDependencyInstaller,
                             public WebStateListObserver {
 public:
  // Interface to be implemented by the UI layer to provide state information.
  class UIStateProvider {
   public:
    virtual ~UIStateProvider() = default;

    virtual bool IsAssistantHiddenByUIState(web::WebState* web_state) = 0;
  };

  ~CobrowseBrowserAgent() override;

  // Sets the provider for UI state information.
  void SetUIStateProvider(UIStateProvider* provider);

  // Returns the current Cobrowse context.
  CobrowseContext* GetCobrowseContext();

  // CobrowseTabHelper::Delegate:
  bool CanShowAssistantForWebState(web::WebState* web_state) override;
  void ConfigureAssistantContextForWebState(web::WebState* web_state) override;
  bool IsSessionActive() override;
  void SetSessionActive(bool active) override;
  bool ShouldHideAssistantForWebState(web::WebState* web_state) override;
  void SetCobrowseContext(CobrowseContext* context) override;
  bool IsWebStateActive(web::WebState* web_state) override;
  void TerminateSession(AssistantAimDismissalReason reason) override;
  void RecordEphemeralPreservedEvent(
      AssistantAimEphemeralPreservedEvent event) override;

  // TabsDependencyInstaller:
  void OnWebStateInserted(web::WebState* web_state) override;
  void OnWebStateRemoved(web::WebState* web_state) override;
  void OnWebStateDeleted(web::WebState* web_state) override;
  void OnActiveWebStateChanged(web::WebState* old_active,
                               web::WebState* new_active) override;

  // WebStateListObserver:
  void WebStateListDidChange(WebStateList* web_state_list,
                             const WebStateListChange& change,
                             const WebStateListStatus& status) override;
  void WebStateListDestroyed(WebStateList* web_state_list) override;

 private:
  friend class BrowserUserData<CobrowseBrowserAgent>;

  // Timestamp and trigger-specific histogram name of an automatic ephemeral
  // dismissal, used to measure how quickly users reopen the sheet.
  struct AutoDismissal {
    base::TimeTicks timestamp;
    std::string_view reopen_histogram;
  };

  explicit CobrowseBrowserAgent(Browser* browser);

  // Called when eligibility changes.
  void OnEligibilityChanged();

  // Returns true if the incoming context update should be accepted.
  // Explicitly rejects contexts originating from an empty query navigation
  // (e.g. q=&) which occur due to an upstream bug. Only reject if there
  // are no attached items and no server session tokens, as a user could
  // legitimately send an empty text query with an attachment or valid session
  // tokens.
  bool ShouldAcceptContextUpdate(CobrowseContext* context) const;

  // The provider for UI state information.
  raw_ptr<UIStateProvider> ui_state_provider_ = nullptr;

  // The context for the Cobrowse flow.
  __strong CobrowseContext* context_ = nil;

  // Whether a cobrowse session is currently active for this browser.
  bool is_session_active_ = false;

  // Preserved event types already recorded during the active session so each
  // type is logged at most once per session.
  base::EnumSet<AssistantAimEphemeralPreservedEvent,
                AssistantAimEphemeralPreservedEvent::kSameDocumentNavigation,
                AssistantAimEphemeralPreservedEvent::kMaxValue>
      recorded_preserved_events_;

  // Most recent automatic ephemeral dismissal, if any.
  std::optional<AutoDismissal> last_auto_dismissal_;

  // Observation of the browser's `WebStateList` to distinguish tab switches,
  // new tabs, and closed tabs for dismissal metrics.
  base::ScopedObservation<WebStateList, WebStateListObserver>
      web_state_list_observation_{this};

  // Subscription for eligibility changes.
  base::CallbackListSubscription eligibility_subscription_;

  // Registrar for observing preference changes.
  PrefChangeRegistrar pref_change_registrar_;

  // Observer for `SceneState` and `TabGridState` transitions. Terminates any
  // active cobrowse session when returning to foreground after the Start
  // Surface inactivity threshold has elapsed, or when entering the Tab Grid
  // with `kEphemeralBottomSheet` enabled.
  __strong CobrowseSceneStateObserver* scene_state_observer_ = nil;
};

#endif  // IOS_CHROME_BROWSER_COBROWSE_MODEL_COBROWSE_BROWSER_AGENT_H_
