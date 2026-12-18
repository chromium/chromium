// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/unload_controller.h"

#include <stddef.h>
#include <stdint.h>

#include <algorithm>
#include <memory>
#include <string_view>
#include <utility>
#include <vector>

#include "ash/constants/web_app_id_constants.h"
#include "base/callback_list.h"
#include "base/command_line.h"
#include "base/containers/span.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/json/json_reader.h"
#include "base/location.h"
#include "base/memory/weak_ptr.h"
#include "base/run_loop.h"
#include "base/strings/string_number_conversions.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/values.h"
#include "build/build_config.h"
#include "chrome/browser/download/download_browsertest_utils.h"
#include "chrome/browser/lifetime/application_lifetime_desktop.h"
#include "chrome/browser/lifetime/browser_shutdown.h"
#include "chrome/browser/policy/policy_test_utils.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_commands.h"
#include "chrome/browser/ui/browser_manager_service.h"
#include "chrome/browser/ui/browser_window.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/global_browser_collection.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/ui_features.h"
#include "chrome/browser/ui/views/frame/base_tab_strip_region_view.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/tabs/common/tab_strip_collection_controller.h"
#include "chrome/browser/ui/views/tabs/shared/tab_strip_types.h"
#include "chrome/browser/ui/views/test/vertical_tabs_browser_test_mixin.h"
#include "chrome/browser/ui/web_applications/test/web_app_browsertest_util.h"
#include "chrome/browser/web_applications/test/prevent_close_test_base.h"
#include "chrome/browser/web_applications/test/web_app_install_test_utils.h"
#include "chrome/browser/web_applications/web_app_install_info.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chrome/test/base/ui_test_utils.h"
#include "components/download/public/common/download_item.h"
#include "components/javascript_dialogs/app_modal_dialog_controller.h"
#include "components/javascript_dialogs/app_modal_dialog_queue.h"
#include "components/javascript_dialogs/app_modal_dialog_view.h"
#include "components/javascript_dialogs/tab_modal_dialog_manager.h"
#include "components/policy/core/browser/browser_policy_connector.h"
#include "components/policy/core/browser/browser_policy_connector_base.h"
#include "components/policy/core/common/mock_configuration_policy_provider.h"
#include "components/policy/core/common/policy_map.h"
#include "components/policy/policy_constants.h"
#include "components/webapps/common/web_app_id.h"
#include "content/public/browser/devtools_agent_host.h"
#include "content/public/browser/devtools_agent_host_client.h"
#include "content/public/browser/download_manager.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/download_test_observer.h"
#include "content/public/test/slow_download_http_response.h"
#include "net/dns/mock_host_resolver.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "ui/base/base_window.h"
#include "ui/base/mojom/window_open_disposition.mojom.h"
#include "ui/views/view_utils.h"
#include "ui/views/widget/any_widget_observer.h"
#include "ui/views/widget/widget.h"
#include "ui/views/widget/widget_delegate.h"
#include "ui/views/window/dialog_delegate.h"
#include "url/gurl.h"

#if BUILDFLAG(IS_CHROMEOS)
#include "chrome/browser/ash/boca/on_task/on_task_locked_controller.h"
#include "chrome/browser/ui/chromeos/locked_state/locked_state_controller.h"
#include "chrome/common/chrome_features.h"
#endif  // BUILDFLAG(IS_CHROMEOS)

namespace {
constexpr char kCalculatorAppUrl[] = "https://calculator.apps.chrome/";

constexpr char kPreventCloseEnabledForCalculator[] = R"([
  {
    "manifest_id": "https://calculator.apps.chrome/",
    "run_on_os_login": "run_windowed",
    "prevent_close_after_run_on_os_login": true
  }
])";

constexpr char kCalculatorForceInstalled[] = R"([
  {
    "url": "https://calculator.apps.chrome/",
    "default_launch_container": "window"
  }
])";

#if BUILDFLAG(IS_CHROMEOS)
constexpr bool kShouldPreventClose = true;
#else
constexpr bool kShouldPreventClose = false;
#endif  // BUILDFLAG(IS_CHROMEOS)

}  // namespace

class UnloadControllerPreventCloseTest
    : public VerticalTabsBrowserTestMixin<PreventCloseTestBase>,
      public testing::WithParamInterface<TabStripOrientation> {
 public:
  UnloadControllerPreventCloseTest() = default;
  ~UnloadControllerPreventCloseTest() override = default;

  TabStripOrientation orientation() const { return GetParam(); }
  bool is_horizontal() const {
    return orientation() == TabStripOrientation::kHorizontal;
  }

  void SetUpOnMainThread() override {
    VerticalTabsBrowserTestMixin<PreventCloseTestBase>::SetUpOnMainThread();
    if (is_horizontal()) {
      ExitVerticalTabsMode();
    }
  }
};

IN_PROC_BROWSER_TEST_P(UnloadControllerPreventCloseTest,
                       PreventCloseEnforcedByPolicy) {
  InstallPWA(GURL(kCalculatorAppUrl), ash::kCalculatorAppId);
  SetPoliciesAndWaitUntilInstalled(ash::kCalculatorAppId,
                                   kPreventCloseEnabledForCalculator,
                                   kCalculatorForceInstalled);

  BrowserWindowInterface* const browser =
      LaunchPWA(ash::kCalculatorAppId, /*launch_in_window=*/true);
  ASSERT_TRUE(browser);

  UnloadController* unload_controller = UnloadController::From(browser);
  EXPECT_EQ(kShouldPreventClose
                ? BrowserWindowInterface::ClosingStatus::kDeniedByPolicy
                : BrowserWindowInterface::ClosingStatus::kPermitted,
            unload_controller->GetBrowserClosingStatusForTesting());
}

IN_PROC_BROWSER_TEST_P(UnloadControllerPreventCloseTest,
                       PreventCloseEnforcedByPolicyTabbedAppShallBeClosable) {
  InstallPWA(GURL(kCalculatorAppUrl), ash::kCalculatorAppId);
  SetPoliciesAndWaitUntilInstalled(ash::kCalculatorAppId,
                                   kPreventCloseEnabledForCalculator,
                                   kCalculatorForceInstalled);

  BrowserWindowInterface* const browser =
      LaunchPWA(ash::kCalculatorAppId, /*launch_in_window=*/false);
  ASSERT_TRUE(browser);

  UnloadController* unload_controller = UnloadController::From(browser);
  EXPECT_EQ(BrowserWindowInterface::ClosingStatus::kPermitted,
            unload_controller->GetBrowserClosingStatusForTesting());
}

