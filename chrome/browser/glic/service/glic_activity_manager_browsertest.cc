// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/glic/public/service/glic_activity_manager.h"

#include <string_view>
#include <variant>

#include "base/callback_list.h"
#include "base/memory/weak_ptr.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/test/gmock_expected_support.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/metrics/user_action_tester.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "build/build_config.h"
#include "chrome/browser/actor/actor_keyed_service.h"
#include "chrome/browser/actor/actor_task.h"
#include "chrome/browser/actor/actor_test_util.h"
#include "chrome/browser/actor/ui/actor_ui_state_manager.h"
#include "chrome/browser/glic/host/glic.mojom.h"
#include "chrome/browser/glic/host/host.h"
#include "chrome/browser/glic/public/features.h"
#include "chrome/browser/glic/public/glic_keyed_service.h"
#include "chrome/browser/glic/public/glic_provider.h"
#include "chrome/browser/glic/public/provider_features.h"
#include "chrome/browser/glic/public/service/glic_activity_types.h"
#include "chrome/browser/glic/public/service/legacy_glic_activity_manager.h"
#include "chrome/browser/glic/service/glic_instance_impl.h"
#include "chrome/browser/glic/test_support/glic_browser_test.h"
#include "chrome/browser/glic/test_support/scoped_glic_provider_override.h"
#include "chrome/browser/tab_list/tab_list_interface.h"
#include "chrome/common/actor_webui.mojom.h"
#include "chrome/common/chrome_features.h"
#include "components/actor/core/task_id.h"
#include "components/actor/core/task_source_info.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

namespace glic {
namespace {

// Matches `ResponseStopCause` values in `glic_api.ts`.
constexpr int kClientResponseStopCauseUser = 0;
constexpr int kClientResponseStopCauseOther = 1;

class GlicActivityManagerBrowserTest : public GlicBrowserTest {
 public:
  GlicActivityManagerBrowserTest() {
    SetGlicPagePath("/glic/test_client/index.html");
    feature_list_.InitWithFeatures(
        {features::kGlicActor, features::kGlicActorPolicyControlExemption,
         features::kGlicActivityHub},
        {});
  }

 protected:
  [[nodiscard]] testing::AssertionResult RegisterConversationInClient(
      GlicInstanceImpl* instance,
      std::string_view conversation_id,
      std::string_view title) {
    return content::ExecJs(instance->host().web_client_contents(),
                           content::JsReplace(
                               R"js(
                                 window.client.browser.registerConversation({
                                   conversationId: $1,
                                   conversationTitle: $2,
                                 })
                               )js",
                               conversation_id, title));
  }

  [[nodiscard]] testing::AssertionResult NotifyUserInputSubmittedInClient(
      GlicInstanceImpl* instance) {
    return content::ExecJs(instance->host().web_client_contents(),
                           R"js(
          window.client.browser.getMetrics().onUserInputSubmitted(0);
        )js");
  }

  [[nodiscard]] testing::AssertionResult NotifyResponseStartedInClient(
      GlicInstanceImpl* instance) {
    return content::ExecJs(instance->host().web_client_contents(),
                           R"js(
          window.client.browser.getMetrics().onResponseStarted();
        )js");
  }

  [[nodiscard]] testing::AssertionResult NotifyResponseStoppedInClient(
      GlicInstanceImpl* instance) {
    return content::ExecJs(instance->host().web_client_contents(),
                           R"js(
          window.client.browser.getMetrics().onResponseStopped();
        )js");
  }

  [[nodiscard]] testing::AssertionResult NotifyResponseStoppedWithCauseInClient(
      GlicInstanceImpl* instance,
      int client_stop_cause) {
    return content::ExecJs(instance->host().web_client_contents(),
                           content::JsReplace(
                               R"js(
              window.client.browser.getMetrics().onResponseStopped({
                cause: $1,
              });
              window.client.browser.getMetrics().onTurnCompleted(0, 100);
            )js",
                               client_stop_cause));
  }

