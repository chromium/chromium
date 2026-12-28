// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ash/boca/on_task/on_task_pod_controller_impl.h"

#include <utility>
#include <vector>

#include "ash/accessibility/accessibility_controller.h"
#include "ash/boca/on_task/on_task_pod_controller.h"
#include "ash/boca/on_task/on_task_pod_utils.h"
#include "ash/boca/on_task/on_task_pod_view.h"
#include "ash/constants/ash_features.h"
#include "ash/shell.h"
#include "ash/wm/desks/desks_controller.h"
#include "ash/wm/desks/desks_test_util.h"
#include "ash/wm/desks/desks_util.h"
#include "ash/wm/overview/overview_controller.h"
#include "ash/wm/overview/overview_test_util.h"
#include "ash/wm/window_pin_util.h"
#include "ash/wm/window_state.h"
#include "ash/wm/wm_event.h"
#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/scoped_observation.h"
#include "base/test/bind.h"
#include "base/test/metrics/user_action_tester.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "chrome/browser/ash/boca/on_task/locked_session_window_tracker_factory.h"
#include "chrome/browser/ash/boca/on_task/on_task_locked_controller.h"
#include "chrome/browser/ash/boca/on_task/on_task_locked_session_window_tracker.h"
#include "chrome/browser/ash/boca/on_task/on_task_system_web_app_manager_impl.h"
#include "chrome/browser/ash/system_web_apps/system_web_app_manager.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/ash/system_web_apps/system_web_app_ui_utils.h"
#include "chrome/browser/ui/browser_commands.h"
#include "chrome/browser/ui/browser_window.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/chromeos/locked_state/locked_state_controller.h"
#include "chrome/browser/ui/tabs/tab_enums.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/common/chrome_features.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chrome/test/base/ui_test_utils.h"
#include "chromeos/ash/components/boca/boca_metrics_util.h"
#include "chromeos/ash/components/boca/proto/bundle.pb.h"
#include "chromeos/ash/components/browser_delegate/browser_delegate.h"
#include "chromeos/ash/components/system_web_apps/system_web_app_type.h"
#include "chromeos/ui/base/window_properties.h"
#include "chromeos/ui/frame/multitask_menu/float_controller_base.h"
#include "components/sessions/core/session_id.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_observer.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/test_navigation_observer.h"
#include "content/public/test/test_utils.h"
#include "net/dns/mock_host_resolver.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/aura/window.h"
#include "ui/base/base_window.h"
#include "ui/views/widget/widget.h"
#include "ui/wm/public/activation_change_observer.h"
#include "ui/wm/public/activation_client.h"
#include "url/gurl.h"

using ::testing::IsNull;
using ::testing::NotNull;

namespace ash {
namespace {

class NavigationStartCounter : public content::WebContentsObserver {
 public:
  explicit NavigationStartCounter(content::WebContents* contents)
      : content::WebContentsObserver(contents) {}

  void DidStartNavigation(content::NavigationHandle* handle) override {
    ++count_;
  }

  int count() const { return count_; }

 private:
  int count_ = 0;
};

class RunOnceOnWindowActivatedObserver : public wm::ActivationChangeObserver {
 public:
  RunOnceOnWindowActivatedObserver(aura::Window* target_window,
                                   base::OnceClosure callback)
      : target_window_(target_window), callback_(std::move(callback)) {
    observation_.Observe(Shell::Get()->activation_client());
  }

  void OnWindowActivating(ActivationReason reason,
                          aura::Window* gaining_active,
                          aura::Window* losing_active) override {}

  void OnWindowActivated(ActivationReason reason,
                         aura::Window* gained_active,
                         aura::Window* lost_active) override {
    if (gained_active == target_window_ && callback_) {
      std::move(callback_).Run();
    }
  }

 private:
  raw_ptr<aura::Window> target_window_;
  base::OnceClosure callback_;
  base::ScopedObservation<wm::ActivationClient, wm::ActivationChangeObserver>
      observation_{this};
};

class OnTaskPodControllerImplBrowserTestBase : public InProcessBrowserTest {
 protected:
  bool IsLockedForOnTask(BrowserWindowInterface* browser) {
    if (::features::IsUseUnifiedLockedStateControllerEnabled()) {
      return chromeos::LockedStateController::From(browser)
          ->IsLockedForOnTask();
    }
    return boca::OnTaskLockedController::From(browser)->is_locked_for_on_task();
  }

  void SetUpOnMainThread() override {
    ash::SystemWebAppManager::Get(profile())->InstallSystemAppsForTesting();
    system_web_app_manager_ =
        std::make_unique<boca::OnTaskSystemWebAppManagerImpl>(profile());
    host_resolver()->AddRule("*", "127.0.0.1");
    InProcessBrowserTest::SetUpOnMainThread();
  }

  void TearDownOnMainThread() override {
    system_web_app_manager_.reset();
    InProcessBrowserTest::TearDownOnMainThread();
  }

  BrowserWindowInterface* FindBocaSystemWebAppBrowser() {
    ash::BrowserDelegate* delegate = ash::FindSystemWebAppBrowser(
        profile(), ash::SystemWebAppType::BOCA, ash::BrowserType::kApp);
    return delegate ? &delegate->GetBrowser() : nullptr;
  }

  Profile* profile() { return browser()->GetProfile(); }

  LockedSessionWindowTracker* window_tracker() {
    return LockedSessionWindowTrackerFactory::GetInstance()
        ->GetForBrowserContext(profile());
  }

  ash::OnTaskPodControllerImpl* on_task_pod_controller() {
    return static_cast<ash::OnTaskPodControllerImpl*>(
        window_tracker()->on_task_pod_controller());
  }

  boca::OnTaskSystemWebAppManagerImpl* system_web_app_manager() {
    return system_web_app_manager_.get();
  }