// Regression test for crbug.com/449247662:
// Verifies that forced browser shutdown (`ShouldIgnoreUnloadHandlers()`)
// forcibly closes `PreventClose` web app tabs via `UnloadController` and
// `TabStripModelDelegate::IsTabClosable()` before destroying the `Browser`.
IN_PROC_BROWSER_TEST_P(
    UnloadControllerPreventCloseTest,
    CloseAllBrowsersIgnoreUnloadHandlersWithPreventClosePWA) {
  InstallPWA(GURL(kCalculatorAppUrl), ash::kCalculatorAppId);
  SetPoliciesAndWaitUntilInstalled(ash::kCalculatorAppId,
                                   kPreventCloseEnabledForCalculator,
                                   kCalculatorForceInstalled);

  BrowserWindowInterface* const app_browser =
      LaunchPWA(ash::kCalculatorAppId, /*launch_in_window=*/true);
  ASSERT_TRUE(app_browser);

  browser_shutdown::OnShutdownStarting(
      browser_shutdown::ShutdownType::kEndSession);
  base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindOnce(&chrome::CloseAllBrowsers));
  RunUntilBrowserProcessQuits();

  EXPECT_TRUE(browser_shutdown::IsTryingToQuit());
  EXPECT_TRUE(GlobalBrowserCollection::GetInstance()->IsEmpty());
}

// Verifies that closing a `PreventClose` web app window with
// `set_force_skip_warning_user_on_close(true)` forcibly closes its tabs and
// schedules browser deletion.
IN_PROC_BROWSER_TEST_P(UnloadControllerPreventCloseTest,
                       ForceCloseWindowWithPreventClosePWA) {
  InstallPWA(GURL(kCalculatorAppUrl), ash::kCalculatorAppId);
  SetPoliciesAndWaitUntilInstalled(ash::kCalculatorAppId,
                                   kPreventCloseEnabledForCalculator,
                                   kCalculatorForceInstalled);

  BrowserWindowInterface* const app_browser =
      LaunchPWA(ash::kCalculatorAppId, /*launch_in_window=*/true);
  ASSERT_TRUE(app_browser);

  bool did_close = false;
  base::CallbackListSubscription did_close_subscription =
      app_browser->RegisterBrowserDidClose(base::BindLambdaForTesting(
          [&did_close](BrowserWindowInterface*) { did_close = true; }));

  ui_test_utils::BrowserDestroyedObserver destroyed_observer(app_browser);
  UnloadController::From(app_browser)
      ->set_force_skip_warning_user_on_close(true);
  app_browser->GetWindow()->Close();

  EXPECT_EQ(0, app_browser->GetTabStripModel()->count());
  EXPECT_TRUE(app_browser->IsDeleteScheduled());
  EXPECT_TRUE(did_close);
  destroyed_observer.Wait();
}

// Verifies that synchronously destroying a `PreventClose` web app browser
// whose tabs are still open forcibly closes its tabs via
// `UnloadController::OnWindowClosing()` while `BrowserWindowFeatures` are still
// valid and emits the browser-did-close notification.
IN_PROC_BROWSER_TEST_P(UnloadControllerPreventCloseTest,
                       SynchronouslyDestroyBrowserWithPreventClosePWA) {
  InstallPWA(GURL(kCalculatorAppUrl), ash::kCalculatorAppId);
  SetPoliciesAndWaitUntilInstalled(ash::kCalculatorAppId,
                                   kPreventCloseEnabledForCalculator,
                                   kCalculatorForceInstalled);

  BrowserWindowInterface* const app_browser =
      LaunchPWA(ash::kCalculatorAppId, /*launch_in_window=*/true);
  ASSERT_TRUE(app_browser);
  ASSERT_EQ(1, app_browser->GetTabStripModel()->count());

  bool did_close = false;
  base::CallbackListSubscription did_close_subscription =
      app_browser->RegisterBrowserDidClose(base::BindLambdaForTesting(
          [&did_close](BrowserWindowInterface*) { did_close = true; }));

  BrowserManagerService::SynchronouslyDestroyBrowser(app_browser);

  EXPECT_TRUE(did_close);
  EXPECT_EQ(1u, GlobalBrowserCollection::GetInstance()->GetSize());
}

INSTANTIATE_TEST_SUITE_P(
    All,
    UnloadControllerPreventCloseTest,
    testing::Values(TabStripOrientation::kVertical,
                    TabStripOrientation::kHorizontal),
    [](const testing::TestParamInfo<TabStripOrientation>& info) {
      switch (info.param) {
        case TabStripOrientation::kVertical:
          return "Vertical";
        case TabStripOrientation::kHorizontal:
          return "Horizontal";
      }
    });

#if BUILDFLAG(IS_CHROMEOS)