  [[nodiscard]] testing::AssertionResult UpdateConversationStatusInClient(
      GlicInstanceImpl* instance,
      std::string_view status_js) {
    return content::ExecJs(
        instance->host().web_client_contents(),
        base::StrCat({"window.client.browser.updateConversationStatus(",
                      status_js, ");"}));
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_F(GlicActivityManagerBrowserTest,
                       StreamsBackgroundConversationTurnAndMarksSeenOnReopen) {
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, OpenGlicForActiveTab());
  ASSERT_OK(WaitForGlicClient(instance));

  ASSERT_TRUE(RegisterConversationInClient(instance, "conv_1", "Trip Planner"));
  ASSERT_TRUE(NotifyUserInputSubmittedInClient(instance));

  // Hide the panel so the conversation runs in the background.
  ToggleGlicForActiveTab();
  ASSERT_OK(WaitForGlicClose(instance));

  ASSERT_TRUE(NotifyResponseStartedInClient(instance));
  ASSERT_OK(RunUntilEqual(
      [&]() { return activity_manager().HasUnseenOrInProgressActivities(); },
      true));

  const GlicActivityKey key{GlicActivityType::kConversationResponse, "conv_1"};
  auto it = activity_manager().activities().find(key);
  ASSERT_NE(it, activity_manager().activities().end());
  EXPECT_EQ(it->second.state, GlicActivityState::kInProgress);
  EXPECT_EQ(it->second.title, u"Trip Planner");
  EXPECT_EQ(activity_manager().GetNumUnseenActivities(), 0u);

  base::test::TestFuture<ActivityInterruptionLevel> alert_future;
  base::CallbackListSubscription alert_sub =
      activity_manager().RegisterActivityAlertCallback(
          alert_future.GetRepeatingCallback());

  ASSERT_TRUE(NotifyResponseStoppedInClient(instance));
  EXPECT_EQ(alert_future.Take(), ActivityInterruptionLevel::kPassiveNudge);

  it = activity_manager().activities().find(key);
  ASSERT_NE(it, activity_manager().activities().end());
  EXPECT_EQ(it->second.state, GlicActivityState::kCompleted);
  EXPECT_FALSE(it->second.has_been_seen);
  EXPECT_EQ(activity_manager().GetNumUnseenActivities(), 1u);
  EXPECT_EQ(activity_manager().GetCurrentActivityNudgeState().text,
            GlicActivityNudgeState::Text::kResponseReady);

  // Re-opening the panel marks the background response as seen via
  // GlicInstanceObserver::OnInstanceVisibilityChanged and emits a silent alert
  // so any open Activity Hub bubble refreshes.
  ASSERT_OK_AND_ASSIGN(instance, OpenGlicForActiveTab());
  EXPECT_EQ(alert_future.Take(), ActivityInterruptionLevel::kSilent);
  EXPECT_EQ(activity_manager().GetNumUnseenActivities(), 0u);
  it = activity_manager().activities().find(key);
  ASSERT_NE(it, activity_manager().activities().end());
  EXPECT_TRUE(it->second.has_been_seen);
}

IN_PROC_BROWSER_TEST_F(GlicActivityManagerBrowserTest,
                       BuffersResponseStartedBeforeConversationRegistration) {
  base::UserActionTester user_action_tester;
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, OpenGlicForActiveTab());
  ASSERT_OK(WaitForGlicClient(instance));

  ASSERT_TRUE(NotifyUserInputSubmittedInClient(instance));
  ASSERT_TRUE(NotifyResponseStartedInClient(instance));
  ASSERT_OK(WaitForUserActionCount(user_action_tester, "GlicResponseStart", 1));

  // Buffered per InstanceId until a conversation ID is registered.
  EXPECT_TRUE(activity_manager().activities().empty());

  ToggleGlicForActiveTab();
  ASSERT_OK(WaitForGlicClose(instance));

  ASSERT_TRUE(
      RegisterConversationInClient(instance, "conv_buffered", "Buffered Chat"));

  const GlicActivityKey key{GlicActivityType::kConversationResponse,
                            "conv_buffered"};
  auto it = activity_manager().activities().find(key);
  ASSERT_NE(it, activity_manager().activities().end());
  EXPECT_EQ(it->second.state, GlicActivityState::kInProgress);
  EXPECT_EQ(it->second.title, u"Buffered Chat");

  ASSERT_TRUE(NotifyResponseStoppedInClient(instance));
  ASSERT_OK(RunUntilEqual(
      [&]() { return activity_manager().GetNumUnseenActivities(); }, 1u));
}