 private:
  std::unique_ptr<boca::OnTaskSystemWebAppManagerImpl> system_web_app_manager_;
};

class OnTaskPodControllerImplSetupBrowserTest
    : public OnTaskPodControllerImplBrowserTestBase,
      public ::testing::WithParamInterface<std::tuple<bool, bool>> {
 protected:
  OnTaskPodControllerImplSetupBrowserTest() {
    scoped_feature_list_.InitWithFeatureStates(
        {{features::kBoca, true},
         {features::kBocaConsumer, true},
         {features::kOnDeviceSpeechRecognition, true},
         {features::kBocaOnTaskPod, IsOnTaskPodEnabled()},
         {::features::kUseUnifiedLockedStateController,
          std::get<1>(GetParam())}});
  }

  bool IsOnTaskPodEnabled() { return std::get<0>(GetParam()); }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

IN_PROC_BROWSER_TEST_P(OnTaskPodControllerImplSetupBrowserTest,
                       PodSetupWithFeatureFlag) {
  // Launch OnTask SWA.
  base::test::TestFuture<bool> launch_future;
  system_web_app_manager()->LaunchSystemWebAppAsync(
      launch_future.GetCallback());
  ASSERT_TRUE(launch_future.Get());
  BrowserWindowInterface* const boca_app_browser =
      FindBocaSystemWebAppBrowser();
  ASSERT_THAT(boca_app_browser, NotNull());
  ASSERT_TRUE(IsLockedForOnTask(boca_app_browser));

  // Set up window tracker to track the app window. Verify that the pod is set
  // up only when the feature flag is enabled.
  const SessionID window_id = boca_app_browser->GetSessionID();
  ASSERT_TRUE(window_id.is_valid());
  system_web_app_manager()->SetWindowTrackerForSystemWebAppWindow(
      window_id, /*observers=*/{});
  if (IsOnTaskPodEnabled()) {
    ASSERT_THAT(on_task_pod_controller(), NotNull());
    views::Widget* const pod_widget =
        on_task_pod_controller()->GetPodWidgetForTesting();
    ASSERT_THAT(pod_widget, NotNull());
    EXPECT_TRUE(pod_widget->IsVisible());
    EXPECT_TRUE(pod_widget->GetContentsView()->GetVisible());
  } else {
    EXPECT_THAT(on_task_pod_controller(), IsNull());
  }
}

INSTANTIATE_TEST_SUITE_P(OnTaskPodControllerImplSetupBrowserTests,
                         OnTaskPodControllerImplSetupBrowserTest,
                         ::testing::Combine(::testing::Bool(),
                                            ::testing::Bool()));

class OnTaskPodControllerImplBrowserTest
    : public OnTaskPodControllerImplBrowserTestBase,
      public ::testing::WithParamInterface<bool> {
 protected:
  OnTaskPodControllerImplBrowserTest() {
    // Enable Boca and consumer experience for testing purposes. This is used
    // to set up the Boca SWA for OnTask.
    scoped_feature_list_.InitWithFeatureStates(
        {{features::kBoca, true},
         {features::kBocaConsumer, true},
         {features::kBocaOnTaskPod, true},
         {features::kOnDeviceSpeechRecognition, true},
         {::features::kUseUnifiedLockedStateController, GetParam()}});
  }

  void SetUpOnMainThread() override {
    OnTaskPodControllerImplBrowserTestBase::SetUpOnMainThread();
    embedded_test_server()->AddDefaultHandlers(GetChromeTestDataDir());
    ASSERT_TRUE(embedded_test_server()->Start());
  }

  BrowserWindowInterface* LaunchAndTrackOnTaskApp() {
    base::test::TestFuture<bool> launch_future;
    system_web_app_manager()->LaunchSystemWebAppAsync(
        launch_future.GetCallback());
    if (!launch_future.Get()) {
      return nullptr;
    }
    BrowserWindowInterface* const boca_app_browser =
        FindBocaSystemWebAppBrowser();
    if (!boca_app_browser || !IsLockedForOnTask(boca_app_browser)) {
      return nullptr;
    }
    const SessionID window_id = boca_app_browser->GetSessionID();
    if (!window_id.is_valid()) {
      return nullptr;
    }
    system_web_app_manager()->SetWindowTrackerForSystemWebAppWindow(
        window_id, /*observers=*/{});
    return on_task_pod_controller() ? boca_app_browser : nullptr;
  }

  // Creates a new background tab with the specified url and navigation
  // restrictions, and waits until the specified url has been loaded.
  // Returns the newly created tab id.
  SessionID CreateBackgroundTabAndWait(
      SessionID window_id,
      const GURL& url,
      ::boca::LockedNavigationOptions::NavigationType restriction_level) {
    content::TestNavigationObserver navigation_observer(url);
    navigation_observer.StartWatchingNewWebContents();
    const SessionID tab_id =
        system_web_app_manager()->CreateBackgroundTabWithUrl(window_id, url,
                                                             restriction_level);
    navigation_observer.Wait();
    return tab_id;
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

IN_PROC_BROWSER_TEST_P(OnTaskPodControllerImplBrowserTest,
                       DestroyPodOnWindowClose) {
  // Launch OnTask SWA.
  base::test::TestFuture<bool> launch_future;
  system_web_app_manager()->LaunchSystemWebAppAsync(
      launch_future.GetCallback());
  ASSERT_TRUE(launch_future.Get());
  BrowserWindowInterface* const boca_app_browser =
      FindBocaSystemWebAppBrowser();
  ASSERT_THAT(boca_app_browser, NotNull());
  ASSERT_TRUE(IsLockedForOnTask(boca_app_browser));

  // Set up window tracker to track the app window. This is when the OnTask pod
  // is set up.
  const SessionID window_id = boca_app_browser->GetSessionID();
  ASSERT_TRUE(window_id.is_valid());
  system_web_app_manager()->SetWindowTrackerForSystemWebAppWindow(
      window_id, /*observers=*/{});
  ASSERT_THAT(on_task_pod_controller(), NotNull());

  boca_app_browser->GetTabStripModel()->CloseAllTabs();
  content::RunAllTasksUntilIdle();
  EXPECT_THAT(on_task_pod_controller(), IsNull());
}

IN_PROC_BROWSER_TEST_P(OnTaskPodControllerImplBrowserTest,
                       HidePodWhenWindowHidden) {
  // Launch OnTask SWA.
  base::test::TestFuture<bool> launch_future;
  system_web_app_manager()->LaunchSystemWebAppAsync(
      launch_future.GetCallback());
  ASSERT_TRUE(launch_future.Get());
  BrowserWindowInterface* const boca_app_browser =
      FindBocaSystemWebAppBrowser();
  ASSERT_THAT(boca_app_browser, NotNull());
  ASSERT_TRUE(IsLockedForOnTask(boca_app_browser));

  // Set up window tracker to track the app window. This is when the OnTask pod
  // is set up.
  const SessionID window_id = boca_app_browser->GetSessionID();
  ASSERT_TRUE(window_id.is_valid());
  system_web_app_manager()->SetWindowTrackerForSystemWebAppWindow(
      window_id, /*observers=*/{});
  ASSERT_THAT(on_task_pod_controller(), NotNull());

  // Hide window and verify the pod widget also gets hidden.
  boca_app_browser->GetWindow()->GetNativeWindow()->Hide();
  EXPECT_FALSE(on_task_pod_controller()->GetPodWidgetForTesting()->IsVisible());
}

IN_PROC_BROWSER_TEST_P(OnTaskPodControllerImplBrowserTest,
                       ShowPodWhenWindowShown) {
  // Launch OnTask SWA.
  base::test::TestFuture<bool> launch_future;
  system_web_app_manager()->LaunchSystemWebAppAsync(
      launch_future.GetCallback());
  ASSERT_TRUE(launch_future.Get());
  BrowserWindowInterface* const boca_app_browser =
      FindBocaSystemWebAppBrowser();
  ASSERT_THAT(boca_app_browser, NotNull());
  ASSERT_TRUE(IsLockedForOnTask(boca_app_browser));

  // Set up window tracker to track the app window. This is when the OnTask pod
  // is set up.
  const SessionID window_id = boca_app_browser->GetSessionID();
  ASSERT_TRUE(window_id.is_valid());
  system_web_app_manager()->SetWindowTrackerForSystemWebAppWindow(
      window_id, /*observers=*/{});
  ASSERT_THAT(on_task_pod_controller(), NotNull());

  // Hide window and verify the pod widget also gets hidden.
  boca_app_browser->GetWindow()->GetNativeWindow()->Hide();
  ASSERT_FALSE(on_task_pod_controller()->GetPodWidgetForTesting()->IsVisible());

  // Show the window and verify the pod is shown.
  boca_app_browser->GetWindow()->GetNativeWindow()->Show();
  EXPECT_TRUE(on_task_pod_controller()->GetPodWidgetForTesting()->IsVisible());
}

IN_PROC_BROWSER_TEST_P(OnTaskPodControllerImplBrowserTest,
                       DestroyPodOnWindowTrackerReset) {
  // Launch OnTask SWA.
  base::test::TestFuture<bool> launch_future;
  system_web_app_manager()->LaunchSystemWebAppAsync(
      launch_future.GetCallback());
  ASSERT_TRUE(launch_future.Get());
  BrowserWindowInterface* const boca_app_browser =
      FindBocaSystemWebAppBrowser();
  ASSERT_THAT(boca_app_browser, NotNull());
  ASSERT_TRUE(IsLockedForOnTask(boca_app_browser));

  // Set up window tracker to track the app window. This is when the OnTask pod
  // is set up.
  const SessionID window_id = boca_app_browser->GetSessionID();
  ASSERT_TRUE(window_id.is_valid());
  system_web_app_manager()->SetWindowTrackerForSystemWebAppWindow(
      window_id, /*observers=*/{});
  ASSERT_THAT(on_task_pod_controller(), NotNull());

  window_tracker()->InitializeBrowserInfoForTracking(nullptr);
  EXPECT_THAT(on_task_pod_controller(), IsNull());
}

IN_PROC_BROWSER_TEST_P(OnTaskPodControllerImplBrowserTest,
                       BackAndForwardButtonDisabled) {
  // Launch OnTask SWA.
  base::test::TestFuture<bool> launch_future;
  system_web_app_manager()->LaunchSystemWebAppAsync(
      launch_future.GetCallback());
  ASSERT_TRUE(launch_future.Get());
  BrowserWindowInterface* const boca_app_browser =
      FindBocaSystemWebAppBrowser();
  ASSERT_THAT(boca_app_browser, NotNull());
  ASSERT_TRUE(IsLockedForOnTask(boca_app_browser));

  // Set up window tracker to track the app window. This is when the OnTask pod
  // is set up.
  const SessionID window_id = boca_app_browser->GetSessionID();
  ASSERT_TRUE(window_id.is_valid());
  system_web_app_manager()->SetWindowTrackerForSystemWebAppWindow(
      window_id, /*observers=*/{});
  ASSERT_THAT(on_task_pod_controller(), NotNull());

  // Spawn a new tab for testing purposes.
  auto* const tab_strip_model = boca_app_browser->GetTabStripModel();
  const GURL tab_url = embedded_test_server()->GetURL("/title1.html");
  CreateBackgroundTabAndWait(
      window_id, tab_url, ::boca::LockedNavigationOptions::DOMAIN_NAVIGATION);
  ASSERT_EQ(tab_strip_model->count(), 2);
  tab_strip_model->ActivateTabAt(1);
  ASSERT_FALSE(on_task_pod_controller()->CanNavigateToPreviousPage());
  ASSERT_FALSE(on_task_pod_controller()->CanNavigateToNextPage());

  tab_strip_model->ActivateTabAt(0);
  ASSERT_FALSE(on_task_pod_controller()->CanNavigateToPreviousPage());
  ASSERT_FALSE(on_task_pod_controller()->CanNavigateToNextPage());
}

IN_PROC_BROWSER_TEST_P(OnTaskPodControllerImplBrowserTest,
                       ForwardButtonDisabled) {
  // Launch OnTask SWA.
  base::test::TestFuture<bool> launch_future;
  system_web_app_manager()->LaunchSystemWebAppAsync(
      launch_future.GetCallback());
  ASSERT_TRUE(launch_future.Get());
  BrowserWindowInterface* const boca_app_browser =
      FindBocaSystemWebAppBrowser();
  ASSERT_THAT(boca_app_browser, NotNull());
  ASSERT_TRUE(IsLockedForOnTask(boca_app_browser));

  // Set up window tracker to track the app window. This is when the OnTask pod
  // is set up.
  const SessionID window_id = boca_app_browser->GetSessionID();
  ASSERT_TRUE(window_id.is_valid());
  system_web_app_manager()->SetWindowTrackerForSystemWebAppWindow(
      window_id, /*observers=*/{});
  ASSERT_THAT(on_task_pod_controller(), NotNull());

  // Spawn a new tab for testing purposes.
  auto* const tab_strip_model = boca_app_browser->GetTabStripModel();
  const GURL tab_url = embedded_test_server()->GetURL("/title1.html");
  CreateBackgroundTabAndWait(window_id, tab_url,
                             ::boca::LockedNavigationOptions::OPEN_NAVIGATION);
  ASSERT_EQ(tab_strip_model->count(), 2);
  tab_strip_model->ActivateTabAt(1);

  // Navigate the tab to a new page.
  const GURL new_url = embedded_test_server()->GetURL("/new_page.html");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(boca_app_browser, new_url));
  EXPECT_EQ(tab_strip_model->GetActiveWebContents()->GetLastCommittedURL(),
            new_url);
  ASSERT_TRUE(on_task_pod_controller()->CanNavigateToPreviousPage());
  ASSERT_FALSE(on_task_pod_controller()->CanNavigateToNextPage());
}

IN_PROC_BROWSER_TEST_P(OnTaskPodControllerImplBrowserTest, BackButtonDisabled) {
  base::UserActionTester actions;

  // Launch OnTask SWA.
  base::test::TestFuture<bool> launch_future;
  system_web_app_manager()->LaunchSystemWebAppAsync(
      launch_future.GetCallback());
  ASSERT_TRUE(launch_future.Get());
  BrowserWindowInterface* const boca_app_browser =
      FindBocaSystemWebAppBrowser();
  ASSERT_THAT(boca_app_browser, NotNull());
  ASSERT_TRUE(IsLockedForOnTask(boca_app_browser));

  // Set up window tracker to track the app window. This is when the OnTask pod
  // is set up.
  const SessionID window_id = boca_app_browser->GetSessionID();
  ASSERT_TRUE(window_id.is_valid());
  system_web_app_manager()->SetWindowTrackerForSystemWebAppWindow(
      window_id, /*observers=*/{});
  ASSERT_THAT(on_task_pod_controller(), NotNull());

  // Spawn a new tab for testing purposes.
  auto* const tab_strip_model = boca_app_browser->GetTabStripModel();
  const GURL tab_url = embedded_test_server()->GetURL("/title1.html");
  CreateBackgroundTabAndWait(window_id, tab_url,
                             ::boca::LockedNavigationOptions::OPEN_NAVIGATION);
  ASSERT_EQ(tab_strip_model->count(), 2);
  tab_strip_model->ActivateTabAt(1);

  // Navigate the tab to a new page and then navigate back.
  const GURL new_url = embedded_test_server()->GetURL("/new_page.html");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(boca_app_browser, new_url));
  EXPECT_EQ(tab_strip_model->GetActiveWebContents()->GetLastCommittedURL(),
            new_url);
  ASSERT_TRUE(on_task_pod_controller()->CanNavigateToPreviousPage());
  on_task_pod_controller()->MaybeNavigateToPreviousPage();
  content::WaitForLoadStop(tab_strip_model->GetActiveWebContents());
  EXPECT_EQ(tab_strip_model->GetActiveWebContents()->GetLastCommittedURL(),
            tab_url);
  ASSERT_FALSE(on_task_pod_controller()->CanNavigateToPreviousPage());
  ASSERT_TRUE(on_task_pod_controller()->CanNavigateToNextPage());

  EXPECT_EQ(
      actions.GetActionCount(boca::kBocaOnTaskActionOfStudentNavigateBack), 1);
}

IN_PROC_BROWSER_TEST_P(OnTaskPodControllerImplBrowserTest,
                       NavigateBackAndForward) {
  base::UserActionTester actions;

  // Launch OnTask SWA.
  base::test::TestFuture<bool> launch_future;
  system_web_app_manager()->LaunchSystemWebAppAsync(
      launch_future.GetCallback());
  ASSERT_TRUE(launch_future.Get());
  BrowserWindowInterface* const boca_app_browser =
      FindBocaSystemWebAppBrowser();
  ASSERT_THAT(boca_app_browser, NotNull());
  ASSERT_TRUE(IsLockedForOnTask(boca_app_browser));

  // Set up window tracker to track the app window. This is when the OnTask pod
  // is set up.
  const SessionID window_id = boca_app_browser->GetSessionID();
  ASSERT_TRUE(window_id.is_valid());
  system_web_app_manager()->SetWindowTrackerForSystemWebAppWindow(
      window_id, /*observers=*/{});
  ASSERT_THAT(on_task_pod_controller(), NotNull());

  // Spawn a new tab for testing purposes.
  auto* const tab_strip_model = boca_app_browser->GetTabStripModel();
  const GURL tab_url = embedded_test_server()->GetURL("/title1.html");
  CreateBackgroundTabAndWait(window_id, tab_url,
                             ::boca::LockedNavigationOptions::OPEN_NAVIGATION);
  ASSERT_EQ(tab_strip_model->count(), 2);
  tab_strip_model->ActivateTabAt(1);

  // Navigate the tab to a new page.
  const GURL new_url = embedded_test_server()->GetURL("/new_page.html");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(boca_app_browser, new_url));
  EXPECT_EQ(tab_strip_model->GetActiveWebContents()->GetLastCommittedURL(),
            new_url);

  // Navigate back to the previous page.
  ASSERT_TRUE(on_task_pod_controller()->CanNavigateToPreviousPage());
  on_task_pod_controller()->MaybeNavigateToPreviousPage();
  content::WaitForLoadStop(tab_strip_model->GetActiveWebContents());
  EXPECT_EQ(tab_strip_model->GetActiveWebContents()->GetLastCommittedURL(),
            tab_url);

  // Navigate forward to the next page.
  ASSERT_TRUE(on_task_pod_controller()->CanNavigateToNextPage());
  on_task_pod_controller()->MaybeNavigateToNextPage();
  content::WaitForLoadStop(tab_strip_model->GetActiveWebContents());
  EXPECT_EQ(tab_strip_model->GetActiveWebContents()->GetLastCommittedURL(),
            new_url);

  EXPECT_EQ(
      actions.GetActionCount(boca::kBocaOnTaskActionOfStudentNavigateBack), 1);
  EXPECT_EQ(
      actions.GetActionCount(boca::kBocaOnTaskActionOfStudentNavigateForward),
      1);
}

IN_PROC_BROWSER_TEST_P(OnTaskPodControllerImplBrowserTest,
                       DifferentTabsWithDifferentPod) {
  // Launch OnTask SWA.
  base::test::TestFuture<bool> launch_future;
  system_web_app_manager()->LaunchSystemWebAppAsync(
      launch_future.GetCallback());
  ASSERT_TRUE(launch_future.Get());
  BrowserWindowInterface* const boca_app_browser =
      FindBocaSystemWebAppBrowser();
  ASSERT_THAT(boca_app_browser, NotNull());
  ASSERT_TRUE(IsLockedForOnTask(boca_app_browser));

  // Set up window tracker to track the app window. This is when the OnTask pod
  // is set up.
  const SessionID window_id = boca_app_browser->GetSessionID();
  ASSERT_TRUE(window_id.is_valid());
  system_web_app_manager()->SetWindowTrackerForSystemWebAppWindow(
      window_id, /*observers=*/{});
  ASSERT_THAT(on_task_pod_controller(), NotNull());

  // Spawn two new tabs for testing purposes.
  auto* const tab_strip_model = boca_app_browser->GetTabStripModel();
  const GURL tab_url_1 = embedded_test_server()->GetURL("/title1.html");
  CreateBackgroundTabAndWait(window_id, tab_url_1,
                             ::boca::LockedNavigationOptions::OPEN_NAVIGATION);
  const GURL tab_url_2 = embedded_test_server()->GetURL("/title2.html");
  CreateBackgroundTabAndWait(window_id, tab_url_2,
                             ::boca::LockedNavigationOptions::OPEN_NAVIGATION);
  ASSERT_EQ(tab_strip_model->count(), 3);

  // Navigate the first tab to a new page.
  tab_strip_model->ActivateTabAt(1);
  const GURL new_url = embedded_test_server()->GetURL("/new_page.html");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(boca_app_browser, new_url));
  EXPECT_EQ(tab_strip_model->GetActiveWebContents()->GetLastCommittedURL(),
            new_url);
  ASSERT_TRUE(on_task_pod_controller()->CanNavigateToPreviousPage());
  ASSERT_FALSE(on_task_pod_controller()->CanNavigateToNextPage());

