// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/actor/actor_navigation_throttle.h"

#include <optional>
#include <string>
#include <string_view>

#include "base/check.h"
#include "base/run_loop.h"
#include "base/test/bind.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "build/build_config.h"
#include "chrome/browser/actor/actor_keyed_service.h"
#include "chrome/browser/actor/actor_task.h"
#include "chrome/browser/actor/actor_test_util.h"
#include "chrome/browser/actor/tools/history_tool.h"
#include "chrome/browser/actor/ui/test_support/mock_actor_ui_tab_controller.h"
#include "chrome/common/chrome_features.h"
#include "chrome/test/base/chrome_render_view_host_test_harness.h"
#include "components/actor/core/actor_features.h"
#include "components/actor/core/actor_surface.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/navigation_throttle.h"
#include "content/public/test/mock_navigation_handle.h"
#include "content/public/test/mock_navigation_throttle_registry.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/page_transition_types.h"
#include "url/gurl.h"
#include "url/origin.h"

#if BUILDFLAG(IS_ANDROID)
#include "base/android/device_info.h"
#endif

namespace actor {
namespace {

using ::testing::Return;
using ThrottleAction = content::NavigationThrottle::ThrottleAction;

class TestActorNavigationDelegate : public ActorNavigationThrottle::Delegate {
 public:
  TestActorNavigationDelegate() = default;
  ~TestActorNavigationDelegate() override = default;

  bool MaybeDeferNavigation(tabs::TabInterface* tab,
                            const GURL& url,
                            NavigationConfirmedCallback callback) override {
    confirm_navigation_called_ = true;
    if (should_defer_) {
      pending_callback_ = std::move(callback);
      return true;
    }
    return false;
  }

  void CancelNavigationConfirmation(tabs::TabInterface* tab) override {
    cancel_navigation_confirmation_called_ = true;
  }

  void RespondToNavigation(bool proceed) {
    if (pending_callback_) {
      std::move(pending_callback_).Run(proceed);
    }
  }

  bool confirm_navigation_called() const { return confirm_navigation_called_; }
  bool cancel_navigation_confirmation_called() const {
    return cancel_navigation_confirmation_called_;
  }
  void set_should_defer(bool should_defer) { should_defer_ = should_defer; }

  base::WeakPtr<TestActorNavigationDelegate> GetWeakPtr() {
    return weak_factory_.GetWeakPtr();
  }

 private:
  bool should_defer_ = false;
  bool confirm_navigation_called_ = false;
  bool cancel_navigation_confirmation_called_ = false;
  base::OnceCallback<void(bool)> pending_callback_;
  base::WeakPtrFactory<TestActorNavigationDelegate> weak_factory_{this};
};

class ActorNavigationThrottleTest : public ChromeRenderViewHostTestHarness {
 public:
  void SetUp() override {
    scoped_feature_list_.InitWithFeatures(
        /*enabled_features=*/{kGlicCrossOriginNavigationGating,
                              features::kGlicActor},
        /*disabled_features=*/{});
    ChromeRenderViewHostTestHarness::SetUp();
#if BUILDFLAG(IS_ANDROID)
    // Only desktop form factors confirm user UI navigations on Android.
    base::android::device_info::set_is_desktop_for_testing(true);
#endif
  }

  void TearDown() override {
#if BUILDFLAG(IS_ANDROID)
    base::android::device_info::reset_is_desktop_for_testing();
#endif
    tab_controller_.reset();
    tab_state_.reset();
    ChromeRenderViewHostTestHarness::TearDown();
  }

 protected:
  // Adds a tab for web_contents() with a mock UI tab controller to a task
  // created by ActorKeyedService::CreateTask.
  ActorTask* CreateTaskOnMockTab() {
    tab_state_.emplace(web_contents());
    tabs::TabLookupFromWebContents::CreateForWebContents(web_contents(),
                                                         &tab_state_->tab);
    tab_controller_.emplace(tab_state_->tab);

    ActorKeyedService* service = ActorKeyedService::Get(profile());
    TaskId task_id =
        service->CreateTask(TestTaskSourceInfo(), NoEnterprisePolicyChecker());
    ActorTask* task = service->GetTask(task_id);
    CHECK(task);
    AddTabToTask(tab_state_->tab, *task);
    return task;
  }

