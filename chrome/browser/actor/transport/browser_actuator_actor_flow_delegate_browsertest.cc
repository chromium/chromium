// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/actor/transport/browser_actuator_actor_flow_delegate.h"

#include <memory>
#include <optional>
#include <string>
#include <utility>

#include "base/callback_list.h"
#include "base/functional/bind.h"
#include "base/test/gmock_expected_support.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "build/build_config.h"
#include "chrome/browser/actor/actor_keyed_service.h"
#include "chrome/browser/actor/actor_task.h"
#include "chrome/browser/actor/actor_test_util.h"
#include "chrome/browser/actor/transport/actor_keyed_service_adapter.h"
#include "chrome/browser/glic/glic_pref_names.h"
#include "chrome/browser/glic/public/features.h"
#include "chrome/browser/glic/public/glic_close_options.h"
#include "chrome/browser/glic/public/glic_enabling.h"
#include "chrome/browser/glic/public/glic_invoke_options.h"
#include "chrome/browser/glic/public/glic_keyed_service.h"
#include "chrome/browser/glic/public/glic_side_panel_coordinator.h"
#include "chrome/browser/glic/service/glic_instance_coordinator_impl.h"
#include "chrome/browser/glic/service/glic_instance_impl.h"
#include "chrome/browser/glic/service/metrics/glic_invoke_metrics.h"
#include "chrome/browser/glic/test_support/glic_browser_test.h"
#include "chrome/browser/glic/test_support/glic_histogram_tester.h"
#include "chrome/browser/glic/test_support/glic_test_environment.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/tab_list/tab_list_interface.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/common/actor.mojom.h"
#include "chrome/common/chrome_features.h"
#include "chrome/common/glic_enums.mojom.h"
#include "components/actor/core/actor_surface_handle.h"
#include "components/actor/core/task_id.h"
#include "components/actor/core/task_source_info.h"
#include "components/actor/transport/proto/actuation_transport.pb.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/test/browser_test.h"
#include "testing/gtest/include/gtest/gtest.h"

#if BUILDFLAG(IS_ANDROID)
#include "base/android/android_info.h"
#else
#include "chrome/browser/glic/test_support/fake_glic_side_panel_coordinator.h"
#include "chrome/browser/ui/browser_window/public/create_browser_window.h"
#include "chrome/browser/ui/tabs/public/tab_features.h"
#include "ui/base/base_window.h"
#include "ui/base/unowned_user_data/user_data_factory.h"
#include "url/gurl.h"
#endif

