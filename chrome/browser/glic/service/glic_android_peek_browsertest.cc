// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <utility>

#include "base/test/bind.h"
#include "base/test/test_future.h"
#include "chrome/browser/actor/actor_task.h"
#include "chrome/browser/glic/public/glic_invoke_options.h"
#include "chrome/browser/glic/public/glic_side_panel_coordinator.h"
#include "chrome/browser/glic/public/widget/glic_side_panel_coordinator_android.h"
#include "chrome/browser/glic/service/metrics/metrics_types.h"
#include "chrome/browser/glic/test_support/glic_browser_test.h"
#include "chrome/browser/glic/test_support/glic_histogram_tester.h"
#include "chrome/browser/ui/browser_window/public/create_browser_window.h"
#include "chrome/common/glic_enums.mojom-shared.h"
#include "content/public/test/browser_test.h"

namespace glic {

class GlicAndroidPeekBrowserTest : public GlicBrowserTest {
 public:
  GlicAndroidPeekBrowserTest() = default;
  ~GlicAndroidPeekBrowserTest() override = default;

  GlicSidePanelCoordinatorAndroid* GetSidePanelCoordinatorAndroid(
      tabs::TabInterface* tab) {
    auto* coordinator = GlicSidePanelCoordinator::GetForTab(tab);
    CHECK(coordinator);
    return static_cast<GlicSidePanelCoordinatorAndroid*>(coordinator);
  }
};

IN_PROC_BROWSER_TEST_F(GlicAndroidPeekBrowserTest,
                       DaisyChainedTabsStartInPeekState) {
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, OpenGlicForActiveTab());

  instance->CreateTab(GetSimpleTestUrl(), /*open_in_background=*/false,
                      std::nullopt, base::DoNothing());

  tabs::TabInterface* new_tab = GetTabListInterface()->GetActiveTab();
  GlicSidePanelCoordinator* coordinator =
      GlicSidePanelCoordinator::GetForTab(new_tab);
  ASSERT_TRUE(coordinator);
  EXPECT_EQ(coordinator->state(), GlicSidePanelCoordinator::State::kPeek);

  EXPECT_TRUE(RunUntil(
      [&]() { return instance->GetActiveEmbedderTabForTesting() == nullptr; },
      "Active embedder tab didn't become null after opening a new tab in peek "
      "state."));
}

IN_PROC_BROWSER_TEST_F(GlicAndroidPeekBrowserTest,
                       MaintainPeekStateOnWindowActivation) {
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, OpenGlicForActiveTab());

  tabs::TabInterface* active_tab = GetTabListInterface()->GetActiveTab();
  auto* coordinator_android = GetSidePanelCoordinatorAndroid(active_tab);
  coordinator_android->OnOpened(false);  // Set to PEEK
  EXPECT_EQ(coordinator_android->state(),
            GlicSidePanelCoordinator::State::kPeek);

  instance->OnBrowserActivated(active_tab->GetBrowserWindowInterface());

  EXPECT_EQ(coordinator_android->state(),
            GlicSidePanelCoordinator::State::kPeek);
  EXPECT_FALSE(instance->GetActiveEmbedderTabForTesting());
}

IN_PROC_BROWSER_TEST_F(GlicAndroidPeekBrowserTest,
                       MaintainPeekStateOnTabSwitch) {
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, OpenGlicForActiveTab());

  tabs::TabInterface* tab1 = GetTabListInterface()->GetActiveTab();
  GlicSidePanelCoordinator* coordinator1 =
      GlicSidePanelCoordinator::GetForTab(tab1);

  CreateAndActivateTab(GetSimpleTestUrl());
  GetTabListInterface()->ActivateTab(tab1->GetHandle());

  EXPECT_EQ(coordinator1->state(), GlicSidePanelCoordinator::State::kPeek);
  EXPECT_TRUE(RunUntil(
      [&]() { return instance->GetActiveEmbedderTabForTesting() == nullptr; },
      "Active embedder tab didn't become null after switching back to a tab "
      "with a peek side panel."));
}

