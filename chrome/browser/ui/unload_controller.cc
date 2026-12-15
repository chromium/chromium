// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/unload_controller.h"

#include <algorithm>
#include <utility>

#include "base/auto_reset.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/location.h"
#include "base/metrics/histogram_functions.h"
#include "base/task/single_thread_task_runner.h"
#include "chrome/browser/actor/actor_tab_close_skip_beforeunload_user_data.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/devtools/devtools_window.h"
#include "chrome/browser/download/download_core_service.h"
#include "chrome/browser/download/download_core_service_factory.h"
#include "chrome/browser/lifetime/application_lifetime_desktop.h"
#include "chrome/browser/lifetime/browser_shutdown.h"
#include "chrome/browser/sessions/session_service_base.h"
#include "chrome/browser/sessions/session_service_lookup.h"
#include "chrome/browser/sessions/tab_restore_service_factory.h"
#include "chrome/browser/ui/browser_commands.h"
#include "chrome/browser/ui/browser_live_tab_context.h"
#include "chrome/browser/ui/browser_manager_service.h"
#include "chrome/browser/ui/browser_tabstrip.h"
#include "chrome/browser/ui/browser_window.h"
#include "chrome/browser/ui/browser_window/public/browser_window_features.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface_iterator.h"
#include "chrome/browser/ui/browser_window/public/desktop_browser_window_capabilities.h"
#include "chrome/browser/ui/chrome_pages.h"
#include "chrome/browser/ui/tabs/tab_enums.h"
#include "chrome/browser/ui/tabs/tab_group_model.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/tabs/tab_strip_model_delegate.h"
#include "chrome/browser/ui/ui_features.h"
#include "chrome/browser/ui/web_applications/app_browser_controller.h"
#include "chrome/browser/ui/web_applications/web_app_tabbed_utils.h"
#include "chrome/browser/web_applications/policy/web_app_policy_manager.h"
#include "chrome/browser/web_applications/web_app_provider.h"
#include "chrome/browser/web_applications/web_app_tab_helper.h"
#include "chrome/common/chrome_features.h"
#include "components/keep_alive_registry/keep_alive_registry.h"
#include "components/performance_manager/public/priority/priority.h"
#include "components/sessions/core/session_id.h"
#include "components/sessions/core/tab_restore_service.h"
#include "components/tab_groups/tab_group_id.h"
#include "components/tabs/public/tab_group.h"
#include "components/tabs/public/tab_interface.h"
#include "components/webapps/common/web_app_id.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_process_host.h"
#include "content/public/browser/render_view_host.h"
#include "content/public/browser/web_contents.h"
#include "extensions/buildflags/buildflags.h"

#if BUILDFLAG(ENABLE_EXTENSIONS)
#include "chrome/browser/profiles/profile.h"
#include "extensions/browser/extension_registry.h"
#include "extensions/common/constants.h"
#endif  // (ENABLE_EXTENSIONS)

#if BUILDFLAG(IS_CHROMEOS)
#include "chrome/browser/ash/boca/on_task/on_task_locked_controller.h"
#include "chrome/browser/ui/chromeos/locked_state/locked_state_controller.h"
#endif  // BUILDFLAG(IS_CHROMEOS)

DEFINE_USER_DATA(UnloadController);

namespace {

// Returns a pair [last_window, last_window_for_profile] indicating if `browser`
// is the only browser in total and for this profile.
// Ignores browsers that are in the process of closing.
std::pair<bool, bool> IsLastWindow(const BrowserWindowInterface* browser) {
  bool last_window = true;
  bool last_window_for_profile = true;
  ForEachCurrentBrowserWindowInterfaceOrderedByActivation(
      [&](BrowserWindowInterface* other_browser) {
        // Don't count this browser window or any other in the process of
        // closing. Window closing may be delayed, and windows that are in the
        // process of closing don't count against our totals.
        if (other_browser == browser ||
            other_browser->capabilities()->IsAttemptingToCloseBrowser()) {
          return true;
        }

        last_window = false;

        if (other_browser->GetProfile() == browser->GetProfile()) {
          last_window_for_profile = false;
        }
        return last_window_for_profile;
      });

  return {last_window, last_window_for_profile};
}

}  // namespace

////////////////////////////////////////////////////////////////////////////////
// UnloadController, public:

// static
UnloadController* UnloadController::From(BrowserWindowInterface* browser) {
  return Get(browser->GetUnownedUserDataHost());
}

// static
const UnloadController* UnloadController::From(
    const BrowserWindowInterface* browser) {
  return Get(browser->GetUnownedUserDataHost());
}

bool UnloadController::HandleBeforeClose() {
  // If `force_skip_warning_user_on_close_` is true, then we should immediately
  // return true.
  if (force_skip_warning_user_on_close()) {
    return true;
  }

  // If the user needs to see one or more warnings, hold off closing the
  // browser.
  if (MaybeWarnBeforeClosing(base::BindOnce(
          &UnloadController::FinishWarnBeforeClosing, GetWeakPtr())) ==
      UnloadController::WarnBeforeClosingResult::kDoNotClose) {
    return false;
  }

  const BrowserWindowInterface::ClosingStatus close_status =
      GetBrowserClosingStatus();
  if (close_status == BrowserWindowInterface::ClosingStatus::kPermitted) {
    on_close_confirmed_.Reset();
    TransitionTo(State::kUnloadCompleted);
    return true;
  }

  if (close_status ==
      BrowserWindowInterface::ClosingStatus::kDeniedUnloadHandlersNeedTime) {
    switch (state_) {
      case State::kIdle:
        CHECK(tabs_needing_before_unload_fired_.empty());
        CHECK(tabs_needing_unload_fired_.empty());
        CHECK(on_close_confirmed_.is_null());
        tabs_needing_before_unload_fired_ = GetTabsNeedingBeforeUnloadFired();
        TransitionTo(State::kRunningBeforeUnloadForWindowClose);
        ProcessPendingTabs(false);
        break;
      case State::kBeforeUnloadConfirmed:
        // Multi-window shutdown (RunBeforeUnloadForShutdown) already confirmed
        // beforeunload for all tabs in this window and moved them to
        // tabs_needing_unload_fired_. Now BrowserCloseManager::CloseBrowsers()
        // is committing the window close, so advance to kRunningUnload to fire
        // their unload handlers (ClosePage).
        CHECK(!on_close_confirmed_.is_null());
        on_close_confirmed_.Reset();
        TransitionTo(State::kRunningUnload);
        ProcessPendingTabs(false);
        break;
      case State::kRunningBeforeUnloadForShutdown:
      case State::kRunningBeforeUnloadForWindowClose:
      case State::kRunningUnload:
        // Unload processing is already in progress; wait for it to complete.
        break;
      case State::kUnloadCompleted:
        NOTREACHED();
    }
  }

  NotifyWindowCloseCancelled(close_status);
  return false;
}

