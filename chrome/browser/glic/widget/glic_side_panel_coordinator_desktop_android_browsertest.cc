// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/glic/public/widget/glic_side_panel_coordinator_desktop_android.h"

#include "base/android/jni_android.h"
#include "base/test/test_timeouts.h"
#include "chrome/browser/actor/actor_keyed_service_factory.h"
#include "chrome/browser/actor/actor_task.h"
#include "chrome/browser/glic/android/glic_helper_android.h"
#include "chrome/browser/glic/public/features.h"
#include "chrome/browser/glic/public/glic_side_panel_coordinator.h"
#include "chrome/browser/glic/test_support/glic_browser_test.h"
#include "chrome/browser/ui/side_panel/android/android_side_panel_enabled_fn.h"
#include "chrome/browser/ui/side_panel/side_panel_entry.h"
#include "chrome/browser/ui/side_panel/side_panel_entry_observer.h"
#include "chrome/browser/ui/side_panel/side_panel_enums.h"
#include "chrome/grit/generated_resources.h"
#include "components/messages/android/mock_message_dispatcher_bridge.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/l10n/l10n_util.h"

using ::testing::_;
using ::testing::Eq;

namespace glic {

class GlicSidePanelCoordinatorDesktopAndroidBrowserTest : public GlicBrowserTest {
 public:
  GlicSidePanelCoordinatorDesktopAndroidBrowserTest() {
    std::vector<base::test::FeatureRefAndParams> enabled_features = {
        {features::kGlicActor, {}},
        {features::kGlicActorPolicyControlExemption, {}},
    };
    scoped_feature_list_.InitWithFeaturesAndParameters(enabled_features, {});
  }
  ~GlicSidePanelCoordinatorDesktopAndroidBrowserTest() override = default;

  void SetUpOnMainThread() override {
    if (!AndroidSidePanelEnabledFn::IsEnabled()) {
      GTEST_SKIP() << "Android Side Panel is disabled";
    }
    if (!base::FeatureList::IsEnabled(features::kGlicAndroidSidePanel)) {
      GTEST_SKIP() << "Glic Android Side Panel is disabled";
    }
    GlicBrowserTest::SetUpOnMainThread();
    messages::MessageDispatcherBridge::SetInstanceForTesting(
        &mock_message_dispatcher_bridge_);
  }

  void TearDownOnMainThread() override {
    GlicBrowserTest::TearDownOnMainThread();
    messages::MessageDispatcherBridge::SetInstanceForTesting(nullptr);
  }

  GlicSidePanelCoordinatorDesktopAndroid* coordinator() {
    auto* tab = GetTabListInterface()->GetActiveTab();
    auto* coordinator = GlicSidePanelCoordinator::GetForTab(tab);
    CHECK(coordinator);
    return static_cast<GlicSidePanelCoordinatorDesktopAndroid*>(coordinator);
  }

  SidePanelEntryObserver* GetCoordinatorAsObserver() {
    return static_cast<SidePanelEntryObserver*>(coordinator());
  }

 protected:
  messages::MockMessageDispatcherBridge mock_message_dispatcher_bridge_;

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

IN_PROC_BROWSER_TEST_F(GlicSidePanelCoordinatorDesktopAndroidBrowserTest,
                       ResizeTriggersToastAndShowsIdleMessage) {
  // Open Glic for the active tab to ensure the side panel is initialized.
  ASSERT_OK(OpenGlicForActiveTab());

  SidePanelEntryObserver* observer = GetCoordinatorAsObserver();

  // Expect the GlicToast message to be enqueued on the
  // MockMessageDispatcherBridge. It should display the exact bold title and
  // description subtitle.
  EXPECT_CALL(
      mock_message_dispatcher_bridge_,
      EnqueueMessage(
          testing::AllOf(
              testing::ResultOf(
                  [](messages::MessageWrapper* m) { return m->GetTitle(); },
                  l10n_util::GetStringUTF16(IDS_GLIC_CHAT_HIDDEN_TITLE)),
              testing::ResultOf(
                  [](messages::MessageWrapper* m) {
                    return m->GetDescription();
                  },
                  l10n_util::GetStringUTF16(IDS_GLIC_CHAT_HIDDEN_DESCRIPTION))),
          _, _, _))
      .WillOnce(testing::Return(true));

  // Trigger a window resize side panel hide event.
  observer->OnEntryHiddenWithReason(coordinator()->GetEntryForTesting(),
                                    SidePanelEntryHideReason::kWindowResized);

  // Re-show the Glic entry to ensure it auto-dismisses the toast banner.
  EXPECT_CALL(mock_message_dispatcher_bridge_, DismissMessage(_, _));

  observer->OnEntryShown(coordinator()->GetEntryForTesting());
}

IN_PROC_BROWSER_TEST_F(GlicSidePanelCoordinatorDesktopAndroidBrowserTest,
                       ResizeTriggersToastAndShowsActuatingMessage) {
  // Open Glic for the active tab.
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, OpenGlicForActiveTab());

