// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "build/build_config.h"
#include "chrome/browser/ui/tabs/tab_enums.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"

#if BUILDFLAG(IS_WIN)
#include <memory>
#include <utility>

#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/test/bind.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/default_browser/default_browser_features.h"
#include "chrome/browser/default_browser/default_browser_manager.h"
#include "chrome/browser/default_browser/setters/default_browser_visual_guided_setter.h"
#include "chrome/browser/default_browser/test_support/fake_default_browser_monitor.h"
#include "chrome/browser/default_browser/test_support/fake_shell_delegate.h"
#include "chrome/browser/global_features.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/tabs/tab_model.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_observer.h"
#include "content/public/common/content_features.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "net/base/url_util.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/unowned_user_data/user_data_factory.h"

namespace default_browser {

namespace {

// Runs a callback synchronously inside the setter's successful navigation.
class RunOnPrimaryNavigation : public content::WebContentsObserver {
 public:
  RunOnPrimaryNavigation(content::WebContents* contents,
                         base::OnceClosure on_navigation)
      : content::WebContentsObserver(contents),
        on_navigation_(std::move(on_navigation)) {}

  void DidStartNavigation(content::NavigationHandle* navigation) override {
    if (navigation->IsInPrimaryMainFrame() && on_navigation_) {
      std::move(on_navigation_).Run();
    }
  }

 private:
  base::OnceClosure on_navigation_;
};

class DeferredShellDelegate : public FakeShellDelegate {
 public:
  void DeferNextCheck() { defer_next_check_ = true; }

  bool HasDeferredCheck() const { return !deferred_check_.is_null(); }

  void CompleteDeferredCheck(DefaultBrowserState state) {
    std::move(deferred_check_).Run(state);
  }

  void StartCheckIsDefault(
      shell_integration::DefaultWebClientWorkerCallback callback) override {
    if (defer_next_check_) {
      defer_next_check_ = false;
      deferred_check_ = std::move(callback);
      return;
    }
    FakeShellDelegate::StartCheckIsDefault(std::move(callback));
  }