void UnloadController::OnWindowClosing() {
  // There may be situations where async tasks, such as
  // UnloadController::ProcessPendingTabs, may call into OnWindowClosing() after
  // deletion has already been scheduled and closed notifications have been
  // propagated. No-op in such cases to avoid duplicating browser-closed
  // handling.
  if (is_delete_scheduled_) {
    return;
  }

  if (!HandleBeforeClose()) {
    return;
  }

  // Don't use GetForProfileIfExisting here, we want to force creation of the
  // session service so that user can restore what was open.
  SessionServiceBase* service =
      GetAppropriateSessionServiceForProfile(browser_);

  if (service) {
    service->WindowClosing(browser_->GetSessionID());
  }

  sessions::TabRestoreService* tab_restore_service =
      TabRestoreServiceFactory::GetForProfile(browser_->GetProfile());

  const auto browser_type = browser_->GetType();
  bool notify_restore_service =
      (browser_type == BrowserWindowInterface::Type::TYPE_NORMAL) &&
      browser_->GetTabStripModel()->count();
#if defined(USE_AURA) || BUILDFLAG(IS_MAC)
  notify_restore_service |=
      (browser_type == BrowserWindowInterface::Type::TYPE_APP) ||
      (browser_type == BrowserWindowInterface::Type::TYPE_APP_POPUP);
#endif

  if (tab_restore_service && notify_restore_service) {
    tab_restore_service->BrowserClosing(BrowserLiveTabContext::From(browser_));
  }

  if (!browser_->GetTabStripModel()->empty()) {
    // Closing all the tabs results in eventually calling back to
    // OnWindowClosing() again.
    browser_->GetTabStripModel()->CloseAllTabs();
  } else {
    // If there are no tabs, then a task will be scheduled (by views) to delete
    // this Browser.
    OnWindowCloseComplete();
  }
}

UnloadController::UnloadController(BrowserWindowInterface* browser)
    : browser_(browser),
      scoped_unowned_user_data_(browser->GetUnownedUserDataHost(), *this),
      web_contents_collection_(this) {
  browser_->tab_strip_model()->AddObserver(this);
}

void UnloadController::AddTabUnloadHandler(
    std::unique_ptr<TabUnloadHandler> handler) {
  tab_unload_handlers_.push_back(std::move(handler));
}

UnloadController::~UnloadController() {
  browser_->tab_strip_model()->RemoveObserver(this);
}

bool UnloadController::ShouldRunUnloadListenerBeforeClosing(
    content::WebContents* web_contents) {
  return !force_skip_warning_user_on_close_ &&
         ShouldRunUnloadEventsHelper(web_contents);
}

bool UnloadController::RunUnloadListenerBeforeClosing(
    content::WebContents* web_contents) {
  return !force_skip_warning_user_on_close_ &&
         RunUnloadEventsHelper(web_contents);
}

bool UnloadController::IsTabClosable(const tabs::TabInterface* tab) const {
  if (force_skip_warning_user_on_close_) {
    return true;
  }
  if (!tab || !web_app::AppBrowserController::IsWebApp(browser_.get())) {
    return true;
  }
  const webapps::AppId* app_id =
      web_app::WebAppTabHelper::GetAppId(tab->GetContents());
  if (!app_id) {
    return true;
  }
  web_app::WebAppProvider* provider =
      web_app::WebAppProvider::GetForWebContents(tab->GetContents());
  return !provider ||
         !provider->policy_manager().IsPreventCloseEnabled(*app_id);
}

void UnloadController::BeforeUnloadFired(content::WebContents* web_contents,
                                         bool proceed,
                                         bool* proceed_to_fire_unload) {
  if ((browser_->GetType() == BrowserWindowInterface::Type::TYPE_DEVTOOLS) &&
      DevToolsWindow::HandleBeforeUnload(web_contents, proceed,
                                         proceed_to_fire_unload)) {
    return;
  }

  *proceed_to_fire_unload = BeforeUnloadFired(web_contents, proceed);
}

void UnloadController::CloseContents(content::WebContents* contents) {
  // Don't try to close the tab when the whole browser is being closed, since
  // that avoids the fast shutdown path where we just kill all the renderers.
  if (is_attempting_to_close_browser()) {
    ClearUnloadState(contents, true);
  }
  if (CanCloseContents(contents)) {
    chrome::CloseWebContents(browser_, contents, true);
  }
}

bool UnloadController::CanCloseContents(content::WebContents* contents) const {
  // In kIdle, kRunningBeforeUnloadForShutdown, and kBeforeUnloadConfirmed,
  // HandleBeforeClose() has not started closing this window
  // (RunBeforeUnloadForShutdown only runs beforeunload confirmation and never
  // calls ClosePage()), so any CanCloseContents() call is for an individual tab
  // close (e.g. window.close() or Cmd+W) and can proceed if the tab is
  // closable.
  //
  // Once HandleBeforeClose() starts closing this window
  // (kRunningBeforeUnloadForWindowClose, kRunningUnload, kUnloadCompleted),
  // return false before inspecting `contents` (which `ClearUnloadState()` in
  // `CloseContents()` may have already detached and destroyed via
  // `OnWindowClosing()` -> `CloseAllTabs()`). Keeping all tabs in TabStripModel
  // until `OnWindowClosing()` ensures `TabRestoreService` records the full
  // window and closes all tabs together via `TabStripModel::CloseAllTabs()`.
  switch (state_) {
    case State::kIdle:
    case State::kRunningBeforeUnloadForShutdown:
    case State::kBeforeUnloadConfirmed:
      break;
    case State::kRunningBeforeUnloadForWindowClose:
    case State::kRunningUnload:
    case State::kUnloadCompleted:
      return false;
  }

  if (!web_app::IsTabClosable(
          browser_->tab_strip_model(),
          browser_->tab_strip_model()->GetIndexOfWebContents(contents))) {
    return false;
  }

#if BUILDFLAG(IS_CHROMEOS)
  // Tabs cannot be closed when the app is locked for OnTask. Only relevant for
  // non-web browser scenarios.
  if (features::IsUseUnifiedLockedStateControllerEnabled()) {
    if (!chromeos::LockedStateController::From(browser_)
             ->GetCapabilities()
             .allow_tab_modification) {
      return false;
    }
  } else {
    if (ash::boca::OnTaskLockedController::From(browser_)
            ->is_locked_for_on_task()) {
      return false;
    }
  }
#endif

  return true;
}

bool UnloadController::ShouldRunUnloadEventsHelper(
    content::WebContents* contents) const {
  bool should_show_custom_confirmation = false;
  for (const auto& handler : tab_unload_handlers_) {
    if (handler->ShouldSkipBeforeUnload(contents)) {
      return false;
    }
    if (handler->ShouldShowCustomConfirmation(contents)) {
      should_show_custom_confirmation = true;
    }
  }
  // If |contents| is being inspected, devtools needs to intercept beforeunload
  // events.
  if (DevToolsWindow::GetInstanceForInspectedWebContents(contents) != nullptr) {
    return true;
  }
  return should_show_custom_confirmation;
}

