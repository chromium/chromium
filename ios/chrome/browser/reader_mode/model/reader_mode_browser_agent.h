// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_READER_MODE_MODEL_READER_MODE_BROWSER_AGENT_H_
#define IOS_CHROME_BROWSER_READER_MODE_MODEL_READER_MODE_BROWSER_AGENT_H_

#import "base/observer_list.h"
#import "base/scoped_multi_source_observation.h"
#import "ios/chrome/browser/reader_mode/model/reader_mode_browser_agent_delegate.h"
#import "ios/chrome/browser/reader_mode/model/reader_mode_dependency_bridge.h"
#import "ios/chrome/browser/reader_mode/model/reader_mode_tab_helper.h"
#import "ios/chrome/browser/shared/model/browser/browser_user_data.h"
#import "ios/chrome/browser/tabs/model/tabs_dependency_installer.h"

// Observes the WebStateList of the associated browser and ensures the Reader
// mode UI is presented and dismissed accordingly when there is a new active
// WebState or when Reader mode content becomes available/unavailable in the
// currently active WebState.
class ReaderModeBrowserAgent final
    : public BrowserUserData<ReaderModeBrowserAgent>,
      public TabsDependencyInstaller,
      public ReaderModeTabHelper::Observer {
 public:
  class Observer : public base::CheckedObserver {
   public:
    virtual void OnReaderModeContentShown(ReaderModeBrowserAgent* agent) {}
    virtual void OnReaderModeContentHidden(ReaderModeBrowserAgent* agent) {}
    virtual void ReaderModeBrowserAgentDestroyed(
        ReaderModeBrowserAgent* agent) {}

   protected:
    ~Observer() override = default;
  };

  ReaderModeBrowserAgent(const ReaderModeBrowserAgent&) = delete;
  ReaderModeBrowserAgent& operator=(const ReaderModeBrowserAgent&) = delete;

  ~ReaderModeBrowserAgent() final;

  // Adds and removes observers.
  void AddObserver(Observer* observer);
  void RemoveObserver(Observer* observer);

  // Sets the `delegate_`.
  void SetDelegate(id<ReaderModeBrowserAgentDelegate> delegate);

 private:
  friend class BrowserUserData<ReaderModeBrowserAgent>;

  explicit ReaderModeBrowserAgent(Browser* browser);

  // Helper returning the active WebState in the browser.
  web::WebState* GetActiveWebState();
  // Returns the ReaderModeTabHelper of the active WebState.
  ReaderModeTabHelper* GetActiveReaderModeTabHelper();

  // Show/hide the Reader mode UI.
  void ShowReaderModeUI(BOOL animated);
  void HideReaderModeUI(BOOL animated);

  // Updates any handlers that rely on the non-Reading mode web state when the
  // Reading mode web state has changed.
  void UpdateHandlersOnActiveWebState();

  // TabsDependencyInstaller methods.
  void OnWebStateInserted(web::WebState* web_state) final;
  void OnWebStateRemoved(web::WebState* web_state) final;
  void OnWebStateDeleted(web::WebState* web_state) final;
  void OnActiveWebStateChanged(web::WebState* old_active,
                               web::WebState* new_active) final;

  // ReaderModeTabHelper::Observer methods.
  void ReaderModeWebStateDidLoadContent(ReaderModeTabHelper* tab_helper,
                                        web::WebState* web_state) final;
  void ReaderModeWebStateWillBecomeUnavailable(
      ReaderModeTabHelper* tab_helper,
      web::WebState* web_state,
      ReaderModeDeactivationReason reason) final;
  void ReaderModeDistillationFailed(ReaderModeTabHelper* tab_helper) final;
  void ReaderModeTabHelperDestroyed(ReaderModeTabHelper* tab_helper,
                                    web::WebState* web_state) final;

  base::ScopedMultiSourceObservation<ReaderModeTabHelper,
                                     ReaderModeTabHelper::Observer>
      reader_mode_tab_helper_scoped_observation_{this};

  // The delegate for this agent.
  __weak id<ReaderModeBrowserAgentDelegate> delegate_;
  base::ObserverList<Observer> observers_;
  ReaderModeDependencyBridge bridge_;
};

#endif  // IOS_CHROME_BROWSER_READER_MODE_MODEL_READER_MODE_BROWSER_AGENT_H_
