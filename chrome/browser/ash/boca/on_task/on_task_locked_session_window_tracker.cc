// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ash/boca/on_task/on_task_locked_session_window_tracker.h"

#include <algorithm>
#include <cstddef>
#include <memory>
#include <string>
#include <utility>

#include "ash/boca/on_task/on_task_pod_controller.h"
#include "ash/constants/ash_features.h"
#include "ash/constants/notifier_catalogs.h"
#include "ash/public/cpp/shell_window_ids.h"
#include "ash/shell.h"
#include "ash/webui/boca_ui/url_constants.h"
#include "ash/wm/screen_pinning_controller.h"
#include "ash/wm/window_state.h"
#include "base/containers/flat_set.h"
#include "base/containers/span.h"
#include "base/functional/bind.h"
#include "base/task/sequenced_task_runner.h"
#include "chrome/browser/ash/boca/on_task/on_task_locked_controller.h"
#include "chrome/browser/ash/boca/on_task/on_task_pod_controller_impl.h"
#include "chrome/browser/ui/ash/system_web_apps/system_web_app_ui_utils.h"
#include "chrome/browser/ui/chromeos/locked_state/locked_state_controller.h"
#include "chrome/common/chrome_features.h"
#include "chromeos/ash/components/boca/boca_metrics_util.h"
#include "chromeos/ash/components/boca/boca_role_util.h"
#include "chromeos/ash/components/boca/boca_window_observer.h"
#include "chromeos/ash/components/boca/on_task/notification_constants.h"
#include "chromeos/ash/components/boca/on_task/on_task_notifications_manager.h"
#include "chromeos/ash/components/boca/proto/bundle.pb.h"
#include "chromeos/ash/components/browser_context_helper/browser_context_helper.h"
#include "chromeos/ash/components/browser_delegate/browser_controller.h"
#include "chromeos/ash/components/browser_delegate/browser_delegate.h"
#include "chromeos/ash/components/system_web_apps/system_web_app_type.h"
#include "chromeos/resources/grit/chromeos_strings.h"
#include "components/policy/core/browser/url_list/url_blocklist_manager.h"
#include "components/sessions/content/session_tab_helper.h"
#include "components/sessions/core/session_id.h"
#include "content/public/browser/browser_thread.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_entry.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/page.h"
#include "content/public/browser/webid/identity_credential_source.h"
#include "net/base/registry_controlled_domains/registry_controlled_domain.h"
#include "ui/aura/window.h"
#include "ui/aura/window_tracker.h"
#include "ui/base/l10n/l10n_util.h"
#include "url/gurl.h"

namespace {

// Maximum number of top-level navigations allowed during an in-tab auth flow
// (e.g., SP -> broker -> municipal IdP -> login/MFA -> broker ACS -> SP ACS)
// before falling back to normal blocklist enforcement.
constexpr size_t kMaxInTabAuthFlowNavigations = 8;

void RecordAuthParticipant(base::flat_set<GURL>& participant_urls,
                           const GURL& url) {
  if (url.SchemeIsHTTPOrHTTPS()) {
    participant_urls.insert(url.GetWithEmptyPath());
  }
}

bool IsVisitedAuthParticipant(const base::flat_set<GURL>& participant_urls,
                              const GURL& url) {
  return std::ranges::any_of(
      participant_urls, [&url](const GURL& participant_url) {
        return OnTaskBlocklist::IsURLInDomain(url, participant_url);
      });
}

}  // namespace

LockedSessionWindowTracker::LockedSessionWindowTracker(
    std::unique_ptr<OnTaskBlocklist> on_task_blocklist,
    content::BrowserContext* context)
    : on_task_blocklist_(std::move(on_task_blocklist)),
      is_consumer_profile_(ash::boca_util::IsConsumer(
          ash::BrowserContextHelper::Get()->GetUserByBrowserContext(context))),
      notifications_manager_(ash::boca::OnTaskNotificationsManager::Create()) {
  // Set up window tracker to observe app instances only on consumer devices.
  // This will enable us to filter out unmanaged app instances.
  if (is_consumer_profile_) {
    browser_controller_observation_.Observe(
        ash::BrowserController::GetInstance());
  }
}