bool UnloadController::RunUnloadEventsHelper(content::WebContents* contents) {
  // Skip custom confirmation and standard website beforeunload handling
  // when a handler requests it.
  TabUnloadHandler* handler_to_show = nullptr;
  for (const auto& handler : tab_unload_handlers_) {
    if (handler->ShouldSkipBeforeUnload(contents)) {
      return false;
    }
    if (!handler_to_show && handler->ShouldShowCustomConfirmation(contents)) {
      handler_to_show = handler.get();
    }
  }

  if (handler_to_show) {
    if (handler_to_show->ShowCustomConfirmation(
            contents,
            base::BindOnce(&UnloadController::OnCustomConfirmationClosed,
                           custom_confirmation_weak_factory_.GetWeakPtr(),
                           contents->GetWeakPtr()))) {
      return true;
    }
  }
#if BUILDFLAG(ENABLE_EXTENSIONS)
  // Don't run for extensions that are disabled or uninstalled; the tabs will
  // be killed if they make any network requests, and the extension shouldn't
  // be doing any work if it's removed.
  GURL url = contents->GetLastCommittedURL();
  if (url.SchemeIs(extensions::kExtensionScheme) &&
      !extensions::ExtensionRegistry::Get(browser_->GetProfile())
           ->enabled_extensions()
           .GetExtensionOrAppByURL(url)) {
    return false;
  }
#endif  // (ENABLE_EXTENSIONS)

  // Special case for when we quit an application. The devtools window can
  // close if it's beforeunload event has already fired which will happen due
  // to the interception of it's content's beforeunload.
  if (browser_->GetType() == BrowserWindowInterface::Type::TYPE_DEVTOOLS &&
      DevToolsWindow::HasFiredBeforeUnloadEventForDevToolsBrowser(browser_)) {
    return false;
  }

  // If there's a devtools window attached to |contents|,
  // we would like devtools to call its own beforeunload handlers first,
  // and then call beforeunload handlers for |contents|.
  // See DevToolsWindow::InterceptPageBeforeUnload for details.
  if (DevToolsWindow::InterceptPageBeforeUnload(contents)) {
    return true;
  }
  // If the WebContents is not connected yet, then there's no unload
  // handler we can fire even if the WebContents has an unload listener.
  // One case where we hit this is in a tab that has an infinite loop
  // before load.
  if (contents->NeedToFireBeforeUnloadOrUnloadEvents()) {
    // Inform PerformanceManager that the page is closing, so the priority of
    // its frames is boosted while beforeunload/unload handlers are running,
    // making page closing faster. This state may be reset in
    // BeforeUnloadFired() if page closing is aborted.
    performance_manager::priority::SetPageIsClosing(contents,
                                                    /*is_closing=*/true);

    // If the page has unload listeners, then we tell the renderer to fire
    // them. Once they have fired, we'll get a message back saying whether
    // to proceed closing the page or not, which sends us back to this method
    // with the NeedToFireBeforeUnloadOrUnloadEvents bit cleared.
    contents->DispatchBeforeUnload(false /* auto_cancel */);
    return true;
  }
  return false;
}

bool UnloadController::BeforeUnloadFired(content::WebContents* contents,
                                         bool proceed) {
  if (!proceed) {
    DevToolsWindow::OnPageCloseCanceled(contents);

    // Inform PerformanceManager that page close was aborted. Any priority boost
    // will be removed.
    performance_manager::priority::SetPageIsClosing(contents,
                                                    /*is_closing=*/false);

    std::optional<tab_groups::TabGroupId> group =
        browser_->tab_strip_model()->GetTabGroupForTab(
            browser_->tab_strip_model()->GetIndexOfWebContents(contents));
    if (group.has_value()) {
      TabGroup* const tab_group =
          browser_->tab_strip_model()->group_model()->GetTabGroup(
              group.value());
      if (tab_group->IsGroupClosing()) {
        browser_->tab_strip_model()->GroupCloseStopped(group.value());
      }
    }
  }

  if (!is_attempting_to_close_browser()) {
    if (!proceed) {
      contents->SetClosedByUserGesture(false);
      TabStripModel* const tab_strip_model = browser_->tab_strip_model();
      const int tab_index = tab_strip_model->GetIndexOfWebContents(contents);
      if (tab_index != TabStripModel::kNoTab) {
        tab_strip_model->NotifyTabCloseCancelled(
            tab_strip_model->GetTabAtIndex(tab_index)->GetHandle(),
            TabStripModelObserver::TabCloseCancelReason::kDeniedByUser);
      }
    }
    return proceed;
  }

  if (!proceed) {
    CancelWindowClose();
    contents->SetClosedByUserGesture(false);
    NotifyWindowCloseCancelled(
        BrowserWindowInterface::ClosingStatus::kDeniedByUser);
    return false;
  }

  if (RemoveFromSet(&tabs_needing_before_unload_fired_, contents)) {
    CHECK(state_ == State::kRunningBeforeUnloadForShutdown ||
          state_ == State::kRunningBeforeUnloadForWindowClose);
    // Now that beforeunload has fired, put the tab on the queue to fire
    // unload.
    tabs_needing_unload_fired_.insert(contents);
    ProcessPendingTabs(false);
    // We want to handle firing the unload event ourselves since we want to
    // fire all the beforeunload events before attempting to fire the unload
    // events should the user cancel closing the browser.
    return false;
  }

  return true;
}

BrowserWindowInterface::ClosingStatus
UnloadController::GetBrowserClosingStatus() const {
  if (IsUnclosableApp()) {
    return BrowserWindowInterface::ClosingStatus::kDeniedByPolicy;
  }

  if (HasCompletedUnloadProcessing()) {
    return BrowserWindowInterface::ClosingStatus::kPermitted;
  }

  // Special case for when we quit an application. The devtools window can
  // close if it's beforeunload event has already fired which will happen due
  // to the interception of it's content's beforeunload.
  if (browser_->GetType() == BrowserWindowInterface::Type::TYPE_DEVTOOLS &&
      DevToolsWindow::HasFiredBeforeUnloadEventForDevToolsBrowser(browser_)) {
    return BrowserWindowInterface::ClosingStatus::kPermitted;
  }

  switch (state_) {
    case State::kIdle:
      return TabsNeedBeforeUnloadFired()
                 ? BrowserWindowInterface::ClosingStatus::
                       kDeniedUnloadHandlersNeedTime
                 : BrowserWindowInterface::ClosingStatus::kPermitted;

    case State::kBeforeUnloadConfirmed:
      CHECK(tabs_needing_before_unload_fired_.empty());
      return tabs_needing_unload_fired_.empty()
                 ? BrowserWindowInterface::ClosingStatus::kPermitted
                 : BrowserWindowInterface::ClosingStatus::
                       kDeniedUnloadHandlersNeedTime;

    case State::kRunningBeforeUnloadForShutdown:
    case State::kRunningBeforeUnloadForWindowClose:
    case State::kRunningUnload:
      return BrowserWindowInterface::ClosingStatus::
          kDeniedUnloadHandlersNeedTime;

    case State::kUnloadCompleted:
      NOTREACHED();
  }
}