IN_PROC_BROWSER_TEST_F(
    GlicActivityManagerBrowserTest,
    TransitionsOutOfInProgressWhenResponseStoppedByUserOrError) {
  base::HistogramTester histogram_tester;
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, OpenGlicForActiveTab());
  ASSERT_OK(WaitForGlicClient(instance));

  ASSERT_TRUE(
      RegisterConversationInClient(instance, "conv_stop", "Stopped Chat"));
  ASSERT_TRUE(NotifyUserInputSubmittedInClient(instance));

  ToggleGlicForActiveTab();
  ASSERT_OK(WaitForGlicClose(instance));

  // User-initiated stop clears in-progress activity even when followed by
  // onTurnCompleted.
  ASSERT_TRUE(NotifyResponseStartedInClient(instance));
  ASSERT_OK(RunUntilEqual(
      [&]() { return activity_manager().HasUnseenOrInProgressActivities(); },
      true));

  ASSERT_TRUE(NotifyResponseStoppedWithCauseInClient(
      instance, kClientResponseStopCauseUser));
  ASSERT_OK(RunUntilEqual(
      [&]() {
        return histogram_tester.GetBucketCount("Glic.Turn.Duration.Default",
                                               100);
      },
      1));
  EXPECT_FALSE(activity_manager().HasUnseenOrInProgressActivities());
  const GlicActivityKey key{GlicActivityType::kConversationResponse,
                            "conv_stop"};
  auto it = activity_manager().activities().find(key);
  ASSERT_NE(it, activity_manager().activities().end());
  EXPECT_EQ(it->second.state, GlicActivityState::kIdle);

  // Error/system stop transitions the background activity to kFailed.
  ASSERT_TRUE(NotifyUserInputSubmittedInClient(instance));
  ASSERT_TRUE(NotifyResponseStartedInClient(instance));
  ASSERT_OK(RunUntilEqual(
      [&]() { return activity_manager().HasUnseenOrInProgressActivities(); },
      true));

  base::test::TestFuture<ActivityInterruptionLevel> alert_future;
  base::CallbackListSubscription alert_sub =
      activity_manager().RegisterActivityAlertCallback(
          alert_future.GetRepeatingCallback());

  ASSERT_TRUE(NotifyResponseStoppedWithCauseInClient(
      instance, kClientResponseStopCauseOther));
  EXPECT_EQ(alert_future.Get(), ActivityInterruptionLevel::kPassiveNudge);
  ASSERT_OK(RunUntilEqual(
      [&]() {
        return histogram_tester.GetBucketCount("Glic.Turn.Duration.Default",
                                               100);
      },
      2));

  it = activity_manager().activities().find(key);
  ASSERT_NE(it, activity_manager().activities().end());
  EXPECT_EQ(it->second.state, GlicActivityState::kFailed);
  EXPECT_EQ(activity_manager().GetNumUnseenActivities(), 1u);
}

IN_PROC_BROWSER_TEST_F(GlicActivityManagerBrowserTest,
                       ClearsInProgressActivityWhenWebClientCleared) {
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, OpenGlicForActiveTab());
  ASSERT_OK(WaitForGlicClient(instance));

  ASSERT_TRUE(
      RegisterConversationInClient(instance, "conv_abort", "Aborted Turn"));
  ASSERT_TRUE(NotifyUserInputSubmittedInClient(instance));

  ToggleGlicForActiveTab();
  ASSERT_OK(WaitForGlicClose(instance));

  ASSERT_TRUE(NotifyResponseStartedInClient(instance));
  ASSERT_OK(RunUntilEqual(
      [&]() { return activity_manager().HasUnseenOrInProgressActivities(); },
      true));

  // Reloading the guest disconnects the prior WebClientHandler Mojo pipe and
  // triggers GlicInstanceObserver::OnInstanceWebClientCleared, resetting the
  // live conversation back to kIdle. Wait for the reloaded client to finish
  // reconnecting so teardown is clean.
  ASSERT_TRUE(content::ExecJs(instance->host().web_client_contents(),
                              "window.location.reload();"));
  ASSERT_OK(RunUntilEqual(
      [&]() { return activity_manager().HasUnseenOrInProgressActivities(); },
      false));
  const GlicActivityKey key{GlicActivityType::kConversationResponse,
                            "conv_abort"};
  auto it = activity_manager().activities().find(key);
  ASSERT_NE(it, activity_manager().activities().end());
  EXPECT_EQ(it->second.state, GlicActivityState::kIdle);
  ASSERT_OK(WaitForGlicClient(instance));
}

IN_PROC_BROWSER_TEST_F(GlicActivityManagerBrowserTest,
                       RemovesConversationActivityWhenInstanceDestroyed) {
  tabs::TabInterface* tab2 = CreateAndActivateTab(GURL("about:blank"));
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, OpenGlicForActiveTab());
  ASSERT_OK(WaitForGlicClient(instance));

  ASSERT_TRUE(RegisterConversationInClient(instance, "conv_closing",
                                           "Closing Tab Chat"));
  ASSERT_TRUE(NotifyUserInputSubmittedInClient(instance));

  ToggleGlicForActiveTab();
  ASSERT_OK(WaitForGlicClose(instance));

  ASSERT_TRUE(NotifyResponseStartedInClient(instance));
  ASSERT_TRUE(NotifyResponseStoppedInClient(instance));
  ASSERT_OK(RunUntilEqual(
      [&]() { return activity_manager().GetNumUnseenActivities(); }, 1u));

  base::WeakPtr<GlicInstanceImpl> weak_instance = instance->GetWeakPtr();
  GetTabListInterface()->CloseTab(tab2->GetHandle());
  ASSERT_OK(WaitForInstanceDeletion(weak_instance));

  EXPECT_TRUE(activity_manager().activities().empty());
  EXPECT_EQ(activity_manager().GetNumUnseenActivities(), 0u);
}