  // Simulate that Glic is currently actuating a task.
  ASSERT_OK_AND_ASSIGN(actor::TaskId task_id, CreateActorTask(instance));

  SidePanelEntryObserver* observer = GetCoordinatorAsObserver();

  // Expect GlicToast to show the exact bold title and description subtitle.
  EXPECT_CALL(
      mock_message_dispatcher_bridge_,
      EnqueueMessage(
          testing::AllOf(
              testing::ResultOf(
                  [](messages::MessageWrapper* m) { return m->GetTitle(); },
                  l10n_util::GetStringUTF16(IDS_GLIC_TASK_PAUSED_TITLE)),
              testing::ResultOf(
                  [](messages::MessageWrapper* m) {
                    return m->GetDescription();
                  },
                  l10n_util::GetStringUTF16(IDS_GLIC_TASK_PAUSED_DESCRIPTION))),
          _, _, _))
      .WillOnce(testing::Return(true));

  // Trigger window resize hide event.
  observer->OnEntryHiddenWithReason(coordinator()->GetEntryForTesting(),
                                    SidePanelEntryHideReason::kWindowResized);

  // Verify that the task was actually paused.
  actor::ActorKeyedService* actor_service =
      actor::ActorKeyedServiceFactory::GetActorKeyedService(GetProfile());
  ASSERT_TRUE(actor_service);
  actor::ActorTask* task = actor_service->GetTask(task_id);
  ASSERT_TRUE(task);
  EXPECT_EQ(task->GetState(), actor::ActorTask::State::kPausedByUser);
}

IN_PROC_BROWSER_TEST_F(
    GlicSidePanelCoordinatorDesktopAndroidBrowserTest,
    ResizeAndDeferDoNotPauseTaskOrShowToastWhenWindowIsNotVisible) {
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, OpenGlicForActiveTab());
  ASSERT_OK_AND_ASSIGN(actor::TaskId task_id, CreateActorTask(instance));

  actor::ActorKeyedService* actor_service =
      actor::ActorKeyedServiceFactory::GetActorKeyedService(GetProfile());
  ASSERT_TRUE(actor_service);
  actor::ActorTask* task = actor_service->GetTask(task_id);
  ASSERT_TRUE(task);
  const actor::ActorTask::State initial_state = task->GetState();
  ASSERT_NE(initial_state, actor::ActorTask::State::kPausedByUser);

  auto window_visible_override = SetWindowVisibleForTesting(false);
  EXPECT_CALL(mock_message_dispatcher_bridge_, EnqueueMessage(_, _, _, _))
      .Times(0);

  SidePanelEntryObserver* observer = GetCoordinatorAsObserver();
  observer->OnEntryHiddenWithReason(coordinator()->GetEntryForTesting(),
                                    SidePanelEntryHideReason::kWindowResized);
  EXPECT_EQ(task->GetState(), initial_state);
  EXPECT_EQ(coordinator()->state(),
            GlicSidePanelCoordinator::State::kBackgrounded);

  observer->OnEntryShowDeferred(coordinator()->GetEntryForTesting());
  EXPECT_EQ(task->GetState(), initial_state);
  EXPECT_EQ(coordinator()->state(),
            GlicSidePanelCoordinator::State::kBackgrounded);
}