LockedSessionWindowTracker::~LockedSessionWindowTracker() {
  if (is_consumer_profile_) {
    browser_controller_observation_.Reset();
  }
  CleanupWindowTracker();
}

void LockedSessionWindowTracker::AddObserver(
    ash::boca::BocaWindowObserver* observer) {
  if (!observers_.HasObserver(observer)) {
    observers_.AddObserver(observer);
  }
}

void LockedSessionWindowTracker::RemoveObserver(
    ash::boca::BocaWindowObserver* observer) {
  observers_.RemoveObserver(observer);
}

void LockedSessionWindowTracker::InitializeBrowserInfoForTracking(
    ash::BrowserDelegate* browser) {
  if (browser_ && browser_ != browser) {
    CleanupWindowTracker();
  }
  if (!browser || browser == browser_) {
    return;
  }
  browser_ = browser;
  tab_observation_.Observe(ash::BrowserController::GetInstance());
  active_tab_observer_.Observe(browser_->GetActiveWebContents());

  if (ash::features::IsBocaOnTaskPodEnabled()) {
    on_task_pod_controller_ =
        std::make_unique<ash::OnTaskPodControllerImpl>(browser_);
  }
}

void LockedSessionWindowTracker::RefreshUrlBlocklist() {
  if (!browser_ || !browser_->GetActiveWebContents() ||
      !browser_->GetActiveWebContents()->GetLastCommittedURL().is_valid()) {
    return;
  }

  on_task_blocklist_->RefreshForUrlBlocklist(browser_->GetActiveWebContents());
}

void LockedSessionWindowTracker::set_oauth_in_progress(
    bool in_progress,
    ash::BrowserDelegate* browser) {
  if (in_progress && !oauth_in_progress_) {
    ash::boca::RecordOnTaskOAuthTriggered();
  }
  oauth_in_progress_ = in_progress;
  if (in_progress && browser &&
      browser->GetType() == ash::BrowserType::kAppPopup) {
    authorized_oauth_browser_ = browser;
  }
}

bool LockedSessionWindowTracker::HasTabAuthFlow(
    const content::WebContents* tab) const {
  if (!tab) {
    return false;
  }
  const SessionID tab_id = sessions::SessionTabHelper::IdForTab(tab);
  return tab_id.is_valid() && tab_auth_flows_.contains(tab_id);
}

bool LockedSessionWindowTracker::OnAuthFlowStarted(
    content::WebContents* tab,
    ash::BrowserDelegate* browser,
    const GURL& auth_provider_url,
    base::span<const GURL> initial_participants) {
  if (browser && browser->GetType() == ash::BrowserType::kAppPopup) {
    set_oauth_in_progress(true, browser);
    return true;
  }
  if (!tab || !auth_provider_url.SchemeIsHTTPOrHTTPS()) {
    return false;
  }
  if (on_task_blocklist_->GetRestrictionLevelForTab(tab) ==
      ::boca::LockedNavigationOptions::OPEN_NAVIGATION) {
    return true;
  }
  const SessionID tab_id = sessions::SessionTabHelper::IdForTab(tab);
  if (!tab_id.is_valid()) {
    return false;
  }
  auto it = tab_auth_flows_.find(tab_id);
  if (it == tab_auth_flows_.end()) {
    const GURL committed_url = tab->GetLastCommittedURL();
    TabAuthFlowState state;
    state.auth_provider_url = auth_provider_url;
    state.initiator_url =
        committed_url != auth_provider_url ? committed_url : GURL();
    for (const GURL& participant_url : initial_participants) {
      RecordAuthParticipant(state.participant_urls, participant_url);
    }
    RecordAuthParticipant(state.participant_urls, auth_provider_url);
    tab_auth_flows_.emplace(tab_id, std::move(state));
    return true;
  }
  if (it->second.navigation_count >= kMaxInTabAuthFlowNavigations) {
    return false;
  }
  ++it->second.navigation_count;
  it->second.auth_provider_url = auth_provider_url;
  for (const GURL& participant_url : initial_participants) {
    RecordAuthParticipant(it->second.participant_urls, participant_url);
  }
  RecordAuthParticipant(it->second.participant_urls, auth_provider_url);
  return true;
}