IN_PROC_BROWSER_TEST_F(GlicActivityManagerBrowserTest,
                       TracksIdleConversationWhilePanelOpenAndClosed) {
  tabs::TabInterface* tab1 = GetTabListInterface()->GetActiveTab();
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance1, OpenGlicForActiveTab());
  ASSERT_OK(WaitForGlicClient(instance1));
  ASSERT_TRUE(
      RegisterConversationInClient(instance1, "conv_bg", "Background Chat"));
  ASSERT_TRUE(NotifyUserInputSubmittedInClient(instance1));

  const GlicActivityKey key{GlicActivityType::kConversationResponse, "conv_bg"};
  ASSERT_OK(RunUntilEqual(
      [&]() { return activity_manager().activities().contains(key); }, true));

  tabs::TabInterface* tab2 = CreateBackgroundTab(GURL("about:blank"));

  // While open on tab1, conv_bg is still included in sorted activities.
  std::vector<const GlicActivityItem*> items =
      activity_manager().GetSortedActivities();
  ASSERT_EQ(items.size(), 1u);
  EXPECT_EQ(items[0]->key.id, "conv_bg");
  EXPECT_EQ(items[0]->state, GlicActivityState::kIdle);
  EXPECT_EQ(items[0]->title, u"Background Chat");

  // Closing the panel on tab1 keeps conv_bg in sorted activities.
  ToggleGlicForActiveTab();
  ASSERT_OK(WaitForGlicClose(instance1));

  items = activity_manager().GetSortedActivities();
  ASSERT_EQ(items.size(), 1u);
  EXPECT_EQ(items[0]->key.id, "conv_bg");

  // Closing tab1 destroys the instance and clears the conversation.
  base::WeakPtr<GlicInstanceImpl> weak_instance = instance1->GetWeakPtr();
  ActivateTab(tab2);
  GetTabListInterface()->CloseTab(tab1->GetHandle());
  ASSERT_OK(WaitForInstanceDeletion(weak_instance));

  EXPECT_TRUE(activity_manager().activities().empty());
  EXPECT_TRUE(activity_manager().GetSortedActivities().empty());
}