// Browser tests for verifying `UnloadController` behavior for apps when locked
// (and not locked) for OnTask. Only relevant for non-web browser scenarios.
class UnloadControllerWithOnTaskTest
    : public InProcessBrowserTest,
      public testing::WithParamInterface<bool> {
 public:
  UnloadControllerWithOnTaskTest() {
    scoped_feature_list_.InitWithFeatureState(
        features::kUseUnifiedLockedStateController, GetParam());
  }

 protected:
  webapps::AppId InstallMockApp() {
    return web_app::test::InstallDummyWebApp(
        browser()->GetProfile(), /*app_name=*/"Mock app",
        /*app_url=*/GURL("https://www.example.com/"));
  }

  void SetLockedForOnTask(BrowserWindowInterface* app_browser, bool locked) {
    if (features::IsUseUnifiedLockedStateControllerEnabled()) {
      auto* controller = chromeos::LockedStateController::From(app_browser);
      if (locked) {
        controller->Lock(chromeos::LockedState::kOnTaskPrepared);
      } else {
        controller->Unlock(chromeos::LockedState::kOnTaskLocked);
      }
    } else {
      ash::boca::OnTaskLockedController::From(app_browser)
          ->set_locked_for_on_task(locked);
    }
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

IN_PROC_BROWSER_TEST_P(UnloadControllerWithOnTaskTest,
                       PreventCloseWhenLockedForOnTask) {
  // Install and launch app.
  webapps::AppId app_id = InstallMockApp();
  BrowserWindowInterface* const app_browser =
      web_app::LaunchWebAppBrowser(browser()->GetProfile(), app_id);
  SetLockedForOnTask(app_browser, true);

  // Verify tab cannot be closed.
  content::WebContents* const active_web_contents =
      app_browser->GetTabStripModel()->GetWebContentsAt(0);
  UnloadController* unload_controller = UnloadController::From(app_browser);
  EXPECT_FALSE(
      unload_controller->CanCloseContentsForTesting(active_web_contents));
}

IN_PROC_BROWSER_TEST_P(UnloadControllerWithOnTaskTest,
                       AllowCloseWhenNotLockedForOnTask) {
  // Install and launch app.
  webapps::AppId app_id = InstallMockApp();
  BrowserWindowInterface* const app_browser =
      web_app::LaunchWebAppBrowser(browser()->GetProfile(), app_id);
  SetLockedForOnTask(app_browser, false);

  // Verify tab can be closed.
  content::WebContents* const active_web_contents =
      app_browser->GetTabStripModel()->GetWebContentsAt(0);
  UnloadController* unload_controller = UnloadController::From(app_browser);
  EXPECT_TRUE(
      unload_controller->CanCloseContentsForTesting(active_web_contents));
}

INSTANTIATE_TEST_SUITE_P(All, UnloadControllerWithOnTaskTest, testing::Bool());

#endif

using UnloadControllerBrowserTest = InProcessBrowserTest;

// Regression test for crbug.com/40075474:
// Verifies that when a tab close (`ClosePage()`) is already in flight and
// batched browser shutdown (`chrome::CloseAllBrowsers()` /
// `UnloadController::RunBeforeUnloadForShutdown()`) begins before
// `ClosePageIgnoringUnloadEvents()` runs, `UnloadController::CloseContents`
// does not attempt to close a `WebContents` that was already removed from
// `TabStripModel` by `OnWindowClosing()`.
IN_PROC_BROWSER_TEST_F(UnloadControllerBrowserTest,
                       TabClosePageOverlappingWithRunBeforeUnloadForShutdown) {
  ASSERT_TRUE(embedded_test_server()->Start());

  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), embedded_test_server()->GetURL("/title1.html")));
  content::WebContents* contents =
      browser()->GetTabStripModel()->GetActiveWebContents();
  ASSERT_TRUE(content::ExecJs(
      contents, "window.addEventListener('beforeunload', () => {});"));
  ASSERT_TRUE(contents->NeedToFireBeforeUnloadOrUnloadEvents());

  // 1. Start closing the tab (sends ClosePage IPC to renderer;
  //    ClosePageIgnoringUnloadEvents() callback is pending).
  contents->ClosePage();
  ASSERT_TRUE(contents->NeedToFireBeforeUnloadOrUnloadEvents());

  // 2. While ClosePage() is in flight, initiate batched browser close
  //    (Cmd+Q -> BrowserCloseManager::TryToCloseBrowsers() ->
  //    UnloadController::RunBeforeUnloadForShutdown()).
  chrome::CloseAllBrowsers();

  // 3. Let the ClosePage() ACK (ClosePageIgnoringUnloadEvents) arrive.
  content::WebContentsDestroyedWatcher(contents).Wait();
}

namespace {

class FakeTabUnloadHandler : public UnloadController::TabUnloadHandler {
 public:
  void RequireConfirmation(content::WebContents* contents) {
    tabs_needing_confirmation_.push_back(contents->GetWeakPtr());
  }

  void set_show_returns_true(bool show_returns_true) {
    show_returns_true_ = show_returns_true;
  }

  void set_on_show_callback(base::RepeatingClosure on_show_callback) {
    on_show_callback_ = std::move(on_show_callback);
  }

  bool ShouldSkipBeforeUnload(content::WebContents* contents) const override {
    return false;
  }

  bool ShouldShowCustomConfirmation(
      content::WebContents* contents) const override {
    for (const auto& weak_contents : tabs_needing_confirmation_) {
      if (weak_contents.get() == contents) {
        return true;
      }
    }
    return false;
  }

  bool ShowCustomConfirmation(
      content::WebContents* contents,
      base::OnceCallback<void(bool)> on_closed) override {
    ++show_calls_;
    if (on_show_callback_) {
      on_show_callback_.Run();
    }
    if (!show_returns_true_) {
      return false;
    }
    // Preserve any existing pending callback for `contents`, matching
    // ActorTaskUnloadHandler's reactivation behavior when ProcessPendingTabs()
    // re-enters while a confirmation dialog is already open.
    if (!HasPendingCallback(contents)) {
      pending_callbacks_.emplace_back(contents->GetWeakPtr(),
                                      std::move(on_closed));
    }
    return true;
  }

  int show_calls() const { return show_calls_; }

  bool HasPendingCallback(content::WebContents* contents) const {
    for (const auto& [weak_contents, callback] : pending_callbacks_) {
      if (weak_contents.get() == contents) {
        return true;
      }
    }
    return false;
  }

  content::WebContents* FirstPendingContents() {
    for (const auto& [weak_contents, callback] : pending_callbacks_) {
      if (weak_contents) {
        return weak_contents.get();
      }
    }
    return nullptr;
  }

  void ResolveConfirmation(content::WebContents* contents, bool confirmed) {
    std::erase_if(tabs_needing_confirmation_,
                  [contents](const base::WeakPtr<content::WebContents>& weak) {
                    return !weak || weak.get() == contents;
                  });
    for (auto it = pending_callbacks_.begin(); it != pending_callbacks_.end();
         ++it) {
      if (it->first.get() == contents) {
        base::OnceCallback<void(bool)> callback = std::move(it->second);
        pending_callbacks_.erase(it);
        std::move(callback).Run(confirmed);
        return;
      }
    }
    ADD_FAILURE() << "No pending confirmation callback for WebContents";
  }

 private:
  std::vector<base::WeakPtr<content::WebContents>> tabs_needing_confirmation_;
  std::vector<std::pair<base::WeakPtr<content::WebContents>,
                        base::OnceCallback<void(bool)>>>
      pending_callbacks_;
  base::RepeatingClosure on_show_callback_;
  bool show_returns_true_ = true;
  int show_calls_ = 0;
};

}  // namespace