bool LockedSessionWindowTracker::TryContinueAuthFlow(
    content::WebContents* tab,
    const ash::BrowserDelegate* browser,
    const GURL& url,
    bool is_auth_complete) {
  if (browser && browser->GetType() == ash::BrowserType::kAppPopup) {
    return is_auth_complete && oauth_in_progress_;
  }
  if (!tab || !url.SchemeIsHTTPOrHTTPS()) {
    return false;
  }
  const SessionID tab_id = sessions::SessionTabHelper::IdForTab(tab);
  if (!tab_id.is_valid()) {
    return false;
  }
  auto it = tab_auth_flows_.find(tab_id);
  if (it == tab_auth_flows_.end() ||
      it->second.navigation_count >= kMaxInTabAuthFlowNavigations) {
    return false;
  }
  if (is_auth_complete) {
    const bool is_return_target =
        IsAllowedAuthReturnTarget(tab, it->second, url);
    const bool is_visited_participant =
        !is_return_target &&
        IsVisitedAuthParticipant(it->second.participant_urls, url);
    if (!is_return_target && !is_visited_participant) {
      return false;
    }
    ++it->second.navigation_count;
    if (is_visited_participant) {
      it->second.auth_provider_url = url;
    }
    return true;
  }
  if (!it->second.auth_provider_url.is_valid() ||
      !OnTaskBlocklist::IsURLInDomain(url, it->second.auth_provider_url)) {
    return false;
  }
  ++it->second.navigation_count;
  it->second.auth_provider_url = url;
  RecordAuthParticipant(it->second.participant_urls, url);
  return true;
}

bool LockedSessionWindowTracker::IsAllowedAuthReturnTarget(
    content::WebContents* tab,
    const TabAuthFlowState& state,
    const GURL& url) const {
  if (!tab || !url.is_valid()) {
    return false;
  }
  const GURL original_url = on_task_blocklist_->GetOriginalURLForTab(tab);
  const GURL& initiator_url = state.initiator_url;
  if (on_task_blocklist_->IsTabRestrictionOneLevelDeep(tab)) {
    return (original_url.is_valid() &&
            OnTaskBlocklist::IsURLInDomain(url, original_url)) ||
           (initiator_url.is_valid() &&
            OnTaskBlocklist::IsURLInDomain(url, initiator_url));
  }
  if (on_task_blocklist_->GetURLBlocklistState(url, tab) ==
      policy::URLBlocklist::URLBlocklistState::URL_IN_ALLOWLIST) {
    return true;
  }
  // Under `BLOCK_NAVIGATION`, exact URL matching rejects same-host ACS
  // endpoints (e.g., `/saml/acs`) even though auth has returned to the SP.
  const ::boca::LockedNavigationOptions::NavigationType restriction =
      on_task_blocklist_->GetRestrictionLevelForTab(tab);
  return (restriction == ::boca::LockedNavigationOptions::BLOCK_NAVIGATION ||
          restriction ==
              ::boca::LockedNavigationOptions::NAVIGATION_TYPE_UNKNOWN) &&
         ((original_url.is_valid() &&
           url.GetHost() == original_url.GetHost()) ||
          (initiator_url.is_valid() &&
           url.GetHost() == initiator_url.GetHost()));
}