IN_PROC_BROWSER_TEST_F(
    GlicActivityManagerBrowserTest,
    TracksMixedActorTaskAndBackgroundConversationsAcrossTabs) {
  tabs::TabInterface* tab1 = GetTabListInterface()->GetActiveTab();
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance1, OpenGlicForActiveTab());
  ASSERT_OK(WaitForGlicClient(instance1));
  ASSERT_TRUE(
      RegisterConversationInClient(instance1, "conv_1", "Flight Search"));
  ASSERT_TRUE(NotifyUserInputSubmittedInClient(instance1));
  ToggleGlicForActiveTab();
  ASSERT_OK(WaitForGlicClose(instance1));

  CreateAndActivateTab(GURL("about:blank"));
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance2, OpenGlicForActiveTab());
  ASSERT_OK(WaitForGlicClient(instance2));
  ASSERT_TRUE(
      RegisterConversationInClient(instance2, "conv_2", "Hotel Options"));
  ASSERT_TRUE(NotifyUserInputSubmittedInClient(instance2));

  actor::ActorTaskOptions options;
  options.webui_task_options = actor::webui::mojom::TaskOptions::New();
  options.webui_task_options->title = "Book Hotel";
  options.webui_task_options->duration =
      actor::webui::mojom::TaskDuration::kDefault;
  actor::ActorKeyedService* actor_service =
      actor::ActorKeyedService::Get(GetProfile());
  actor::TaskId task_id = actor_service->CreateTaskWithOptions(
      actor::TestTaskSourceInfo(), actor::NoEnterprisePolicyChecker(),
      actor::ui::ActorUiStateManager::Get(GetProfile()), std::move(options));
  actor::AddTabToTask(*tab1, *actor_service->GetTask(task_id));
  actor_service->GetTask(task_id)->Pause(/*from_actor=*/true);

  const std::string task_id_str = base::NumberToString(task_id.value());
  const GlicActivityKey task_key{GlicActivityType::kActorTask, task_id_str};
  ASSERT_OK(RunUntilEqual(
      [&]() { return activity_manager().activities().contains(task_key); },
      true));

  // Even while instance2 is open on the active tab, all three activities are
  // returned with the attention-needing Actor task first.
  std::vector<const GlicActivityItem*> items =
      activity_manager().GetSortedActivities();
  ASSERT_EQ(items.size(), 3u);
  EXPECT_EQ(items[0]->type(), GlicActivityType::kActorTask);
  EXPECT_EQ(items[0]->key.id, task_id_str);
  EXPECT_EQ(items[0]->state, GlicActivityState::kNeedsAttention);
  EXPECT_EQ(items[0]->title, u"Book Hotel");
  EXPECT_THAT((std::vector<std::string>{items[1]->key.id, items[2]->key.id}),
              testing::UnorderedElementsAre("conv_1", "conv_2"));
  EXPECT_EQ(items[1]->state, GlicActivityState::kIdle);
  EXPECT_EQ(items[2]->state, GlicActivityState::kIdle);

  // Start a background response on conv_1 so all three activities have distinct
  // priority levels while instance2 is still open, and verify the ordering both
  // before and after closing instance2.
  ASSERT_TRUE(NotifyResponseStartedInClient(instance1));
  const GlicActivityKey conv1_key{GlicActivityType::kConversationResponse,
                                  "conv_1"};
  ASSERT_OK(RunUntilEqual(
      [&]() {
        auto it = activity_manager().activities().find(conv1_key);
        return it != activity_manager().activities().end() &&
               it->second.state == GlicActivityState::kInProgress;
      },
      true));

  auto expect_priority_order = [&]() {
    std::vector<const GlicActivityItem*> sorted =
        activity_manager().GetSortedActivities();
    ASSERT_EQ(sorted.size(), 3u);
    EXPECT_EQ(sorted[0]->key.id, task_id_str);
    EXPECT_EQ(sorted[0]->state, GlicActivityState::kNeedsAttention);
    EXPECT_EQ(sorted[1]->key.id, "conv_1");
    EXPECT_EQ(sorted[1]->state, GlicActivityState::kInProgress);
    EXPECT_EQ(sorted[2]->key.id, "conv_2");
    EXPECT_EQ(sorted[2]->state, GlicActivityState::kIdle);
  };
  expect_priority_order();

  ToggleGlicForActiveTab();
  ASSERT_OK(WaitForGlicClose(instance2));
  expect_priority_order();
}

IN_PROC_BROWSER_TEST_F(GlicActivityManagerBrowserTest,
                       DeduplicatesActuationTasksPerConversation) {
  tabs::TabInterface* tab1 = GetTabListInterface()->GetActiveTab();
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance1, OpenGlicForActiveTab());
  ASSERT_OK(WaitForGlicClient(instance1));
  ASSERT_TRUE(
      RegisterConversationInClient(instance1, "conv_actuate", "Book Flight"));
  ASSERT_TRUE(NotifyUserInputSubmittedInClient(instance1));
  ToggleGlicForActiveTab();
  ASSERT_OK(WaitForGlicClose(instance1));

  CreateAndActivateTab(GURL("about:blank"));

  auto create_glic_task = [&](std::string_view title) {
    actor::ActorTaskOptions options;
    options.webui_task_options = actor::webui::mojom::TaskOptions::New();
    options.webui_task_options->title = std::string(title);
    options.webui_task_options->duration =
        actor::webui::mojom::TaskDuration::kDefault;
    actor::ActorKeyedService* actor_service =
        actor::ActorKeyedService::Get(GetProfile());
    return actor_service->CreateTaskWithOptions(
        actor::TaskSourceInfo(
            actor::TaskSourceInfo::Client::kGlic,
            actor::TaskSourceInfo::Conversation{
                actor::TaskSourceInfo::Conversation::Provider::kGemini,
                "conv_actuate"}),
        actor::NoEnterprisePolicyChecker(),
        actor::ui::ActorUiStateManager::Get(GetProfile()), std::move(options));
  };

  actor::ActorKeyedService* actor_service =
      actor::ActorKeyedService::Get(GetProfile());
  actor::TaskId task_1 = create_glic_task("Search flights");
  actor::AddTabToTask(*tab1, *actor_service->GetTask(task_1));
  actor_service->GetTask(task_1)->Pause(/*from_actor=*/true);

  ASSERT_OK(RunUntilEqual(
      [&]() {
        const GlicActivityItem* item =
            activity_manager().GetActivityForTask(task_1);
        return item && item->task_id == task_1;
      },
      true));

  // Only one unified activity entry exists for conv_actuate with task_1
  // attached.
  EXPECT_EQ(activity_manager().activities().size(), 1u);
  std::vector<const GlicActivityItem*> items =
      activity_manager().GetSortedActivities();
  ASSERT_EQ(items.size(), 1u);
  EXPECT_EQ(items[0]->type(), GlicActivityType::kConversationResponse);
  EXPECT_EQ(items[0]->key.id, "conv_actuate");
  EXPECT_TRUE(items[0]->has_actor_task());
  EXPECT_EQ(items[0]->task_id, task_1);

  // Completing task_1 and starting a second actuation in the same conversation
  // updates the same unified conversation entry to task_2.
  actor_service->StopTask(task_1,
                          actor::ActorTask::StoppedReason::kTaskComplete);
  actor::TaskId task_2 = create_glic_task("Checkout flight");
  actor::AddTabToTask(*tab1, *actor_service->GetTask(task_2));
  actor_service->GetTask(task_2)->Pause(/*from_actor=*/true);

  ASSERT_OK(RunUntilEqual(
      [&]() {
        const GlicActivityItem* item =
            activity_manager().GetActivityForTask(task_2);
        return item && item->task_id == task_2;
      },
      true));

  EXPECT_EQ(activity_manager().activities().size(), 1u);
  items = activity_manager().GetSortedActivities();
  ASSERT_EQ(items.size(), 1u);
  EXPECT_EQ(items[0]->type(), GlicActivityType::kConversationResponse);
  EXPECT_EQ(items[0]->key.id, "conv_actuate");
  EXPECT_TRUE(items[0]->has_actor_task());
  EXPECT_EQ(items[0]->task_id, task_2);
  EXPECT_EQ(items[0]->title, u"Checkout flight");
}