// Verifies that ProcessPendingTabs() does not invalidate weak_factory_ (so
// GetWeakPtr() stays valid across ProcessPendingTabs()), and that coalesced
// ClearUnloadState(..., /*process_now=*/false) tasks still fire even when
// another WeakPtr from GetWeakPtr() is already held.
IN_PROC_BROWSER_TEST_F(
    UnloadControllerBrowserTest,
    WeakPtrSurvivesProcessPendingTabsAndCoalescedClearUnloadState) {
  ASSERT_TRUE(embedded_test_server()->Start());
  const GURL url = embedded_test_server()->GetURL("/title1.html");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url));
  content::WebContents* const tab0 =
      browser()->GetTabStripModel()->GetWebContentsAt(0);

  ui_test_utils::NavigateToURLWithDisposition(
      browser(), url, ui::mojom::WindowOpenDisposition::kNewForegroundTab,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP);
  content::WebContents* const tab1 =
      browser()->GetTabStripModel()->GetWebContentsAt(1);

  ui_test_utils::NavigateToURLWithDisposition(
      browser(), url, ui::mojom::WindowOpenDisposition::kNewForegroundTab,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP);
  content::WebContents* const tab2 =
      browser()->GetTabStripModel()->GetWebContentsAt(2);
  ASSERT_EQ(3, browser()->GetTabStripModel()->count());

  UnloadController* const unload_controller = UnloadController::From(browser());
  auto handler = std::make_unique<FakeTabUnloadHandler>();
  FakeTabUnloadHandler* const handler_ptr = handler.get();
  handler_ptr->RequireConfirmation(tab0);
  handler_ptr->RequireConfirmation(tab1);
  handler_ptr->RequireConfirmation(tab2);
  unload_controller->AddTabUnloadHandler(std::move(handler));

  base::WeakPtr<UnloadController> weak_controller =
      unload_controller->GetWeakPtrForTesting();
  ASSERT_TRUE(weak_controller);

  // Starting window close invokes ProcessPendingTabs(), which must not
  // invalidate existing WeakPtrs.
  ASSERT_FALSE(unload_controller->HandleBeforeClose());
  EXPECT_TRUE(unload_controller->is_attempting_to_close_browser());
  EXPECT_TRUE(weak_controller);
  EXPECT_EQ(1, handler_ptr->show_calls());

  // Detach two tabs back-to-back while `weak_controller` is still alive. Each
  // detach triggers ClearUnloadState(..., false), which must coalesce into a
  // single ProcessPendingTabsFromTask() that prompts the remaining tab once.
  browser()->GetTabStripModel()->DetachAndDeleteWebContentsAt(1);
  browser()->GetTabStripModel()->DetachAndDeleteWebContentsAt(0);
  ASSERT_EQ(1, browser()->GetTabStripModel()->count());
  EXPECT_TRUE(weak_controller);

  base::RunLoop flush_posted_tasks;
  base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, flush_posted_tasks.QuitClosure());
  flush_posted_tasks.Run();
  EXPECT_EQ(2, handler_ptr->show_calls());
  ASSERT_TRUE(handler_ptr->HasPendingCallback(tab2));
  EXPECT_TRUE(weak_controller);

  ui_test_utils::BrowserDestroyedObserver browser_destroyed(browser());
  handler_ptr->ResolveConfirmation(tab2, /*confirmed=*/true);
  browser_destroyed.Wait();
  EXPECT_FALSE(weak_controller);
}

// Verifies that custom confirmation callbacks bound to `weak_factory_` remain
// valid when ProcessPendingTabs() runs again before the user responds (e.g.
// when another tab detaches while a confirmation dialog is open).
IN_PROC_BROWSER_TEST_F(UnloadControllerBrowserTest,
                       CustomConfirmationCallbackSurvivesProcessPendingTabs) {
  ASSERT_TRUE(embedded_test_server()->Start());
  const GURL url = embedded_test_server()->GetURL("/title1.html");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url));
  content::WebContents* const tab0 =
      browser()->GetTabStripModel()->GetWebContentsAt(0);

  ui_test_utils::NavigateToURLWithDisposition(
      browser(), url, ui::mojom::WindowOpenDisposition::kNewForegroundTab,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP);
  content::WebContents* const tab1 =
      browser()->GetTabStripModel()->GetWebContentsAt(1);
  ASSERT_EQ(2, browser()->GetTabStripModel()->count());

  UnloadController* const unload_controller = UnloadController::From(browser());
  auto handler = std::make_unique<FakeTabUnloadHandler>();
  FakeTabUnloadHandler* const handler_ptr = handler.get();
  handler_ptr->RequireConfirmation(tab0);
  handler_ptr->RequireConfirmation(tab1);
  unload_controller->AddTabUnloadHandler(std::move(handler));

  ASSERT_FALSE(unload_controller->HandleBeforeClose());
  content::WebContents* const prompted_tab =
      handler_ptr->FirstPendingContents();
  ASSERT_TRUE(prompted_tab);
  content::WebContents* const other_tab = (prompted_tab == tab0) ? tab1 : tab0;

  // Detach the other tab and wait for ProcessPendingTabsFromTask() to run
  // ProcessPendingTabs() while `prompted_tab`'s confirmation callback is still
  // pending.
  const int other_index =
      browser()->GetTabStripModel()->GetIndexOfWebContents(other_tab);
  ASSERT_NE(TabStripModel::kNoTab, other_index);
  base::RunLoop second_process_loop;
  handler_ptr->set_on_show_callback(second_process_loop.QuitClosure());
  browser()->GetTabStripModel()->DetachAndDeleteWebContentsAt(other_index);
  second_process_loop.Run();
  handler_ptr->set_on_show_callback(base::RepeatingClosure());

  EXPECT_EQ(2, handler_ptr->show_calls());
  EXPECT_TRUE(unload_controller->is_attempting_to_close_browser());
  EXPECT_FALSE(unload_controller->is_delete_scheduled());

  // Resolving the original confirmation callback from before the second
  // ProcessPendingTabs() must still complete closing the window.
  ui_test_utils::BrowserDestroyedObserver browser_destroyed(browser());
  handler_ptr->ResolveConfirmation(prompted_tab, /*confirmed=*/true);
  browser_destroyed.Wait();
}

