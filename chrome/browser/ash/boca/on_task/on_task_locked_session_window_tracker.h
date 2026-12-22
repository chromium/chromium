// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_ASH_BOCA_ON_TASK_ON_TASK_LOCKED_SESSION_WINDOW_TRACKER_H_
#define CHROME_BROWSER_ASH_BOCA_ON_TASK_ON_TASK_LOCKED_SESSION_WINDOW_TRACKER_H_

#include <cstddef>
#include <memory>

#include "base/cancelable_callback.h"
#include "base/containers/flat_set.h"
#include "base/containers/span.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/observer_list.h"
#include "base/scoped_observation.h"
#include "chromeos/ash/components/boca/on_task/on_task_blocklist.h"
#include "chromeos/ash/components/boca/on_task/on_task_notifications_manager.h"
#include "chromeos/ash/components/browser_delegate/browser_controller.h"
#include "components/keyed_service/core/keyed_service.h"
#include "components/sessions/core/session_id.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/browser_thread.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_observer.h"
#include "third_party/abseil-cpp/absl/container/flat_hash_map.h"
#include "url/gurl.h"

namespace content::webid {
class IdentityCredentialSource;
}

namespace ash {
class BrowserDelegate;
class OnTaskPodController;
}  // namespace ash

namespace ash::boca {
class BocaWindowObserver;
}