// Glic floaty is not supported on Android.
#if !BUILDFLAG(IS_ANDROID)
IN_PROC_BROWSER_TEST_F(GlicActivityManagerBrowserTest,
                       IncludesDetachedFloatyConversation) {
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance,
                       OpenGlicForActiveTabAndDetach());
  ASSERT_OK(WaitForGlicClient(instance));
  ASSERT_TRUE(
      RegisterConversationInClient(instance, "conv_floaty", "Floating Chat"));
  ASSERT_TRUE(NotifyUserInputSubmittedInClient(instance));

  const GlicActivityKey key{GlicActivityType::kConversationResponse,
                            "conv_floaty"};
  ASSERT_OK(RunUntilEqual(
      [&]() { return activity_manager().activities().contains(key); }, true));

  CreateAndActivateTab(GURL("about:blank"));

  // Detached floaty conversations remain included in sorted activities while
  // open and after closing.
  std::vector<const GlicActivityItem*> items =
      activity_manager().GetSortedActivities();
  ASSERT_EQ(items.size(), 1u);
  EXPECT_EQ(items[0]->key.id, "conv_floaty");
  EXPECT_EQ(items[0]->title, u"Floating Chat");

  instance->CloseAllEmbedders({});
  ASSERT_OK(WaitForGlicClose(instance));

  items = activity_manager().GetSortedActivities();
  ASSERT_EQ(items.size(), 1u);
  EXPECT_EQ(items[0]->key.id, "conv_floaty");
}
#endif  // !BUILDFLAG(IS_ANDROID)

IN_PROC_BROWSER_TEST_F(
    GlicActivityManagerBrowserTest,
    UpdateConversationStatusDrivesNeedsAttentionAndIdleFromWebClient) {
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, OpenGlicForActiveTab());
  ASSERT_OK(WaitForGlicClient(instance));
  ASSERT_TRUE(
      RegisterConversationInClient(instance, "conv_plan", "Book Tickets"));
  ToggleGlicForActiveTab();
  ASSERT_OK(WaitForGlicClose(instance));

  const GlicActivityKey key{GlicActivityType::kConversationResponse,
                            "conv_plan"};

  // Start responding, then transition to needsAttention (CONFIRMATION = 1).
  ASSERT_TRUE(UpdateConversationStatusInClient(instance, "{responding: {}}"));
  ASSERT_OK(RunUntilEqual(
      [&]() {
        auto it = activity_manager().activities().find(key);
        return it != activity_manager().activities().end() &&
               it->second.state == GlicActivityState::kInProgress;
      },
      true));

  ASSERT_TRUE(UpdateConversationStatusInClient(
      instance, "{needsAttention: {reason: 1}}"));
  ASSERT_OK(RunUntilEqual(
      [&]() {
        auto it = activity_manager().activities().find(key);
        return it != activity_manager().activities().end() &&
               it->second.state == GlicActivityState::kNeedsAttention;
      },
      true));
  EXPECT_EQ(activity_manager().GetCurrentActivityNudgeState().text,
            GlicActivityNudgeState::Text::kNeedsAttention);

  // Legacy onResponseStopped() from metrics must not clobber needsAttention.
  // Flush the Mojo pipe via onTurnCompleted() so OnInstanceResponseStopped()
  // has been processed on the UI thread before asserting.
  base::HistogramTester histogram_tester;
  ASSERT_TRUE(NotifyUserInputSubmittedInClient(instance));
  ASSERT_TRUE(NotifyResponseStoppedInClient(instance));
  ASSERT_TRUE(content::ExecJs(
      instance->host().web_client_contents(),
      "window.client.browser.getMetrics().onTurnCompleted(0, 100);"));
  ASSERT_OK(RunUntilEqual(
      [&]() {
        return histogram_tester.GetBucketCount("Glic.Turn.Duration.Default",
                                               100);
      },
      1));
  EXPECT_EQ(activity_manager().activities().at(key).state,
            GlicActivityState::kNeedsAttention);
  EXPECT_EQ(activity_manager().GetCurrentActivityNudgeState().text,
            GlicActivityNudgeState::Text::kNeedsAttention);

  // Transitioning to idle (e.g., local card dismissal) clears attention.
  ASSERT_TRUE(UpdateConversationStatusInClient(instance, "{idle: {}}"));
  ASSERT_OK(RunUntilEqual(
      [&]() {
        auto it = activity_manager().activities().find(key);
        return it != activity_manager().activities().end() &&
               it->second.state == GlicActivityState::kIdle;
      },
      true));
  EXPECT_EQ(activity_manager().GetCurrentActivityNudgeState().text,
            GlicActivityNudgeState::Text::kDefault);
}