IN_PROC_BROWSER_TEST_F(GlicSidePanelCoordinatorDesktopAndroidBrowserTest,
                       ShowDeferredTriggersToastAndSetsBackgroundedState) {
  // Open Glic for the active tab to ensure the side panel is initialized.
  ASSERT_OK(OpenGlicForActiveTab());

  SidePanelEntryObserver* observer = GetCoordinatorAsObserver();

  EXPECT_CALL(
      mock_message_dispatcher_bridge_,
      EnqueueMessage(
          testing::AllOf(
              testing::ResultOf(
                  [](messages::MessageWrapper* m) { return m->GetTitle(); },
                  l10n_util::GetStringUTF16(IDS_GLIC_CHAT_HIDDEN_TITLE)),
              testing::ResultOf(
                  [](messages::MessageWrapper* m) {
                    return m->GetDescription();
                  },
                  l10n_util::GetStringUTF16(IDS_GLIC_CHAT_HIDDEN_DESCRIPTION))),
          _, _, _))
      .WillOnce(testing::Return(true));

  // Trigger a "ShowDeferred" event.
  observer->OnEntryShowDeferred(coordinator()->GetEntryForTesting());

  EXPECT_EQ(coordinator()->state(),
            GlicSidePanelCoordinator::State::kBackgrounded);

  // Re-show the Glic entry to ensure it auto-dismisses the toast banner.
  EXPECT_CALL(mock_message_dispatcher_bridge_, DismissMessage(_, _));
  observer->OnEntryShown(coordinator()->GetEntryForTesting());
  EXPECT_EQ(coordinator()->state(), GlicSidePanelCoordinator::State::kShown);
}

IN_PROC_BROWSER_TEST_F(
    GlicSidePanelCoordinatorDesktopAndroidBrowserTest,
    TwoShowDeferredEventsEnqueueOneToastIfFirstToastIsNotDismissed) {
  // Open Glic for the active tab to ensure the side panel is initialized.
  ASSERT_OK(OpenGlicForActiveTab());

  SidePanelEntryObserver* observer = GetCoordinatorAsObserver();

  // Expect EnqueueMessage to be called exactly once.
  EXPECT_CALL(mock_message_dispatcher_bridge_, EnqueueMessage(_, _, _, _))
      .Times(1)
      .WillOnce(testing::Return(true));

  // Trigger two "ShowDeferred" events.
  observer->OnEntryShowDeferred(coordinator()->GetEntryForTesting());
  observer->OnEntryShowDeferred(coordinator()->GetEntryForTesting());
}

IN_PROC_BROWSER_TEST_F(
    GlicSidePanelCoordinatorDesktopAndroidBrowserTest,
    TwoShowDeferredEventsEnqueueTwoToastsIfFirstToastIsDismissed) {
  // Open Glic for the active tab to ensure the side panel is initialized.
  ASSERT_OK(OpenGlicForActiveTab());

  SidePanelEntryObserver* observer = GetCoordinatorAsObserver();

  // Capture the first toast enqueued.
  messages::MessageWrapper* first_toast = nullptr;
  EXPECT_CALL(mock_message_dispatcher_bridge_, EnqueueMessage(_, _, _, _))
      .WillOnce(testing::DoAll(testing::SaveArg<0>(&first_toast),
                               testing::Return(true)));

  // Trigger the first "ShowDeferred" event.
  observer->OnEntryShowDeferred(coordinator()->GetEntryForTesting());
  ASSERT_NE(first_toast, nullptr);

  // Dismiss the first toast.
  first_toast->HandleDismissCallback(
      base::android::AttachCurrentThread(),
      static_cast<int>(messages::DismissReason::TIMER));

  // Expect a second toast to be enqueued when "ShowDeferred" is triggered
  // again.
  EXPECT_CALL(mock_message_dispatcher_bridge_, EnqueueMessage(_, _, _, _))
      .WillOnce(testing::Return(true));

  // Trigger the second ShowDeferred event.
  observer->OnEntryShowDeferred(coordinator()->GetEntryForTesting());
}