// Verifies that a synthetic BeforeUnloadFired() task posted when a custom
// TabUnloadHandler declines to show a dialog is ignored if CancelWindowClose()
// and a new close attempt run before the posted task executes.
IN_PROC_BROWSER_TEST_F(UnloadControllerBrowserTest,
                       StaleSyntheticBeforeUnloadIgnoredAfterCancelAndRestart) {
  ASSERT_TRUE(embedded_test_server()->Start());
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), embedded_test_server()->GetURL("/title1.html")));
  content::WebContents* const tab0 =
      browser()->GetTabStripModel()->GetWebContentsAt(0);

  UnloadController* const unload_controller = UnloadController::From(browser());
  auto handler = std::make_unique<FakeTabUnloadHandler>();
  FakeTabUnloadHandler* const handler_ptr = handler.get();
  handler_ptr->RequireConfirmation(tab0);
  handler_ptr->set_show_returns_true(false);
  unload_controller->AddTabUnloadHandler(std::move(handler));

  // Close attempt #1: handler declines to show confirmation, so
  // ProcessPendingTabs() posts a synthetic BeforeUnloadFired(tab0, true).
  ASSERT_FALSE(unload_controller->HandleBeforeClose());
  EXPECT_EQ(1, handler_ptr->show_calls());

  // Synchronously cancel and start close attempt #2, which shows a
  // confirmation dialog, before the posted synthetic task executes.
  unload_controller->CancelWindowCloseForTesting();
  ASSERT_FALSE(unload_controller->is_attempting_to_close_browser());
  handler_ptr->set_show_returns_true(true);
  ASSERT_FALSE(unload_controller->HandleBeforeClose());
  EXPECT_EQ(2, handler_ptr->show_calls());
  ASSERT_TRUE(handler_ptr->HasPendingCallback(tab0));

  // Flush tasks posted to the current sequence so attempt #1's stale synthetic
  // task runs; it must not confirm attempt #2's pending dialog.
  base::RunLoop flush_posted_tasks;
  base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, flush_posted_tasks.QuitClosure());
  flush_posted_tasks.Run();
  EXPECT_TRUE(unload_controller->is_attempting_to_close_browser());
  EXPECT_FALSE(unload_controller->is_delete_scheduled());
  EXPECT_EQ(1, browser()->GetTabStripModel()->count());

  // Cleanly cancel attempt #2 so test teardown closes the window normally.
  handler_ptr->ResolveConfirmation(tab0, /*confirmed=*/false);
  EXPECT_FALSE(unload_controller->is_attempting_to_close_browser());
}

namespace {

class NoOpDevToolsAgentHostClient : public content::DevToolsAgentHostClient {
 public:
  void DispatchProtocolMessage(content::DevToolsAgentHost* agent_host,
                               base::span<const uint8_t> message) override {}
  void AgentHostClosed(content::DevToolsAgentHost* agent_host) override {}
};

// Shows a JavaScript `alert()` dialog on `tab` with a debugger client attached
// so `TabModalDialogManager` does not auto-dismiss the dialog on background
// tabs. This makes `IsPageReadyToBeClosed()` return `true`
// (`delegate_->IsJavaScriptDialogShowing()`) so a subsequent
// `WebContents::ClosePage()` completes synchronously inside the dispatch loop.
void ShowJavaScriptAlertDialog(content::WebContents* tab,
                               NoOpDevToolsAgentHostClient& devtools_client) {
  content::DevToolsAgentHost::GetOrCreateFor(tab)->AttachClient(
      &devtools_client);
  auto* const dialog_manager =
      javascript_dialogs::TabModalDialogManager::FromWebContents(tab);
  base::RunLoop dialog_shown_loop;
  dialog_manager->SetDialogShownCallbackForTesting(
      dialog_shown_loop.QuitClosure());
  content::ExecuteScriptAsync(tab, "alert('block');");
  dialog_shown_loop.Run();
}

}  // namespace

class ParallelUnloadControllerBrowserTest : public InProcessBrowserTest {
 public:
  using Batch = std::pair<size_t, size_t>;

  ParallelUnloadControllerBrowserTest() {
    scoped_feature_list_.InitAndEnableFeature(
        features::kParallelUnloadDispatch);
  }
  explicit ParallelUnloadControllerBrowserTest(size_t max_in_flight) {
    scoped_feature_list_.InitAndEnableFeatureWithParameters(
        features::kParallelUnloadDispatch,
        {{features::kParallelUnloadMaxInFlight.name,
          base::NumberToString(max_in_flight)}});
  }
  ~ParallelUnloadControllerBrowserTest() override = default;

  void SetUpCommandLine(base::CommandLine* command_line) override {
    InProcessBrowserTest::SetUpCommandLine(command_line);
    content::IsolateAllSitesForTesting(command_line);
  }

  void SetUpOnMainThread() override {
    InProcessBrowserTest::SetUpOnMainThread();
    host_resolver()->AddRule("*", "127.0.0.1");
    ASSERT_TRUE(embedded_test_server()->Start());
  }

 protected:
  content::WebContents* OpenTabWithPageHideListener(std::string_view host,
                                                    bool in_new_tab) {
    const GURL url = embedded_test_server()->GetURL(host, "/title1.html");
    if (in_new_tab) {
      ui_test_utils::NavigateToURLWithDisposition(
          browser(), url, ui::mojom::WindowOpenDisposition::kNewForegroundTab,
          ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP);
    } else {
      EXPECT_TRUE(ui_test_utils::NavigateToURL(browser(), url));
    }
    content::WebContents* const tab =
        browser()->GetTabStripModel()->GetActiveWebContents();
    EXPECT_TRUE(
        content::ExecJs(tab, "window.addEventListener('pagehide', () => {});"));
    EXPECT_TRUE(tab->NeedToFireBeforeUnloadOrUnloadEvents());
    return tab;
  }