void LockedSessionWindowTracker::ClearTabAuthFlow(
    const content::WebContents* tab) {
  if (!tab) {
    return;
  }
  const SessionID tab_id = sessions::SessionTabHelper::IdForTab(tab);
  if (tab_id.is_valid()) {
    tab_auth_flows_.erase(tab_id);
  }
}

void LockedSessionWindowTracker::UpdateOrClearTabAuthFlowOnCommit(
    content::WebContents* tab,
    const GURL& committed_url,
    bool was_server_redirect) {
  if (!tab || !committed_url.is_valid()) {
    return;
  }
  const SessionID tab_id = sessions::SessionTabHelper::IdForTab(tab);
  if (!tab_id.is_valid()) {
    return;
  }
  const auto it = tab_auth_flows_.find(tab_id);
  if (it == tab_auth_flows_.end()) {
    return;
  }
  if (IsAllowedAuthReturnTarget(tab, it->second, committed_url)) {
    tab_auth_flows_.erase(it);
    return;
  }
  // Keep `auth_provider_url` and visited participants aligned with the
  // committed page when an active auth flow server-redirects to another host on
  // the same registrable domain (e.g., `broker.unilogin.dk/auth` ->
  // `login.unilogin.dk/signin`), so subsequent form submissions on the
  // redirected login page can proceed without re-pinning arbitrary cross-domain
  // redirects.
  if (was_server_redirect &&
      it->second.navigation_count < kMaxInTabAuthFlowNavigations &&
      committed_url.SchemeIsHTTPOrHTTPS() &&
      it->second.auth_provider_url.is_valid() &&
      net::registry_controlled_domains::SameDomainOrHost(
          committed_url, it->second.auth_provider_url,
          // Treat private hosting suffixes (e.g., appspot.com) as separate
          // domains so unrelated tenants are not grouped together.
          net::registry_controlled_domains::INCLUDE_PRIVATE_REGISTRIES)) {
    it->second.auth_provider_url = committed_url;
    RecordAuthParticipant(it->second.participant_urls, committed_url);
  }
}

void LockedSessionWindowTracker::MaybeCloseBrowser(
    ash::BrowserDelegate* browser) {
  CHECK(browser);
  pending_close_tasks_.erase(browser);

  // The browser window needs to be closed if:
  // 1. It is a duplicate instance of the Boca SWA outside the one being
  //    tracked.
  // 2. It is an unmanaged instance of the Boca SWA spawned through
  //    non-conventional means.
  // 3. It is not a Boca app instance and the tracking window happens to be in
  //    locked fullscreen mode.
  // 4. It is an oauth popup and the oauth operation has completed.
  //
  // The inverse checks below ensure we do not attempt to close the window if
  // they do not fall under any of the scenarios outlined above.
  if (browser == browser_) {
    // Same instance as the one being tracked. Skip close.
    return;
  }
  if (!browser_) {
    // New instance that has been prepared for OnTask but is not being tracked
    // yet. Skip close because it is a managed instance.
    if (::features::IsUseUnifiedLockedStateControllerEnabled()) {
      if (chromeos::LockedStateController::From(&browser->GetBrowser())
              ->IsLockedForOnTask()) {
        return;
      }
    } else {
      if (ash::boca::OnTaskLockedController::From(&browser->GetBrowser())
              ->is_locked_for_on_task()) {
        return;
      }
    }
  }
  if (browser->GetType() == ash::BrowserType::kAppPopup && oauth_in_progress_ &&
      browser == authorized_oauth_browser_) {
    // Authorized Oauth popup and oauth is still in progress. Skip close.
    return;
  }

  bool is_boca_app_instance =
      ash::IsBrowserForSystemWebApp(*browser, ash::SystemWebAppType::BOCA);

  if (browser_ &&
      !browser_->IsOnTaskState(ash::BrowserDelegate::OnTaskState::kLocked) &&
      !is_boca_app_instance) {
    // New instance that is not a Boca SWA instance and was spawned when the
    // Boca SWA instance being tracked is not in locked fullscreen mode. Skip
    // close.
    return;
  }
  if (!browser_ && !is_boca_app_instance) {
    // New instance that is not a Boca SWA instance and is spawned when there is
    // no Boca SWA instance being tracked. Skip close for now.
    return;
  }
  // Skip close warnings (`beforeunload`, downloads) so a close issued by this
  // tracker cannot be deferred or cancelled by the page.
  browser->SetSkipWarningUserOnClose(true);
  browser->Close();
}