IN_PROC_BROWSER_TEST_F(GlicSidePanelCoordinatorDesktopAndroidBrowserTest,
                       BackgroundedOnTabSwitch) {
  // Open Glic for the active tab (Tab 1).
  ASSERT_OK(OpenGlicForActiveTab());
  EXPECT_EQ(coordinator()->state(), GlicSidePanelCoordinator::State::kShown);

  SidePanelEntry* entry = coordinator()->GetEntryForTesting();
  ASSERT_TRUE(entry);
  EXPECT_EQ(entry->last_open_trigger(), SidePanelOpenTrigger::kGlicOpened);

  tabs::TabInterface* first_tab = GetTabListInterface()->GetActiveTab();
  GlicSidePanelCoordinatorDesktopAndroid* first_coordinator = coordinator();

  base::test::TestFuture<GlicSidePanelCoordinator::State> first_state_future;
  base::CallbackListSubscription subscription =
      first_coordinator->AddStateCallback(
          first_state_future.GetRepeatingCallback());

  // Create a new tab and switch to it.
  tabs::TabInterface* second_tab = CreateAndActivateTab(GetSimpleTestUrl());
  EXPECT_NE(first_tab, second_tab);

  // The first tab's coordinator should transition to kBackgrounded.
  EXPECT_EQ(first_state_future.Take(),
            GlicSidePanelCoordinator::State::kBackgrounded);
  EXPECT_EQ(first_coordinator->state(),
            GlicSidePanelCoordinator::State::kBackgrounded);

  // Switch back to the first tab.
  GetTabListInterface()->ActivateTab(first_tab->GetHandle());

  // It should transition back to kShown.
  EXPECT_EQ(first_state_future.Take(), GlicSidePanelCoordinator::State::kShown);
  EXPECT_EQ(first_coordinator->state(),
            GlicSidePanelCoordinator::State::kShown);

  EXPECT_EQ(entry->last_open_trigger(), SidePanelOpenTrigger::kTabChanged);
}

IN_PROC_BROWSER_TEST_F(GlicSidePanelCoordinatorDesktopAndroidBrowserTest,
                       FocusRestoredOnTabSwitchBack) {
  tabs::TabInterface* first_tab = GetTabListInterface()->GetActiveTab();
  ASSERT_TRUE(
      content::NavigateToURL(first_tab->GetContents(), GetSimpleTestUrl()));
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, OpenGlicForActiveTab());
  ASSERT_OK(WaitForGlicClient(instance));
  ASSERT_OK(WaitUntilGuestIsShowing(instance));
  ASSERT_OK(FocusGlic(instance));

  CreateAndActivateTab(GetSimpleTestUrl());
  ASSERT_OK(WaitForSidePanelState(
      first_tab, GlicSidePanelCoordinator::State::kBackgrounded));
  ASSERT_OK(RunUntilEqual<bool>(
      [&]() { return instance->HasFocus(); }, false,
      "Expected Glic to lose focus when its tab is backgrounded"));

  ActivateTab(first_tab);
  ASSERT_OK(WaitForSidePanelState(first_tab,
                                  GlicSidePanelCoordinator::State::kShown));
  ASSERT_OK(WaitForActiveEmbedderToMatchTab(instance, first_tab));
  ASSERT_OK(RunUntilEqual<bool>(
      [&]() { return instance->HasFocus(); }, true,
      "Expected Glic to regain focus when its tab is activated again"));
}

IN_PROC_BROWSER_TEST_F(GlicSidePanelCoordinatorDesktopAndroidBrowserTest,
                       FocusNotStolenOnTabSwitchBack) {
  tabs::TabInterface* first_tab = GetTabListInterface()->GetActiveTab();
  ASSERT_TRUE(
      content::NavigateToURL(first_tab->GetContents(), GetSimpleTestUrl()));
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, OpenGlicForActiveTab());
  ASSERT_OK(WaitForGlicClient(instance));
  ASSERT_OK(WaitUntilGuestIsShowing(instance));

  first_tab->GetContents()->Focus();
  ASSERT_OK(
      RunUntilEqual<bool>([&]() { return instance->HasFocus(); }, false,
                          "Expected Glic to lose focus to the tab contents"));

  CreateAndActivateTab(GetSimpleTestUrl());
  ASSERT_OK(WaitForSidePanelState(
      first_tab, GlicSidePanelCoordinator::State::kBackgrounded));

  ActivateTab(first_tab);
  ASSERT_OK(WaitForSidePanelState(first_tab,
                                  GlicSidePanelCoordinator::State::kShown));
  ASSERT_OK(WaitForActiveEmbedderToMatchTab(instance, first_tab));
  WaitForDuration(TestTimeouts::tiny_timeout());
  EXPECT_FALSE(instance->HasFocus());
}

}  // namespace glic