  void RecordUnloadBatches(std::vector<Batch>& batches) {
    UnloadController::From(browser())->SetUnloadBatchCallbackForTesting(
        base::BindLambdaForTesting(
            [&batches](size_t dispatched, size_t in_flight) {
              batches.emplace_back(dispatched, in_flight);
            }));
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

// Verifies that two tabs in separate processes are dispatched in a single
// parallel batch `(2, 2)` and that
// `Browser.UnloadController.UnloadPhaseDuration` is recorded once when unload
// completes.
IN_PROC_BROWSER_TEST_F(ParallelUnloadControllerBrowserTest, ParallelDispatch) {
  base::HistogramTester histograms;
  content::WebContents* const tab1 =
      OpenTabWithPageHideListener("a.test", /*in_new_tab=*/false);
  content::WebContents* const tab2 =
      OpenTabWithPageHideListener("b.test", /*in_new_tab=*/true);
  ASSERT_NE(tab1->GetPrimaryMainFrame()->GetProcess(),
            tab2->GetPrimaryMainFrame()->GetProcess());

  std::vector<Batch> batches;
  RecordUnloadBatches(batches);

  ui_test_utils::BrowserDestroyedObserver browser_destroyed(browser());
  chrome::CloseWindow(browser());
  browser_destroyed.Wait();

  EXPECT_THAT(batches, testing::ElementsAre(Batch{2, 2}));
  histograms.ExpectTotalCount("Browser.UnloadController.UnloadPhaseDuration",
                              1);
}

// Verifies that tabs sharing a renderer process are dispatched one at a time
// `[(1, 1), (1, 1)]` so they do not contend for a single 500 ms unload timer.
IN_PROC_BROWSER_TEST_F(ParallelUnloadControllerBrowserTest, SameProcess) {
  content::WebContents* const tab1 =
      OpenTabWithPageHideListener("a.test", /*in_new_tab=*/false);

  ui_test_utils::TabAddedWaiter tab_added(browser());
  ASSERT_TRUE(content::ExecJs(tab1, "window.open('/title2.html');"));
  content::WebContents* const tab2 = tab_added.Wait();
  ASSERT_TRUE(content::WaitForLoadStop(tab2));
  ASSERT_EQ(tab1->GetPrimaryMainFrame()->GetProcess(),
            tab2->GetPrimaryMainFrame()->GetProcess());
  ASSERT_TRUE(
      content::ExecJs(tab2, "window.addEventListener('pagehide', () => {});"));
  ASSERT_TRUE(tab2->NeedToFireBeforeUnloadOrUnloadEvents());

  std::vector<Batch> batches;
  RecordUnloadBatches(batches);

  ui_test_utils::BrowserDestroyedObserver browser_destroyed(browser());
  chrome::CloseWindow(browser());
  browser_destroyed.Wait();

  EXPECT_THAT(batches, testing::ElementsAre(Batch{1, 1}, Batch{1, 1}));
}

// Verifies that when two tabs complete `ClosePage()` synchronously inside the
// dispatch loop (`IsPageReadyToBeClosed() == true`) alongside one async tab,
// `is_dispatching_unload_` suppresses mid-loop recursion and records `(3, 1)`.
IN_PROC_BROWSER_TEST_F(ParallelUnloadControllerBrowserTest,
                       SynchronousCompletion) {
  content::WebContents* const tab1 =
      OpenTabWithPageHideListener("a.test", /*in_new_tab=*/false);
  content::WebContents* const tab2 =
      OpenTabWithPageHideListener("b.test", /*in_new_tab=*/true);
  OpenTabWithPageHideListener("c.test", /*in_new_tab=*/true);

  // Queue all three tabs into `tabs_needing_unload_fired_` before showing the
  // JavaScript alert dialogs: once a dialog is showing on a tab,
  // `IsPageReadyToBeClosed()` is already true, which causes
  // `NeedToFireBeforeUnloadOrUnloadEvents()` to return false and would make
  // `GetTabsNeedingBeforeUnloadFired()` skip the tab during a fresh scan.
  UnloadController* const unload_controller = UnloadController::From(browser());
  unload_controller->RunBeforeUnloadForShutdown(/*skip_beforeunload=*/true,
                                                base::DoNothing());
  NoOpDevToolsAgentHostClient devtools_client1;
  NoOpDevToolsAgentHostClient devtools_client2;
  ShowJavaScriptAlertDialog(tab1, devtools_client1);
  ShowJavaScriptAlertDialog(tab2, devtools_client2);

  std::vector<Batch> batches;
  RecordUnloadBatches(batches);

  ui_test_utils::BrowserDestroyedObserver browser_destroyed(browser());
  chrome::CloseWindow(browser());
  browser_destroyed.Wait();

  EXPECT_THAT(batches, testing::ElementsAre(Batch{3, 1}));
}

// Verifies that batched browser shutdown (`chrome::CloseAllBrowsers()`,
// `kBeforeUnloadConfirmed` -> `kRunningUnload`) dispatches tabs in parallel.
IN_PROC_BROWSER_TEST_F(ParallelUnloadControllerBrowserTest, ShutdownPath) {
  OpenTabWithPageHideListener("a.test", /*in_new_tab=*/false);
  OpenTabWithPageHideListener("b.test", /*in_new_tab=*/true);

  std::vector<Batch> batches;
  RecordUnloadBatches(batches);

  ui_test_utils::BrowserDestroyedObserver browser_destroyed(browser());
  chrome::CloseAllBrowsers();
  browser_destroyed.Wait();

  EXPECT_THAT(batches, testing::ElementsAre(Batch{2, 2}));
}

class ParallelUnloadMaxInFlightBrowserTest
    : public ParallelUnloadControllerBrowserTest,
      public testing::WithParamInterface<size_t> {
 public:
  ParallelUnloadMaxInFlightBrowserTest()
      : ParallelUnloadControllerBrowserTest(/*max_in_flight=*/GetParam()) {}
};

IN_PROC_BROWSER_TEST_P(ParallelUnloadMaxInFlightBrowserTest,
                       RespectsMaxInFlightCap) {
  OpenTabWithPageHideListener("a.test", /*in_new_tab=*/false);
  OpenTabWithPageHideListener("b.test", /*in_new_tab=*/true);
  OpenTabWithPageHideListener("c.test", /*in_new_tab=*/true);

  std::vector<Batch> batches;
  RecordUnloadBatches(batches);

  ui_test_utils::BrowserDestroyedObserver browser_destroyed(browser());
  chrome::CloseWindow(browser());
  browser_destroyed.Wait();

  if (GetParam() == 1) {
    EXPECT_THAT(batches,
                testing::ElementsAre(Batch{1, 1}, Batch{1, 1}, Batch{1, 1}));
  } else {
    EXPECT_THAT(batches, testing::ElementsAre(Batch{2, 2}, Batch{1, 2}));
  }
}

INSTANTIATE_TEST_SUITE_P(All,
                         ParallelUnloadMaxInFlightBrowserTest,
                         testing::Values(size_t{1}, size_t{2}));

// On Mac and ChromeOS, in-progress downloads of regular profiles don't block
// window close, so the download warning dialog is never shown.
#if !BUILDFLAG(IS_MAC) && !BUILDFLAG(IS_CHROMEOS)

class UnloadControllerDownloadBrowserTest : public InProcessBrowserTest {
 protected:
  void SetUpOnMainThread() override {
    InProcessBrowserTest::SetUpOnMainThread();
    embedded_test_server()->RegisterRequestHandler(base::BindRepeating(
        &content::SlowDownloadHttpResponse::HandleSlowDownloadRequest));
    ASSERT_TRUE(embedded_test_server()->Start());
  }

  void TearDownOnMainThread() override {
    // Cancel the stalled download so that browser teardown is not blocked on
    // another download warning.
    if (!GlobalBrowserCollection::GetInstance()->IsEmpty() && browser()) {
      content::DownloadManager::DownloadVector downloads;
      browser()->GetProfile()->GetDownloadManager()->GetAllDownloads(
          &downloads);
      for (download::DownloadItem* download : downloads) {
        download->Cancel(/*user_cancel=*/true);
      }
    }
    InProcessBrowserTest::TearDownOnMainThread();
  }

  // Starts a download that never completes, from the active tab. The tab stays
  // in the tab strip since the download navigation does not commit.
  void CreateStalledDownload() {
    content::DownloadTestObserverInProgress observer(
        browser()->GetProfile()->GetDownloadManager(), 1);
    SetPromptForDownload(browser(), false);
    ui_test_utils::NavigateToURLWithDisposition(
        browser(),
        embedded_test_server()->GetURL(
            content::SlowDownloadHttpResponse::kKnownSizeUrl),
        ui::mojom::WindowOpenDisposition::kCurrentTab,
        ui_test_utils::BROWSER_TEST_NO_WAIT);
    observer.WaitForFinished();
    ASSERT_EQ(1u, observer.NumDownloadsSeenInState(
                      download::DownloadItem::IN_PROGRESS));
  }
};

// Regression test for crbug.com/570186027:
// Closing the last tab through a path that does not pre-check in-progress
// downloads (e.g. Ctrl+W -> chrome::CloseTab()) empties the tab strip first.
// The resulting window close (Browser::TabStripEmpty() -> HandleBeforeClose())
// shows the download warning, and UnloadController::TabStripEmpty() moves to
// kUnloadCompleted while the warning is open. Cancelling that warning must not
// crash and must leave the browser window usable.
IN_PROC_BROWSER_TEST_F(UnloadControllerDownloadBrowserTest,
                       CancelDownloadWarningAfterClosingLastTabViaAccelerator) {
  ASSERT_NO_FATAL_FAILURE(CreateStalledDownload());
  ASSERT_EQ(1, browser()->GetTabStripModel()->count());

  views::NamedWidgetShownWaiter waiter(views::test::AnyWidgetTestPasskey(),
                                       "DownloadInProgressDialogView");
  chrome::CloseTab(browser());
  views::Widget* const dialog = waiter.WaitIfNeededAndGet();
  ASSERT_TRUE(dialog);

  // The last tab is already gone by the time the download warning shows up.
  EXPECT_TRUE(browser()->GetTabStripModel()->empty());

  // "Continue download" (i.e. cancel closing the window).
  dialog->widget_delegate()->AsDialogDelegate()->CancelDialog();

  UnloadController* const unload_controller = UnloadController::From(browser());
  EXPECT_FALSE(unload_controller->is_attempting_to_close_browser());
  EXPECT_FALSE(unload_controller->is_delete_scheduled());

  // The window stays open and shows the downloads page.
  ASSERT_EQ(1, browser()->GetTabStripModel()->count());
  EXPECT_EQ(
      GURL(chrome::kChromeUIDownloadsURL),
      browser()->GetTabStripModel()->GetWebContentsAt(0)->GetVisibleURL());

  // The download keeps running, even though the tab that started it is gone.
  content::DownloadManager::DownloadVector downloads;
  browser()->GetProfile()->GetDownloadManager()->GetAllDownloads(&downloads);
  ASSERT_EQ(1u, downloads.size());
  EXPECT_EQ(download::DownloadItem::IN_PROGRESS, downloads[0]->GetState());
}

IN_PROC_BROWSER_TEST_F(UnloadControllerDownloadBrowserTest,
                       DownloadWarningNotifiesCloseCancelledOnlyOnCancel) {
  ASSERT_NO_FATAL_FAILURE(CreateStalledDownload());

  std::vector<BrowserWindowInterface::ClosingStatus> cancelled_statuses;
  base::CallbackListSubscription subscription =
      browser()->RegisterBrowserCloseCancelled(base::BindLambdaForTesting(
          [&](BrowserWindowInterface* bwi,
              BrowserWindowInterface::ClosingStatus status) {
            cancelled_statuses.push_back(status);
          }));

  views::NamedWidgetShownWaiter waiter(views::test::AnyWidgetTestPasskey(),
                                       "DownloadInProgressDialogView");
  chrome::CloseWindow(browser());
  views::Widget* const dialog = waiter.WaitIfNeededAndGet();
  ASSERT_TRUE(dialog);

  // Opening the warning dialog must not prematurely notify kDeniedByUser.
  EXPECT_TRUE(cancelled_statuses.empty());

  dialog->widget_delegate()->AsDialogDelegate()->CancelDialog();
  EXPECT_THAT(cancelled_statuses,
              testing::ElementsAre(
                  BrowserWindowInterface::ClosingStatus::kDeniedByUser));
}

IN_PROC_BROWSER_TEST_F(UnloadControllerDownloadBrowserTest,
                       DownloadWarningDoesNotNotifyCloseCancelledOnAccept) {
  ASSERT_NO_FATAL_FAILURE(CreateStalledDownload());

  std::vector<BrowserWindowInterface::ClosingStatus> cancelled_statuses;
  base::CallbackListSubscription subscription =
      browser()->RegisterBrowserCloseCancelled(base::BindLambdaForTesting(
          [&](BrowserWindowInterface* bwi,
              BrowserWindowInterface::ClosingStatus status) {
            cancelled_statuses.push_back(status);
          }));

  views::NamedWidgetShownWaiter waiter(views::test::AnyWidgetTestPasskey(),
                                       "DownloadInProgressDialogView");
  ui_test_utils::BrowserDestroyedObserver browser_destroyed(browser());
  chrome::CloseWindow(browser());
  views::Widget* const dialog = waiter.WaitIfNeededAndGet();
  ASSERT_TRUE(dialog);
  EXPECT_TRUE(cancelled_statuses.empty());

  dialog->widget_delegate()->AsDialogDelegate()->AcceptDialog();
  browser_destroyed.Wait();
  EXPECT_TRUE(cancelled_statuses.empty());
}

// Verifies that detaching a tab while the in-progress download warning dialog
// is open (after unload processing has already reached kUnloadCompleted) does
// not re-enter MaybeWarnBeforeClosing() and hit its DCHECK.
IN_PROC_BROWSER_TEST_F(UnloadControllerDownloadBrowserTest,
                       DetachTabWhileDownloadWarningOpenDoesNotReenter) {
  const GURL url = embedded_test_server()->GetURL("/title1.html");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url));
  content::WebContents* const tab0 =
      browser()->GetTabStripModel()->GetWebContentsAt(0);