void LockedSessionWindowTracker::MaybeCloseWebContents(
    base::WeakPtr<content::WebContents> weak_tab_ptr) {
  content::WebContents* const tab = weak_tab_ptr.get();
  if (!tab || tab->GetLastCommittedURL().is_valid() ||
      on_task_blocklist()->IsParentTab(tab)) {
    return;
  }
  if (browser_->GetWebContentsCount() > 1) {
    std::optional<size_t> index = browser_->GetIndexOfWebContents(tab);
    if (!index) {
      return;
    }
    on_task_blocklist()->RemoveChildFilter(tab);
    browser_->CloseWebContentsAt(*index,
                                 ash::BrowserDelegate::UserGesture::kNo);
  }
}

void LockedSessionWindowTracker::ObserveWebContents(
    content::WebContents* web_content) {
  Observe(web_content);
}

void LockedSessionWindowTracker::OnPauseModeChanged(bool paused) {
  CHECK(browser_, base::NotFatalUntil::M160);
  if (on_task_pod_controller_) {
    on_task_pod_controller_->OnPauseModeChanged(paused);
  }

  // Immersive mode is disabled when in pause mode to ensure users cannot switch
  // tabs. We keep the window property always set to restore the window to its
  // previously intended state.
  browser_->SetImmersiveAllowedWhileTrustedPinned(!paused);
}

void LockedSessionWindowTracker::set_can_start_navigation_throttle(
    bool is_ready) {
  CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M160);
  can_start_navigation_throttle_ = is_ready;
}

OnTaskBlocklist* LockedSessionWindowTracker::on_task_blocklist() {
  return on_task_blocklist_.get();
}

ash::BrowserDelegate* LockedSessionWindowTracker::browser() {
  return browser_;
}

bool LockedSessionWindowTracker::CanOpenNewPopup() {
  return can_open_new_popup_;
}

void LockedSessionWindowTracker::CleanupWindowTracker() {
  tab_observation_.Reset();
  active_tab_observer_.Observe(nullptr);
  if (on_task_blocklist_) {
    on_task_blocklist_->CleanupBlocklist();
  }
  on_task_pod_controller_.reset();

  browser_ = nullptr;
  can_open_new_popup_ = true;
  oauth_in_progress_ = false;
  authorized_oauth_browser_ = nullptr;
  tab_auth_flows_.clear();
  identity_credential_source_for_testing_ = nullptr;

  for (auto& observer : observers_) {
    observer.OnWindowTrackerCleanedup();
    RemoveObserver(&observer);
  }

  if (ash::Shell::HasInstance()) {
    ash::Shell::Get()
        ->screen_pinning_controller()
        ->SetAllowWindowStackingWithPinnedWindow(false);
  }
}

void LockedSessionWindowTracker::NotifyActiveTabChanged(
    const std::u16string& title) {
  for (auto& observer : observers_) {
    observer.OnActiveTabChanged(title);
  }
}

void LockedSessionWindowTracker::ShowURLBlockedToast() {
  ash::boca::OnTaskNotificationsManager::ToastCreateParams toast_create_params(
      ash::boca::kOnTaskUrlBlockedToastId,
      ash::ToastCatalogName::kOnTaskUrlBlocked,
      /*text_description_callback=*/
      base::BindRepeating([](base::TimeDelta countdown_period) {
        return l10n_util::GetStringUTF16(
            IDS_ON_TASK_URL_BLOCKED_NOTIFICATION_MESSAGE);
      }));
  notifications_manager_->CreateToast(std::move(toast_create_params));
}