// This class is used to track the windows and tabs that are opened in the
// user's OnTask locked session. Only one browser window is allowed at a time to
// be tracked. Attempting to track another browser while there is one already
// tracked will reset the tracker and setup for the new browser. It will be used
// to block the navigation of the tabs that are not allowed to be opened in the
// locked session. Each tab has its set of rules as defined in the
// `OnTaskBlocklist` which determines what types of urls are allowed on a per
// tab basis. See `OnTaskBlocklist` for more details about what the restrictions
// are. All of these calls should be called from the main thread.
class LockedSessionWindowTracker : public KeyedService,
                                   public ash::BrowserController::Observer,
                                   public ash::BrowserController::TabObserver,
                                   public content::WebContentsObserver {
 public:
  LockedSessionWindowTracker(std::unique_ptr<OnTaskBlocklist> on_task_blocklist,
                             content::BrowserContext* context);
  LockedSessionWindowTracker(const LockedSessionWindowTracker&) = delete;
  LockedSessionWindowTracker& operator=(const LockedSessionWindowTracker&) =
      delete;
  ~LockedSessionWindowTracker() override;

  void AddObserver(ash::boca::BocaWindowObserver* observer);
  void RemoveObserver(ash::boca::BocaWindowObserver* observer);

  // Starts tracking the `browser` for navigation changes.
  void InitializeBrowserInfoForTracking(ash::BrowserDelegate* browser);

  // Displays a toast that indicates the URL was blocked.
  void ShowURLBlockedToast();

  // Updates the current blocklist with its appropriate restriction. This should
  // rarely be explicitly called except for when we start tracking a new browser
  // window. All other calls should come from active tab changes.
  // TODO: b/357139784 - Remove RefreshBlockList.
  void RefreshUrlBlocklist();

  // Checks to make sure this is the first time an OAuth popup has occurred.
  // This is to make sure popup retries don't try to reopen windows while older
  // popups are still open.
  bool CanOpenNewPopup();

  // Observe the web contents so that we can close any unintended popup windows
  // or new tabs that are opened when a navigation
  void ObserveWebContents(content::WebContents* web_content);

  // Callback triggered to configure the browsing instance and the OnTask pod
  // when entering or exiting pause mode.
  void OnPauseModeChanged(bool paused);

  bool can_start_navigation_throttle() {
    CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M160);
    return can_start_navigation_throttle_;
  }
  virtual void set_can_start_navigation_throttle(bool is_ready);

  bool oauth_in_progress() { return oauth_in_progress_; }
  void set_oauth_in_progress(bool in_progress, ash::BrowserDelegate* browser);

  // Returns whether `tab` currently has an active or exhausted in-tab auth
  // flow entry. Returns false if `tab` is null or has no valid session ID.
  bool HasTabAuthFlow(const content::WebContents* tab) const;

  // Records the start (or chained IdP handoff) of an auth flow for `tab` in
  // `browser` navigating to `auth_provider_url`.
  // - `browser` may be null, in which case the navigation is treated as an
  //   in-tab flow. When `browser` is non-null with type
  //   `ash::BrowserType::kAppPopup`, this marks popup auth in progress and
  //   retains `browser` in `authorized_oauth_browser_` until the popup closes
  //   or the tracker is cleaned up (ignoring `tab` and `initial_participants`).
  // - For non-popup navigations, `tab` may be null (returns false) and is not
  //   retained. Starts or advances bounded per-tab tracking (never bypassing
  //   sensitive URL checks) and records `auth_provider_url` plus any HTTP(S)
  //   `initial_participants` as visited flow participants. Returns false if
  //   `tab` is null, `auth_provider_url` is not HTTP(S), or the tab's hop
  //   budget is exhausted.
  bool OnAuthFlowStarted(content::WebContents* tab,
                         ash::BrowserDelegate* browser,
                         const GURL& auth_provider_url,
                         base::span<const GURL> initial_participants = {});

  // Attempts to allow a follow-up navigation to `url` as part of an active
  // auth flow for `tab` in `browser`. Neither `tab` nor `browser` is retained;
  // both may be null.
  // - When `browser` is non-null with type `ash::BrowserType::kAppPopup`,
  //   `tab` is ignored and this returns true iff `is_auth_complete` and
  //   `oauth_in_progress_` are both true.
  // - Otherwise (including when `browser` is null), returns false if `tab` is
  //   null, `url` is not HTTP(S), no flow is active for `tab`, or the per-tab
  //   hop limit is exhausted. When `is_auth_complete` is true, permits `url`
  //   only if it matches a previously visited flow participant or the tab's
  //   allowed return target; when false, permits only same-provider-domain
  //   in-tab hops.
  bool TryContinueAuthFlow(content::WebContents* tab,
                           const ash::BrowserDelegate* browser,
                           const GURL& url,
                           bool is_auth_complete);

  ash::OnTaskPodController* on_task_pod_controller();
  OnTaskBlocklist* on_task_blocklist();
  ash::BrowserDelegate* browser();

  // Test helpers:
  void SetNotificationManagerForTesting(
      std::unique_ptr<ash::boca::OnTaskNotificationsManager>
          notification_manager);
  void SetIdentityCredentialSourceForTesting(
      content::webid::IdentityCredentialSource* source);
  void TriggerFedCmFederatedLoginCompletionForTesting(bool success);
  bool IsTabAuthFlowInProgressForTesting(const content::WebContents* tab) const;

 private:
  // Observes the active tab's WebContents for title updates and page
  // navigations.
  class ActiveTabWebContentsObserver : public content::WebContentsObserver {
   public:
    explicit ActiveTabWebContentsObserver(LockedSessionWindowTracker* tracker);
    ~ActiveTabWebContentsObserver() override;

    using content::WebContentsObserver::Observe;

    // content::WebContentsObserver:
    void DidFinishNavigation(
        content::NavigationHandle* navigation_handle) override;
    void TitleWasSet(content::NavigationEntry* entry) override;

   private:
    const raw_ptr<LockedSessionWindowTracker> tracker_;
  };

  // ash::BrowserController::TabObserver:
  void OnTabInserted(ash::BrowserDelegate* browser,
                     content::WebContents* contents) override;
  void OnTabRemoved(ash::BrowserDelegate* browser,
                    content::WebContents* contents,
                    bool will_delete) override;
  void OnActiveWebContentsChanged(ash::BrowserDelegate* browser,
                                  content::WebContents* old_contents,
                                  content::WebContents* new_contents,
                                  bool selection_only) override;

  // ash::BrowserController::Observer:
  void OnBrowserCreated(ash::BrowserDelegate* browser) override;
  void OnBrowserActivated(ash::BrowserDelegate* browser) override;
  void OnBrowserClosed(ash::BrowserDelegate* browser) override;

  // content::WebContentsObserver Impl
  void DidFinishNavigation(
      content::NavigationHandle* navigation_handle) override;
  void DidFinishLoad(content::RenderFrameHost* render_frame_host,
                     const GURL& validated_url) override;
  void OnFedCmFederatedLogin(bool success) override;

  void MaybeCloseWebContents(base::WeakPtr<content::WebContents> weak_tab_ptr);
  void MaybeCloseBrowser(ash::BrowserDelegate* browser);
  void EnsureMaybeCloseBrowserTaskPosted(ash::BrowserDelegate* browser);

  content::webid::IdentityCredentialSource* GetIdentityCredentialSource(
      content::Page& page);

  struct TabAuthFlowState {
    // Active IdP/broker URL currently handling authentication for this tab.
    GURL auth_provider_url;
    // Last committed URL on the tab before the auth flow started.
    GURL initiator_url;
    // HTTP(S) origin URLs visited during this auth flow (e.g., an intermediate
    // SSO broker and downstream municipal IdP).
    base::flat_set<GURL> participant_urls;
    // Number of follow-up navigations consumed during this auth flow.
    size_t navigation_count = 0;
  };

  bool IsAllowedAuthReturnTarget(content::WebContents* tab,
                                 const TabAuthFlowState& state,
                                 const GURL& url) const;
  void ClearTabAuthFlow(const content::WebContents* tab);
  void UpdateOrClearTabAuthFlowOnCommit(content::WebContents* tab,
                                        const GURL& committed_url,
                                        bool was_server_redirect);
  void CleanupWindowTracker();
  void NotifyActiveTabChanged(const std::u16string& title);

  bool can_open_new_popup_ = true;
  bool can_start_navigation_throttle_ = true;
  bool oauth_in_progress_ = false;
  const std::unique_ptr<OnTaskBlocklist> on_task_blocklist_;
  const bool is_consumer_profile_;
  std::unique_ptr<ash::boca::OnTaskNotificationsManager> notifications_manager_;
  std::unique_ptr<ash::OnTaskPodController> on_task_pod_controller_;
  raw_ptr<ash::BrowserDelegate> browser_ = nullptr;
  raw_ptr<ash::BrowserDelegate> authorized_oauth_browser_ = nullptr;
  raw_ptr<content::webid::IdentityCredentialSource>
      identity_credential_source_for_testing_ = nullptr;
  base::ScopedObservation<ash::BrowserController,
                          ash::BrowserController::Observer>
      browser_controller_observation_{this};
  ActiveTabWebContentsObserver active_tab_observer_{this};
  base::ScopedObservation<ash::BrowserController,
                          ash::BrowserController::TabObserver>
      tab_observation_{this};
  absl::flat_hash_map<ash::BrowserDelegate*,
                      std::unique_ptr<base::CancelableOnceClosure>>
      pending_close_tasks_;
  absl::flat_hash_map<SessionID, TabAuthFlowState, SessionID::Hasher>
      tab_auth_flows_;
  base::ObserverList<ash::boca::BocaWindowObserver> observers_;
  base::WeakPtrFactory<LockedSessionWindowTracker> weak_pointer_factory_{this};
};

#endif  // CHROME_BROWSER_ASH_BOCA_ON_TASK_ON_TASK_LOCKED_SESSION_WINDOW_TRACKER_H_