  ui_test_utils::NavigateToURLWithDisposition(
      browser(), url, ui::mojom::WindowOpenDisposition::kNewForegroundTab,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP);
  ASSERT_EQ(2, browser()->GetTabStripModel()->count());

  UnloadController* const unload_controller = UnloadController::From(browser());
  auto handler = std::make_unique<FakeTabUnloadHandler>();
  FakeTabUnloadHandler* const handler_ptr = handler.get();
  handler_ptr->RequireConfirmation(tab0);
  unload_controller->AddTabUnloadHandler(std::move(handler));

  // Start closing before any download is in progress so unload processing waits
  // on `tab0`'s confirmation dialog.
  ASSERT_FALSE(unload_controller->HandleBeforeClose());
  ASSERT_TRUE(handler_ptr->HasPendingCallback(tab0));

  // Start a blocking download from the active tab (`tab1`), then confirm
  // `tab0`. Unload completes and opens the download warning dialog with both
  // tabs still in the tab strip.
  ASSERT_NO_FATAL_FAILURE(CreateStalledDownload());
  views::NamedWidgetShownWaiter waiter(views::test::AnyWidgetTestPasskey(),
                                       "DownloadInProgressDialogView");
  handler_ptr->ResolveConfirmation(tab0, /*confirmed=*/true);
  views::Widget* const dialog = waiter.WaitIfNeededAndGet();
  ASSERT_TRUE(dialog);
  ASSERT_EQ(2, browser()->GetTabStripModel()->count());
  EXPECT_TRUE(unload_controller->is_attempting_to_close_browser());