// LockedSessionWindowTracker::ActiveTabWebContentsObserver Implementation
LockedSessionWindowTracker::ActiveTabWebContentsObserver::
    ActiveTabWebContentsObserver(LockedSessionWindowTracker* tracker)
    : tracker_(tracker) {}

LockedSessionWindowTracker::ActiveTabWebContentsObserver::
    ~ActiveTabWebContentsObserver() = default;

void LockedSessionWindowTracker::ActiveTabWebContentsObserver::
    DidFinishNavigation(content::NavigationHandle* navigation_handle) {
  if (!navigation_handle->IsInPrimaryMainFrame() ||
      !navigation_handle->HasCommitted()) {
    return;
  }
  tracker_->UpdateOrClearTabAuthFlowOnCommit(
      web_contents(), web_contents()->GetLastCommittedURL(),
      navigation_handle->WasServerRedirect());
  tracker_->RefreshUrlBlocklist();
  if (tracker_->on_task_pod_controller_) {
    tracker_->on_task_pod_controller_->OnPageNavigationContextChanged();
  }
  tracker_->NotifyActiveTabChanged(web_contents()->GetTitle());
}

void LockedSessionWindowTracker::ActiveTabWebContentsObserver::TitleWasSet(
    content::NavigationEntry* entry) {
  if (web_contents() && entry &&
      entry == web_contents()->GetController().GetLastCommittedEntry()) {
    tracker_->NotifyActiveTabChanged(web_contents()->GetTitle());
  }
}

ash::OnTaskPodController* LockedSessionWindowTracker::on_task_pod_controller() {
  if (!on_task_pod_controller_) {
    return nullptr;
  }
  return on_task_pod_controller_.get();
}

void LockedSessionWindowTracker::SetNotificationManagerForTesting(
    std::unique_ptr<ash::boca::OnTaskNotificationsManager>
        notifications_manager) {
  notifications_manager_ = std::move(notifications_manager);
}

void LockedSessionWindowTracker::SetIdentityCredentialSourceForTesting(
    content::webid::IdentityCredentialSource* source) {
  identity_credential_source_for_testing_ = source;
}

void LockedSessionWindowTracker::TriggerFedCmFederatedLoginCompletionForTesting(
    bool success) {
  OnFedCmFederatedLogin(success);
}

bool LockedSessionWindowTracker::IsTabAuthFlowInProgressForTesting(
    const content::WebContents* tab) const {
  if (!tab) {
    return false;
  }
  const SessionID tab_id = sessions::SessionTabHelper::IdForTab(tab);
  if (!tab_id.is_valid()) {
    return false;
  }
  const auto it = tab_auth_flows_.find(tab_id);
  return it != tab_auth_flows_.end() &&
         it->second.navigation_count < kMaxInTabAuthFlowNavigations;
}

void LockedSessionWindowTracker::OnTabInserted(ash::BrowserDelegate* browser,
                                               content::WebContents* contents) {
  if (browser != browser_) {
    return;
  }
  const SessionID tab_id = sessions::SessionTabHelper::IdForTab(contents);
  const GURL url = contents->GetVisibleURL();
  SessionID parent_tab_id = SessionID::InvalidValue();
  content::WebContents* const opener =
      contents->GetFirstWebContentsInLiveOriginalOpenerChain();
  if (opener) {
    parent_tab_id = sessions::SessionTabHelper::IdForTab(opener);
  } else {
    content::WebContents* const active_contents =
        active_tab_observer_.web_contents();
    // When new tabs are added, if there is no active tab or it is the boca app
    // homepage, then we set `parent_tab_id` to be invalid.
    if (active_contents && (active_contents->GetVisibleURL() !=
                            GURL(ash::boca::kChromeBocaAppUntrustedIndexURL))) {
      parent_tab_id = sessions::SessionTabHelper::IdForTab(active_contents);
    }
  }
  for (auto& observer : observers_) {
    observer.OnTabAdded(parent_tab_id, tab_id, url);
  }
}