IN_PROC_BROWSER_TEST_F(GlicActivityManagerBrowserTest,
                       HibernateClearsInProgressAndPreservesUnseenCompletion) {
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, OpenGlicForActiveTab());
  ASSERT_OK(WaitForGlicClient(instance));
  ASSERT_TRUE(
      RegisterConversationInClient(instance, "conv_hibernate", "Hibernated"));
  ToggleGlicForActiveTab();
  ASSERT_OK(WaitForGlicClose(instance));

  const GlicActivityKey key{GlicActivityType::kConversationResponse,
                            "conv_hibernate"};

  // Hibernating while a response is in progress clears kInProgress back to
  // kIdle so Activity Hub is not stuck on "Working...".
  ASSERT_TRUE(UpdateConversationStatusInClient(instance, "{responding: {}}"));
  ASSERT_OK(RunUntilEqual(
      [&]() {
        auto it = activity_manager().activities().find(key);
        return it != activity_manager().activities().end() &&
               it->second.state == GlicActivityState::kInProgress;
      },
      true));

  instance->Hibernate(GlicHibernationReason::kAwakeLimit);
  ASSERT_TRUE(instance->IsHibernated());
  ASSERT_TRUE(activity_manager().activities().contains(key));
  EXPECT_EQ(activity_manager().activities().at(key).state,
            GlicActivityState::kIdle);
  EXPECT_FALSE(activity_manager().HasUnseenOrInProgressActivities());

  // Re-opening wakes the hibernated instance so a reloaded web client can
  // report live state again.
  ToggleGlicForActiveTab();
  ASSERT_OK(WaitForGlicClient(instance));
  ToggleGlicForActiveTab();
  ASSERT_OK(WaitForGlicClose(instance));

  // Hibernating after a background response has already finished preserves the
  // unseen "Response ready" state until the user opens the conversation again.
  ASSERT_TRUE(
      UpdateConversationStatusInClient(instance, "{responseReady: {}}"));
  ASSERT_OK(RunUntilEqual(
      [&]() { return activity_manager().GetNumUnseenActivities(); }, 1u));
  EXPECT_EQ(activity_manager().activities().at(key).state,
            GlicActivityState::kCompleted);

  instance->Hibernate(GlicHibernationReason::kAwakeLimit);
  ASSERT_TRUE(instance->IsHibernated());
  EXPECT_EQ(activity_manager().activities().at(key).state,
            GlicActivityState::kCompleted);
  EXPECT_EQ(activity_manager().GetNumUnseenActivities(), 1u);

  // Re-opening wakes the instance and marks the preserved completion as seen,
  // and the reloaded client's IDLE status settles it back to kIdle.
  ToggleGlicForActiveTab();
  ASSERT_OK(WaitForGlicClient(instance));
  EXPECT_EQ(activity_manager().GetNumUnseenActivities(), 0u);
  EXPECT_TRUE(activity_manager().activities().at(key).has_been_seen);

  ASSERT_TRUE(UpdateConversationStatusInClient(instance, "{idle: {}}"));
  ASSERT_OK(RunUntilEqual(
      [&]() { return activity_manager().activities().at(key).state; },
      GlicActivityState::kIdle));
}