bool UnloadController::RunBeforeUnloadForShutdown(
    bool skip_beforeunload,
    const base::RepeatingCallback<void(bool)>& on_close_confirmed) {
  cancel_download_confirmation_state_ =
      CancelDownloadConfirmationState::kResponseReceived;
  // The devtools browser gets its beforeunload events as the results of
  // intercepting events from the inspected tab, so don't send them here as
  // well.
  if (browser_->GetType() == BrowserWindowInterface::Type::TYPE_DEVTOOLS ||
      HasCompletedUnloadProcessing() || state_ == State::kRunningUnload) {
    return false;
  }

  tabs_needing_before_unload_fired_ = GetTabsNeedingBeforeUnloadFired();
  if (tabs_needing_before_unload_fired_.empty()) {
    return false;
  }

  on_close_confirmed_ = on_close_confirmed;
  TransitionTo(State::kRunningBeforeUnloadForShutdown);

  ProcessPendingTabs(skip_beforeunload);
  return !skip_beforeunload;
}

void UnloadController::ResetBeforeUnloadForShutdown() {
  cancel_download_confirmation_state_ =
      CancelDownloadConfirmationState::kNotPrompted;
  if (state_ != State::kRunningBeforeUnloadForShutdown &&
      state_ != State::kBeforeUnloadConfirmed) {
    return;
  }
  CancelWindowClose();
  NotifyWindowCloseCancelled(
      BrowserWindowInterface::ClosingStatus::kDeniedByUser);
}

bool UnloadController::TabsNeedBeforeUnloadFired() const {
  return !GetTabsNeedingBeforeUnloadFired().empty();
}

UnloadController::UnloadListenerSet
UnloadController::GetTabsNeedingBeforeUnloadFired() const {
  if (!is_attempting_to_close_browser()) {
    CHECK(tabs_needing_unload_fired_.empty());
    CHECK(tabs_unload_in_flight_.empty());
  }

  UnloadListenerSet tabs_needing_beforeunload;
  for (int i = 0; i < browser_->tab_strip_model()->count(); ++i) {
    content::WebContents* const contents =
        browser_->tab_strip_model()->GetWebContentsAt(i);
    // Evaluate tab unload handlers (e.g., `ActorTaskUnloadHandler`) first.
    // If a handler indicates that beforeunload should be skipped for this tab
    // (for example, if the user already confirmed tab closure via a custom
    // task dialog), `should_skip` acts as a veto filter so that standard page
    // or DevTools beforeunload prompts are not triggered.
    bool should_skip = false;
    bool should_show_custom_confirmation = false;
    for (const auto& handler : tab_unload_handlers_) {
      if (handler->ShouldSkipBeforeUnload(contents)) {
        should_skip = true;
        break;
      }
      if (handler->ShouldShowCustomConfirmation(contents)) {
        should_show_custom_confirmation = true;
      }
    }
    const bool should_fire_beforeunload =
        !should_skip &&
        (contents->NeedToFireBeforeUnloadOrUnloadEvents() ||
         DevToolsWindow::NeedsToInterceptBeforeUnload(contents) ||
         should_show_custom_confirmation);
    // Note that we filter out tabs in `tabs_needing_unload_fired_` as they have
    // already had their BeforeUnload fired (and don't need it fired again
    // unless browser closing gets cancelled).
    if (!tabs_needing_unload_fired_.contains(contents) &&
        should_fire_beforeunload) {
      tabs_needing_beforeunload.insert(contents);
    }
  }
  return tabs_needing_beforeunload;
}

void UnloadController::CancelWindowClose() {
  // Note that this method may be called if closing was canceled in a number of
  // different ways, so is_attempting_to_close_browser() may be false. In that
  // case some of this code might not have an effect, but it's still useful to,
  // for example, call the notification(s).
  tabs_needing_before_unload_fired_.clear();
  for (const auto& it : tabs_needing_unload_fired_) {
    DevToolsWindow::OnPageCloseCanceled(it);
  }
  tabs_needing_unload_fired_.clear();

  for (int i = 0; i < browser_->tab_strip_model()->count(); ++i) {
    content::WebContents* contents_to_clear =
        browser_->tab_strip_model()->GetWebContentsAt(i);
    actor::ActorTabCloseSkipBeforeUnloadUserData::DeleteForWebContents(
        contents_to_clear);
  }

  const State previous_state = state_;
  base::RepeatingCallback<void(bool)> on_close_confirmed =
      std::move(on_close_confirmed_);
  TransitionTo(State::kIdle);
  if (previous_state == State::kRunningBeforeUnloadForShutdown ||
      previous_state == State::kBeforeUnloadConfirmed) {
    CHECK(!on_close_confirmed.is_null());
    std::move(on_close_confirmed).Run(false);
  } else {
    CHECK(on_close_confirmed.is_null());
  }

  chrome::OnClosingAllBrowsers(false);
}

////////////////////////////////////////////////////////////////////////////////
// UnloadController, WebContentsCollection::Observer implementation:

void UnloadController::RenderProcessGone(content::WebContents* web_contents,
                                         base::TerminationStatus status) {
  if (is_attempting_to_close_browser()) {
    ClearUnloadState(web_contents,
                     false);  // See comment for ClearUnloadState().
  }
  web_contents_collection_.StopObserving(web_contents);
}

////////////////////////////////////////////////////////////////////////////////
// UnloadController, TabStripModelObserver implementation:

void UnloadController::OnTabStripModelChanged(
    TabStripModel* tab_strip_model,
    const TabStripModelChange& change,
    const TabStripSelectionChange& selection) {
  std::vector<content::WebContents*> new_contents;
  std::vector<content::WebContents*> old_contents;

  if (change.type() == TabStripModelChange::kInserted) {
    for (const auto& contents : change.GetInsert()->contents) {
      new_contents.push_back(contents.contents);
    }
  } else if (change.type() == TabStripModelChange::kReplaced) {
    new_contents.push_back(change.GetReplace()->new_contents);
    old_contents.push_back(change.GetReplace()->old_contents);
  } else if (change.type() == TabStripModelChange::kRemoved) {
    for (const auto& contents : change.GetRemove()->contents) {
      old_contents.push_back(contents.contents);
    }
  }

  for (auto* contents : old_contents) {
    TabDetachedImpl(contents);
  }
  for (auto* contents : new_contents) {
    TabAttachedImpl(contents);
  }
}