void LockedSessionWindowTracker::OnTabRemoved(ash::BrowserDelegate* browser,
                                              content::WebContents* contents,
                                              bool will_delete) {
  if (browser != browser_) {
    return;
  }
  if (contents == active_tab_observer_.web_contents()) {
    active_tab_observer_.Observe(nullptr);
  }
  on_task_blocklist()->RemoveParentFilter(contents);
  on_task_blocklist()->RemoveChildFilter(contents);
  ClearTabAuthFlow(contents);
  const SessionID tab_id = sessions::SessionTabHelper::IdForTab(contents);
  for (auto& observer : observers_) {
    observer.OnTabRemoved(tab_id);
  }
}

void LockedSessionWindowTracker::OnActiveWebContentsChanged(
    ash::BrowserDelegate* browser,
    content::WebContents* old_contents,
    content::WebContents* new_contents,
    bool selection_only) {
  if (browser != browser_) {
    return;
  }
  active_tab_observer_.Observe(new_contents);
  RefreshUrlBlocklist();
  if (on_task_pod_controller_) {
    on_task_pod_controller_->OnPageNavigationContextChanged();
  }
  NotifyActiveTabChanged(new_contents->GetTitle());
}

// ash::BrowserController::Observer Implementation
void LockedSessionWindowTracker::OnBrowserClosed(
    ash::BrowserDelegate* browser) {
  pending_close_tasks_.erase(browser);
  if (browser == browser_) {
    // Notify not in workbook when boca closed.
    NotifyActiveTabChanged(l10n_util::GetStringUTF16(IDS_NOT_IN_CLASS_TOOLS));
    CleanupWindowTracker();  // Will reset `browser_`.
  }
  if (browser->GetType() == ash::BrowserType::kAppPopup) {
    ash::Shell::Get()
        ->screen_pinning_controller()
        ->SetAllowWindowStackingWithPinnedWindow(false);
    can_open_new_popup_ = true;
    oauth_in_progress_ = false;
    authorized_oauth_browser_ = nullptr;
  }
}

void LockedSessionWindowTracker::OnBrowserCreated(
    ash::BrowserDelegate* browser) {
  if (browser->GetType() == ash::BrowserType::kAppPopup) {
    ash::Shell::Get()
        ->screen_pinning_controller()
        ->SetAllowWindowStackingWithPinnedWindow(true);
    // Since this is called after the window is created, but before we set the
    // pinning controller to allow the popup window to be on top of the
    // pinned window, we need to explicitly move this `browser` to be on top.
    // Otherwise, the popup window would still be beneath the pinned window.
    aura::Window* const top_container =
        ash::Shell::GetContainer(ash::Shell::GetPrimaryRootWindow(),
                                 ash::kShellWindowId_AlwaysOnTopContainer);
    top_container->StackChildAtTop(browser->GetNativeWindow());
    can_open_new_popup_ = false;
  } else {
    EnsureMaybeCloseBrowserTaskPosted(browser);
  }
}

void LockedSessionWindowTracker::OnBrowserActivated(
    ash::BrowserDelegate* browser) {
  if (!browser || !browser_) {
    return;
  }

  if (browser != browser_) {
    if (browser->GetType() == ash::BrowserType::kNormal &&
        browser != authorized_oauth_browser_ &&
        browser_->IsOnTaskState(ash::BrowserDelegate::OnTaskState::kLocked)) {
      aura::Window* const window = browser->GetNativeWindow();
      if (window) {
        std::unique_ptr<aura::WindowTracker> tracker =
            std::make_unique<aura::WindowTracker>();
        tracker->Add(window);
        base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
            FROM_HERE, base::BindOnce(
                           [](std::unique_ptr<aura::WindowTracker> tracker) {
                             if (!tracker->windows().empty()) {
                               aura::Window* w = tracker->windows()[0];
                               auto* window_state = ash::WindowState::Get(w);
                               if (window_state) {
                                 window_state->Minimize();
                               }
                             }
                           },
                           std::move(tracker)));
      }
    }
    NotifyActiveTabChanged(l10n_util::GetStringUTF16(IDS_NOT_IN_CLASS_TOOLS));
    return;
  }
  if (!browser_->GetActiveWebContents()) {
    return;
  }
  NotifyActiveTabChanged(browser_->GetActiveWebContents()->GetTitle());
}