// Gemini Enterprise profiles follow `kGeicActivityHub`, not
// `features::kGlicActivityHub`.
class GlicActivityHubGeminiEnterpriseBrowserTest
    : public GlicBrowserTest,
      public testing::WithParamInterface<bool> {
 public:
  GlicActivityHubGeminiEnterpriseBrowserTest() {
    if (IsGeminiEnterpriseActivityHubEnabled()) {
      feature_list_.InitWithFeatures({features::kGeicActivityHub},
                                     {features::kGlicActivityHub});
    } else {
      feature_list_.InitWithFeatures({features::kGlicActivityHub},
                                     {features::kGeicActivityHub});
    }
  }

  bool IsGeminiEnterpriseActivityHubEnabled() const { return GetParam(); }

 private:
  ScopedGlicProviderOverride provider_override_{
      GlicProvider::kGeminiEnterprise};
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_P(GlicActivityHubGeminiEnterpriseBrowserTest,
                       CreatesActivityManagerOnlyWithGeminiEnterpriseFlag) {
  Profile* profile = GetProfile();
  const bool enabled = IsGeminiEnterpriseActivityHubEnabled();
  EXPECT_EQ(GlicActivityManager::IsEnabled(profile), enabled);
  EXPECT_EQ(GlicActivityManager::Get(profile) != nullptr, enabled);
  // `LegacyGlicActivityManager::Get()` may only be called when the Activity
  // Hub is disabled.
  if (!enabled) {
    EXPECT_NE(LegacyGlicActivityManager::Get(profile), nullptr);
  }
}

INSTANTIATE_TEST_SUITE_P(All,
                         GlicActivityHubGeminiEnterpriseBrowserTest,
                         testing::Bool());

// Consumer Gemini profiles keep following `features::kGlicActivityHub` and
// ignore `kGeicActivityHub`.
class GlicActivityHubConsumerIgnoresGeicFlagBrowserTest
    : public GlicBrowserTest {
 public:
  GlicActivityHubConsumerIgnoresGeicFlagBrowserTest() {
    feature_list_.InitWithFeatures({features::kGeicActivityHub},
                                   {features::kGlicActivityHub});
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_F(GlicActivityHubConsumerIgnoresGeicFlagBrowserTest,
                       UsesLegacyActivityManager) {
  Profile* profile = GetProfile();
  EXPECT_FALSE(GlicActivityManager::IsEnabled(profile));
  EXPECT_EQ(GlicActivityManager::Get(profile), nullptr);
  EXPECT_NE(LegacyGlicActivityManager::Get(profile), nullptr);
}

// On Gemini Enterprise profiles, only web clients that report an explicit
// conversation status get Activity Hub rows.
class GlicActivityManagerGeicBrowserTest : public GlicBrowserTest {
 public:
  GlicActivityManagerGeicBrowserTest() {
    feature_list_.InitAndEnableFeature(features::kGeicActivityHub);
  }

 private:
  ScopedGlicProviderOverride provider_override_{
      GlicProvider::kGeminiEnterprise};
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_F(GlicActivityManagerGeicBrowserTest,
                       OnlyExplicitConversationStatusCreatesRows) {
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, OpenGlicForActiveTab());
  RegisterConversation(instance, "conv_geic");

  // A web client that only uses the legacy callbacks (e.g. Classic Gemini
  // Enterprise) gets no rows, but still keeps the hibernation guard.
  instance->OnResponseStarted();
  instance->OnConversationStatusChanged(
      mojom::ConversationStatus::NewResponding(std::monostate{}),
      Host::InstanceDelegate::ConversationStatusSource::kSynthesized);
  EXPECT_TRUE(*instance->awaiting_response());
  instance->OnResponseStopped(mojom::ResponseStopCause::kUnknown);
  instance->OnConversationStatusChanged(
      mojom::ConversationStatus::NewResponseReady(std::monostate{}),
      Host::InstanceDelegate::ConversationStatusSource::kSynthesized);
  EXPECT_TRUE(activity_manager().activities().empty());
  EXPECT_FALSE(activity_manager().HasUnseenOrInProgressActivities());

  // An explicit status creates the row.
  instance->OnConversationStatusChanged(
      mojom::ConversationStatus::NewNeedsAttention(
          mojom::ConversationNeedsAttention::New(
              mojom::ConversationAttentionReason::kConfirmation)),
      Host::InstanceDelegate::ConversationStatusSource::kExplicit);
  const GlicActivityKey key{GlicActivityType::kConversationResponse,
                            "conv_geic"};
  ASSERT_TRUE(activity_manager().activities().contains(key));
  EXPECT_EQ(activity_manager().activities().at(key).state,
            GlicActivityState::kNeedsAttention);
}
}  // namespace
}  // namespace glic