 private:
  bool defer_next_check_ = false;
  shell_integration::DefaultWebClientWorkerCallback deferred_check_;
};

}  // namespace

class DefaultBrowserVisualGuidedSetterBrowserTest
    : public InProcessBrowserTest {
 protected:
  void SetUpInProcessBrowserTestFixture() override {
    global_feature_override_ =
        GlobalFeatures::GetUserDataFactoryForTesting().AddOverrideForTesting(
            base::BindLambdaForTesting([&](BrowserProcess& browser_process) {
              auto shell = std::make_unique<DeferredShellDelegate>();
              shell->set_default_state(DefaultBrowserState::NOT_DEFAULT);
              shell_ = shell.get();
              auto monitor = std::make_unique<FakeDefaultBrowserMonitor>();
              monitor_ = monitor.get();
              return std::make_unique<DefaultBrowserManager>(
                  &browser_process, std::move(shell),
                  base::BindLambdaForTesting(
                      [&]() { return browser()->GetProfile(); }),
                  std::move(monitor));
            }));
  }

  void TearDownOnMainThread() override {
    shell_ = nullptr;
    monitor_ = nullptr;
    InProcessBrowserTest::TearDownOnMainThread();
  }

  void NotifyDefaultBrowserState(DefaultBrowserState state) {
    shell_->set_default_state(state);
    monitor_->TriggerChange();
  }

  DeferredShellDelegate& shell_delegate() { return *shell_; }

  std::unique_ptr<content::WebContents> CreateReplacementContents() {
    return content::WebContents::Create(
        content::WebContents::CreateParams(browser()->GetProfile()));
  }

 private:
  raw_ptr<DeferredShellDelegate> shell_ = nullptr;
  raw_ptr<FakeDefaultBrowserMonitor> monitor_ = nullptr;
  ui::UserDataFactory::ScopedOverride global_feature_override_;
};

IN_PROC_BROWSER_TEST_F(DefaultBrowserVisualGuidedSetterBrowserTest, Execute) {
  DefaultBrowserVisualGuidedSetter setter(*browser()->GetProfile());
  base::test::TestFuture<DefaultBrowserState> future;

  int initial_tab_count = browser()->tab_strip_model()->count();

  setter.Execute(future.GetCallback(), /*params*/ {});

  EXPECT_EQ(browser()->tab_strip_model()->count(), initial_tab_count + 1);
  content::WebContents* active_contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  EXPECT_EQ(active_contents->GetVisibleURL(),
            GetDefaultBrowserVisualGuideURL());

  EXPECT_FALSE(future.IsReady());

  // Closing the guided setter tab completes the flow.
  browser()->tab_strip_model()->CloseWebContentsAt(
      browser()->tab_strip_model()->active_index(),
      TabCloseTypes::CLOSE_USER_GESTURE);

  ASSERT_TRUE(future.Wait());
  EXPECT_EQ(future.Get(), DefaultBrowserState::NOT_DEFAULT);
}

IN_PROC_BROWSER_TEST_F(DefaultBrowserVisualGuidedSetterBrowserTest,
                       ContentsReplaced) {
  DefaultBrowserVisualGuidedSetter setter(*browser()->GetProfile());
  base::test::TestFuture<DefaultBrowserState> future;
  int completion_count = 0;
  setter.Execute(base::BindLambdaForTesting([&](DefaultBrowserState state) {
                   ++completion_count;
                   future.SetValue(state);
                 }),
                 {});
  auto* tab_strip = browser()->tab_strip_model();
  auto* guide = tab_strip->GetActiveWebContents();
  ASSERT_TRUE(content::WaitForLoadStop(guide));
  const int guide_index = tab_strip->active_index();
  auto* tab = tabs::TabInterface::GetFromContents(guide);
  tab_strip->ActivateTabAt(0);
  ASSERT_FALSE(future.IsReady());

  // Retain the old contents so destruction cannot mask a missing subscription.
  auto retained_guide =
      tab_strip->DiscardWebContents(guide, CreateReplacementContents());
  EXPECT_EQ(retained_guide.get(), guide);
  EXPECT_EQ(tab_strip->GetTabAtIndex(guide_index), tab);
  ASSERT_TRUE(future.IsReady());
  EXPECT_EQ(future.Get(), DefaultBrowserState::NOT_DEFAULT);
  EXPECT_EQ(completion_count, 1);

  NotifyDefaultBrowserState(DefaultBrowserState::IS_DEFAULT);
  content::RunAllTasksUntilIdle();
  EXPECT_EQ(retained_guide->GetLastCommittedURL(),
            GetDefaultBrowserVisualGuideURL());
  tab_strip->CloseWebContentsAt(guide_index, TabCloseTypes::CLOSE_USER_GESTURE);
  retained_guide.reset();
  EXPECT_EQ(completion_count, 1);
}

IN_PROC_BROWSER_TEST_F(DefaultBrowserVisualGuidedSetterBrowserTest,
                       ContentsReplacedAfterWindowTransfer) {
  DefaultBrowserVisualGuidedSetter setter(*browser()->GetProfile());
  base::test::TestFuture<DefaultBrowserState> future;
  setter.Execute(future.GetCallback(), {});
  auto* tab_strip = browser()->tab_strip_model();
  auto* guide = tab_strip->GetActiveWebContents();
  ASSERT_TRUE(content::WaitForLoadStop(guide));
  auto detached_tab =
      tab_strip->DetachTabAtForInsertion(tab_strip->active_index());
  EXPECT_FALSE(future.IsReady());

  auto* other_browser = CreateBrowser(browser()->GetProfile());
  auto* other_tab_strip = other_browser->tab_strip_model();
  other_tab_strip->InsertDetachedTabAt(
      other_tab_strip->count(), std::move(detached_tab), AddTabTypes::ADD_NONE);
  ASSERT_FALSE(future.IsReady());
  auto retained_guide =
      other_tab_strip->DiscardWebContents(guide, CreateReplacementContents());
  ASSERT_TRUE(future.IsReady());
  EXPECT_EQ(future.Get(), DefaultBrowserState::NOT_DEFAULT);
}

IN_PROC_BROWSER_TEST_F(DefaultBrowserVisualGuidedSetterBrowserTest,
                       NavigateWithinGuide) {
  DefaultBrowserVisualGuidedSetter setter(*browser()->GetProfile());
  base::test::TestFuture<DefaultBrowserState> future;
  setter.Execute(future.GetCallback(), {});
  auto* guide = browser()->tab_strip_model()->GetActiveWebContents();
  ASSERT_TRUE(content::WaitForLoadStop(guide));
  ASSERT_TRUE(content::NavigateToURL(
      guide, net::AppendQueryParameter(GetDefaultBrowserVisualGuideURL(),
                                       "can_pin_to_taskbar", "true")));
  EXPECT_FALSE(future.IsReady());
}

IN_PROC_BROWSER_TEST_F(DefaultBrowserVisualGuidedSetterBrowserTest,
                       NavigateAwayFromGuide) {
  DefaultBrowserVisualGuidedSetter setter(*browser()->GetProfile());
  base::test::TestFuture<DefaultBrowserState> future;
  setter.Execute(future.GetCallback(), {});
  auto* guide = browser()->tab_strip_model()->GetActiveWebContents();
  ASSERT_TRUE(content::WaitForLoadStop(guide));
  ASSERT_TRUE(content::NavigateToURL(guide, GURL(chrome::kChromeUIVersionURL)));
  ASSERT_TRUE(future.IsReady());
  EXPECT_EQ(future.Get(), DefaultBrowserState::NOT_DEFAULT);
}

IN_PROC_BROWSER_TEST_F(DefaultBrowserVisualGuidedSetterBrowserTest, Success) {
  DefaultBrowserVisualGuidedSetter setter(*browser()->GetProfile());
  base::test::TestFuture<DefaultBrowserState> future;
  setter.Execute(future.GetCallback(), {});
  auto* guide = browser()->tab_strip_model()->GetActiveWebContents();
  ASSERT_TRUE(content::WaitForLoadStop(guide));
  ASSERT_FALSE(future.IsReady());

  NotifyDefaultBrowserState(DefaultBrowserState::IS_DEFAULT);
  ASSERT_TRUE(future.IsReady());
  EXPECT_EQ(future.Get(), DefaultBrowserState::IS_DEFAULT);
  EXPECT_EQ(guide->GetVisibleURL(), GURL(chrome::kChromeUINewTabURL));
}

IN_PROC_BROWSER_TEST_F(DefaultBrowserVisualGuidedSetterBrowserTest,
                       SuccessNavigationReplacesContents) {
  auto setter = std::make_unique<DefaultBrowserVisualGuidedSetter>(
      *browser()->GetProfile());
  base::test::TestFuture<DefaultBrowserState> future;
  int completion_count = 0;
  setter->Execute(base::BindLambdaForTesting([&](DefaultBrowserState state) {
                    ++completion_count;
                    setter.reset();
                    future.SetValue(state);
                  }),
                  {});
  auto* tab_strip = browser()->tab_strip_model();
  auto* guide = tab_strip->GetActiveWebContents();
  ASSERT_TRUE(content::WaitForLoadStop(guide));
  std::unique_ptr<content::WebContents> retained_guide;
  RunOnPrimaryNavigation observer(guide, base::BindLambdaForTesting([&]() {
                                    retained_guide =
                                        tab_strip->DiscardWebContents(
                                            guide, CreateReplacementContents());
                                    EXPECT_FALSE(future.IsReady());
                                  }));

  NotifyDefaultBrowserState(DefaultBrowserState::IS_DEFAULT);
  ASSERT_TRUE(retained_guide);
  ASSERT_TRUE(future.IsReady());
  EXPECT_EQ(future.Get(), DefaultBrowserState::IS_DEFAULT);
  EXPECT_EQ(completion_count, 1);
  EXPECT_FALSE(setter);
}

IN_PROC_BROWSER_TEST_F(DefaultBrowserVisualGuidedSetterBrowserTest,
                       SetterDestroyedDuringSuccessNavigation) {
  auto setter = std::make_unique<DefaultBrowserVisualGuidedSetter>(
      *browser()->GetProfile());
  base::test::TestFuture<DefaultBrowserState> future;
  setter->Execute(future.GetCallback(), {});
  auto* guide = browser()->tab_strip_model()->GetActiveWebContents();
  ASSERT_TRUE(content::WaitForLoadStop(guide));
  RunOnPrimaryNavigation observer(
      guide, base::BindLambdaForTesting([&]() { setter.reset(); }));

  // The runner is destroyed while Navigate() is still on its stack.
  NotifyDefaultBrowserState(DefaultBrowserState::IS_DEFAULT);
  EXPECT_FALSE(setter);
  EXPECT_FALSE(future.IsReady());
  EXPECT_EQ(guide->GetVisibleURL(), GURL(chrome::kChromeUINewTabURL));
}

IN_PROC_BROWSER_TEST_F(DefaultBrowserVisualGuidedSetterBrowserTest,
                       RunReplacedDuringSuccessNavigation) {
  DefaultBrowserVisualGuidedSetter setter(*browser()->GetProfile());
  base::test::TestFuture<DefaultBrowserState> old_run;
  base::test::TestFuture<DefaultBrowserState> new_run;
  shell_delegate().DeferNextCheck();
  setter.Execute(old_run.GetCallback(), {});
  ASSERT_TRUE(shell_delegate().HasDeferredCheck());
  auto* tab_strip = browser()->tab_strip_model();
  auto* guide = tab_strip->GetActiveWebContents();
  ASSERT_TRUE(content::WaitForLoadStop(guide));
  RunOnPrimaryNavigation observer(guide, base::BindLambdaForTesting([&]() {
                                    setter.Execute(new_run.GetCallback(), {});
                                  }));

  // Use the initial check so the new run doesn't receive an in-flight monitor
  // notification intended for the old run.
  shell_delegate().CompleteDeferredCheck(DefaultBrowserState::IS_DEFAULT);
  EXPECT_FALSE(old_run.IsReady());
  ASSERT_FALSE(new_run.IsReady());
  auto* new_guide = tab_strip->GetActiveWebContents();
  ASSERT_NE(new_guide, guide);
  EXPECT_EQ(new_guide->GetVisibleURL(), GetDefaultBrowserVisualGuideURL());

  tab_strip->CloseWebContents(new_guide, TabCloseTypes::CLOSE_USER_GESTURE);
  ASSERT_TRUE(new_run.Wait());
  EXPECT_EQ(new_run.Get(), DefaultBrowserState::NOT_DEFAULT);
  EXPECT_FALSE(old_run.IsReady());
}

IN_PROC_BROWSER_TEST_F(DefaultBrowserVisualGuidedSetterBrowserTest,
                       DefaultChangeDuringSuccessNavigation) {
  DefaultBrowserVisualGuidedSetter setter(*browser()->GetProfile());
  base::test::TestFuture<DefaultBrowserState> future;
  int completion_count = 0;
  setter.Execute(base::BindLambdaForTesting([&](DefaultBrowserState state) {
                   ++completion_count;
                   future.SetValue(state);
                 }),
                 {});
  auto* guide = browser()->tab_strip_model()->GetActiveWebContents();
  ASSERT_TRUE(content::WaitForLoadStop(guide));
  RunOnPrimaryNavigation observer(
      guide, base::BindLambdaForTesting([&]() {
        NotifyDefaultBrowserState(DefaultBrowserState::IS_DEFAULT);
        EXPECT_FALSE(future.IsReady());
      }));

  NotifyDefaultBrowserState(DefaultBrowserState::IS_DEFAULT);
  ASSERT_TRUE(future.IsReady());
  EXPECT_EQ(future.Get(), DefaultBrowserState::IS_DEFAULT);
  EXPECT_EQ(completion_count, 1);
  EXPECT_EQ(guide->GetVisibleURL(), GURL(chrome::kChromeUINewTabURL));
}

IN_PROC_BROWSER_TEST_F(DefaultBrowserVisualGuidedSetterBrowserTest,
                       DeferredCheckAfterReplacement) {
  DefaultBrowserVisualGuidedSetter setter(*browser()->GetProfile());
  base::test::TestFuture<DefaultBrowserState> future;
  int completion_count = 0;
  shell_delegate().DeferNextCheck();
  setter.Execute(base::BindLambdaForTesting([&](DefaultBrowserState state) {
                   ++completion_count;
                   future.SetValue(state);
                 }),
                 {});
  ASSERT_TRUE(shell_delegate().HasDeferredCheck());
  auto* tab_strip = browser()->tab_strip_model();
  auto* guide = tab_strip->GetActiveWebContents();
  ASSERT_TRUE(content::WaitForLoadStop(guide));
  tab_strip->ActivateTabAt(0);
  auto retained_guide =
      tab_strip->DiscardWebContents(guide, CreateReplacementContents());
  ASSERT_TRUE(future.IsReady());
  EXPECT_EQ(future.Get(), DefaultBrowserState::NOT_DEFAULT);

  shell_delegate().CompleteDeferredCheck(DefaultBrowserState::IS_DEFAULT);
  content::RunAllTasksUntilIdle();
  EXPECT_EQ(completion_count, 1);
  EXPECT_EQ(retained_guide->GetLastCommittedURL(),
            GetDefaultBrowserVisualGuideURL());
}

IN_PROC_BROWSER_TEST_F(DefaultBrowserVisualGuidedSetterBrowserTest,
                       SetterDestructionDoesNotComplete) {
  auto setter = std::make_unique<DefaultBrowserVisualGuidedSetter>(
      *browser()->GetProfile());
  base::test::TestFuture<DefaultBrowserState> future;
  setter->Execute(future.GetCallback(), {});
  auto* tab_strip = browser()->tab_strip_model();
  auto* guide = tab_strip->GetActiveWebContents();
  ASSERT_TRUE(content::WaitForLoadStop(guide));

  setter.reset();
  EXPECT_FALSE(future.IsReady());
  tab_strip->CloseWebContents(guide, TabCloseTypes::CLOSE_USER_GESTURE);
  EXPECT_FALSE(future.IsReady());
}

class DefaultBrowserVisualGuidedSetterDiscardBrowserTest
    : public DefaultBrowserVisualGuidedSetterBrowserTest {
 public:
  DefaultBrowserVisualGuidedSetterDiscardBrowserTest() {
    feature_list_.InitAndEnableFeature(features::kWebContentsDiscard);
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_F(DefaultBrowserVisualGuidedSetterDiscardBrowserTest,
                       DiscardWithoutReplacement) {
  DefaultBrowserVisualGuidedSetter setter(*browser()->GetProfile());
  base::test::TestFuture<DefaultBrowserState> future;
  int completion_count = 0;
  setter.Execute(base::BindLambdaForTesting([&](DefaultBrowserState state) {
                   ++completion_count;
                   future.SetValue(state);
                 }),
                 {});
  auto* tab_strip = browser()->tab_strip_model();
  auto* guide = tab_strip->GetActiveWebContents();
  ASSERT_TRUE(content::WaitForLoadStop(guide));
  auto* tab = tabs::TabInterface::GetFromContents(guide);
  tab_strip->ActivateTabAt(0);
  ASSERT_FALSE(future.IsReady());

  base::test::TestFuture<void> discarded;
  guide->Discard(discarded.GetCallback());
  ASSERT_TRUE(discarded.Wait());
  EXPECT_EQ(tab->GetContents(), guide);
  ASSERT_TRUE(guide->WasDiscarded());
  ASSERT_TRUE(future.IsReady());
  EXPECT_EQ(future.Get(), DefaultBrowserState::NOT_DEFAULT);

  NotifyDefaultBrowserState(DefaultBrowserState::IS_DEFAULT);
  content::RunAllTasksUntilIdle();
  EXPECT_EQ(guide->GetVisibleURL(), GetDefaultBrowserVisualGuideURL());
  EXPECT_TRUE(guide->WasDiscarded());
  tab_strip->CloseWebContents(guide, TabCloseTypes::CLOSE_USER_GESTURE);
  EXPECT_EQ(completion_count, 1);
}

IN_PROC_BROWSER_TEST_F(DefaultBrowserVisualGuidedSetterBrowserTest,
                       DestroyingSetterClosesGuideTab) {
  auto setter = std::make_unique<DefaultBrowserVisualGuidedSetter>(
      *browser()->GetProfile());
  int initial_tab_count = browser()->tab_strip_model()->count();

  base::test::TestFuture<DefaultBrowserState> future;
  setter->Execute(future.GetCallback(), /*params*/ {});
  EXPECT_EQ(browser()->tab_strip_model()->count(), initial_tab_count + 1);

  setter.reset();
  EXPECT_FALSE(future.IsReady());
  // The tab closes after the caller returns.
  EXPECT_EQ(browser()->tab_strip_model()->count(), initial_tab_count + 1);
  EXPECT_TRUE(base::test::RunUntil([&]() {
    return browser()->tab_strip_model()->count() == initial_tab_count;
  }));
}

}  // namespace default_browser
#endif  // BUILDFLAG(IS_WIN)