// content::WebContentsObserver Impl
void LockedSessionWindowTracker::DidFinishNavigation(
    content::NavigationHandle* navigation_handle) {
  ash::BrowserDelegate* const browser =
      ash::BrowserController::GetInstance()->GetBrowserForTab(
          navigation_handle->GetWebContents());
  if (!browser || !browser_) {
    return;
  }
  if (browser == browser_) {
    content::WebContents* const tab = navigation_handle->GetWebContents();
    if (navigation_handle->IsInPrimaryMainFrame() &&
        navigation_handle->HasCommitted()) {
      UpdateOrClearTabAuthFlowOnCommit(tab, tab->GetLastCommittedURL(),
                                       navigation_handle->WasServerRedirect());
    }
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE,
        base::BindOnce(&LockedSessionWindowTracker::MaybeCloseWebContents,
                       weak_pointer_factory_.GetWeakPtr(), tab->GetWeakPtr()));
  }
}

void LockedSessionWindowTracker::DidFinishLoad(
    content::RenderFrameHost* render_frame_host,
    const GURL& validated_url) {
  if (!render_frame_host->IsInPrimaryMainFrame()) {
    return;
  }
  ash::BrowserDelegate* const browser =
      ash::BrowserController::GetInstance()->GetBrowserForTab(
          content::WebContents::FromRenderFrameHost(render_frame_host));
  if (!browser || !browser_) {
    return;
  }
  if (browser != browser_) {
    if (browser->GetType() == ash::BrowserType::kAppPopup) {
      // Verify if there are pending FedCM oauth requests for tracking purposes.
      content::webid::IdentityCredentialSource* const source =
          GetIdentityCredentialSource(render_frame_host->GetPage());
      if (source && source->HasPendingRequest()) {
        set_oauth_in_progress(true, browser);
      }
    }
    EnsureMaybeCloseBrowserTaskPosted(browser);
  }
}

void LockedSessionWindowTracker::OnFedCmFederatedLogin(bool success) {
  set_oauth_in_progress(false, nullptr);
  if (web_contents()) {
    ash::BrowserDelegate* const browser =
        ash::BrowserController::GetInstance()->GetBrowserForTab(web_contents());
    if (browser && browser != browser_) {
      // Attempt to close the oauth popup window now that the oauth flow has
      // completed.
      EnsureMaybeCloseBrowserTaskPosted(browser);
    }
  }
}

void LockedSessionWindowTracker::EnsureMaybeCloseBrowserTaskPosted(
    ash::BrowserDelegate* browser) {
  if (pending_close_tasks_.contains(browser)) {
    return;
  }
  auto task = std::make_unique<base::CancelableOnceClosure>(
      base::BindOnce(&LockedSessionWindowTracker::MaybeCloseBrowser,
                     weak_pointer_factory_.GetWeakPtr(), browser));
  pending_close_tasks_.emplace(browser, std::move(task));
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, pending_close_tasks_[browser]->callback());
}

content::webid::IdentityCredentialSource*
LockedSessionWindowTracker::GetIdentityCredentialSource(content::Page& page) {
  if (identity_credential_source_for_testing_) {
    return identity_credential_source_for_testing_.get();
  }
  return content::webid::IdentityCredentialSource::FromPage(page);
}