IN_PROC_BROWSER_TEST_F(GlicAndroidPeekBrowserTest,
                       NotShowingOnTabSwitchIfPreviouslyClosed) {
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, OpenGlicForActiveTab());

  tabs::TabInterface* tab1 = GetTabListInterface()->GetActiveTab();
  ASSERT_OK(
      WaitForSidePanelState(tab1, GlicSidePanelCoordinator::State::kShown));

  ASSERT_OK(CloseAllEmbeddersAndWait(instance));
  ASSERT_OK(
      WaitForSidePanelState(tab1, GlicSidePanelCoordinator::State::kClosed));

  CreateAndActivateTab(GetSimpleTestUrl());

  base::test::TestFuture<tabs::TabInterface*> focused_tab_future;
  base::CallbackListSubscription subscription =
      instance->GetSharingManagerInternal().AddFocusedTabChangedCallback(
          base::BindLambdaForTesting([&](const FocusedTabData& data) {
            focused_tab_future.SetValue(data.focus());
          }));
  GetTabListInterface()->ActivateTab(tab1->GetHandle());
  ASSERT_EQ(focused_tab_future.Get(), tab1);

  ASSERT_OK(
      WaitForSidePanelState(tab1, GlicSidePanelCoordinator::State::kClosed));
  EXPECT_FALSE(instance->GetActiveEmbedderTabForTesting());
}

IN_PROC_BROWSER_TEST_F(GlicAndroidPeekBrowserTest,
                       TransitionToActiveEmbedderOnExpansion) {
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, OpenGlicForActiveTab());

  tabs::TabInterface* active_tab = GetTabListInterface()->GetActiveTab();
  auto* coordinator_android = GetSidePanelCoordinatorAndroid(active_tab);
  coordinator_android->OnOpened(false);  // Set to PEEK
  EXPECT_EQ(coordinator_android->state(),
            GlicSidePanelCoordinator::State::kPeek);

  coordinator_android->OnOpened(true);  // Set to Expanded

  EXPECT_EQ(coordinator_android->state(),
            GlicSidePanelCoordinator::State::kShown);
  EXPECT_TRUE(RunUntil(
      [&]() {
        return instance->GetActiveEmbedderTabForTesting() == active_tab;
      },
      "Active tab didn't become the active embedder after expansion."));
}

IN_PROC_BROWSER_TEST_F(GlicAndroidPeekBrowserTest,
                       OnTabAddedToTaskStartsInPeekState) {
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, OpenGlicForActiveTab());

  tabs::TabInterface* new_tab = CreateAndActivateTab(GetSimpleTestUrl());

  instance->OnTabAddedToTask(actor::TaskId(1), new_tab->GetHandle());

  ASSERT_OK(
      WaitForSidePanelState(new_tab, GlicSidePanelCoordinator::State::kPeek));
}

IN_PROC_BROWSER_TEST_F(GlicAndroidPeekBrowserTest,
                       ShowDoesNotDeactivateActiveEmbedder) {
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, OpenGlicForActiveTab());
  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();
  ASSERT_OK(
      WaitForSidePanelState(tab, GlicSidePanelCoordinator::State::kShown));

  EXPECT_TRUE(instance->IsShowing());
  EXPECT_EQ(instance->GetActiveEmbedderTabForTesting(), tab);

  auto* embedder_before = instance->GetEmbedderForTab(tab);
  ASSERT_TRUE(embedder_before);

  // Call Show again with prefer_peek = true.
  SidePanelShowOptions side_panel_options{*tab};
  side_panel_options.prefer_peek = true;

  instance->Show(ShowOptions{side_panel_options});

  // It should still be showing and active.
  EXPECT_TRUE(instance->IsShowing());
  EXPECT_EQ(instance->GetActiveEmbedderTabForTesting(), tab);
  EXPECT_EQ(embedder_before, instance->GetEmbedderForTab(tab));
}