void UnloadController::TabStripEmpty() {
  // Set state_ here, so that extensions, etc, do not attempt to add tabs to the
  // browser before it closes.
  if (state_ == State::kIdle) {
    TransitionTo(State::kUnloadCompleted);
  }
}

////////////////////////////////////////////////////////////////////////////////
// UnloadController, private:

void UnloadController::TransitionTo(State new_state) {
  switch (new_state) {
    case State::kIdle:
      // CancelWindowClose() may be called from any non-committed state (or
      // when already in kIdle).
      CHECK(state_ == State::kIdle ||
            state_ == State::kRunningBeforeUnloadForShutdown ||
            state_ == State::kBeforeUnloadConfirmed ||
            state_ == State::kRunningBeforeUnloadForWindowClose ||
            state_ == State::kUnloadCompleted);
      // kUnloadCompleted -> kIdle can happen when the last tab is closed
      // without going through the window close flow (e.g. Ctrl+W): the window
      // close triggered by Browser::TabStripEmpty() shows the in-progress
      // download warning (HandleBeforeClose()), and TabStripEmpty() below then
      // moves state_ to kUnloadCompleted while the warning is still open. If
      // the user cancels the warning, the window has not been closed, so it
      // must become usable again (see crbug.com/570186027).
      // TODO(crbug.com/570223950): Show the in-progress download warning
      // before the last tab is closed (like beforeunload, from TabStripModel)
      // so that a window close can no longer be cancelled after
      // TabStripEmpty(). Then kUnloadCompleted can be terminal again and this
      // transition removed.
      CHECK(state_ != State::kUnloadCompleted || !is_delete_scheduled_);
      CHECK(tabs_needing_before_unload_fired_.empty());
      CHECK(tabs_needing_unload_fired_.empty());
      CHECK(tabs_unload_in_flight_.empty());
      CHECK(on_close_confirmed_.is_null());
      break;

    case State::kRunningBeforeUnloadForShutdown:
      CHECK(state_ == State::kIdle ||
            state_ == State::kRunningBeforeUnloadForShutdown ||
            state_ == State::kBeforeUnloadConfirmed ||
            state_ == State::kRunningBeforeUnloadForWindowClose);
      CHECK(!tabs_needing_before_unload_fired_.empty());
      CHECK(tabs_unload_in_flight_.empty());
      CHECK(!on_close_confirmed_.is_null());
      break;

    case State::kBeforeUnloadConfirmed:
      CHECK_EQ(state_, State::kRunningBeforeUnloadForShutdown);
      CHECK(tabs_needing_before_unload_fired_.empty());
      CHECK(tabs_unload_in_flight_.empty());
      CHECK(!on_close_confirmed_.is_null());
      break;

    case State::kRunningBeforeUnloadForWindowClose:
      // Can transition from:
      // - kIdle: when HandleBeforeClose() starts a single-window close.
      // - kRunningBeforeUnloadForWindowClose / kRunningUnload /
      //   kUnloadCompleted: when all previously queued beforeunload and unload
      //   tabs have drained, and ProcessPendingTabs() re-scans the tab strip
      //   and finds a tab that dynamically registered a beforeunload handler
      //   while other tabs were closing. In particular, kUnloadCompleted ->
      //   kRunningBeforeUnloadForWindowClose can happen if a
      //   ProcessPendingTabs() task posted earlier via TabDetachedImpl() ->
      //   ClearUnloadState(..., /*process_now=*/false) runs after state_
      //   already reached kUnloadCompleted and discovers a newly registered
      //   beforeunload handler.
      CHECK(state_ == State::kIdle ||
            state_ == State::kRunningBeforeUnloadForWindowClose ||
            state_ == State::kRunningUnload ||
            state_ == State::kUnloadCompleted);
      CHECK(!tabs_needing_before_unload_fired_.empty());
      CHECK(tabs_unload_in_flight_.empty());
      break;

    case State::kRunningUnload:
      CHECK(state_ == State::kBeforeUnloadConfirmed ||
            state_ == State::kRunningBeforeUnloadForWindowClose ||
            state_ == State::kRunningUnload);
      CHECK(tabs_needing_before_unload_fired_.empty());
      CHECK(!tabs_needing_unload_fired_.empty());
      CHECK(on_close_confirmed_.is_null());
      if (unload_phase_start_time_.is_null()) {
        unload_phase_start_time_ = base::TimeTicks::Now();
      }
      break;

    case State::kUnloadCompleted:
      CHECK(state_ == State::kIdle || state_ == State::kBeforeUnloadConfirmed ||
            state_ == State::kRunningBeforeUnloadForWindowClose ||
            state_ == State::kRunningUnload ||
            state_ == State::kUnloadCompleted);
      CHECK(tabs_needing_before_unload_fired_.empty());
      CHECK(tabs_needing_unload_fired_.empty());
      CHECK(tabs_unload_in_flight_.empty());
      CHECK(on_close_confirmed_.is_null());
      if (!unload_phase_start_time_.is_null()) {
        base::UmaHistogramMediumTimes(
            "Browser.UnloadController.UnloadPhaseDuration",
            base::TimeTicks::Now() - unload_phase_start_time_);
      }
      break;
  }
  if (new_state != State::kRunningUnload) {
    unload_phase_start_time_ = base::TimeTicks();
  }
  state_ = new_state;
}

void UnloadController::TabAttachedImpl(content::WebContents* contents) {
  // If the tab crashes in the beforeunload or unload handler, it won't be
  // able to ack. But we know we can close it.
  web_contents_collection_.StartObserving(contents);
}

void UnloadController::TabDetachedImpl(content::WebContents* contents) {
  if (is_attempting_to_close_browser()) {
    ClearUnloadState(contents, false);
  }
  // TODO(crbug.com/40054609): This CHECK is only in place to diagnose a UAF
  // bug. This is both used to confirm that a WebContents* isn't being removed
  // from this set, and also if that hypothesis is correct turns a UAF into a
  // non-security crash.
  CHECK(tabs_needing_before_unload_fired_.find(contents) ==
        tabs_needing_before_unload_fired_.end());
  web_contents_collection_.StopObserving(contents);
}