namespace actor {
namespace {

class BrowserActuatorActorFlowDelegateBrowserTest
    : public glic::GlicBrowserTest {
 public:
  BrowserActuatorActorFlowDelegateBrowserTest() {
    actor_feature_list_.InitWithFeatures(
        /*enabled_features=*/{features::kGlicActor,
                              features::kGlicActorPolicyControlExemption},
        /*disabled_features=*/{});
  }
  ~BrowserActuatorActorFlowDelegateBrowserTest() override = default;

  void SetUpOnMainThread() override {
#if BUILDFLAG(IS_ANDROID)
    if (base::android::android_info::sdk_int() <
        base::android::android_info::SDK_VERSION_S) {
      GTEST_SKIP() << "Actor requires Android S+ to run";
    }
#endif
    glic::GlicBrowserTest::SetUpOnMainThread();
    invoke_finished_subscription_ =
        coordinator().AddInvokeFinishedCallback(base::BindRepeating(
            &BrowserActuatorActorFlowDelegateBrowserTest::OnGlicInvokeFinished,
            base::Unretained(this)));
    flow_delegate_ = std::make_unique<BrowserActuatorActorFlowDelegate>(
        *actor_keyed_service());
    adapter_ = std::make_unique<ActorKeyedServiceAdapter>(
        actor_keyed_service(), NoEnterprisePolicyChecker());
  }

  void TearDownOnMainThread() override {
    adapter_.reset();
    flow_delegate_.reset();
    invoke_finished_subscription_ = {};
    glic::GlicBrowserTest::TearDownOnMainThread();
  }

 protected:
  ActorKeyedService* actor_keyed_service() {
    return ActorKeyedService::Get(GetProfile());
  }

  BrowserActuatorActorFlowDelegate& flow_delegate() { return *flow_delegate_; }

  int invoke_finished_count() const { return invoke_finished_count_; }

  TaskId CreateTaskWithGeminiConversation(
      std::optional<std::string> gemini_conversation_id) {
    std::optional<TaskSourceInfo::Conversation> conversation;
    if (gemini_conversation_id.has_value()) {
      conversation = TaskSourceInfo::Conversation{
          TaskSourceInfo::Conversation::Provider::kGemini,
          std::move(*gemini_conversation_id)};
    }
    return actor_keyed_service()->CreateTask(
        TaskSourceInfo(TaskSourceInfo::Client::kBrowserActuator,
                       /*id=*/std::nullopt, std::move(conversation)),
        NoEnterprisePolicyChecker());
  }

  void OpenSidePanelForConversation(tabs::TabInterface* tab,
                                    const std::string& conversation_id) {
    base::test::TestFuture<void> opened;
    glic::GlicInvokeOptions initial_options(
        glic::Target(*tab, glic::ConversationId(conversation_id)),
        glic::mojom::InvocationSource::kTopChromeButton);
    initial_options.on_success = opened.GetCallback();
    service()->Invoke(std::move(initial_options));
    ASSERT_TRUE(opened.Wait());
    ASSERT_TRUE(glic::GlicSidePanelCoordinator::IsGlicSidePanelActive(tab));
  }

  void ExpectNoSidePanelOpened(
      TaskId task_id,
      std::optional<tabs::TabHandle> tab_handle_override = std::nullopt) {
    glic::GlicHistogramTester histogram_tester;
    tabs::TabInterface* active_tab = GetTabListInterface()->GetActiveTab();
    ASSERT_TRUE(active_tab);
    flow_delegate().OnTabAddedToTask(
        task_id, tab_handle_override.value_or(active_tab->GetHandle()));

    EXPECT_FALSE(
        glic::GlicSidePanelCoordinator::IsGlicSidePanelActive(active_tab));
    EXPECT_EQ(GetInstanceForTab(active_tab), nullptr);
    histogram_tester.ExpectBucketCount(
        "Glic.Invoke.InvocationSource",
        glic::mojom::InvocationSource::kActorTaskTabAdded, 0);
  }

  TaskId StartTransportTask(std::optional<std::string> gemini_conversation_id,
                            tabs::TabInterface* target_tab = nullptr) {
    proto::StartTaskRequest request;
    if (gemini_conversation_id.has_value()) {
      request.mutable_conversation_context()
          ->mutable_gemini()
          ->set_conversation_id(*gemini_conversation_id);
    }
    if (target_tab) {
      proto::TargetSurface* surface = request.add_target_surfaces();
      surface->set_tab_id(
          ActorSurfaceHandle::From(target_tab->GetHandle()).raw_value());
      surface->set_execution_mode(proto::TargetSurface::HEADED);
    }

    base::test::TestFuture<TaskId, proto::StartTaskResponse> future;
    adapter_->StartTask(request, future.GetCallback());
    const auto& [task_id, response] = future.Get();
    EXPECT_EQ(response.status(), proto::StartTaskResponse::STATUS_OK);
    return task_id;
  }

  bool WaitForSidePanelOpenAndInvokeFinished(tabs::TabInterface* tab,
                                             int expected_invoke_count) {
    return glic::RunUntil(
        [&]() {
          return invoke_finished_count_ >= expected_invoke_count &&
                 glic::GlicSidePanelCoordinator::IsGlicSidePanelActive(tab);
        },
        "Timed out waiting for Glic side panel to open and finish invoke.");
  }

 private:
  void OnGlicInvokeFinished() { ++invoke_finished_count_; }

  base::test::ScopedFeatureList actor_feature_list_;
  int invoke_finished_count_ = 0;
  base::CallbackListSubscription invoke_finished_subscription_;
  std::unique_ptr<BrowserActuatorActorFlowDelegate> flow_delegate_;
  std::unique_ptr<ActorKeyedServiceAdapter> adapter_;
};

IN_PROC_BROWSER_TEST_F(BrowserActuatorActorFlowDelegateBrowserTest,
                       OnTabAddedOpensSidePanelForGeminiConversation) {
  glic::GlicHistogramTester histogram_tester;
  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();
  ASSERT_TRUE(tab);
  ASSERT_FALSE(glic::GlicSidePanelCoordinator::IsGlicSidePanelActive(tab));

  TaskId task_id = CreateTaskWithGeminiConversation("gemini-conv-1");
  const int previous_invoke_count = invoke_finished_count();
  flow_delegate().OnTabAddedToTask(task_id, tab->GetHandle());
  ASSERT_TRUE(
      WaitForSidePanelOpenAndInvokeFinished(tab, previous_invoke_count + 1));

  glic::GlicInstanceImpl* tab_instance = GetInstanceForTab(tab);
  ASSERT_TRUE(tab_instance);
  EXPECT_EQ(tab_instance->conversation_id(), "gemini-conv-1");
  EXPECT_FALSE(tab_instance->HasFocus());
  histogram_tester.ExpectUniqueSample("Glic.InvokeResult2.ActorTaskTabAdded",
                                      glic::GlicInvokeResult::kSuccess, 1);

  glic::GlicSidePanelCoordinator* side_panel_coordinator =
      glic::GlicSidePanelCoordinator::GetForTab(tab);
  ASSERT_TRUE(side_panel_coordinator);
  if (side_panel_coordinator->SupportsPeek()) {
    EXPECT_EQ(side_panel_coordinator->state(),
              glic::GlicSidePanelCoordinator::State::kPeek);
  } else {
    EXPECT_EQ(side_panel_coordinator->state(),
              glic::GlicSidePanelCoordinator::State::kShown);
    histogram_tester.ExpectUniqueSample(
        "Glic.Instance.InitialInvocationSource",
        glic::mojom::InvocationSource::kActorTaskTabAdded, 1);
  }
}

IN_PROC_BROWSER_TEST_F(BrowserActuatorActorFlowDelegateBrowserTest,
                       AlreadyOpenSidePanelHandling) {
  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();
  ASSERT_TRUE(tab);
  OpenSidePanelForConversation(tab, "gemini-conv-a");

  TaskId same_conv_task = CreateTaskWithGeminiConversation("gemini-conv-a");
  glic::GlicHistogramTester same_conv_histograms;
  flow_delegate().OnTabAddedToTask(same_conv_task, tab->GetHandle());
  EXPECT_TRUE(glic::GlicSidePanelCoordinator::IsGlicSidePanelActive(tab));
  same_conv_histograms.ExpectBucketCount(
      "Glic.Invoke.InvocationSource",
      glic::mojom::InvocationSource::kActorTaskTabAdded, 0);

  TaskId other_conv_task = CreateTaskWithGeminiConversation("gemini-conv-b");
  glic::GlicHistogramTester switch_conv_histograms;
  const int before_switch = invoke_finished_count();
  flow_delegate().OnTabAddedToTask(other_conv_task, tab->GetHandle());
  ASSERT_TRUE(WaitForSidePanelOpenAndInvokeFinished(tab, before_switch + 1));
  ASSERT_TRUE(GetInstanceForTab(tab));
  EXPECT_EQ(GetInstanceForTab(tab)->conversation_id(), "gemini-conv-b");
  switch_conv_histograms.ExpectUniqueSample(
      "Glic.InvokeResult2.ActorTaskTabAdded", glic::GlicInvokeResult::kSuccess,
      1);

  glic::GlicSidePanelCoordinator::GetForTab(tab)->Close(
      {.suppress_animations = true});
  ASSERT_OK(glic::WaitForSidePanelState(
      tab, glic::GlicSidePanelCoordinator::State::kClosed));

  const int before_reopen = invoke_finished_count();
  flow_delegate().OnTabAddedToTask(other_conv_task, tab->GetHandle());
  ASSERT_TRUE(WaitForSidePanelOpenAndInvokeFinished(tab, before_reopen + 1));
  ASSERT_TRUE(GetInstanceForTab(tab));
  EXPECT_EQ(GetInstanceForTab(tab)->conversation_id(), "gemini-conv-b");
}

IN_PROC_BROWSER_TEST_F(BrowserActuatorActorFlowDelegateBrowserTest,
                       SkipsInvalidInputsCompletedTaskAndUnconsentedProfile) {
  ExpectNoSidePanelOpened(CreateTaskWithGeminiConversation(std::nullopt));
  ExpectNoSidePanelOpened(TaskId(99999));

  TaskId stopped_task = CreateTaskWithGeminiConversation("gemini-conv-stopped");
  actor_keyed_service()->StopTask(stopped_task,
                                  ActorTask::StoppedReason::kTaskComplete);
  ExpectNoSidePanelOpened(stopped_task);

  ExpectNoSidePanelOpened(
      CreateTaskWithGeminiConversation("gemini-conv-null-tab"),
      tabs::TabHandle());

  glic::GlicTestEnvironment::GetService(GetProfile())
      ->SetFRECompletion(glic::prefs::FreStatus::kNotStarted);
  ASSERT_FALSE(glic::GlicEnabling::IsEnabledAndConsentForProfile(GetProfile()));
  ExpectNoSidePanelOpened(
      CreateTaskWithGeminiConversation("gemini-conv-unconsented"));
}

IN_PROC_BROWSER_TEST_F(BrowserActuatorActorFlowDelegateBrowserTest,
                       OnTabAddedForBackgroundTabKeepsTabBackgrounded) {
  tabs::TabInterface* background_tab = GetTabListInterface()->GetActiveTab();
  ASSERT_TRUE(background_tab);
  tabs::TabInterface* foreground_tab = CreateAndActivateTab(GetSimpleTestUrl());
  ASSERT_TRUE(foreground_tab);
  ASSERT_FALSE(background_tab->IsActivated());
  ASSERT_EQ(GetTabListInterface()->GetActiveTab(), foreground_tab);

  TaskId task_id = CreateTaskWithGeminiConversation("gemini-conv-background");
  const int previous_invoke_count = invoke_finished_count();
  flow_delegate().OnTabAddedToTask(task_id, background_tab->GetHandle());
  ASSERT_TRUE(glic::RunUntil(
      [&]() { return invoke_finished_count() >= previous_invoke_count + 1; },
      "Timed out waiting for Glic invoke to finish."));
  ASSERT_OK(glic::WaitForSidePanelState(
      background_tab, glic::GlicSidePanelCoordinator::State::kBackgrounded));

  EXPECT_FALSE(background_tab->IsActivated());
  EXPECT_EQ(GetTabListInterface()->GetActiveTab(), foreground_tab);
  glic::GlicInstanceImpl* tab_instance = GetInstanceForTab(background_tab);
  ASSERT_TRUE(tab_instance);
  EXPECT_EQ(tab_instance->conversation_id(), "gemini-conv-background");
}

#if !BUILDFLAG(IS_ANDROID)
IN_PROC_BROWSER_TEST_F(
    BrowserActuatorActorFlowDelegateBrowserTest,
    OnTabAddedOpensPeekedSidePanelWhenCoordinatorSupportsPeek) {
  glic::GlicHistogramTester histogram_tester;
  ::ui::UserDataFactory::ScopedOverride coordinator_override =
      tabs::TabFeatures::GetUserDataFactoryForTesting().AddOverrideForTesting(
          base::BindRepeating([](tabs::TabInterface& tab) {
            return std::make_unique<glic::FakeGlicSidePanelCoordinator>(
                &tab, /*showing=*/false, /*supports_peek=*/true);
          }));

  tabs::TabInterface* tab = CreateAndActivateTab(GetSimpleTestUrl());
  glic::GlicSidePanelCoordinator* side_panel_coordinator =
      glic::GlicSidePanelCoordinator::GetForTab(tab);
  ASSERT_TRUE(side_panel_coordinator);
  ASSERT_TRUE(side_panel_coordinator->SupportsPeek());

  TaskId task_id = CreateTaskWithGeminiConversation("gemini-conv-peek");
  const int previous_invoke_count = invoke_finished_count();
  flow_delegate().OnTabAddedToTask(task_id, tab->GetHandle());
  ASSERT_TRUE(
      WaitForSidePanelOpenAndInvokeFinished(tab, previous_invoke_count + 1));

  EXPECT_EQ(side_panel_coordinator->state(),
            glic::GlicSidePanelCoordinator::State::kPeek);
  EXPECT_TRUE(glic::GlicSidePanelCoordinator::IsGlicSidePanelActive(tab));
  ASSERT_TRUE(GetInstanceForTab(tab));
  EXPECT_EQ(GetInstanceForTab(tab)->conversation_id(), "gemini-conv-peek");
  histogram_tester.ExpectUniqueSample("Glic.InvokeResult2.ActorTaskTabAdded",
                                      glic::GlicInvokeResult::kSuccess, 1);

  flow_delegate().OnTabAddedToTask(task_id, tab->GetHandle());
  EXPECT_EQ(side_panel_coordinator->state(),
            glic::GlicSidePanelCoordinator::State::kPeek);
  histogram_tester.ExpectBucketCount(
      "Glic.Invoke.InvocationSource",
      glic::mojom::InvocationSource::kActorTaskTabAdded, 1);
}

IN_PROC_BROWSER_TEST_F(BrowserActuatorActorFlowDelegateBrowserTest,
                       PreservesActiveFloatingPanel) {
  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();
  ASSERT_TRUE(tab);
  OpenSidePanelForConversation(tab, "gemini-conv-floaty");
  glic::GlicInstanceImpl* instance = GetInstanceForTab(tab);
  ASSERT_TRUE(instance);
  instance->Detach(*tab);
  ASSERT_TRUE(glic::RunUntil([instance]() { return instance->IsDetached(); },
                             "Timed out waiting for Glic to detach."));

  TaskId task_id = CreateTaskWithGeminiConversation("gemini-conv-floaty");
  glic::GlicHistogramTester already_bound_histograms;
  flow_delegate().OnTabAddedToTask(task_id, tab->GetHandle());
  already_bound_histograms.ExpectBucketCount(
      "Glic.Invoke.InvocationSource",
      glic::mojom::InvocationSource::kActorTaskTabAdded, 0);
  EXPECT_TRUE(instance->IsDetached());
  EXPECT_FALSE(glic::GlicSidePanelCoordinator::IsGlicSidePanelActive(tab));

  tabs::TabInterface* second_tab = CreateAndActivateTab(GetSimpleTestUrl());
  ASSERT_TRUE(second_tab);
  ASSERT_EQ(GetInstanceForTab(second_tab), nullptr);
  const int previous_invoke_count = invoke_finished_count();
  flow_delegate().OnTabAddedToTask(task_id, second_tab->GetHandle());
  ASSERT_TRUE(glic::RunUntil(
      [&]() { return invoke_finished_count() >= previous_invoke_count + 1; },
      "Timed out waiting for Glic invoke to finish."));

  EXPECT_TRUE(instance->IsDetached());
  EXPECT_FALSE(
      glic::GlicSidePanelCoordinator::IsGlicSidePanelActive(second_tab));
  EXPECT_EQ(GetInstanceForTab(second_tab), instance);
}

IN_PROC_BROWSER_TEST_F(BrowserActuatorActorFlowDelegateBrowserTest,
                       SkipsNonNormalBrowserWindow) {
  BrowserWindowInterface* popup_browser = CreateBrowserWindow(
      BrowserWindowCreateParams(BrowserWindowInterface::Type::TYPE_POPUP,
                                GetProfile(), /*from_user_gesture=*/true));
  ASSERT_TRUE(popup_browser);
  popup_browser->GetWindow()->Show();
  tabs::TabInterface* popup_tab =
      TabListInterface::From(popup_browser)
          ->OpenTab(GURL("about:blank"), -1, /*foreground=*/true);
  ASSERT_TRUE(popup_tab);

  glic::GlicHistogramTester histogram_tester;
  TaskId task_id = CreateTaskWithGeminiConversation("gemini-conv-popup");
  flow_delegate().OnTabAddedToTask(task_id, popup_tab->GetHandle());

  EXPECT_EQ(GetInstanceForTab(popup_tab), nullptr);
  histogram_tester.ExpectBucketCount(
      "Glic.Invoke.InvocationSource",
      glic::mojom::InvocationSource::kActorTaskTabAdded, 0);

  CloseBrowserSynchronously(popup_browser);
}
#endif  // !BUILDFLAG(IS_ANDROID)

IN_PROC_BROWSER_TEST_F(BrowserActuatorActorFlowDelegateBrowserTest,
                       StartTaskWithTabOpensSidePanelForGeminiConversation) {
  glic::GlicHistogramTester histogram_tester;
  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();
  ASSERT_TRUE(tab);
  ASSERT_FALSE(glic::GlicSidePanelCoordinator::IsGlicSidePanelActive(tab));

  const int previous_invoke_count = invoke_finished_count();
  TaskId task_id = StartTransportTask("gemini-conv-start-task", tab);
  ASSERT_FALSE(task_id.is_null());
  ASSERT_TRUE(
      WaitForSidePanelOpenAndInvokeFinished(tab, previous_invoke_count + 1));

  glic::GlicInstanceImpl* tab_instance = GetInstanceForTab(tab);
  ASSERT_TRUE(tab_instance);
  EXPECT_EQ(tab_instance->conversation_id(), "gemini-conv-start-task");
  histogram_tester.ExpectUniqueSample("Glic.InvokeResult2.ActorTaskTabAdded",
                                      glic::GlicInvokeResult::kSuccess, 1);
}

IN_PROC_BROWSER_TEST_F(
    BrowserActuatorActorFlowDelegateBrowserTest,
    PromoteHeadlessSurfaceOpensSidePanelForGeminiConversation) {
  glic::GlicHistogramTester histogram_tester;
  ScopedHeadlessActorSurface headless =
      actor_keyed_service()->CreateHeadlessActorSurface();
  const ActorSurfaceHandle handle = headless.actor_surface_handle();

  TaskId task_id = StartTransportTask("gemini-conv-promote");
  ASSERT_FALSE(task_id.is_null());
  ActorTask* task = actor_keyed_service()->GetTask(task_id);
  ASSERT_TRUE(task);

  base::test::TestFuture<mojom::ActionResultPtr> added;
  task->AddActorSurface(handle, /*stop_task_on_detach=*/true,
                        added.GetCallback());
  ExpectOkResult(added);

  histogram_tester.ExpectBucketCount(
      "Glic.Invoke.InvocationSource",
      glic::mojom::InvocationSource::kActorTaskTabAdded, 0);

  const int previous_invoke_count = invoke_finished_count();
  tabs::TabInterface* promoted_tab =
      actor_keyed_service()->PromoteHeadlessActorSurface(headless,
                                                         *GetBrowser());
  ASSERT_TRUE(promoted_tab);
  ASSERT_TRUE(WaitForSidePanelOpenAndInvokeFinished(promoted_tab,
                                                    previous_invoke_count + 1));

  glic::GlicInstanceImpl* tab_instance = GetInstanceForTab(promoted_tab);
  ASSERT_TRUE(tab_instance);
  EXPECT_EQ(tab_instance->conversation_id(), "gemini-conv-promote");
  histogram_tester.ExpectUniqueSample("Glic.InvokeResult2.ActorTaskTabAdded",
                                      glic::GlicInvokeResult::kSuccess, 1);
}

}  // namespace
}  // namespace actor