// This is a crash regression test, see crbug.com/512567837.
IN_PROC_BROWSER_TEST_F(GlicAndroidPeekBrowserTest,
                       ShowFailsWhenSuppressedCausesCrash) {
  ASSERT_OK(OpenGlicForActiveTab());
  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();

  auto* coordinator_android = GetSidePanelCoordinatorAndroid(tab);
  ASSERT_TRUE(coordinator_android);

  // Set the side panel to peek state so that state_ is State::kPeek.
  coordinator_android->OnOpened(false);
  EXPECT_EQ(coordinator_android->state(),
            GlicSidePanelCoordinator::State::kPeek);

  // Suppress the bottom sheet so that the next Show() will fail synchronously.
  coordinator_android->SuppressBottomSheetForTesting(true);

  // Call Invoke to attempt to expand the panel with focus_on_show = true.
  // In the buggy implementation, bridge_->Show will return false,
  // SetState(kClosed) will transition from kPeek to kClosed, synchronously
  // destroying the embedder. GlicInstanceImpl::Show will then call Focus() on
  // the destroyed embedder, causing a SIGSEGV crash.
  GlicInvokeOptions options(glic::Target(*tab),
                            mojom::InvocationSource::kTopChromeButton);
  options.focus_on_show = true;
  coordinator().Invoke(std::move(options));

  coordinator_android->SuppressBottomSheetForTesting(false);
}

// Serves a page that never bootstraps a web client so invocations stay in their
// loading (`!client_ready`) state. `SetGlicPagePath()` must be called before
// `SetUpCommandLine()` initializes the test servers.
class GlicAndroidPeekNeverReadyClientBrowserTest
    : public GlicAndroidPeekBrowserTest {
 public:
  GlicAndroidPeekNeverReadyClientBrowserTest() {
    SetGlicPagePath("/title1.html");
  }
};

// Regression test for crbug.com/575088540: when `Show()` synchronously fails
// and transitions from `kPeek` to `kClosed` while the client is still loading,
// `DidCloseFor(kExplicitlyClosed)` synchronously cancels and destroys the
// running show-only `GlicInvokeHandler` (and `ShowInstanceTask`).
IN_PROC_BROWSER_TEST_F(GlicAndroidPeekNeverReadyClientBrowserTest,
                       ShowFailsWhenSuppressedWhileLoadingCancelsInvoke) {
  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();
  auto* coordinator_android = GetSidePanelCoordinatorAndroid(tab);

  // Set the C++ coordinator to `State::kPeek` while the Java bottom sheet is
  // still in `SheetState.NONE` so that when `Show()` is suppressed below,
  // `SetState(State::kClosed)` transitions from `kPeek` to `kClosed` and fires
  // state callbacks synchronously.
  coordinator_android->OnOpened(false);

  // Suppress the bottom sheet so that the next Show() fails synchronously and
  // transitions from kPeek to kClosed inside ShowInstanceTask::Start().
  coordinator_android->SuppressBottomSheetForTesting(true);

  base::test::TestFuture<GlicInvokeError> error_future;
  GlicInvokeOptions options(glic::Target(*tab),
                            mojom::InvocationSource::kTopChromeButton);
  options.focus_on_show = true;
  options.on_error = error_future.GetCallback();
  coordinator().Invoke(std::move(options));

  EXPECT_EQ(error_future.Get(), GlicInvokeError::kPanelClosed);
  coordinator_android->SuppressBottomSheetForTesting(false);
}

IN_PROC_BROWSER_TEST_F(GlicAndroidPeekBrowserTest,
                       TransitionToPeekOnActiveEmbedderSwapAcrossWindows) {
  // Setup the first window and show Glic in expanded state on its active
  // tab.
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, OpenGlicForActiveTab());
  tabs::TabInterface* tab1 = GetTabListInterface()->GetActiveTab();
  ASSERT_OK(
      WaitForSidePanelState(tab1, GlicSidePanelCoordinator::State::kShown));
  EXPECT_EQ(instance->GetActiveEmbedderTabForTesting(), tab1);

  // Create a second window/browser.
  BrowserWindowInterface* browser2 = CreateAdditionalBrowserWindow();
  ASSERT_NE(GetBrowser(), browser2);

  // Get the active tab in the second window.
  tabs::TabInterface* tab2 = TabListInterface::From(browser2)->GetActiveTab();

  // Swap active embedders by showing Glic on the second window's active
  // tab. This will trigger the deactivation of tab1's active embedder,
  // replacing it with GlicInactiveSidePanelUi, which will then call
  // InitializeAfterRegistration(). Since tab1 is still the active/activated tab
  // in the first window, its bottom sheet transitions to the peek state.
  SidePanelShowOptions show_options{*tab2};
  show_options.prefer_peek = false;
  instance->Show(ShowOptions{show_options});

  ASSERT_OK(
      WaitForSidePanelState(tab1, GlicSidePanelCoordinator::State::kPeek));
  ASSERT_OK(
      WaitForSidePanelState(tab2, GlicSidePanelCoordinator::State::kShown));
  EXPECT_EQ(instance->GetActiveEmbedderTabForTesting(), tab2);

  // Cleanup created window
  browser2->GetWindow()->Close();
}