void UnloadController::ProcessPendingTabs(bool skip_beforeunload) {
  if (is_dispatching_unload_) {
    CHECK(!skip_beforeunload);
    pending_reentrant_process_tabs_ = true;
    return;
  }

  // Cancel posted/queued ProcessPendingTabs task if there is any.
  weak_factory_.InvalidateWeakPtrs();

  if (!is_attempting_to_close_browser()) {
    // Because we might invoke this after a delay it's possible for the value of
    // is_attempting_to_close_browser() to have changed since we scheduled the
    // task.
    return;
  }

  // If the window close is committed and all previously queued beforeunload and
  // unload tabs have finished, re-scan the tab strip in case a tab registered a
  // new beforeunload handler while other tabs were closing. If none did, finish
  // closing the window; otherwise transition back to
  // `kRunningBeforeUnloadForWindowClose` and fall through to process those
  // tabs.
  //
  // Note: `state_` can also be `kUnloadCompleted` here if a
  // `ProcessPendingTabs()` task posted earlier via `TabDetachedImpl()` ->
  // `ClearUnloadState(..., /*process_now=*/false)` runs after `state_` already
  // reached `kUnloadCompleted`.
  if ((state_ == State::kRunningBeforeUnloadForWindowClose ||
       state_ == State::kRunningUnload || state_ == State::kUnloadCompleted) &&
      tabs_needing_before_unload_fired_.empty() &&
      tabs_needing_unload_fired_.empty()) {
    tabs_needing_before_unload_fired_ = GetTabsNeedingBeforeUnloadFired();
    if (tabs_needing_before_unload_fired_.empty()) {
      TransitionTo(State::kUnloadCompleted);
      CHECK(HasCompletedUnloadProcessing());
      UnloadController::From(browser_)->OnWindowClosing();
      return;
    }
    TransitionTo(State::kRunningBeforeUnloadForWindowClose);
  }

  if (skip_beforeunload) {
    tabs_needing_unload_fired_.insert(tabs_needing_before_unload_fired_.begin(),
                                      tabs_needing_before_unload_fired_.end());
    tabs_needing_before_unload_fired_.clear();
  }

  // 1. Process beforeunload tabs first.
  if (!tabs_needing_before_unload_fired_.empty()) {
    CHECK(state_ == State::kRunningBeforeUnloadForShutdown ||
          state_ == State::kRunningBeforeUnloadForWindowClose);
    content::WebContents* const web_contents =
        *(tabs_needing_before_unload_fired_.begin());
    // Null check render_view_host here as this gets called on a PostTask and
    // the tab's render_view_host may have been nulled out.
    if (web_contents->GetPrimaryMainFrame()->GetRenderViewHost()) {
      bool needs_custom_handling = false;
      for (const auto& handler : tab_unload_handlers_) {
        if (handler->ShouldSkipBeforeUnload(web_contents) ||
            handler->ShouldShowCustomConfirmation(web_contents)) {
          needs_custom_handling = true;
          break;
        }
      }

      if (needs_custom_handling) {
        performance_manager::priority::SetPageIsClosing(web_contents,
                                                        /*is_closing=*/true);

        if (!RunUnloadEventsHelper(web_contents)) {
          base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
              FROM_HERE,
              base::BindOnce(
                  [](base::WeakPtr<UnloadController> controller,
                     base::WeakPtr<content::WebContents> weak_contents) {
                    if (controller && weak_contents) {
                      controller->BeforeUnloadFired(weak_contents.get(), true);
                    }
                  },
                  weak_factory_.GetWeakPtr(), web_contents->GetWeakPtr()));
        }
      } else {
        // If there's a devtools window attached to |web_contents|,
        // we would like devtools to call its own beforeunload handlers first,
        // and then call beforeunload handlers for |web_contents|.
        // See DevToolsWindow::InterceptPageBeforeUnload for details.
        if (!DevToolsWindow::InterceptPageBeforeUnload(web_contents)) {
          // Inform PerformanceManager that the page is closing, so the priority
          // of its frames is boosted while beforeunload/unload handlers are
          // running, making page closing faster. This state may be reset in
          // BeforeUnloadFired() if page closing is aborted.
          performance_manager::priority::SetPageIsClosing(web_contents,
                                                          /*is_closing=*/true);

          web_contents->DispatchBeforeUnload(false /* auto_cancel */);
        }
      }
    } else {
      ClearUnloadState(web_contents, true);
    }
    return;
  }

  // 2. All beforeunload tabs have been processed. If we are in batched
  // shutdown (`RunBeforeUnloadForShutdown()`), transition to
  // `kBeforeUnloadConfirmed` and notify `on_close_confirmed_`.
  if (state_ == State::kRunningBeforeUnloadForShutdown) {
    TransitionTo(State::kBeforeUnloadConfirmed);
    if (!skip_beforeunload) {
      // Copy `on_close_confirmed_` to guard against re-entrancy, as running the
      // callback may synchronously invoke `HandleBeforeClose()` or
      // `ResetBeforeUnloadForShutdown()` and reset `on_close_confirmed_` (or
      // destroy `this`).
      base::RepeatingCallback<void(bool)> on_close_confirmed =
          on_close_confirmed_;
      on_close_confirmed.Run(true);
    }
    return;
  }

  if (state_ == State::kBeforeUnloadConfirmed) {
    CHECK(tabs_needing_before_unload_fired_.empty());
    return;
  }

  // 3. All beforeunload events have finished and `tabs_needing_unload_fired_`
  // is non-empty; transition to `kRunningUnload` and fire unload events
  // (in parallel when `kParallelUnloadDispatch` is enabled, or serially
  // otherwise).
  // TODO(ojan): We should add a call to browser_shutdown::OnShutdownStarting
  // somewhere around here so that we have accurate measurements of shutdown
  // time.
  TransitionTo(State::kRunningUnload);
  if (base::FeatureList::IsEnabled(features::kParallelUnloadDispatch)) {
    const size_t max_in_flight = features::kParallelUnloadMaxInFlight.Get();

    // Track main-frame renderer processes that already have an unload in
    // flight. Tabs sharing a renderer process run their handlers one after
    // another on one main thread while each ClosePage() starts its own 500 ms
    // timer, so dispatching them together makes them share one 500 ms budget.
    //
    // Progress is guaranteed: if nothing is in flight, no process is blocked,
    // so the first candidate is always selected. Every completion calls
    // ClearUnloadState() -> ProcessPendingTabs(), which selects the next tab
    // for that process. A synchronous completion inside the loop sets
    // `pending_reentrant_process_tabs_`, so the retry picks up skipped tabs.
    std::set<content::RenderProcessHost*> processes_in_flight;
    for (content::WebContents* const wc : tabs_unload_in_flight_) {
      processes_in_flight.insert(wc->GetPrimaryMainFrame()->GetProcess());
    }

    std::vector<base::WeakPtr<content::WebContents>> tabs_to_close;
    for (content::WebContents* const wc : tabs_needing_unload_fired_) {
      if (max_in_flight > 0 &&
          tabs_unload_in_flight_.size() + tabs_to_close.size() >=
              max_in_flight) {
        break;
      }
      if (tabs_unload_in_flight_.contains(wc)) {
        continue;
      }
      if (!processes_in_flight.insert(wc->GetPrimaryMainFrame()->GetProcess())
               .second) {
        continue;
      }
      tabs_to_close.push_back(wc->GetWeakPtr());
    }
    if (tabs_to_close.empty()) {
      return;
    }

    size_t dispatched = 0;
    {
      // Safe because `this` outlives the loop: browser deletion is posted,
      // never synchronous from ClosePage().
      base::AutoReset<bool> dispatching(&is_dispatching_unload_, true);
      for (const base::WeakPtr<content::WebContents>& weak_contents :
           tabs_to_close) {
        content::WebContents* const web_contents = weak_contents.get();
        if (!web_contents ||
            !tabs_needing_unload_fired_.contains(web_contents) ||
            !tabs_unload_in_flight_.insert(web_contents).second) {
          continue;
        }
        ++dispatched;
        DispatchUnload(web_contents);
      }
    }
    if (unload_batch_callback_for_testing_) {
      unload_batch_callback_for_testing_.Run(dispatched,
                                             tabs_unload_in_flight_.size());
    }
    if (pending_reentrant_process_tabs_) {
      pending_reentrant_process_tabs_ = false;
      ProcessPendingTabs(false);
    }
  } else {
    DispatchUnload(*(tabs_needing_unload_fired_.begin()));
  }
}