  // The second tab should have both back and forward buttons disabled.
  tab_strip_model->ActivateTabAt(2);
  ASSERT_FALSE(on_task_pod_controller()->CanNavigateToPreviousPage());
  ASSERT_FALSE(on_task_pod_controller()->CanNavigateToNextPage());
}

IN_PROC_BROWSER_TEST_P(OnTaskPodControllerImplBrowserTest, ReloadCurrentTab) {
  base::UserActionTester actions;

  // Launch OnTask SWA.
  base::test::TestFuture<bool> launch_future;
  system_web_app_manager()->LaunchSystemWebAppAsync(
      launch_future.GetCallback());
  ASSERT_TRUE(launch_future.Get());
  BrowserWindowInterface* const boca_app_browser =
      FindBocaSystemWebAppBrowser();
  ASSERT_THAT(boca_app_browser, NotNull());
  ASSERT_TRUE(IsLockedForOnTask(boca_app_browser));

  // Set up window tracker to track the app window. This is when the OnTask pod
  // is set up.
  const SessionID window_id = boca_app_browser->GetSessionID();
  ASSERT_TRUE(window_id.is_valid());
  system_web_app_manager()->SetWindowTrackerForSystemWebAppWindow(
      window_id, /*observers=*/{});
  ASSERT_THAT(on_task_pod_controller(), NotNull());

  // Spawn a new tab for testing purposes.
  auto* const tab_strip_model = boca_app_browser->GetTabStripModel();
  const GURL tab_url = embedded_test_server()->GetURL("/title1.html");
  CreateBackgroundTabAndWait(
      window_id, tab_url, ::boca::LockedNavigationOptions::DOMAIN_NAVIGATION);
  ASSERT_EQ(tab_strip_model->count(), 2);
  tab_strip_model->ActivateTabAt(1);

  on_task_pod_controller()->ReloadCurrentPage();
  content::WaitForLoadStop(tab_strip_model->GetActiveWebContents());
  EXPECT_EQ(tab_strip_model->GetActiveWebContents()->GetLastCommittedURL(),
            tab_url);

  tab_strip_model->ActivateTabAt(0);
  on_task_pod_controller()->ReloadCurrentPage();
  content::WaitForLoadStop(tab_strip_model->GetActiveWebContents());
  EXPECT_NE(tab_strip_model->GetActiveWebContents()->GetLastCommittedURL(),
            tab_url);

  EXPECT_EQ(actions.GetActionCount(boca::kBocaOnTaskActionOfStudentReloadPage),
            2);
}

IN_PROC_BROWSER_TEST_P(OnTaskPodControllerImplBrowserTest,
                       ReloadCurrentTabDuringPendingDeskRemoval) {
  BrowserWindowInterface* const boca_app_browser = LaunchAndTrackOnTaskApp();
  ASSERT_THAT(boca_app_browser, NotNull());

  // Create Desk 2 and keep the default browser there so overview stays open and
  // the browser process stays alive while Desk 1 is pending removal.
  auto* const desks_controller = DesksController::Get();
  const Desk* const desk_1 = desks_controller->active_desk();
  NewDesk();
  ASSERT_EQ(desks_controller->GetNumberOfDesks(), 2);
  desks_controller->SendToDeskAtIndex(browser()->GetWindow()->GetNativeWindow(),
                                      1);
  ASSERT_EQ(desks_controller->active_desk(), desk_1);

  content::WebContents* const active_contents =
      boca_app_browser->GetTabStripModel()->GetActiveWebContents();
  ASSERT_THAT(active_contents, NotNull());
  content::WaitForLoadStop(active_contents);
  base::WeakPtr<content::WebContents> weak_contents =
      active_contents->GetWeakPtr();

  // Spoken feedback keeps the desk-removal undo toast persistent, and reduced
  // animations cause cancelling the toast to finalize desk removal immediately.
  auto* const accessibility_controller =
      Shell::Get()->accessibility_controller();
  accessibility_controller->spoken_feedback().SetEnabled(true);
  accessibility_controller->reduced_animations().SetEnabled(true);
  ASSERT_TRUE(accessibility_controller->spoken_feedback().enabled());

  ToggleOverview();
  WaitForOverviewEntered();
  ASSERT_TRUE(OverviewController::Get()->InOverviewSession());

  RemoveDesk(desk_1, DeskCloseType::kCloseAllWindowsAndWait);
  ASSERT_EQ(desks_controller->GetNumberOfDesks(), 1);
  ASSERT_TRUE(OverviewController::Get()->InOverviewSession());

  // Reload is ignored while the window's desk is pending removal, leaving the
  // tab alive and overview open until the removal is committed or undone.
  NavigationStartCounter nav_counter(active_contents);
  base::UserActionTester actions;
  on_task_pod_controller()->ReloadCurrentPage();
  EXPECT_TRUE(weak_contents);
  EXPECT_TRUE(OverviewController::Get()->InOverviewSession());
  EXPECT_EQ(nav_counter.count(), 0);
  EXPECT_EQ(actions.GetActionCount(boca::kBocaOnTaskActionOfStudentReloadPage),
            0);

  desks_controller->MaybeCommitPendingDeskRemoval();
  content::RunAllTasksUntilIdle();
  EXPECT_FALSE(weak_contents);
  EXPECT_THAT(on_task_pod_controller(), IsNull());
}

IN_PROC_BROWSER_TEST_P(OnTaskPodControllerImplBrowserTest,
                       ReloadCurrentTabFloatedDuringPendingDeskRemoval) {
  BrowserWindowInterface* const boca_app_browser = LaunchAndTrackOnTaskApp();
  ASSERT_THAT(boca_app_browser, NotNull());

  // Simulate a Boca window that was floated before OnTask preparation cleared
  // `kSupportsFloatedStateKey` (clearing the property does not unfloat it).
  aura::Window* const boca_window =
      boca_app_browser->GetWindow()->GetNativeWindow();
  boca_window->SetProperty(chromeos::kSupportsFloatedStateKey, true);
  const WindowFloatWMEvent float_event(
      chromeos::FloatStartLocation::kBottomRight);
  WindowState::Get(boca_window)->OnWMEvent(&float_event);
  boca_window->SetProperty(chromeos::kSupportsFloatedStateKey, false);
  ASSERT_TRUE(WindowState::Get(boca_window)->IsFloated());
  ASSERT_THAT(desks_util::GetDeskContainerForContext(boca_window), IsNull());

  auto* const desks_controller = DesksController::Get();
  const Desk* const desk_1 = desks_controller->active_desk();
  ASSERT_EQ(desks_util::GetDeskForContext(boca_window), desk_1);
  NewDesk();
  ASSERT_EQ(desks_controller->GetNumberOfDesks(), 2);
  desks_controller->SendToDeskAtIndex(browser()->GetWindow()->GetNativeWindow(),
                                      1);

  content::WebContents* const active_contents =
      boca_app_browser->GetTabStripModel()->GetActiveWebContents();
  ASSERT_THAT(active_contents, NotNull());
  content::WaitForLoadStop(active_contents);
  base::WeakPtr<content::WebContents> weak_contents =
      active_contents->GetWeakPtr();

  auto* const accessibility_controller =
      Shell::Get()->accessibility_controller();
  accessibility_controller->spoken_feedback().SetEnabled(true);
  accessibility_controller->reduced_animations().SetEnabled(true);

  ToggleOverview();
  WaitForOverviewEntered();
  RemoveDesk(desk_1, DeskCloseType::kCloseAllWindowsAndWait);
  ASSERT_EQ(desks_controller->GetNumberOfDesks(), 1);
  ASSERT_EQ(desks_util::GetDeskForContext(boca_window), desk_1);
  ASSERT_FALSE(desks_controller->HasDesk(desk_1));

  NavigationStartCounter nav_counter(active_contents);
  base::UserActionTester actions;
  on_task_pod_controller()->ReloadCurrentPage();
  EXPECT_TRUE(weak_contents);
  EXPECT_TRUE(OverviewController::Get()->InOverviewSession());
  EXPECT_EQ(nav_counter.count(), 0);
  EXPECT_EQ(actions.GetActionCount(boca::kBocaOnTaskActionOfStudentReloadPage),
            0);

  desks_controller->MaybeCommitPendingDeskRemoval();
  content::RunAllTasksUntilIdle();
  EXPECT_FALSE(weak_contents);
  EXPECT_THAT(on_task_pod_controller(), IsNull());
}

IN_PROC_BROWSER_TEST_P(OnTaskPodControllerImplBrowserTest,
                       ReloadCurrentTabClosedDuringFocus) {
  BrowserWindowInterface* const boca_app_browser = LaunchAndTrackOnTaskApp();
  ASSERT_THAT(boca_app_browser, NotNull());

  auto* const tab_strip_model = boca_app_browser->GetTabStripModel();
  const GURL tab_url = embedded_test_server()->GetURL("/title1.html");
  CreateBackgroundTabAndWait(boca_app_browser->GetSessionID(), tab_url,
                             ::boca::LockedNavigationOptions::OPEN_NAVIGATION);
  ASSERT_EQ(tab_strip_model->count(), 2);
  tab_strip_model->ActivateTabAt(1);

  content::WebContents* const home_contents =
      tab_strip_model->GetWebContentsAt(0);
  content::WebContents* const active_contents =
      tab_strip_model->GetActiveWebContents();
  ASSERT_THAT(home_contents, NotNull());
  ASSERT_THAT(active_contents, NotNull());
  ASSERT_NE(home_contents, active_contents);
  base::WeakPtr<content::WebContents> weak_active_contents =
      active_contents->GetWeakPtr();

  // Move activation to the default browser so `ReloadCurrentPage()` triggers a
  // window activation when focusing `active_contents`.
  browser()->GetWindow()->Activate();
  ASSERT_FALSE(boca_app_browser->GetWindow()->IsActive());

  RunOnceOnWindowActivatedObserver close_observer(
      boca_app_browser->GetWindow()->GetNativeWindow(),
      base::BindLambdaForTesting([tab_strip_model]() {
        tab_strip_model->CloseWebContentsAt(/*index=*/1,
                                            TabCloseTypes::CLOSE_NONE);
      }));
  NavigationStartCounter home_nav_counter(home_contents);

  on_task_pod_controller()->ReloadCurrentPage();
  EXPECT_FALSE(weak_active_contents);
  EXPECT_EQ(tab_strip_model->count(), 1);
  EXPECT_EQ(home_nav_counter.count(), 0);
}

IN_PROC_BROWSER_TEST_P(OnTaskPodControllerImplBrowserTest,
                       ReloadCurrentTabSwitchedDuringFocus) {
  BrowserWindowInterface* const boca_app_browser = LaunchAndTrackOnTaskApp();
  ASSERT_THAT(boca_app_browser, NotNull());

  auto* const tab_strip_model = boca_app_browser->GetTabStripModel();
  const GURL tab_url = embedded_test_server()->GetURL("/title1.html");
  CreateBackgroundTabAndWait(boca_app_browser->GetSessionID(), tab_url,
                             ::boca::LockedNavigationOptions::OPEN_NAVIGATION);
  ASSERT_EQ(tab_strip_model->count(), 2);
  tab_strip_model->ActivateTabAt(1);

  content::WebContents* const home_contents =
      tab_strip_model->GetWebContentsAt(0);
  content::WebContents* const second_contents =
      tab_strip_model->GetActiveWebContents();
  ASSERT_THAT(home_contents, NotNull());
  ASSERT_THAT(second_contents, NotNull());
  ASSERT_NE(home_contents, second_contents);
  base::WeakPtr<content::WebContents> weak_second_contents =
      second_contents->GetWeakPtr();

  browser()->GetWindow()->Activate();
  ASSERT_FALSE(boca_app_browser->GetWindow()->IsActive());

  RunOnceOnWindowActivatedObserver switch_observer(
      boca_app_browser->GetWindow()->GetNativeWindow(),
      base::BindLambdaForTesting(
          [tab_strip_model]() { tab_strip_model->ActivateTabAt(0); }));
  NavigationStartCounter home_nav_counter(home_contents);
  NavigationStartCounter second_nav_counter(second_contents);

  on_task_pod_controller()->ReloadCurrentPage();
  EXPECT_TRUE(weak_second_contents);
  EXPECT_EQ(tab_strip_model->count(), 2);
  EXPECT_EQ(tab_strip_model->GetActiveWebContents(), home_contents);
  EXPECT_EQ(home_nav_counter.count(), 0);
  EXPECT_EQ(second_nav_counter.count(), 0);
}

IN_PROC_BROWSER_TEST_P(OnTaskPodControllerImplBrowserTest,
                       ReloadCurrentTabControllerDestroyedDuringFocus) {
  BrowserWindowInterface* const boca_app_browser = LaunchAndTrackOnTaskApp();
  ASSERT_THAT(boca_app_browser, NotNull());

  content::WebContents* const active_contents =
      boca_app_browser->GetTabStripModel()->GetActiveWebContents();
  ASSERT_THAT(active_contents, NotNull());
  content::WaitForLoadStop(active_contents);
  base::WeakPtr<content::WebContents> weak_contents =
      active_contents->GetWeakPtr();

  browser()->GetWindow()->Activate();
  ASSERT_FALSE(boca_app_browser->GetWindow()->IsActive());

  // Reset tracking during activation so `OnTaskPodControllerImpl` is destroyed
  // synchronously while `active_contents` stays alive, exercising `!weak_this`
  // independently of `!weak_contents`.
  RunOnceOnWindowActivatedObserver destroy_observer(
      boca_app_browser->GetWindow()->GetNativeWindow(),
      base::BindLambdaForTesting([this]() {
        window_tracker()->InitializeBrowserInfoForTracking(nullptr);
      }));
  NavigationStartCounter nav_counter(active_contents);

  on_task_pod_controller()->ReloadCurrentPage();
  EXPECT_THAT(on_task_pod_controller(), IsNull());
  EXPECT_TRUE(weak_contents);
  EXPECT_EQ(nav_counter.count(), 0);
}

IN_PROC_BROWSER_TEST_P(OnTaskPodControllerImplBrowserTest,
                       ReloadCurrentTabWhenMinimized) {
  BrowserWindowInterface* const boca_app_browser = LaunchAndTrackOnTaskApp();
  ASSERT_THAT(boca_app_browser, NotNull());

  views::Widget* const pod_widget =
      on_task_pod_controller()->GetPodWidgetForTesting();
  ASSERT_THAT(pod_widget, NotNull());

  content::WebContents* const active_contents =
      boca_app_browser->GetTabStripModel()->GetActiveWebContents();
  ASSERT_THAT(active_contents, NotNull());
  content::WaitForLoadStop(active_contents);

  boca_app_browser->GetWindow()->Minimize();
  ASSERT_TRUE(boca_app_browser->GetWindow()->IsMinimized());
  ASSERT_FALSE(pod_widget->IsVisible());

  NavigationStartCounter nav_counter(active_contents);
  on_task_pod_controller()->ReloadCurrentPage();
  EXPECT_FALSE(boca_app_browser->GetWindow()->IsMinimized());
  EXPECT_TRUE(boca_app_browser->GetWindow()->IsActive());
  EXPECT_TRUE(pod_widget->IsVisible());
  EXPECT_FALSE(pod_widget->IsActive());
  EXPECT_EQ(nav_counter.count(), 1);
  content::WaitForLoadStop(active_contents);
}

IN_PROC_BROWSER_TEST_P(OnTaskPodControllerImplBrowserTest,
                       DisablePinTabStripFunctionalityWhenUnlocked) {
  // Launch OnTask SWA.
  base::test::TestFuture<bool> launch_future;
  system_web_app_manager()->LaunchSystemWebAppAsync(
      launch_future.GetCallback());
  ASSERT_TRUE(launch_future.Get());
  BrowserWindowInterface* const boca_app_browser =
      FindBocaSystemWebAppBrowser();
  ASSERT_THAT(boca_app_browser, NotNull());
  ASSERT_TRUE(IsLockedForOnTask(boca_app_browser));

  // Set up window tracker to track the app window. This is when the OnTask pod
  // is set up.
  const SessionID window_id = boca_app_browser->GetSessionID();
  ASSERT_TRUE(window_id.is_valid());
  system_web_app_manager()->SetWindowTrackerForSystemWebAppWindow(
      window_id, /*observers=*/{});
  ASSERT_THAT(on_task_pod_controller(), NotNull());

  // Spawn a new tab for testing purposes.
  auto* const tab_strip_model = boca_app_browser->GetTabStripModel();
  const GURL tab_url = embedded_test_server()->GetURL("/title1.html");
  CreateBackgroundTabAndWait(window_id, tab_url,
                             ::boca::LockedNavigationOptions::OPEN_NAVIGATION);
  ASSERT_EQ(tab_strip_model->count(), 2);
  EXPECT_FALSE(on_task_pod_controller()->CanToggleTabStripVisibility());
}

IN_PROC_BROWSER_TEST_P(OnTaskPodControllerImplBrowserTest,
                       EnablePinTabStripFunctionalityWhenLocked) {
  // Launch OnTask SWA.
  base::test::TestFuture<bool> launch_future;
  system_web_app_manager()->LaunchSystemWebAppAsync(
      launch_future.GetCallback());
  ASSERT_TRUE(launch_future.Get());
  BrowserWindowInterface* const boca_app_browser =
      FindBocaSystemWebAppBrowser();
  ASSERT_THAT(boca_app_browser, NotNull());
  ASSERT_TRUE(IsLockedForOnTask(boca_app_browser));

  // Set up window tracker to track the app window. This is when the OnTask pod
  // is set up.
  const SessionID window_id = boca_app_browser->GetSessionID();
  ASSERT_TRUE(window_id.is_valid());
  system_web_app_manager()->SetWindowTrackerForSystemWebAppWindow(
      window_id, /*observers=*/{});
  system_web_app_manager()->SetPinStateForSystemWebAppWindow(/*pinned=*/true,
                                                             window_id);
  ASSERT_THAT(on_task_pod_controller(), NotNull());

  // Spawn a new tab for testing purposes.
  auto* const tab_strip_model = boca_app_browser->GetTabStripModel();
  const GURL tab_url = embedded_test_server()->GetURL("/title1.html");
  CreateBackgroundTabAndWait(window_id, tab_url,
                             ::boca::LockedNavigationOptions::OPEN_NAVIGATION);
  ASSERT_EQ(tab_strip_model->count(), 2);
  EXPECT_TRUE(on_task_pod_controller()->CanToggleTabStripVisibility());
}

IN_PROC_BROWSER_TEST_P(
    OnTaskPodControllerImplBrowserTest,
    EnablePinTabStripFunctionalityWhenLockedAndPinAnotherWindow) {
  // Launch OnTask SWA.
  base::test::TestFuture<bool> launch_future;
  system_web_app_manager()->LaunchSystemWebAppAsync(
      launch_future.GetCallback());
  ASSERT_TRUE(launch_future.Get());
  BrowserWindowInterface* const boca_app_browser =
      FindBocaSystemWebAppBrowser();
  ASSERT_THAT(boca_app_browser, NotNull());
  ASSERT_TRUE(IsLockedForOnTask(boca_app_browser));

  // Set up window tracker to track the app window. This is when the OnTask pod
  // is set up.
  const SessionID window_id = boca_app_browser->GetSessionID();
  ASSERT_TRUE(window_id.is_valid());
  system_web_app_manager()->SetWindowTrackerForSystemWebAppWindow(
      window_id, /*observers=*/{});
  system_web_app_manager()->SetPinStateForSystemWebAppWindow(/*pinned=*/true,
                                                             window_id);
  ASSERT_THAT(on_task_pod_controller(), NotNull());

  // Spawn a new tab for testing purposes.
  auto* const tab_strip_model = boca_app_browser->GetTabStripModel();
  const GURL tab_url = embedded_test_server()->GetURL("/title1.html");
  CreateBackgroundTabAndWait(window_id, tab_url,
                             ::boca::LockedNavigationOptions::OPEN_NAVIGATION);
  ASSERT_EQ(tab_strip_model->count(), 2);
  ASSERT_TRUE(on_task_pod_controller()->CanToggleTabStripVisibility());

  // Pin another browser.
  BrowserWindowInterface* const new_browser = browser();
  chrome::NewTab(new_browser, NewTabTypes::kNoUserAction);
  aura::Window* const new_window = new_browser->GetWindow()->GetNativeWindow();
  PinWindow(new_window, /*trusted=*/true);
  ASSERT_TRUE(on_task_pod_controller()->CanToggleTabStripVisibility());
}

IN_PROC_BROWSER_TEST_P(OnTaskPodControllerImplBrowserTest, HidePodWhenPaused) {
  // Launch OnTask SWA.
  base::test::TestFuture<bool> launch_future;
  system_web_app_manager()->LaunchSystemWebAppAsync(
      launch_future.GetCallback());
  ASSERT_TRUE(launch_future.Get());
  BrowserWindowInterface* const boca_app_browser =
      FindBocaSystemWebAppBrowser();
  ASSERT_THAT(boca_app_browser, NotNull());
  ASSERT_TRUE(IsLockedForOnTask(boca_app_browser));

  // Set up window tracker to track the app window. This is when the OnTask pod
  // is set up.
  const SessionID window_id = boca_app_browser->GetSessionID();
  ASSERT_TRUE(window_id.is_valid());
  system_web_app_manager()->SetWindowTrackerForSystemWebAppWindow(
      window_id, /*observers=*/{});

  // Pause the app and verify the pod widget also gets hidden.
  system_web_app_manager()->SetPinStateForSystemWebAppWindow(/*pinned=*/true,
                                                             window_id);
  system_web_app_manager()->SetPauseStateForSystemWebAppWindow(/*paused=*/true,
                                                               window_id);
  ASSERT_THAT(on_task_pod_controller(), NotNull());
  EXPECT_FALSE(on_task_pod_controller()->GetPodWidgetForTesting()->IsVisible());
  EXPECT_FALSE(on_task_pod_controller()->CanToggleTabStripVisibility());
}

IN_PROC_BROWSER_TEST_P(OnTaskPodControllerImplBrowserTest,
                       ShowPodWhenUnpaused) {
  // Launch OnTask SWA.
  base::test::TestFuture<bool> launch_future;
  system_web_app_manager()->LaunchSystemWebAppAsync(
      launch_future.GetCallback());
  ASSERT_TRUE(launch_future.Get());
  BrowserWindowInterface* const boca_app_browser =
      FindBocaSystemWebAppBrowser();
  ASSERT_THAT(boca_app_browser, NotNull());
  ASSERT_TRUE(IsLockedForOnTask(boca_app_browser));

  // Set up window tracker to track the app window. This is when the OnTask pod
  // is set up.
  const SessionID window_id = boca_app_browser->GetSessionID();
  ASSERT_TRUE(window_id.is_valid());
  system_web_app_manager()->SetWindowTrackerForSystemWebAppWindow(
      window_id, /*observers=*/{});

  // Pause the app and verify the pod widget also gets hidden.
  system_web_app_manager()->SetPinStateForSystemWebAppWindow(/*pinned=*/true,
                                                             window_id);
  system_web_app_manager()->SetPauseStateForSystemWebAppWindow(/*paused=*/true,
                                                               window_id);
  ASSERT_THAT(on_task_pod_controller(), NotNull());
  EXPECT_FALSE(on_task_pod_controller()->GetPodWidgetForTesting()->IsVisible());
  EXPECT_FALSE(on_task_pod_controller()->CanToggleTabStripVisibility());

  // Unpin and unpause the app and verify the pod widget is shown.
  system_web_app_manager()->SetPinStateForSystemWebAppWindow(/*pinned=*/false,
                                                             window_id);
  system_web_app_manager()->SetPauseStateForSystemWebAppWindow(/*paused=*/false,
                                                               window_id);
  ASSERT_THAT(on_task_pod_controller(), NotNull());
  EXPECT_TRUE(on_task_pod_controller()->GetPodWidgetForTesting()->IsVisible());
  EXPECT_FALSE(on_task_pod_controller()->CanToggleTabStripVisibility());

  // Pin the app and verify that the pin tab strip button is now visible.
  system_web_app_manager()->SetPinStateForSystemWebAppWindow(/*pinned=*/true,
                                                             window_id);
  EXPECT_TRUE(on_task_pod_controller()->GetPodWidgetForTesting()->IsVisible());
  EXPECT_TRUE(on_task_pod_controller()->CanToggleTabStripVisibility());
}

IN_PROC_BROWSER_TEST_P(OnTaskPodControllerImplBrowserTest,
                       ShowAndHideTabStripWhenTogglePinTabStripButton) {
  base::UserActionTester actions;

  // Launch OnTask SWA.
  base::test::TestFuture<bool> launch_future;
  system_web_app_manager()->LaunchSystemWebAppAsync(
      launch_future.GetCallback());
  ASSERT_TRUE(launch_future.Get());
  BrowserWindowInterface* const boca_app_browser =
      FindBocaSystemWebAppBrowser();
  ASSERT_THAT(boca_app_browser, NotNull());
  ASSERT_TRUE(IsLockedForOnTask(boca_app_browser));

  // Set up window tracker to track the app window. This is when the OnTask pod
  // is set up.
  const SessionID window_id = boca_app_browser->GetSessionID();
  ASSERT_TRUE(window_id.is_valid());
  system_web_app_manager()->SetWindowTrackerForSystemWebAppWindow(
      window_id, /*observers=*/{});
  system_web_app_manager()->SetPinStateForSystemWebAppWindow(/*pinned=*/true,
                                                             window_id);
  ASSERT_THAT(on_task_pod_controller(), NotNull());

  // Spawn a new tab for testing purposes.
  auto* const tab_strip_model = boca_app_browser->GetTabStripModel();
  const GURL tab_url = embedded_test_server()->GetURL("/title1.html");
  CreateBackgroundTabAndWait(window_id, tab_url,
                             ::boca::LockedNavigationOptions::OPEN_NAVIGATION);
  ASSERT_EQ(tab_strip_model->count(), 2);
  ASSERT_TRUE(on_task_pod_controller()->CanToggleTabStripVisibility());

  on_task_pod_controller()->ToggleTabStripVisibility(true, true);
  EXPECT_THAT(on_task_pod_controller()->GetTabStripRevealLockForTesting(),
              NotNull());
  on_task_pod_controller()->ToggleTabStripVisibility(false, true);
  EXPECT_THAT(on_task_pod_controller()->GetTabStripRevealLockForTesting(),
              IsNull());

  EXPECT_EQ(actions.GetActionCount(
                boca::kBocaOnTaskActionOfStudentToggleTabStripVisibility),
            2);
}

IN_PROC_BROWSER_TEST_P(OnTaskPodControllerImplBrowserTest,
                       RepositionPodOnWindowBoundsChanged) {
  // Launch OnTask SWA.
  base::test::TestFuture<bool> launch_future;
  system_web_app_manager()->LaunchSystemWebAppAsync(
      launch_future.GetCallback());
  ASSERT_TRUE(launch_future.Get());
  BrowserWindowInterface* const boca_app_browser =
      FindBocaSystemWebAppBrowser();
  ASSERT_THAT(boca_app_browser, NotNull());
  ASSERT_TRUE(IsLockedForOnTask(boca_app_browser));

  // Set up window tracker to track the app window. This is when the OnTask pod
  // is set up.
  const SessionID window_id = boca_app_browser->GetSessionID();
  ASSERT_TRUE(window_id.is_valid());
  system_web_app_manager()->SetWindowTrackerForSystemWebAppWindow(
      window_id, /*observers=*/{});
  ASSERT_THAT(on_task_pod_controller(), NotNull());

  // Verify initial pod position.
  ASSERT_EQ(on_task_pod_controller()->GetSnapLocationForTesting(),
            OnTaskPodSnapLocation::kTopLeft);
  views::Widget* const on_task_pod_widget =
      on_task_pod_controller()->GetPodWidgetForTesting();
  const gfx::Rect boca_app_browser_bounds =
      on_task_pod_widget->parent()->GetWindowBoundsInScreen();
  const int boca_app_browser_frame_header_height =
      boca::GetFrameHeaderHeight(on_task_pod_widget->parent());
  EXPECT_EQ(on_task_pod_widget->GetWindowBoundsInScreen().origin(),
            gfx::Point(boca_app_browser_bounds.x() + kPodVerticalBorder,
                       boca_app_browser_bounds.y() +
                           boca_app_browser_frame_header_height +
                           kPodHorizontalBorder));

  // Update browser window bounds and verify the new position of the pod.
  const gfx::Rect new_boca_app_browser_bounds(
      boca_app_browser_bounds.x() + 1, boca_app_browser_bounds.y() + 1,
      boca_app_browser_bounds.width() + 1,
      boca_app_browser_bounds.height() + 1);
  on_task_pod_widget->parent()->SetBounds(new_boca_app_browser_bounds);
  EXPECT_EQ(on_task_pod_widget->GetWindowBoundsInScreen().origin(),
            gfx::Point(new_boca_app_browser_bounds.x() + kPodVerticalBorder,
                       new_boca_app_browser_bounds.y() +
                           boca_app_browser_frame_header_height +
                           kPodHorizontalBorder));
}

IN_PROC_BROWSER_TEST_P(OnTaskPodControllerImplBrowserTest, SetPodSnapLocation) {
  base::UserActionTester actions;

  // Launch OnTask SWA.
  base::test::TestFuture<bool> launch_future;
  system_web_app_manager()->LaunchSystemWebAppAsync(
      launch_future.GetCallback());
  ASSERT_TRUE(launch_future.Get());
  BrowserWindowInterface* const boca_app_browser =
      FindBocaSystemWebAppBrowser();
  ASSERT_THAT(boca_app_browser, NotNull());
  ASSERT_TRUE(IsLockedForOnTask(boca_app_browser));

  // Set up window tracker to track the app window. This is when the OnTask pod
  // is set up.
  const SessionID window_id = boca_app_browser->GetSessionID();
  ASSERT_TRUE(window_id.is_valid());
  system_web_app_manager()->SetWindowTrackerForSystemWebAppWindow(
      window_id, /*observers=*/{});
  ASSERT_THAT(on_task_pod_controller(), NotNull());

  // Verify initial pod snap location with position.
  ASSERT_EQ(on_task_pod_controller()->GetSnapLocationForTesting(),
            OnTaskPodSnapLocation::kTopLeft);
  views::Widget* const on_task_pod_widget =
      on_task_pod_controller()->GetPodWidgetForTesting();
  const gfx::Rect boca_app_browser_bounds =
      on_task_pod_widget->parent()->GetWindowBoundsInScreen();
  const int boca_app_browser_frame_header_height =
      boca::GetFrameHeaderHeight(on_task_pod_widget->parent());
  EXPECT_EQ(on_task_pod_widget->GetWindowBoundsInScreen().origin(),
            gfx::Point(boca_app_browser_bounds.x() + kPodVerticalBorder,
                       boca_app_browser_bounds.y() +
                           boca_app_browser_frame_header_height +
                           kPodHorizontalBorder));

  // Update pod snap location and verify its new position.
  on_task_pod_controller()->SetSnapLocation(OnTaskPodSnapLocation::kTopRight);
  ASSERT_EQ(on_task_pod_controller()->GetSnapLocationForTesting(),
            OnTaskPodSnapLocation::kTopRight);
  EXPECT_EQ(on_task_pod_widget->GetWindowBoundsInScreen().origin(),
            gfx::Point(boca_app_browser_bounds.right() -
                           on_task_pod_widget->GetContentsView()
                               ->GetPreferredSize()
                               .width() -
                           kPodVerticalBorder,
                       boca_app_browser_bounds.y() +
                           boca_app_browser_frame_header_height +
                           kPodHorizontalBorder));

  // Update pod snap location to its initial value and verify its position is
  // reset.
  on_task_pod_controller()->SetSnapLocation(OnTaskPodSnapLocation::kTopLeft);
  ASSERT_EQ(on_task_pod_controller()->GetSnapLocationForTesting(),
            OnTaskPodSnapLocation::kTopLeft);
  EXPECT_EQ(on_task_pod_widget->GetWindowBoundsInScreen().origin(),
            gfx::Point(boca_app_browser_bounds.x() + kPodVerticalBorder,
                       boca_app_browser_bounds.y() +
                           boca_app_browser_frame_header_height +
                           kPodHorizontalBorder));

  EXPECT_EQ(actions.GetActionCount(
                boca::kBocaOnTaskActionOfStudentSetSnapLocationToRight),
            1);
  EXPECT_EQ(actions.GetActionCount(
                boca::kBocaOnTaskActionOfStudentSetSnapLocationToLeft),
            1);
}

IN_PROC_BROWSER_TEST_P(OnTaskPodControllerImplBrowserTest,
                       RepositionPodWhenSnapLocationAndLocked) {
  base::UserActionTester actions;

  // Launch OnTask SWA.
  base::test::TestFuture<bool> launch_future;
  system_web_app_manager()->LaunchSystemWebAppAsync(
      launch_future.GetCallback());
  ASSERT_TRUE(launch_future.Get());
  BrowserWindowInterface* const boca_app_browser =
      FindBocaSystemWebAppBrowser();
  ASSERT_THAT(boca_app_browser, NotNull());
  ASSERT_TRUE(IsLockedForOnTask(boca_app_browser));

  // Set up window tracker to track the app window. This is when the OnTask pod
  // is set up.
  const SessionID window_id = boca_app_browser->GetSessionID();
  ASSERT_TRUE(window_id.is_valid());
  system_web_app_manager()->SetWindowTrackerForSystemWebAppWindow(
      window_id, /*observers=*/{});
  ASSERT_THAT(on_task_pod_controller(), NotNull());

  // Verify initial pod position.
  ASSERT_EQ(on_task_pod_controller()->GetSnapLocationForTesting(),
            OnTaskPodSnapLocation::kTopLeft);
  views::Widget* const on_task_pod_widget =
      on_task_pod_controller()->GetPodWidgetForTesting();
  const gfx::Rect boca_app_browser_bounds =
      on_task_pod_widget->parent()->GetWindowBoundsInScreen();
  const int boca_app_browser_frame_header_height =
      boca::GetFrameHeaderHeight(on_task_pod_widget->parent());
  EXPECT_EQ(on_task_pod_widget->GetWindowBoundsInScreen().origin(),
            gfx::Point(boca_app_browser_bounds.x() + kPodVerticalBorder,
                       boca_app_browser_bounds.y() +
                           boca_app_browser_frame_header_height +
                           kPodHorizontalBorder));

  // Update pod snap location and verify its new position.
  on_task_pod_controller()->SetSnapLocation(OnTaskPodSnapLocation::kTopRight);
  ASSERT_EQ(on_task_pod_controller()->GetSnapLocationForTesting(),
            OnTaskPodSnapLocation::kTopRight);
  EXPECT_EQ(on_task_pod_widget->GetWindowBoundsInScreen().origin(),
            gfx::Point(boca_app_browser_bounds.right() -
                           on_task_pod_widget->GetContentsView()
                               ->GetPreferredSize()
                               .width() -
                           kPodVerticalBorder,
                       boca_app_browser_bounds.y() +
                           boca_app_browser_frame_header_height +
                           kPodHorizontalBorder));

  // Pin the window and verify the new position of the pod.
  system_web_app_manager()->SetPinStateForSystemWebAppWindow(/*pinned=*/true,
                                                             window_id);
  ASSERT_THAT(on_task_pod_controller(), NotNull());
  const gfx::Rect new_boca_app_browser_bounds =
      on_task_pod_widget->parent()->GetWindowBoundsInScreen();
  EXPECT_EQ(on_task_pod_widget->GetWindowBoundsInScreen().origin(),
            gfx::Point(new_boca_app_browser_bounds.right() -
                           on_task_pod_widget->GetContentsView()
                               ->GetPreferredSize()
                               .width() -
                           kPodVerticalBorder,
                       new_boca_app_browser_bounds.y() +
                           boca_app_browser_frame_header_height +
                           kPodHorizontalBorder));

  EXPECT_EQ(actions.GetActionCount(
                boca::kBocaOnTaskActionOfStudentSetSnapLocationToRight),
            1);
}

IN_PROC_BROWSER_TEST_P(OnTaskPodControllerImplBrowserTest,
                       FocusShouldEscapePod) {
  // Launch OnTask SWA.
  base::test::TestFuture<bool> launch_future;
  system_web_app_manager()->LaunchSystemWebAppAsync(
      launch_future.GetCallback());
  ASSERT_TRUE(launch_future.Get());
  BrowserWindowInterface* const boca_app_browser =
      FindBocaSystemWebAppBrowser();
  ASSERT_THAT(boca_app_browser, NotNull());
  ASSERT_TRUE(IsLockedForOnTask(boca_app_browser));

  // Set up window tracker to track the app window. This is when the OnTask pod
  // is set up.
  const SessionID window_id = boca_app_browser->GetSessionID();
  ASSERT_TRUE(window_id.is_valid());
  system_web_app_manager()->SetWindowTrackerForSystemWebAppWindow(
      window_id, /*observers=*/{});
  ASSERT_THAT(on_task_pod_controller(), NotNull());
  views::Widget* const on_task_pod_widget =
      on_task_pod_controller()->GetPodWidgetForTesting();
  OnTaskPodView* const on_task_pod_view =
      static_cast<OnTaskPodView*>(on_task_pod_widget->GetContentsView());
  views::FocusManager* const focus_manager =
      on_task_pod_widget->GetFocusManager();

  // Set focus to the last focusable element, focus should move outside the pod
  // widget when advancing focus.
  focus_manager->SetFocusedView(
      on_task_pod_view->reload_tab_button_for_testing());
  ASSERT_EQ(on_task_pod_view->reload_tab_button_for_testing(),
            focus_manager->GetFocusedView());
  focus_manager->AdvanceFocus(/*reverse=*/false);
  EXPECT_NE(on_task_pod_view->dock_left_button_for_testing(),
            focus_manager->GetFocusedView());

  // Set focus to the first focusable element, focus should move outside the pod
  // widget when reverse advancing focus.
  focus_manager->SetFocusedView(
      on_task_pod_view->dock_left_button_for_testing());
  ASSERT_EQ(on_task_pod_view->dock_left_button_for_testing(),
            focus_manager->GetFocusedView());
  focus_manager->AdvanceFocus(/*reverse=*/true);
  EXPECT_NE(on_task_pod_view->reload_tab_button_for_testing(),
            focus_manager->GetFocusedView());
}

INSTANTIATE_TEST_SUITE_P(All,
                         OnTaskPodControllerImplBrowserTest,
                         ::testing::Bool());

}  // namespace
}  // namespace ash