  // Detaching `tab1` triggers ClearUnloadState(..., false). Flushing the
  // posted ProcessPendingTabsFromTask() must leave the open download warning
  // alone without re-entering MaybeWarnBeforeClosing().
  browser()->GetTabStripModel()->DetachAndDeleteWebContentsAt(1);
  base::RunLoop flush_posted_tasks;
  base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, flush_posted_tasks.QuitClosure());
  flush_posted_tasks.Run();

  EXPECT_EQ(1, browser()->GetTabStripModel()->count());
  EXPECT_TRUE(unload_controller->is_attempting_to_close_browser());
  EXPECT_FALSE(unload_controller->is_delete_scheduled());

  // Accepting the download warning must still finish closing the window.
  ui_test_utils::BrowserDestroyedObserver browser_destroyed(browser());
  dialog->widget_delegate()->AsDialogDelegate()->AcceptDialog();
  browser_destroyed.Wait();
}

#endif  // !BUILDFLAG(IS_MAC) && !BUILDFLAG(IS_CHROMEOS)

using UnloadControllerCloseCancelledBrowserTest = InProcessBrowserTest;

IN_PROC_BROWSER_TEST_F(UnloadControllerCloseCancelledBrowserTest,
                       BeforeUnloadCancelNotifiesBrowserCloseCancelled) {
  ASSERT_TRUE(embedded_test_server()->Start());
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), embedded_test_server()->GetURL("/title1.html")));
  content::WebContents* contents =
      browser()->GetTabStripModel()->GetActiveWebContents();
  ASSERT_TRUE(contents);
  ASSERT_TRUE(content::ExecJs(
      contents, "window.onbeforeunload = function() { return 'stay'; };"));
  content::PrepContentsForBeforeUnloadTest(contents);
  base::ScopedClosureRunner clear_beforeunload(base::BindOnce(
      [](base::WeakPtr<content::WebContents> wc) {
        if (wc) {
          EXPECT_TRUE(
              content::ExecJs(wc.get(), "window.onbeforeunload = null;"));
        }
      },
      contents->GetWeakPtr()));

  std::vector<BrowserWindowInterface::ClosingStatus> cancelled_statuses;
  base::CallbackListSubscription subscription =
      browser()->RegisterBrowserCloseCancelled(base::BindLambdaForTesting(
          [&](BrowserWindowInterface* bwi,
              BrowserWindowInterface::ClosingStatus status) {
            cancelled_statuses.push_back(status);
          }));

  chrome::CloseWindow(browser());

  auto* dialog_queue = javascript_dialogs::AppModalDialogQueue::GetInstance();
  ASSERT_TRUE(base::test::RunUntil(
      [dialog_queue]() { return dialog_queue->HasActiveDialog(); }));
  javascript_dialogs::AppModalDialogController* dialog =
      dialog_queue->active_dialog();
  ASSERT_TRUE(dialog);
  ASSERT_TRUE(dialog->is_before_unload_dialog());
  dialog->view()->CancelAppModalDialog();

  EXPECT_TRUE(base::test::RunUntil([&]() {
    return std::ranges::contains(
        cancelled_statuses,
        BrowserWindowInterface::ClosingStatus::kDeniedByUser);
  }));
}