void UnloadController::DispatchUnload(content::WebContents* web_contents) {
  // Null check render_view_host here as this gets called on a PostTask and
  // the tab's render_view_host may have been nulled out.
  if (web_contents->GetPrimaryMainFrame()->GetRenderViewHost()) {
    web_contents->ClosePage();
  } else {
    ClearUnloadState(web_contents, /*process_now=*/true);
  }
}

bool UnloadController::HasCompletedUnloadProcessing() const {
  if (state_ == State::kUnloadCompleted) {
    CHECK(tabs_needing_before_unload_fired_.empty());
    CHECK(tabs_needing_unload_fired_.empty());
    return true;
  }
  return false;
}

bool UnloadController::RemoveFromSet(UnloadListenerSet* set,
                                     content::WebContents* web_contents) {
  CHECK(is_attempting_to_close_browser());

  auto iter = std::ranges::find(*set, web_contents);
  if (iter != set->end()) {
    set->erase(iter);
    return true;
  }
  return false;
}

void UnloadController::ClearUnloadState(content::WebContents* web_contents,
                                        bool process_now) {
  actor::ActorTabCloseSkipBeforeUnloadUserData::DeleteForWebContents(
      web_contents);
  if (is_attempting_to_close_browser()) {
    RemoveFromSet(&tabs_needing_before_unload_fired_, web_contents);
    RemoveFromSet(&tabs_needing_unload_fired_, web_contents);
    RemoveFromSet(&tabs_unload_in_flight_, web_contents);
    if (process_now) {
      ProcessPendingTabs(false);
    } else {
      // Do not post a new task if there is already any.
      if (weak_factory_.HasWeakPtrs()) {
        return;
      }
      base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
          FROM_HERE, base::BindOnce(&UnloadController::ProcessPendingTabs,
                                    weak_factory_.GetWeakPtr(), false));
    }
  }
}

void UnloadController::OnCustomConfirmationClosed(
    base::WeakPtr<content::WebContents> web_contents,
    bool confirmed) {
  if (!web_contents) {
    return;
  }
  if (is_attempting_to_close_browser()) {
    // A dialog from an earlier single-tab close can outlive the tab's pending
    // entry. Only answer for tabs this close still waits on.
    if (tabs_needing_before_unload_fired_.contains(web_contents.get())) {
      BeforeUnloadFired(web_contents.get(), confirmed);
    }
    return;
  }
  if (confirmed) {
    base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE,
        base::BindOnce(
            [](base::WeakPtr<content::WebContents> web_contents) {
              if (!web_contents) {
                return;
              }
              // Retrieve the tab host browser via TabInterface. This works both
              // when the tab remains in its original browser window and when it
              // has been dragged to another window while the confirmation
              // dialog was open.
              BrowserWindowInterface* browser = nullptr;
              if (tabs::TabInterface* tab =
                      tabs::TabInterface::GetFromContents(web_contents.get())) {
                browser = tab->GetBrowserWindowInterface();
              }
              if (browser && browser->GetTabStripModel()) {
                if (browser->GetTabStripModel()->GetIndexOfWebContents(
                        web_contents.get()) != TabStripModel::kNoTab) {
                  // Retry closing the tab in its current browser. The Actor
                  // confirmation tag is checked by the unload handlers.
                  browser->GetTabStripModel()->CloseWebContents(
                      web_contents.get(), TabCloseTypes::CLOSE_USER_GESTURE);
                }
              }
            },
            web_contents));
  } else {
    BeforeUnloadFired(web_contents.get(), false);
  }
}

bool UnloadController::IsUnclosableApp() const {
  if (!web_app::AppBrowserController::IsWebApp(browser_.get())) {
    return false;
  }

  content::WebContents* const active_web_contents =
      browser_->tab_strip_model()->GetActiveWebContents();
  if (!active_web_contents) {
    return false;
  }
  auto* const app_controller = web_app::AppBrowserController::From(browser_);
  return web_app::WebAppProvider::GetForWebContents(active_web_contents)
      ->policy_manager()
      .IsPreventCloseEnabled(app_controller->app_id());
}

UnloadController::WarnBeforeClosingResult
UnloadController::MaybeWarnBeforeClosing(
    WarnBeforeClosingCallback warn_callback) {
  // If the browser can close right away (we've indicated that we want to skip
  // before-unload handlers by setting `force_skip_warning_user_on_close_` to
  // true or there are no pending downloads we need to prompt about) then
  // there's no need to warn.
  if (force_skip_warning_user_on_close()) {
    return WarnBeforeClosingResult::kOkToClose;
  }

  // `CanCloseWithInProgressDownloads()` may trigger a modal dialog.
  bool can_close_with_downloads = CanCloseWithInProgressDownloads();
  if (can_close_with_downloads) {
    return WarnBeforeClosingResult::kOkToClose;
  }

  DCHECK(!warn_before_closing_callback_)
      << "Tried to close window during close warning; dialog should be modal.";
  warn_before_closing_callback_ = std::move(warn_callback);

  return WarnBeforeClosingResult::kDoNotClose;
}