  base::test::ScopedFeatureList scoped_feature_list_;
  std::optional<TestTabState> tab_state_;
  std::optional<testing::NiceMock<ui::MockActorUiTabController>>
      tab_controller_;
};

TEST_F(ActorNavigationThrottleTest, PrerenderedMainFrame_CancelIfDeferred) {
  ActorKeyedService* service = ActorKeyedService::Get(profile());
  TaskId task_id =
      service->CreateTask(TestTaskSourceInfo(), NoEnterprisePolicyChecker());
  ActorTask* task = service->GetTask(task_id);
  ASSERT_TRUE(task);

  NavigateAndCommit(GURL("https://source.com"));

  testing::NiceMock<content::MockNavigationHandle> handle(
      GURL("https://destination.com"), main_rfh());
  ON_CALL(handle, IsInPrerenderedMainFrame()).WillByDefault(Return(true));
  handle.set_initiator_origin(
      url::Origin::Create(GURL("https://initiator.com")));

  content::MockNavigationThrottleRegistry registry(&handle);
  ActorNavigationThrottle throttle =
      ActorNavigationThrottle::CreateForTesting(registry, *task);

  EXPECT_EQ(content::NavigationThrottle::DEFER,
            throttle.WillProcessResponse().action());

  base::test::TestFuture<content::NavigationThrottle::ThrottleCheckResult>
      future;
  throttle.set_cancel_deferred_navigation_callback_for_testing(
      future.GetRepeatingCallback());

  EXPECT_EQ(content::NavigationThrottle::CANCEL_AND_IGNORE,
            future.Get().action());
}

TEST_F(ActorNavigationThrottleTest, PrerenderedMainFrame_ProceedIfSameOrigin) {
  const GURL kPageUrl("https://example.com");
  ActorKeyedService* service = ActorKeyedService::Get(profile());
  TaskId task_id =
      service->CreateTask(TestTaskSourceInfo(), NoEnterprisePolicyChecker());
  ActorTask* task = service->GetTask(task_id);
  ASSERT_TRUE(task);

  NavigateAndCommit(kPageUrl);

  testing::NiceMock<content::MockNavigationHandle> handle(kPageUrl, main_rfh());
  ON_CALL(handle, IsInPrerenderedMainFrame()).WillByDefault(Return(true));
  handle.set_initiator_origin(url::Origin::Create(kPageUrl));

  content::MockNavigationThrottleRegistry registry(&handle);
  ActorNavigationThrottle throttle =
      ActorNavigationThrottle::CreateForTesting(registry, *task);

  EXPECT_EQ(content::NavigationThrottle::DEFER,
            throttle.WillProcessResponse().action());

  base::test::TestFuture<void> future;
  throttle.set_resume_callback_for_testing(future.GetRepeatingCallback());

  EXPECT_TRUE(future.Wait());
}

TEST_F(ActorNavigationThrottleTest, BrowserInitiated_DeferAndConfirm) {
  ActorKeyedService* service = ActorKeyedService::Get(profile());
  TaskId task_id =
      service->CreateTask(TestTaskSourceInfo(), NoEnterprisePolicyChecker());
  ActorTask* task = service->GetTask(task_id);
  ASSERT_TRUE(task);

  NavigateAndCommit(GURL("https://source.com"));

  TestActorNavigationDelegate test_delegate;
  test_delegate.set_should_defer(true);
  task->SetNavigationDelegate(test_delegate.GetWeakPtr());

  testing::NiceMock<content::MockNavigationHandle> handle(
      GURL("https://destination.com"), main_rfh());
  handle.set_is_renderer_initiated(false);
  handle.set_page_transition(::ui::PAGE_TRANSITION_HOME_PAGE);
  handle.set_initiator_origin(url::Origin::Create(GURL("https://source.com")));

  content::MockNavigationThrottleRegistry registry(&handle);
  ActorNavigationThrottle throttle =
      ActorNavigationThrottle::CreateForTesting(registry, *task);

  EXPECT_EQ(content::NavigationThrottle::DEFER,
            throttle.WillStartRequest().action());
  EXPECT_TRUE(test_delegate.confirm_navigation_called());

  bool cancel_called = false;
  throttle.set_cancel_deferred_navigation_callback_for_testing(
      base::BindLambdaForTesting(
          [&](content::NavigationThrottle::ThrottleCheckResult result) {
            cancel_called = true;
            EXPECT_EQ(content::NavigationThrottle::CANCEL_AND_IGNORE,
                      result.action());
          }));

  test_delegate.RespondToNavigation(false);
  EXPECT_TRUE(cancel_called);
}

TEST_F(ActorNavigationThrottleTest, BrowserInitiated_DeferAndProceed) {
  ActorKeyedService* service = ActorKeyedService::Get(profile());
  TaskId task_id =
      service->CreateTask(TestTaskSourceInfo(), NoEnterprisePolicyChecker());
  ActorTask* task = service->GetTask(task_id);
  ASSERT_TRUE(task);

  NavigateAndCommit(GURL("https://source.com"));

  TestActorNavigationDelegate test_delegate;
  test_delegate.set_should_defer(true);
  task->SetNavigationDelegate(test_delegate.GetWeakPtr());

  testing::NiceMock<content::MockNavigationHandle> handle(
      GURL("https://destination.com"), main_rfh());
  handle.set_is_renderer_initiated(false);
  handle.set_page_transition(::ui::PAGE_TRANSITION_HOME_PAGE);
  handle.set_initiator_origin(url::Origin::Create(GURL("https://source.com")));

  content::MockNavigationThrottleRegistry registry(&handle);
  ActorNavigationThrottle throttle =
      ActorNavigationThrottle::CreateForTesting(registry, *task);

  EXPECT_EQ(content::NavigationThrottle::DEFER,
            throttle.WillStartRequest().action());
  EXPECT_TRUE(test_delegate.confirm_navigation_called());

  bool resume_called = false;
  throttle.set_resume_callback_for_testing(
      base::BindLambdaForTesting([&]() { resume_called = true; }));

  test_delegate.RespondToNavigation(true);
  EXPECT_TRUE(resume_called);
  EXPECT_EQ(nullptr, service->GetTask(task_id));
}

// Uses the delegate installed by ActorKeyedService::CreateTask, which routes
// user UI navigations to the tab's ActorUiTabControllerInterface.
TEST_F(ActorNavigationThrottleTest, BrowserInitiated_CreateTaskRoutesToTab) {
  NavigateAndCommit(GURL("https://source.com"));
  ActorTask* task = CreateTaskOnMockTab();
  ASSERT_TRUE(task->navigation_delegate());

  const GURL destination("https://destination.com");
  testing::NiceMock<content::MockNavigationHandle> handle(destination,
                                                          main_rfh());
  handle.set_is_renderer_initiated(false);
  handle.set_page_transition(::ui::PAGE_TRANSITION_TYPED);

  content::MockNavigationThrottleRegistry registry(&handle);
  ActorNavigationThrottle throttle =
      ActorNavigationThrottle::CreateForTesting(registry, *task);

  EXPECT_CALL(*tab_controller_,
              MaybeDeferNavigation(&tab_state_->tab, destination, ::testing::_))
      .WillOnce(Return(true));
  EXPECT_EQ(content::NavigationThrottle::DEFER,
            throttle.WillStartRequest().action());
}

// The AI Mode button and the omnibox AI Mode popup navigate with GENERATED and
// no FROM_ADDRESS_BAR.
TEST_F(ActorNavigationThrottleTest,
       BrowserInitiated_DeferForGeneratedWithoutAddressBar) {
  NavigateAndCommit(GURL("https://source.com"));
  ActorTask* task = CreateTaskOnMockTab();
  ASSERT_TRUE(task->navigation_delegate());

  const GURL destination("https://destination.com");
  testing::NiceMock<content::MockNavigationHandle> handle(destination,
                                                          main_rfh());
  handle.set_is_renderer_initiated(false);
  handle.set_page_transition(::ui::PAGE_TRANSITION_GENERATED);

  content::MockNavigationThrottleRegistry registry(&handle);
  ActorNavigationThrottle throttle =
      ActorNavigationThrottle::CreateForTesting(registry, *task);

  EXPECT_CALL(*tab_controller_,
              MaybeDeferNavigation(&tab_state_->tab, destination, ::testing::_))
      .WillOnce(Return(true));
  EXPECT_EQ(content::NavigationThrottle::DEFER,
            throttle.WillStartRequest().action());
}

// User UI navigations on a paused task proceed without prompting.
TEST_F(ActorNavigationThrottleTest,
       BrowserInitiated_PausedTaskProceedsWithoutPrompt) {
  NavigateAndCommit(GURL("https://source.com"));
  ActorTask* task = CreateTaskOnMockTab();
  ASSERT_TRUE(task->navigation_delegate());
  task->Pause(/*from_actor=*/false);

  const GURL destination("https://destination.com");
  testing::NiceMock<content::MockNavigationHandle> handle(destination,
                                                          main_rfh());
  handle.set_is_renderer_initiated(false);
  handle.set_page_transition(::ui::PAGE_TRANSITION_TYPED);

  content::MockNavigationThrottleRegistry registry(&handle);
  ActorNavigationThrottle throttle =
      ActorNavigationThrottle::CreateForTesting(registry, *task);

  EXPECT_CALL(*tab_controller_,
              MaybeDeferNavigation(&tab_state_->tab, destination, ::testing::_))
      .Times(0);
  EXPECT_EQ(content::NavigationThrottle::PROCEED,
            throttle.WillStartRequest().action());
}

// A same-URL navigation closes the pending confirmation through the tab's
// ActorUiTabControllerInterface.
TEST_F(ActorNavigationThrottleTest,
       BrowserInitiated_SameUrlCancelsConfirmationOnTab) {
  const GURL kPageUrl("https://site.com/page");
  NavigateAndCommit(kPageUrl);
  ActorTask* task = CreateTaskOnMockTab();
  ASSERT_TRUE(task->navigation_delegate());

  testing::NiceMock<content::MockNavigationHandle> handle(kPageUrl, main_rfh());
  handle.set_is_renderer_initiated(false);
  handle.set_page_transition(::ui::PAGE_TRANSITION_TYPED);

  content::MockNavigationThrottleRegistry registry(&handle);
  ActorNavigationThrottle throttle =
      ActorNavigationThrottle::CreateForTesting(registry, *task);

  EXPECT_CALL(*tab_controller_, CancelNavigationConfirmation(&tab_state_->tab));
  EXPECT_CALL(*tab_controller_, MaybeDeferNavigation).Times(0);
  EXPECT_EQ(content::NavigationThrottle::PROCEED,
            throttle.WillStartRequest().action());
}

// Typing in the Omnibox starts a speculative prerender carrying the same
// transition as the navigation the user may eventually commit. Cancelling such
// a prerender without prompting ensures the committed navigation reaches this
// throttle instead of activating the prerender (activation does not run
// throttles).
TEST_F(ActorNavigationThrottleTest,
       BrowserInitiated_PrerenderCancelledWithoutPrompt) {
  ActorKeyedService* service = ActorKeyedService::Get(profile());
  TaskId task_id =
      service->CreateTask(TestTaskSourceInfo(), NoEnterprisePolicyChecker());
  ActorTask* task = service->GetTask(task_id);
  ASSERT_TRUE(task);

  NavigateAndCommit(GURL("https://source.com"));

  TestActorNavigationDelegate test_delegate;
  test_delegate.set_should_defer(true);
  task->SetNavigationDelegate(test_delegate.GetWeakPtr());

  // Simulate an Omnibox speculative prerender navigation triggered while typing
  // in the address bar without hitting Enter.
  testing::NiceMock<content::MockNavigationHandle> handle(
      GURL("https://destination.com"), main_rfh());
  ON_CALL(handle, IsInPrerenderedMainFrame()).WillByDefault(Return(true));
  handle.set_is_renderer_initiated(false);
  handle.set_page_transition(::ui::PageTransitionFromInt(
      ::ui::PAGE_TRANSITION_TYPED | ::ui::PAGE_TRANSITION_FROM_ADDRESS_BAR));

  content::MockNavigationThrottleRegistry registry(&handle);
  ActorNavigationThrottle throttle =
      ActorNavigationThrottle::CreateForTesting(registry, *task);

  // Speculative prerender for a user UI navigation should be cancelled
  // immediately without prompting the user.
  EXPECT_EQ(content::NavigationThrottle::CANCEL_AND_IGNORE,
            throttle.WillStartRequest().action());
  EXPECT_FALSE(test_delegate.confirm_navigation_called());
}

#if !BUILDFLAG(IS_ANDROID)
// With the confirmation feature disabled on Desktop, browser-initiated user UI
// navigations (including speculative prerenders) proceed without cancelling or
// prompting.
TEST_F(ActorNavigationThrottleTest,
       BrowserInitiated_PrerenderUnchangedWhenConfirmDisabled) {
  base::test::ScopedFeatureList confirm_feature;
  confirm_feature.InitAndDisableFeature(features::kGlicConfirmTabClose);

  ActorKeyedService* service = ActorKeyedService::Get(profile());
  TaskId task_id =
      service->CreateTask(TestTaskSourceInfo(), NoEnterprisePolicyChecker());
  ActorTask* task = service->GetTask(task_id);
  ASSERT_TRUE(task);

  NavigateAndCommit(GURL("https://source.com"));

  TestActorNavigationDelegate test_delegate;
  test_delegate.set_should_defer(true);
  task->SetNavigationDelegate(test_delegate.GetWeakPtr());

  testing::NiceMock<content::MockNavigationHandle> handle(
      GURL("https://destination.com"), main_rfh());
  ON_CALL(handle, IsInPrerenderedMainFrame()).WillByDefault(Return(true));
  handle.set_is_renderer_initiated(false);
  handle.set_page_transition(::ui::PageTransitionFromInt(
      ::ui::PAGE_TRANSITION_TYPED | ::ui::PAGE_TRANSITION_FROM_ADDRESS_BAR));

  content::MockNavigationThrottleRegistry registry(&handle);
  ActorNavigationThrottle throttle =
      ActorNavigationThrottle::CreateForTesting(registry, *task);

  EXPECT_EQ(content::NavigationThrottle::PROCEED,
            throttle.WillStartRequest().action());
  EXPECT_FALSE(test_delegate.confirm_navigation_called());
}
#else
// On Android phones, browser-initiated user UI navigations (including
// speculative prerenders and history navigations) proceed without cancelling or
// prompting.
TEST_F(ActorNavigationThrottleTest,
       BrowserInitiated_PhoneProceedsWithoutPrompt) {
  base::android::device_info::set_is_desktop_for_testing(false);

  ActorKeyedService* service = ActorKeyedService::Get(profile());
  TaskId task_id =
      service->CreateTask(TestTaskSourceInfo(), NoEnterprisePolicyChecker());
  ActorTask* task = service->GetTask(task_id);
  ASSERT_TRUE(task);

  NavigateAndCommit(GURL("https://source.com"));

  TestActorNavigationDelegate test_delegate;
  test_delegate.set_should_defer(true);
  task->SetNavigationDelegate(test_delegate.GetWeakPtr());

  for (bool is_prerender : {false, true}) {
    SCOPED_TRACE(is_prerender);
    testing::NiceMock<content::MockNavigationHandle> handle(
        GURL("https://destination.com"), main_rfh());
    ON_CALL(handle, IsInPrerenderedMainFrame())
        .WillByDefault(Return(is_prerender));
    handle.set_is_renderer_initiated(false);
    handle.set_page_transition(::ui::PageTransitionFromInt(
        ::ui::PAGE_TRANSITION_TYPED | ::ui::PAGE_TRANSITION_FROM_ADDRESS_BAR));

    content::MockNavigationThrottleRegistry registry(&handle);
    ActorNavigationThrottle throttle =
        ActorNavigationThrottle::CreateForTesting(registry, *task);

    EXPECT_EQ(content::NavigationThrottle::PROCEED,
              throttle.WillStartRequest().action());
  }

  testing::NiceMock<content::MockNavigationHandle> history_handle(
      GURL("https://destination.com"), main_rfh());
  history_handle.set_is_renderer_initiated(false);
  history_handle.set_page_transition(::ui::PageTransitionFromInt(
      ::ui::PAGE_TRANSITION_LINK | ::ui::PAGE_TRANSITION_FORWARD_BACK));
  content::MockNavigationThrottleRegistry history_registry(&history_handle);
  ActorNavigationThrottle history_throttle =
      ActorNavigationThrottle::CreateForTesting(history_registry, *task);
  EXPECT_EQ(content::NavigationThrottle::PROCEED,
            history_throttle.WillStartRequest().action());

  EXPECT_FALSE(test_delegate.confirm_navigation_called());
}
#endif  // !BUILDFLAG(IS_ANDROID)

TEST_F(ActorNavigationThrottleTest,
       BrowserInitiated_NoDeferForNonUiTransition) {
  ActorKeyedService* service = ActorKeyedService::Get(profile());
  TaskId task_id =
      service->CreateTask(TestTaskSourceInfo(), NoEnterprisePolicyChecker());
  ActorTask* task = service->GetTask(task_id);
  ASSERT_TRUE(task);

  NavigateAndCommit(GURL("https://source.com"));

  TestActorNavigationDelegate test_delegate;
  test_delegate.set_should_defer(true);
  task->SetNavigationDelegate(test_delegate.GetWeakPtr());

  testing::NiceMock<content::MockNavigationHandle> handle(
      GURL("https://destination.com"), main_rfh());
  handle.set_is_renderer_initiated(false);
  handle.set_page_transition(::ui::PAGE_TRANSITION_LINK);
  handle.set_initiator_origin(url::Origin::Create(GURL("https://source.com")));

  content::MockNavigationThrottleRegistry registry(&handle);
  ActorNavigationThrottle throttle =
      ActorNavigationThrottle::CreateForTesting(registry, *task);

  EXPECT_EQ(content::NavigationThrottle::PROCEED,
            throttle.WillStartRequest().action());
  EXPECT_FALSE(test_delegate.confirm_navigation_called());
}

// History entries retain their original core transition, so going back to a
// page opened from a link arrives as LINK | FORWARD_BACK. Without the
// HistoryTool tag it follows the user UI confirmation checks, on desktop
// Android too. Stay cancels the navigation and keeps the task.
TEST_F(ActorNavigationThrottleTest, BrowserInitiated_UntaggedBackForwardStay) {
  ActorKeyedService* service = ActorKeyedService::Get(profile());
  TaskId task_id =
      service->CreateTask(TestTaskSourceInfo(), NoEnterprisePolicyChecker());
  ActorTask* task = service->GetTask(task_id);
  ASSERT_TRUE(task);

  NavigateAndCommit(GURL("https://source.com"));

  TestActorNavigationDelegate test_delegate;
  test_delegate.set_should_defer(true);
  task->SetNavigationDelegate(test_delegate.GetWeakPtr());

  testing::NiceMock<content::MockNavigationHandle> handle(
      GURL("https://destination.com"), main_rfh());
  handle.set_is_renderer_initiated(false);
  handle.set_page_transition(::ui::PageTransitionFromInt(
      ::ui::PAGE_TRANSITION_LINK | ::ui::PAGE_TRANSITION_FORWARD_BACK));

  content::MockNavigationThrottleRegistry registry(&handle);
  ActorNavigationThrottle throttle =
      ActorNavigationThrottle::CreateForTesting(registry, *task);

  EXPECT_EQ(content::NavigationThrottle::DEFER,
            throttle.WillStartRequest().action());
  EXPECT_TRUE(test_delegate.confirm_navigation_called());

  bool cancel_called = false;
  throttle.set_cancel_deferred_navigation_callback_for_testing(
      base::BindLambdaForTesting(
          [&](content::NavigationThrottle::ThrottleCheckResult result) {
            cancel_called = true;
            EXPECT_EQ(content::NavigationThrottle::CANCEL_AND_IGNORE,
                      result.action());
          }));

  test_delegate.RespondToNavigation(false);
  EXPECT_TRUE(cancel_called);
  EXPECT_EQ(task, service->GetTask(task_id));
}

// Leave on an untagged Back/Forward stops the task and resumes the navigation.
TEST_F(ActorNavigationThrottleTest, BrowserInitiated_UntaggedBackForwardLeave) {
  ActorKeyedService* service = ActorKeyedService::Get(profile());
  TaskId task_id =
      service->CreateTask(TestTaskSourceInfo(), NoEnterprisePolicyChecker());
  ActorTask* task = service->GetTask(task_id);
  ASSERT_TRUE(task);

  NavigateAndCommit(GURL("https://source.com"));

  TestActorNavigationDelegate test_delegate;
  test_delegate.set_should_defer(true);
  task->SetNavigationDelegate(test_delegate.GetWeakPtr());

  testing::NiceMock<content::MockNavigationHandle> handle(
      GURL("https://destination.com"), main_rfh());
  handle.set_is_renderer_initiated(false);
  handle.set_page_transition(::ui::PageTransitionFromInt(
      ::ui::PAGE_TRANSITION_LINK | ::ui::PAGE_TRANSITION_FORWARD_BACK));

  content::MockNavigationThrottleRegistry registry(&handle);
  ActorNavigationThrottle throttle =
      ActorNavigationThrottle::CreateForTesting(registry, *task);

  EXPECT_EQ(content::NavigationThrottle::DEFER,
            throttle.WillStartRequest().action());
  EXPECT_TRUE(test_delegate.confirm_navigation_called());

  bool resume_called = false;
  throttle.set_resume_callback_for_testing(
      base::BindLambdaForTesting([&]() { resume_called = true; }));

  test_delegate.RespondToNavigation(true);
  EXPECT_TRUE(resume_called);
  EXPECT_EQ(nullptr, service->GetTask(task_id));
}

// HistoryTool tags the history navigations it starts, so the actor's own
// Back/Forward proceeds without a confirmation.
TEST_F(ActorNavigationThrottleTest,
       BrowserInitiated_NoDeferForHistoryToolBackForward) {
  ActorKeyedService* service = ActorKeyedService::Get(profile());
  TaskId task_id =
      service->CreateTask(TestTaskSourceInfo(), NoEnterprisePolicyChecker());
  ActorTask* task = service->GetTask(task_id);
  ASSERT_TRUE(task);

  NavigateAndCommit(GURL("https://source.com"));

  TestActorNavigationDelegate test_delegate;
  test_delegate.set_should_defer(true);
  task->SetNavigationDelegate(test_delegate.GetWeakPtr());

  testing::NiceMock<content::MockNavigationHandle> handle(
      GURL("https://destination.com"), main_rfh());
  handle.set_is_renderer_initiated(false);
  handle.set_page_transition(::ui::PageTransitionFromInt(
      ::ui::PAGE_TRANSITION_LINK | ::ui::PAGE_TRANSITION_FORWARD_BACK));
  HistoryToolNavigation::CreateForNavigationHandle(handle);

  content::MockNavigationThrottleRegistry registry(&handle);
  ActorNavigationThrottle throttle =
      ActorNavigationThrottle::CreateForTesting(registry, *task);

  EXPECT_EQ(content::NavigationThrottle::PROCEED,
            throttle.WillStartRequest().action());
  EXPECT_FALSE(test_delegate.confirm_navigation_called());
}

// Pressing Return in the omnibox on the current URL starts a new navigation
// rather than a reload. It does not leave the page, so like Reload it proceeds
// without confirmation and the task keeps running.
TEST_F(ActorNavigationThrottleTest, BrowserInitiated_NoDeferForSameUrl) {
  const GURL kPageUrl("https://site.com/page");
  ActorKeyedService* service = ActorKeyedService::Get(profile());
  TaskId task_id =
      service->CreateTask(TestTaskSourceInfo(), NoEnterprisePolicyChecker());
  ActorTask* task = service->GetTask(task_id);
  ASSERT_TRUE(task);

  NavigateAndCommit(kPageUrl);

  TestActorNavigationDelegate test_delegate;
  test_delegate.set_should_defer(true);
  task->SetNavigationDelegate(test_delegate.GetWeakPtr());

  testing::NiceMock<content::MockNavigationHandle> handle(kPageUrl, main_rfh());
  handle.set_is_renderer_initiated(false);
  handle.set_page_transition(::ui::PageTransitionFromInt(
      ::ui::PAGE_TRANSITION_TYPED | ::ui::PAGE_TRANSITION_FROM_ADDRESS_BAR));

  content::MockNavigationThrottleRegistry registry(&handle);
  ActorNavigationThrottle throttle =
      ActorNavigationThrottle::CreateForTesting(registry, *task);

  EXPECT_EQ(content::NavigationThrottle::PROCEED,
            throttle.WillStartRequest().action());
  EXPECT_FALSE(test_delegate.confirm_navigation_called());
  EXPECT_TRUE(test_delegate.cancel_navigation_confirmation_called());
  EXPECT_EQ(task, service->GetTask(task_id));
}

// A bookmark to the current page without its fragment reloads the same page.
TEST_F(ActorNavigationThrottleTest,
       BrowserInitiated_NoDeferForSameUrlWithoutRef) {
  ActorKeyedService* service = ActorKeyedService::Get(profile());
  TaskId task_id =
      service->CreateTask(TestTaskSourceInfo(), NoEnterprisePolicyChecker());
  ActorTask* task = service->GetTask(task_id);
  ASSERT_TRUE(task);

  NavigateAndCommit(GURL("https://site.com/page#section"));

  TestActorNavigationDelegate test_delegate;
  test_delegate.set_should_defer(true);
  task->SetNavigationDelegate(test_delegate.GetWeakPtr());

  testing::NiceMock<content::MockNavigationHandle> handle(
      GURL("https://site.com/page"), main_rfh());
  handle.set_is_renderer_initiated(false);
  handle.set_page_transition(::ui::PAGE_TRANSITION_AUTO_BOOKMARK);

  content::MockNavigationThrottleRegistry registry(&handle);
  ActorNavigationThrottle throttle =
      ActorNavigationThrottle::CreateForTesting(registry, *task);

  EXPECT_EQ(content::NavigationThrottle::PROCEED,
            throttle.WillStartRequest().action());
  EXPECT_FALSE(test_delegate.confirm_navigation_called());
  EXPECT_TRUE(test_delegate.cancel_navigation_confirmation_called());
}

// Two history entries can share a URL, for example after visiting A, B and then
// A again. A history navigation between them goes to another entry instead of
// reloading the page, so the same-URL exemption does not apply.
TEST_F(ActorNavigationThrottleTest,
       BrowserInitiated_DeferForBackForwardToSameUrl) {
  const GURL kPageUrl("https://site.com/page");
  ActorKeyedService* service = ActorKeyedService::Get(profile());
  TaskId task_id =
      service->CreateTask(TestTaskSourceInfo(), NoEnterprisePolicyChecker());
  ActorTask* task = service->GetTask(task_id);
  ASSERT_TRUE(task);

  NavigateAndCommit(kPageUrl);

  TestActorNavigationDelegate test_delegate;
  test_delegate.set_should_defer(true);
  task->SetNavigationDelegate(test_delegate.GetWeakPtr());

  testing::NiceMock<content::MockNavigationHandle> handle(kPageUrl, main_rfh());
  handle.set_is_renderer_initiated(false);
  handle.set_page_transition(::ui::PageTransitionFromInt(
      ::ui::PAGE_TRANSITION_LINK | ::ui::PAGE_TRANSITION_FORWARD_BACK));

  content::MockNavigationThrottleRegistry registry(&handle);
  ActorNavigationThrottle throttle =
      ActorNavigationThrottle::CreateForTesting(registry, *task);

  EXPECT_EQ(content::NavigationThrottle::DEFER,
            throttle.WillStartRequest().action());
  EXPECT_TRUE(test_delegate.confirm_navigation_called());
  EXPECT_FALSE(test_delegate.cancel_navigation_confirmation_called());
}

// Only the current URL is exempt. Another page on the same site still leaves
// the current page, so it is confirmed.
TEST_F(ActorNavigationThrottleTest,
       BrowserInitiated_DeferForSameSiteDifferentUrl) {
  ActorKeyedService* service = ActorKeyedService::Get(profile());
  TaskId task_id =
      service->CreateTask(TestTaskSourceInfo(), NoEnterprisePolicyChecker());
  ActorTask* task = service->GetTask(task_id);
  ASSERT_TRUE(task);

  NavigateAndCommit(GURL("https://site.com/page"));

  TestActorNavigationDelegate test_delegate;
  test_delegate.set_should_defer(true);
  task->SetNavigationDelegate(test_delegate.GetWeakPtr());

  testing::NiceMock<content::MockNavigationHandle> handle(
      GURL("https://site.com/other"), main_rfh());
  handle.set_is_renderer_initiated(false);
  handle.set_page_transition(::ui::PageTransitionFromInt(
      ::ui::PAGE_TRANSITION_TYPED | ::ui::PAGE_TRANSITION_FROM_ADDRESS_BAR));

  content::MockNavigationThrottleRegistry registry(&handle);
  ActorNavigationThrottle throttle =
      ActorNavigationThrottle::CreateForTesting(registry, *task);

  EXPECT_EQ(content::NavigationThrottle::DEFER,
            throttle.WillStartRequest().action());
  EXPECT_TRUE(test_delegate.confirm_navigation_called());
  EXPECT_FALSE(test_delegate.cancel_navigation_confirmation_called());
}

// A pasted URL accepted while the omnibox popup is closed is committed as
// LINK | FROM_ADDRESS_BAR instead of TYPED. It still leaves the page, so it is
// confirmed.
TEST_F(ActorNavigationThrottleTest,
       BrowserInitiated_DeferForPastedUrlFromAddressBar) {
  ActorKeyedService* service = ActorKeyedService::Get(profile());
  TaskId task_id =
      service->CreateTask(TestTaskSourceInfo(), NoEnterprisePolicyChecker());
  ActorTask* task = service->GetTask(task_id);
  ASSERT_TRUE(task);

  NavigateAndCommit(GURL("https://source.com"));

  TestActorNavigationDelegate test_delegate;
  test_delegate.set_should_defer(true);
  task->SetNavigationDelegate(test_delegate.GetWeakPtr());

  testing::NiceMock<content::MockNavigationHandle> handle(
      GURL("https://destination.com"), main_rfh());
  handle.set_is_renderer_initiated(false);
  handle.set_page_transition(::ui::PageTransitionFromInt(
      ::ui::PAGE_TRANSITION_LINK | ::ui::PAGE_TRANSITION_FROM_ADDRESS_BAR));

  content::MockNavigationThrottleRegistry registry(&handle);
  ActorNavigationThrottle throttle =
      ActorNavigationThrottle::CreateForTesting(registry, *task);

  EXPECT_EQ(content::NavigationThrottle::DEFER,
            throttle.WillStartRequest().action());
  EXPECT_TRUE(test_delegate.confirm_navigation_called());
}

// A tab-to-search query is committed as KEYWORD | FROM_ADDRESS_BAR.
TEST_F(ActorNavigationThrottleTest,
       BrowserInitiated_DeferForKeywordSearchFromAddressBar) {
  ActorKeyedService* service = ActorKeyedService::Get(profile());
  TaskId task_id =
      service->CreateTask(TestTaskSourceInfo(), NoEnterprisePolicyChecker());
  ActorTask* task = service->GetTask(task_id);
  ASSERT_TRUE(task);

  NavigateAndCommit(GURL("https://source.com"));

  TestActorNavigationDelegate test_delegate;
  test_delegate.set_should_defer(true);
  task->SetNavigationDelegate(test_delegate.GetWeakPtr());

  testing::NiceMock<content::MockNavigationHandle> handle(
      GURL("https://destination.com/search?q=query"), main_rfh());
  handle.set_is_renderer_initiated(false);
  handle.set_page_transition(::ui::PageTransitionFromInt(
      ::ui::PAGE_TRANSITION_KEYWORD | ::ui::PAGE_TRANSITION_FROM_ADDRESS_BAR));

  content::MockNavigationThrottleRegistry registry(&handle);
  ActorNavigationThrottle throttle =
      ActorNavigationThrottle::CreateForTesting(registry, *task);

  EXPECT_EQ(content::NavigationThrottle::DEFER,
            throttle.WillStartRequest().action());
  EXPECT_TRUE(test_delegate.confirm_navigation_called());
}

// Going back to an entry that was committed from the address bar keeps the
// FROM_ADDRESS_BAR qualifier. The HistoryTool tag still skips the confirmation.
TEST_F(ActorNavigationThrottleTest,
       BrowserInitiated_NoDeferForHistoryToolBackForwardFromAddressBar) {
  ActorKeyedService* service = ActorKeyedService::Get(profile());
  TaskId task_id =
      service->CreateTask(TestTaskSourceInfo(), NoEnterprisePolicyChecker());
  ActorTask* task = service->GetTask(task_id);
  ASSERT_TRUE(task);

  NavigateAndCommit(GURL("https://source.com"));

  TestActorNavigationDelegate test_delegate;
  test_delegate.set_should_defer(true);
  task->SetNavigationDelegate(test_delegate.GetWeakPtr());

  testing::NiceMock<content::MockNavigationHandle> handle(
      GURL("https://destination.com"), main_rfh());
  handle.set_is_renderer_initiated(false);
  handle.set_page_transition(::ui::PageTransitionFromInt(
      ::ui::PAGE_TRANSITION_LINK | ::ui::PAGE_TRANSITION_FROM_ADDRESS_BAR |
      ::ui::PAGE_TRANSITION_FORWARD_BACK));
  HistoryToolNavigation::CreateForNavigationHandle(handle);

  content::MockNavigationThrottleRegistry registry(&handle);
  ActorNavigationThrottle throttle =
      ActorNavigationThrottle::CreateForTesting(registry, *task);

  EXPECT_EQ(content::NavigationThrottle::PROCEED,
            throttle.WillStartRequest().action());
  EXPECT_FALSE(test_delegate.confirm_navigation_called());
}

TEST_F(ActorNavigationThrottleTest, UserConfirmedLeave_Proceed) {
  ActorKeyedService* service = ActorKeyedService::Get(profile());
  TaskId task_id =
      service->CreateTask(TestTaskSourceInfo(), NoEnterprisePolicyChecker());
  ActorTask* task = service->GetTask(task_id);
  ASSERT_TRUE(task);

  TestActorNavigationDelegate test_delegate;
  test_delegate.set_should_defer(true);
  task->SetNavigationDelegate(test_delegate.GetWeakPtr());

  NavigateAndCommit(GURL("https://site.com"));

  testing::NiceMock<content::MockNavigationHandle> handle(
      GURL("https://another-site.com"), main_rfh());
  handle.set_is_renderer_initiated(false);
  handle.set_page_transition(::ui::PAGE_TRANSITION_TYPED);
  handle.set_initiator_origin(url::Origin::Create(GURL("https://site.com")));

  content::MockNavigationThrottleRegistry registry(&handle);
  ActorNavigationThrottle throttle =
      ActorNavigationThrottle::CreateForTesting(registry, *task);

  // 1. First check should DEFER because it's a user UI navigation and delegate
  // says defer.
  EXPECT_EQ(content::NavigationThrottle::DEFER,
            throttle.WillStartRequest().action());
  EXPECT_TRUE(test_delegate.confirm_navigation_called());

  bool resume_called = false;
  throttle.set_resume_callback_for_testing(
      base::BindLambdaForTesting([&]() { resume_called = true; }));

  // 2. Simulate user clicking "Leave".
  test_delegate.RespondToNavigation(true);
  EXPECT_TRUE(resume_called);

  // 3. Stop the task (removes it from active tasks list).
  service->StopTask(task_id, ActorTask::StoppedReason::kUserNavigatedAway);
  ASSERT_EQ(nullptr, service->GetTask(task_id));

  // 4. Verify that subsequent checks (both redirect and response processing,
  // even before `StopTask()`'s deferred `RunLater()` deletion destroys the
  // `ActorTask` in `pending_delete_tasks_`) PROCEED because the user confirmed
  // leaving the task.
  EXPECT_EQ(content::NavigationThrottle::PROCEED,
            throttle.WillRedirectRequest().action());
  EXPECT_EQ(content::NavigationThrottle::PROCEED,
            throttle.WillProcessResponse().action());
}

TEST_F(ActorNavigationThrottleTest, PlainAutoToplevel_Proceed) {
  ActorKeyedService* service = ActorKeyedService::Get(profile());
  TaskId task_id =
      service->CreateTask(TestTaskSourceInfo(), NoEnterprisePolicyChecker());
  ActorTask* task = service->GetTask(task_id);
  ASSERT_TRUE(task);

  NavigateAndCommit(GURL("https://site.com"));

  TestActorNavigationDelegate test_delegate;
  test_delegate.set_should_defer(true);
  task->SetNavigationDelegate(test_delegate.GetWeakPtr());

  // Plain AUTO_TOPLEVEL navigation (representing Glic navigation or non-UI
  // action)
  testing::NiceMock<content::MockNavigationHandle> handle(
      GURL("https://another-site.com"), main_rfh());
  handle.set_is_renderer_initiated(false);
  handle.set_page_transition(::ui::PAGE_TRANSITION_AUTO_TOPLEVEL);
  handle.set_initiator_origin(url::Origin::Create(GURL("https://site.com")));

  content::MockNavigationThrottleRegistry registry(&handle);
  ActorNavigationThrottle throttle =
      ActorNavigationThrottle::CreateForTesting(registry, *task);

  // Should PROCEED immediately without prompting the user!
  EXPECT_EQ(content::NavigationThrottle::PROCEED,
            throttle.WillStartRequest().action());
  EXPECT_FALSE(test_delegate.confirm_navigation_called());
}

TEST_F(ActorNavigationThrottleTest,
       AllowUserNavigations_BypassesRedirectAndResponseGating) {
  tab_state_.emplace(web_contents());
  tabs::TabLookupFromWebContents::CreateForWebContents(web_contents(),
                                                       &tab_state_->tab);
  tab_controller_.emplace(tab_state_->tab);

  ActorKeyedService* service = ActorKeyedService::Get(profile());
  ActorTaskOptions options;
  options.is_exclusive = false;
  TaskId task_id = service->CreateTaskWithOptionsForTesting(
      TestTaskSourceInfo(), NoEnterprisePolicyChecker(), std::move(options));
  ActorTask* task = service->GetTask(task_id);
  ASSERT_TRUE(task);
  AddTabToTask(tab_state_->tab, *task);
  const ActorSurfaceHandle surface_handle =
      ActorSurfaceHandle::From(web_contents());
  ASSERT_TRUE(task->HasActorSurface(surface_handle));

  NavigateAndCommit(GURL("https://site.com"));

  ActResultFuture act_future;
  ActResultFuture follow_up_future;
  task->Act(ToRequestList(MakeWaitRequest(/*observe_tab=*/nullptr)),
            base::BindLambdaForTesting(
                [&](std::vector<ToolResultWithLatencyInfo> results,
                    TabObservationStrategy observation_strategy) {
                  EXPECT_FALSE(task->HasActorSurface(surface_handle));
                  act_future.GetCallback().Run(std::move(results),
                                               std::move(observation_strategy));
                  // Start a follow-up Act() synchronously to verify a stale
                  // posted OnFinishedAct() from the cancelled action does not
                  // clobber it.
                  task->Act(
                      ToRequestList(MakeWaitRequest(/*observe_tab=*/nullptr)),
                      follow_up_future.GetCallback());
                }));
  // Flush early tab-add callbacks so ExecutionEngine::Act() is in flight.
  base::RunLoop().RunUntilIdle();
  ASSERT_FALSE(act_future.IsReady());

  testing::NiceMock<content::MockNavigationHandle> handle(
      GURL("https://another-site.com"), main_rfh());
  handle.set_is_renderer_initiated(false);
  handle.set_page_transition(::ui::PageTransitionFromInt(
      ::ui::PAGE_TRANSITION_TYPED | ::ui::PAGE_TRANSITION_FROM_ADDRESS_BAR));

  content::MockNavigationThrottleRegistry registry(&handle);
  ActorNavigationThrottle throttle =
      ActorNavigationThrottle::CreateForTesting(registry, *task);

  EXPECT_EQ(content::NavigationThrottle::PROCEED,
            throttle.WillStartRequest().action());
  // Surface is detached synchronously, while the Act() callback is posted
  // asynchronously so it cannot destroy WebContents while the throttle is on
  // the stack.
  EXPECT_FALSE(task->HasActorSurface(surface_handle));
  EXPECT_FALSE(act_future.IsReady());
  EXPECT_EQ(content::NavigationThrottle::PROCEED,
            throttle.WillRedirectRequest().action());
  EXPECT_EQ(content::NavigationThrottle::PROCEED,
            throttle.WillProcessResponse().action());
  ExpectErrorResult(act_future, mojom::ActionResultCode::kUserNavigatedAway);
  base::RunLoop().RunUntilIdle();
  EXPECT_FALSE(follow_up_future.IsReady());
  EXPECT_NE(nullptr, service->GetTask(task_id));

  // Stop the task before `follow_up_future` leaves scope so profile teardown
  // does not invoke a callback bound to a destroyed stack variable.
  service->StopTask(task_id, ActorTask::StoppedReason::kTaskComplete);
  ExpectErrorResult(follow_up_future, mojom::ActionResultCode::kTaskWentAway);
}

TEST_F(ActorNavigationThrottleTest,
       AllowUserNavigations_PlainAutoToplevelStillGatedOnResponse) {
  ActorKeyedService* service = ActorKeyedService::Get(profile());
  ActorTaskOptions options;
  options.is_exclusive = false;
  TaskId task_id = service->CreateTaskWithOptionsForTesting(
      TestTaskSourceInfo(), NoEnterprisePolicyChecker(), std::move(options));
  ActorTask* task = service->GetTask(task_id);
  ASSERT_TRUE(task);

  NavigateAndCommit(GURL("https://site.com"));

  testing::NiceMock<content::MockNavigationHandle> handle(
      GURL("https://another-site.com"), main_rfh());
  handle.set_is_renderer_initiated(false);
  handle.set_page_transition(::ui::PAGE_TRANSITION_AUTO_TOPLEVEL);

  content::MockNavigationThrottleRegistry registry(&handle);
  ActorNavigationThrottle throttle =
      ActorNavigationThrottle::CreateForTesting(registry, *task);

  EXPECT_EQ(content::NavigationThrottle::PROCEED,
            throttle.WillStartRequest().action());
  EXPECT_EQ(content::NavigationThrottle::DEFER,
            throttle.WillProcessResponse().action());
}

TEST_F(ActorNavigationThrottleTest,
       NonExclusive_PrerenderProceedsWithoutCancellingAction) {
  tab_state_.emplace(web_contents());
  tabs::TabLookupFromWebContents::CreateForWebContents(web_contents(),
                                                       &tab_state_->tab);
  tab_controller_.emplace(tab_state_->tab);

  ActorKeyedService* service = ActorKeyedService::Get(profile());
  ActorTaskOptions options;
  options.is_exclusive = false;
  TaskId task_id = service->CreateTaskWithOptionsForTesting(
      TestTaskSourceInfo(), NoEnterprisePolicyChecker(), std::move(options));
  ActorTask* task = service->GetTask(task_id);
  ASSERT_TRUE(task);
  AddTabToTask(tab_state_->tab, *task);
  const ActorSurfaceHandle surface_handle =
      ActorSurfaceHandle::From(web_contents());
  ASSERT_TRUE(task->HasActorSurface(surface_handle));

  NavigateAndCommit(GURL("https://site.com"));

  ActResultFuture act_future;
  task->Act(ToRequestList(MakeWaitRequest(/*observe_tab=*/nullptr)),
            act_future.GetCallback());
  base::RunLoop().RunUntilIdle();
  ASSERT_FALSE(act_future.IsReady());

  testing::NiceMock<content::MockNavigationHandle> handle(
      GURL("https://another-site.com"), main_rfh());
  handle.set_is_renderer_initiated(false);
  handle.set_page_transition(::ui::PageTransitionFromInt(
      ::ui::PAGE_TRANSITION_TYPED | ::ui::PAGE_TRANSITION_FROM_ADDRESS_BAR));
  ON_CALL(handle, IsInPrerenderedMainFrame())
      .WillByDefault(testing::Return(true));

  content::MockNavigationThrottleRegistry registry(&handle);
  ActorNavigationThrottle throttle =
      ActorNavigationThrottle::CreateForTesting(registry, *task);

  EXPECT_EQ(content::NavigationThrottle::PROCEED,
            throttle.WillStartRequest().action());
  EXPECT_EQ(content::NavigationThrottle::PROCEED,
            throttle.WillRedirectRequest().action());
  EXPECT_EQ(content::NavigationThrottle::PROCEED,
            throttle.WillProcessResponse().action());
  base::RunLoop().RunUntilIdle();
  EXPECT_TRUE(task->HasActorSurface(surface_handle));
  EXPECT_FALSE(act_future.IsReady());

  service->StopTask(task_id, ActorTask::StoppedReason::kTaskComplete);
  ExpectErrorResult(act_future, mojom::ActionResultCode::kTaskWentAway);
}

TEST_F(ActorNavigationThrottleTest,
       AllowUserNavigations_HistoryToolBackForwardStillGatedOnResponse) {
  ActorKeyedService* service = ActorKeyedService::Get(profile());
  ActorTaskOptions options;
  options.is_exclusive = false;
  TaskId task_id = service->CreateTaskWithOptionsForTesting(
      TestTaskSourceInfo(), NoEnterprisePolicyChecker(), std::move(options));
  ActorTask* task = service->GetTask(task_id);
  ASSERT_TRUE(task);

  NavigateAndCommit(GURL("https://site.com"));

  testing::NiceMock<content::MockNavigationHandle> handle(
      GURL("https://another-site.com"), main_rfh());
  handle.set_is_renderer_initiated(false);
  handle.set_page_transition(::ui::PageTransitionFromInt(
      ::ui::PAGE_TRANSITION_LINK | ::ui::PAGE_TRANSITION_FORWARD_BACK));
  HistoryToolNavigation::CreateForNavigationHandle(handle);

  content::MockNavigationThrottleRegistry registry(&handle);
  ActorNavigationThrottle throttle =
      ActorNavigationThrottle::CreateForTesting(registry, *task);

  EXPECT_EQ(content::NavigationThrottle::PROCEED,
            throttle.WillStartRequest().action());
  EXPECT_EQ(content::NavigationThrottle::DEFER,
            throttle.WillRedirectRequest().action());
  EXPECT_EQ(content::NavigationThrottle::DEFER,
            throttle.WillProcessResponse().action());
}

// MaybeCreateAndAdd() attaches the throttle to a navigation in a tab the task
// is acting on.
TEST_F(ActorNavigationThrottleTest, MaybeCreateAndAdd_AttachesForActingTab) {
  CreateTaskOnMockTab();
  NavigateAndCommit(GURL("https://source.com"));

  testing::NiceMock<content::MockNavigationHandle> handle(
      GURL("https://destination.com"), main_rfh());
  content::MockNavigationThrottleRegistry registry(
      &handle,
      content::MockNavigationThrottleRegistry::RegistrationMode::kHold);
  ActorNavigationThrottle::MaybeCreateAndAdd(registry);

  EXPECT_EQ(registry.throttles().size(), 1u);
}

// MaybeCreateAndAdd() also attaches the throttle to a navigation in a headless
// page (a surface without a tab) the task is acting on.
TEST_F(ActorNavigationThrottleTest,
       MaybeCreateAndAdd_AttachesForActingHeadlessPage) {
  ActorKeyedService* service = ActorKeyedService::Get(profile());
  ScopedHeadlessActorSurface headless = service->CreateHeadlessActorSurface();
  ActorSurface* actor_surface = headless.actor_surface_handle().Get();
  ASSERT_TRUE(actor_surface);
  content::WebContents* headless_contents = actor_surface->GetWebContents();
  ASSERT_FALSE(tabs::TabInterface::MaybeGetFromContents(headless_contents));

  TaskId task_id =
      service->CreateTask(TestTaskSourceInfo(), NoEnterprisePolicyChecker());
  ActorTask* task = service->GetTask(task_id);
  ASSERT_TRUE(task);
  // The UI only acts on tabs, so the result reported for a headless page is
  // not checked here; the task does control the page.
  task->AddActorSurface(actor_surface->GetHandle(),
                        /*stop_task_on_detach=*/true, base::DoNothing());
  ASSERT_TRUE(task->IsActingOnActorSurface(actor_surface->GetHandle()));

  testing::NiceMock<content::MockNavigationHandle> handle(
      GURL("https://destination.com"),
      headless_contents->GetPrimaryMainFrame());
  content::MockNavigationThrottleRegistry registry(
      &handle,
      content::MockNavigationThrottleRegistry::RegistrationMode::kHold);
  ActorNavigationThrottle::MaybeCreateAndAdd(registry);

  EXPECT_EQ(registry.throttles().size(), 1u);

  registry.throttles().clear();
  service->StopTask(task_id, ActorTask::StoppedReason::kTaskComplete);
}

// MaybeCreateAndAdd() doesn't attach the throttle to a page no task acts on.
TEST_F(ActorNavigationThrottleTest, MaybeCreateAndAdd_SkipsPageWithoutTask) {
  NavigateAndCommit(GURL("https://source.com"));

  testing::NiceMock<content::MockNavigationHandle> handle(
      GURL("https://destination.com"), main_rfh());
  content::MockNavigationThrottleRegistry registry(
      &handle,
      content::MockNavigationThrottleRegistry::RegistrationMode::kHold);
  ActorNavigationThrottle::MaybeCreateAndAdd(registry);

  EXPECT_TRUE(registry.throttles().empty());
}

}  // namespace
}  // namespace actor