IN_PROC_BROWSER_TEST_F(GlicAndroidPeekBrowserTest,
                       CloseFromPeekStateNotifiesVisibility) {
  GlicHistogramTester histogram_tester;
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, OpenGlicForActiveTab());
  tabs::TabInterface* active_tab = GetTabListInterface()->GetActiveTab();
  auto* coordinator_android = GetSidePanelCoordinatorAndroid(active_tab);

  // Set to PEEK
  coordinator_android->OnOpened(false);
  EXPECT_EQ(coordinator_android->state(),
            GlicSidePanelCoordinator::State::kPeek);
  EXPECT_TRUE(instance->IsShowing());
  EXPECT_NE(instance->GetEmbedderForTab(active_tab), nullptr);
  histogram_tester.ExpectBucketCount("Glic.Instance.EventCounts",
                                     GlicInstanceEvent::kClose, 0);

  int visibility_change_count = 0;
  auto subscription =
      instance->service()->instance_coordinator().AddGlobalShowHideCallback(
          base::BindLambdaForTesting([&]() { visibility_change_count++; }));

  // Close the side panel from peek mode.
  coordinator_android->OnClosed();
  ASSERT_OK(WaitForSidePanelState(active_tab,
                                  GlicSidePanelCoordinator::State::kClosed));
  EXPECT_FALSE(instance->IsShowing());

  // Verify that closing from peek mode notified global visibility observers
  // (such as Java's GlicButtonStateController) and recorded the close event.
  EXPECT_GT(visibility_change_count, 0);
  histogram_tester.ExpectBucketCount("Glic.Instance.EventCounts",
                                     GlicInstanceEvent::kClose, 1);
}

IN_PROC_BROWSER_TEST_F(GlicAndroidPeekBrowserTest,
                       InvokeWithPreferPeekStartsInPeekState) {
  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();
  GlicSidePanelCoordinator* side_panel_coordinator =
      GlicSidePanelCoordinator::GetForTab(tab);
  ASSERT_TRUE(side_panel_coordinator);
  ASSERT_TRUE(side_panel_coordinator->SupportsPeek());

  base::test::TestFuture<void> success_future;
  base::test::TestFuture<GlicInvokeError> error_future;
  GlicInvokeOptions options(
      glic::Target(*tab, glic::ConversationId("android-peek-conv")),
      mojom::InvocationSource::kTopChromeButton);
  options.prefer_peek = true;
  options.on_success = success_future.GetCallback();
  options.on_error = error_future.GetCallback();

  coordinator().Invoke(std::move(options));

  ASSERT_TRUE(success_future.Wait());
  EXPECT_FALSE(error_future.IsReady());
  EXPECT_EQ(side_panel_coordinator->state(),
            GlicSidePanelCoordinator::State::kPeek);
  EXPECT_TRUE(GlicSidePanelCoordinator::IsGlicSidePanelActive(tab));

  GlicInstanceImpl* instance = GetInstanceForTab(tab);
  ASSERT_TRUE(instance);
  EXPECT_EQ(instance->conversation_id(), "android-peek-conv");
  EXPECT_EQ(instance->GetActiveEmbedderTabForTesting(), nullptr);

  base::test::TestFuture<void> expand_success_future;
  GlicInvokeOptions expand_options(
      glic::Target(*tab, glic::ConversationId("android-peek-conv")),
      mojom::InvocationSource::kTopChromeButton);
  expand_options.prefer_peek = false;
  expand_options.on_success = expand_success_future.GetCallback();

  coordinator().Invoke(std::move(expand_options));

  ASSERT_TRUE(expand_success_future.Wait());
  EXPECT_EQ(side_panel_coordinator->state(),
            GlicSidePanelCoordinator::State::kShown);
  EXPECT_EQ(instance->GetActiveEmbedderTabForTesting(), tab);
}

}  // namespace glic