UnloadController::DownloadCloseType
UnloadController::OkToCloseWithInProgressDownloads(
    int* num_downloads_blocking) const {
  CHECK(num_downloads_blocking, base::NotFatalUntil::M162);
  *num_downloads_blocking = 0;

  // If we're not running a full browser process with a profile manager
  // (testing), it's ok to close the browser.
  if (!g_browser_process->profile_manager()) {
    return DownloadCloseType::kOk;
  }

  int total_download_count =
      DownloadCoreService::BlockingShutdownCountAllProfiles();
  if (total_download_count == 0) {
    return DownloadCloseType::kOk;  // No downloads; can definitely close.
  }

  // Figure out how many windows are open total, and associated with this
  // profile, that are relevant for the ok-to-close decision.
  auto [last_window, last_window_for_profile] = IsLastWindow(browser_);

  // If there aren't any other windows, we're at browser shutdown,
  // which would cancel all current downloads.
  if (last_window) {
    *num_downloads_blocking = total_download_count;
    return DownloadCloseType::kBrowserShutdown;
  }

  // If there aren't any other windows on our profile, and we're an Incognito
  // or Guest profile, and there are downloads associated with that profile,
  // those downloads would be cancelled by our window (-> profile) close.
  // The profile's DownloadCoreService may already be torn down (e.g. during
  // OTR profile shutdown), in which case there's nothing left to block on.
  DownloadCoreService* download_core_service =
      DownloadCoreServiceFactory::GetForBrowserContext(browser_->GetProfile());
  if (last_window_for_profile && download_core_service &&
      (download_core_service->BlockingShutdownCount() > 0) &&
      (browser_->GetProfile()->IsPrimaryOTRProfileWithRegularParent() ||
       browser_->GetProfile()->IsGuestSession())) {
    *num_downloads_blocking = download_core_service->BlockingShutdownCount();
    return browser_->GetProfile()->IsGuestSession()
               ? DownloadCloseType::kLastWindowInGuestSession
               : DownloadCloseType::kLastWindowInIncognitoProfile;
  }

  // Those are the only conditions under which we will block shutdown.
  return DownloadCloseType::kOk;
}

bool UnloadController::CanCloseWithInProgressDownloads() {
#if BUILDFLAG(IS_MAC) || BUILDFLAG(IS_CHROMEOS)
  // On Mac and ChromeOS, non-incognito and non-Guest downloads can still
  // continue after window is closed.
  if (!browser_->GetProfile()->IsOffTheRecord()) {
    return true;
  }
#endif

  // If we've prompted, we need to hear from the user before we
  // can close.
  if (cancel_download_confirmation_state_ !=
      CancelDownloadConfirmationState::kNotPrompted) {
    return cancel_download_confirmation_state_ !=
           CancelDownloadConfirmationState::kWaitingForResponse;
  }

  int num_downloads_blocking;
  DownloadCloseType dialog_type =
      OkToCloseWithInProgressDownloads(&num_downloads_blocking);
  if (dialog_type == DownloadCloseType::kOk) {
    return true;
  }

  // Closing this window will kill some downloads; prompt to make sure
  // that's ok.
  cancel_download_confirmation_state_ =
      CancelDownloadConfirmationState::kWaitingForResponse;
  BrowserWindow::FromBrowser(browser_)->ConfirmBrowserCloseWithPendingDownloads(
      num_downloads_blocking, dialog_type,
      base::BindOnce(&UnloadController::InProgressDownloadResponse,
                     weak_factory_.GetWeakPtr()));

  // Return false so the browser does not close.  We'll close if the user
  // confirms in the dialog.
  return false;
}

void UnloadController::SetUnloadBatchCallbackForTesting(
    UnloadBatchCallbackForTesting callback) {
  unload_batch_callback_for_testing_ = std::move(callback);
}

base::WeakPtr<UnloadController> UnloadController::GetWeakPtr() {
  return weak_factory_.GetWeakPtr();
}

void UnloadController::InProgressDownloadResponse(bool cancel_downloads) {
  if (cancel_downloads) {
    cancel_download_confirmation_state_ =
        CancelDownloadConfirmationState::kResponseReceived;
    std::move(warn_before_closing_callback_)
        .Run(WarnBeforeClosingResult::kOkToClose);
    return;
  }

  // Sets the confirmation state to
  // CancelDownloadConfirmationState::kNotPrompted so that if the user tries to
  // close again we'll show the warning again.
  cancel_download_confirmation_state_ =
      CancelDownloadConfirmationState::kNotPrompted;

  // Cancel the window close first so that `state_` is no longer
  // kUnloadCompleted when the downloads tab below is added; otherwise tab
  // strip observers may skip this browser because it is still attempting to
  // close.
  std::move(warn_before_closing_callback_)
      .Run(WarnBeforeClosingResult::kDoNotClose);

  // Show the download page so the user can figure-out what downloads are still
  // in-progress.
  chrome::ShowDownloads(browser_);
}

void UnloadController::FinishWarnBeforeClosing(WarnBeforeClosingResult result) {
  switch (result) {
    case WarnBeforeClosingResult::kOkToClose:
      chrome::CloseWindow(browser_);
      break;
    case WarnBeforeClosingResult::kDoNotClose:
      // Reset UnloadController::is_attempting_to_close_browser_ so that we
      // don't prompt every time any tab is closed. http://crbug.com/40336263
      CancelWindowClose();
      NotifyWindowCloseCancelled(
          BrowserWindowInterface::ClosingStatus::kDeniedByUser);
      break;
  }
}

void UnloadController::NotifyWindowCloseCancelled(
    BrowserWindowInterface::ClosingStatus status) {
  browser_close_cancelled_callback_list_.Notify(browser_, status);
}

void UnloadController::OnWindowCloseComplete() {
  // If there are no tabs, then a task will be scheduled (by views) to delete
  // this Browser.
  is_delete_scheduled_ = true;

  // At this point the browser has successfully closed and is scheduled for
  // deletion.
  browser_did_close_callback_list_.Notify(browser_);

  // Application should shutdown on last window close if the user is
  // explicitly trying to quit, or if there is nothing keeping the browser
  // alive (such as AppController on the Mac, or BackgroundContentsService for
  // background pages).
  const bool should_quit_if_last_browser =
      browser_shutdown::IsTryingToQuit() ||
      KeepAliveRegistry::GetInstance()->IsKeepingAliveOnlyByBrowserOrigin();

  // Below will not consider browsers for which delete has already been
  // scheduled.
  const bool is_last_browser =
      !GetLastActiveBrowserWindowInterfaceWithAnyProfile();

  if (should_quit_if_last_browser && is_last_browser) {
    browser_shutdown::OnShutdownStarting(
        browser_shutdown::ShutdownType::kWindowClose);
  }

  // Once a Browser has successfully closed, client code expects control to
  // return to the run loop before the instance is finally deleted. To
  // maintain existing expectations schedule the delete asynchronously here.
  // TODO(crbug.com/413168662): Explore synchronously destroying the browser
  // instead.
  base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE,
      base::BindOnce(
          [](base::WeakPtr<BrowserWindowInterface> browser) {
            if (browser) {
              BrowserManagerService::SynchronouslyDestroyBrowser(browser.get());
            }
          },
          browser_->GetWeakPtr()));
}

base::CallbackListSubscription UnloadController::RegisterBrowserDidClose(
    BrowserWindowInterface::BrowserDidCloseCallback callback) {
  return browser_did_close_callback_list_.Add(std::move(callback));
}

base::CallbackListSubscription UnloadController::RegisterBrowserCloseCancelled(
    BrowserWindowInterface::BrowserCloseCancelledCallback callback) {
  return browser_close_cancelled_callback_list_.Add(std::move(callback));
}
