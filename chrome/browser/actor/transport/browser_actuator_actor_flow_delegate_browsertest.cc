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
#include "base/android/device_info.h"
#include "chrome/browser/actor/tools/tools_test_util.h"
#include "components/sessions/core/session_id.h"
#else
#include "base/memory/raw_ptr.h"
#include "base/test/run_until.h"
#include "chrome/browser/glic/test_support/fake_glic_side_panel_coordinator.h"
#include "chrome/browser/ui/browser_window/public/browser_window_features.h"
#include "chrome/browser/ui/browser_window/public/create_browser_window.h"
#include "chrome/browser/ui/side_panel/side_panel_entry.h"
#include "chrome/browser/ui/side_panel/side_panel_entry_id.h"
#include "chrome/browser/ui/side_panel/side_panel_entry_key.h"
#include "chrome/browser/ui/side_panel/side_panel_ui.h"
#include "chrome/browser/ui/tabs/public/tab_features.h"
#include "chrome/browser/ui/tabs/tab_enums.h"
#include "chrome/browser/ui/tabs/tab_model.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/side_panel/actor_task/actor_task_side_panel_coordinator.h"
#include "chrome/browser/ui/views/side_panel/side_panel.h"
#include "content/public/test/browser_test_utils.h"
#include "ui/base/base_window.h"
#include "ui/base/unowned_user_data/user_data_factory.h"
#include "ui/views/controls/webview/webview.h"
#include "ui/views/focus/focus_manager.h"
#include "url/gurl.h"
#endif

namespace actor {
namespace {

class BrowserActuatorActorFlowDelegateBrowserTest
    : public glic::GlicBrowserTest {
 public:
  explicit BrowserActuatorActorFlowDelegateBrowserTest(
      bool enable_actor_task_ui = false) {
    if (enable_actor_task_ui) {
      actor_feature_list_.InitWithFeatures(
          /*enabled_features=*/{features::kGlicActor,
                                features::kGlicActorPolicyControlExemption,
                                features::kActorTaskUi},
          /*disabled_features=*/{});
    } else {
      actor_feature_list_.InitWithFeatures(
          /*enabled_features=*/{features::kGlicActor,
                                features::kGlicActorPolicyControlExemption},
          /*disabled_features=*/{features::kActorTaskUi});
    }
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
        actor_keyed_service(), NoEnterprisePolicyChecker(),
        "test-transport-session", ActuationFlowLogger::FlowSink());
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
                       std::move(conversation)),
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
                       OnTaskTakenOverOpensGlicWhenActorTaskUiDisabled) {
  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();
  ASSERT_TRUE(tab);
  ASSERT_FALSE(glic::GlicSidePanelCoordinator::IsGlicSidePanelActive(tab));

  TaskId task_id = CreateTaskWithGeminiConversation("gemini-conv-takeover-off");
  flow_delegate().OnTaskTakenOver(task_id, tab->GetHandle());
  ASSERT_TRUE(glic::RunUntil(
      [&]() {
        return glic::GlicSidePanelCoordinator::IsGlicSidePanelActive(tab);
      },
      "Timed out waiting for Glic side panel to open on takeover."));
}

IN_PROC_BROWSER_TEST_F(
    BrowserActuatorActorFlowDelegateBrowserTest,
    OnTaskTakenOverSkipsInvalidCompletedNonGeminiAndUnconsentedTasks) {
  tabs::TabInterface* active_tab = GetTabListInterface()->GetActiveTab();
  ASSERT_TRUE(active_tab);

  auto expect_no_takeover_ui =
      [&](TaskId task_id,
          std::optional<tabs::TabHandle> tab_handle_override = std::nullopt) {
        flow_delegate().OnTaskTakenOver(
            task_id, tab_handle_override.value_or(active_tab->GetHandle()));
        EXPECT_FALSE(
            glic::GlicSidePanelCoordinator::IsGlicSidePanelActive(active_tab));
        EXPECT_EQ(GetInstanceForTab(active_tab), nullptr);
      };

  expect_no_takeover_ui(CreateTaskWithGeminiConversation(std::nullopt));
  expect_no_takeover_ui(TaskId(99999));

  TaskId stopped_task =
      CreateTaskWithGeminiConversation("gemini-conv-takeover-stopped");
  actor_keyed_service()->StopTask(stopped_task,
                                  ActorTask::StoppedReason::kTaskComplete);
  expect_no_takeover_ui(stopped_task);

  expect_no_takeover_ui(
      CreateTaskWithGeminiConversation("gemini-conv-takeover-null-tab"),
      tabs::TabHandle());

  glic::GlicTestEnvironment::GetService(GetProfile())
      ->SetFRECompletion(glic::prefs::FreStatus::kNotStarted);
  ASSERT_FALSE(glic::GlicEnabling::IsEnabledAndConsentForProfile(GetProfile()));
  expect_no_takeover_ui(
      CreateTaskWithGeminiConversation("gemini-conv-takeover-unconsented"));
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

std::pair<BrowserWindowInterface*, tabs::TabInterface*> OpenWindowWithTab(
    Profile* profile,
    BrowserWindowInterface::Type type) {
  BrowserWindowInterface* browser_window =
      InProcessBrowserTest::CreateBrowserWindowForTesting(
          BrowserWindowCreateParams(type, profile, /*from_user_gesture=*/true));
  if (!browser_window) {
    return {nullptr, nullptr};
  }
  browser_window->GetWindow()->Show();
  tabs::TabInterface* tab =
      TabListInterface::From(browser_window)
          ->OpenTab(GURL("about:blank"), -1, /*foreground=*/true);
  return {browser_window, tab};
}

IN_PROC_BROWSER_TEST_F(BrowserActuatorActorFlowDelegateBrowserTest,
                       SkipsNonNormalBrowserWindow) {
  auto [popup_browser, popup_tab] =
      OpenWindowWithTab(GetProfile(), BrowserWindowInterface::Type::TYPE_POPUP);
  ASSERT_TRUE(popup_browser);
  ASSERT_TRUE(popup_tab);

  glic::GlicHistogramTester histogram_tester;
  TaskId task_id = CreateTaskWithGeminiConversation("gemini-conv-popup");
  flow_delegate().OnTabAddedToTask(task_id, popup_tab->GetHandle());
  flow_delegate().OnTaskTakenOver(task_id, popup_tab->GetHandle());

  EXPECT_EQ(GetInstanceForTab(popup_tab), nullptr);
  histogram_tester.ExpectBucketCount(
      "Glic.Invoke.InvocationSource",
      glic::mojom::InvocationSource::kActorTaskTabAdded, 0);

  CloseBrowserSynchronously(popup_browser);
}

class BrowserActuatorActorFlowDelegateWindowlessTabBrowserTest
    : public BrowserActuatorActorFlowDelegateBrowserTest {
 public:
  explicit BrowserActuatorActorFlowDelegateWindowlessTabBrowserTest(
      bool enable_actor_task_ui = false)
      : BrowserActuatorActorFlowDelegateBrowserTest(enable_actor_task_ui) {}

  void SetUpOnMainThread() override {
    BrowserActuatorActorFlowDelegateBrowserTest::SetUpOnMainThread();
    tabs::TabInterface* tab = GetTabListInterface()->OpenTab(
        GURL("about:blank"), -1, /*foreground=*/false);
    ASSERT_TRUE(tab);
    ASSERT_TRUE(content::WaitForLoadStop(tab->GetContents()));
    browser_ = tab->GetBrowserWindowInterface();
    ASSERT_TRUE(browser_);
    tab_index_ = browser_->GetTabStripModel()->GetIndexOfTab(tab);
    ASSERT_GE(tab_index_, 0);
    windowless_tab_ =
        browser_->GetTabStripModel()->DetachTabAtForInsertion(tab_index_);
    ASSERT_TRUE(windowless_tab_);
  }

  void TearDownOnMainThread() override {
    if (windowless_tab_) {
      browser_->GetTabStripModel()->InsertDetachedTabAt(
          tab_index_, std::move(windowless_tab_), AddTabTypes::ADD_NONE);
    }
    browser_ = nullptr;
    BrowserActuatorActorFlowDelegateBrowserTest::TearDownOnMainThread();
  }

 protected:
  tabs::TabInterface* windowless_tab() { return windowless_tab_.get(); }

 private:
  raw_ptr<BrowserWindowInterface> browser_ = nullptr;
  int tab_index_ = -1;
  std::unique_ptr<tabs::TabModel> windowless_tab_;
};

IN_PROC_BROWSER_TEST_F(BrowserActuatorActorFlowDelegateWindowlessTabBrowserTest,
                       OnTabAddedBindsWindowlessTabToGeminiConversation) {
  TaskId task_id = CreateTaskWithGeminiConversation("gemini-conv-windowless");
  const int previous_invoke_count = invoke_finished_count();
  flow_delegate().OnTabAddedToTask(task_id, windowless_tab()->GetHandle());
  ASSERT_TRUE(glic::RunUntil(
      [&]() { return invoke_finished_count() >= previous_invoke_count + 1; },
      "Timed out waiting for Glic invoke to finish."));

  glic::GlicInstanceImpl* instance = GetInstanceForTab(windowless_tab());
  ASSERT_TRUE(instance);
  EXPECT_EQ(instance->conversation_id(), "gemini-conv-windowless");
}

IN_PROC_BROWSER_TEST_F(BrowserActuatorActorFlowDelegateWindowlessTabBrowserTest,
                       OnTabAddedSkipsWindowlessTabAlreadyBound) {
  TaskId task_id =
      CreateTaskWithGeminiConversation("gemini-conv-windowless-bound");
  const int previous_invoke_count = invoke_finished_count();
  flow_delegate().OnTabAddedToTask(task_id, windowless_tab()->GetHandle());
  ASSERT_TRUE(glic::RunUntil(
      [&]() { return invoke_finished_count() >= previous_invoke_count + 1; },
      "Timed out waiting for Glic invoke to finish."));

  glic::GlicHistogramTester histogram_tester;
  flow_delegate().OnTabAddedToTask(task_id, windowless_tab()->GetHandle());

  histogram_tester.ExpectBucketCount(
      "Glic.Invoke.InvocationSource",
      glic::mojom::InvocationSource::kActorTaskTabAdded, 0);
}

IN_PROC_BROWSER_TEST_F(BrowserActuatorActorFlowDelegateWindowlessTabBrowserTest,
                       OnTaskTakenOverSkipsWindowlessTab) {
  TaskId task_id =
      CreateTaskWithGeminiConversation("gemini-conv-windowless-takeover");
  flow_delegate().OnTaskTakenOver(task_id, windowless_tab()->GetHandle());

  EXPECT_EQ(GetInstanceForTab(windowless_tab()), nullptr);
}

class BrowserActuatorActorFlowDelegateWindowlessTabActorTaskUiBrowserTest
    : public BrowserActuatorActorFlowDelegateWindowlessTabBrowserTest {
 public:
  BrowserActuatorActorFlowDelegateWindowlessTabActorTaskUiBrowserTest()
      : BrowserActuatorActorFlowDelegateWindowlessTabBrowserTest(
            /*enable_actor_task_ui=*/true) {}
};

IN_PROC_BROWSER_TEST_F(
    BrowserActuatorActorFlowDelegateWindowlessTabActorTaskUiBrowserTest,
    OnTabAddedSkipsWindowlessTabWithoutInvokingGlic) {
  glic::GlicHistogramTester histogram_tester;
  TaskId task_id =
      CreateTaskWithGeminiConversation("gemini-conv-windowless-task-ui");
  flow_delegate().OnTabAddedToTask(task_id, windowless_tab()->GetHandle());
  flow_delegate().OnTaskTakenOver(task_id, windowless_tab()->GetHandle());

  EXPECT_EQ(GetInstanceForTab(windowless_tab()), nullptr);
  histogram_tester.ExpectBucketCount(
      "Glic.Invoke.InvocationSource",
      glic::mojom::InvocationSource::kActorTaskTabAdded, 0);
}

bool IsActorTaskSidePanelShowing(BrowserWindowInterface* browser) {
  SidePanelUI* side_panel_ui = SidePanelUI::From(browser);
  return side_panel_ui && side_panel_ui->IsSidePanelEntryShowing(
                              SidePanelEntryKey(SidePanelEntryId::kActorTask));
}

class BrowserActuatorActorFlowDelegateActorTaskUiBrowserTest
    : public BrowserActuatorActorFlowDelegateBrowserTest {
 public:
  BrowserActuatorActorFlowDelegateActorTaskUiBrowserTest()
      : BrowserActuatorActorFlowDelegateBrowserTest(
            /*enable_actor_task_ui=*/true) {}
  ~BrowserActuatorActorFlowDelegateActorTaskUiBrowserTest() override = default;
};

IN_PROC_BROWSER_TEST_F(BrowserActuatorActorFlowDelegateActorTaskUiBrowserTest,
                       SkipsInvalidCompletedAndNonNormalWindow) {
  glic::GlicHistogramTester histogram_tester;
  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();
  ASSERT_TRUE(tab);
  BrowserWindowInterface* browser = tab->GetBrowserWindowInterface();
  ASSERT_TRUE(browser);
  SidePanelUI* side_panel_ui = SidePanelUI::From(browser);
  ASSERT_TRUE(side_panel_ui);

  auto expect_not_opened = [&]() {
    EXPECT_FALSE(IsActorTaskSidePanelShowing(browser));
    EXPECT_EQ(side_panel_ui->GetLoadingEntryForTesting(), nullptr);
  };

  flow_delegate().OnTabAddedToTask(TaskId(99999), tab->GetHandle());
  expect_not_opened();

  TaskId stopped_task = CreateTaskWithGeminiConversation("gemini-conv-stopped");
  actor_keyed_service()->StopTask(stopped_task,
                                  ActorTask::StoppedReason::kTaskComplete);
  flow_delegate().OnTabAddedToTask(stopped_task, tab->GetHandle());
  expect_not_opened();

  TaskId gemini_task = CreateTaskWithGeminiConversation("gemini-conv-task-ui");
  flow_delegate().OnTabAddedToTask(gemini_task, tabs::TabHandle());
  expect_not_opened();

  auto [popup_browser, popup_tab] =
      OpenWindowWithTab(GetProfile(), BrowserWindowInterface::Type::TYPE_POPUP);
  ASSERT_TRUE(popup_browser);
  ASSERT_TRUE(popup_tab);
  flow_delegate().OnTabAddedToTask(gemini_task, popup_tab->GetHandle());
  expect_not_opened();
  EXPECT_EQ(GetInstanceForTab(popup_tab), nullptr);
  CloseBrowserSynchronously(popup_browser);

  EXPECT_EQ(GetInstanceForTab(tab), nullptr);
  histogram_tester.ExpectBucketCount(
      "Glic.Invoke.InvocationSource",
      glic::mojom::InvocationSource::kActorTaskTabAdded, 0);
}

IN_PROC_BROWSER_TEST_F(
    BrowserActuatorActorFlowDelegateActorTaskUiBrowserTest,
    OpensActorTaskSidePanelForGeminiTaskWithoutInvokingGlic) {
  glic::GlicHistogramTester histogram_tester;
  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();
  ASSERT_TRUE(tab);
  BrowserWindowInterface* browser = tab->GetBrowserWindowInterface();
  ASSERT_TRUE(browser);
  SidePanelUI* side_panel_ui = SidePanelUI::From(browser);
  ASSERT_TRUE(side_panel_ui);
  // Restore normal load gating so `PopulateSidePanel()` runs after `ShowUI()`
  // makes the side panel WebView visible and focusable, matching production.
  side_panel_ui->SetNoDelaysForTesting(false);

  BrowserView* browser_view = BrowserView::GetBrowserViewForBrowser(browser);
  ASSERT_TRUE(browser_view);
  browser_view->GetActiveContentsWebView()->RequestFocus();
  views::FocusManager* focus_manager = browser_view->GetFocusManager();
  ASSERT_TRUE(focus_manager);
  ASSERT_EQ(focus_manager->GetStoredFocusView(),
            browser_view->GetActiveContentsWebView());

  TaskId gemini_task = CreateTaskWithGeminiConversation("gemini-conv-task-ui");
  flow_delegate().OnTabAddedToTask(gemini_task, tab->GetHandle());
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return IsActorTaskSidePanelShowing(browser); }));
  EXPECT_EQ(focus_manager->GetStoredFocusView(),
            browser_view->GetActiveContentsWebView());
  EXPECT_FALSE(browser_view->side_panel()->Contains(
      focus_manager->GetStoredFocusView()));
  EXPECT_FALSE(glic::GlicSidePanelCoordinator::IsGlicSidePanelActive(tab));
  EXPECT_EQ(GetInstanceForTab(tab), nullptr);

  // Re-calling while already showing is a no-op and does not start a new load.
  flow_delegate().OnTabAddedToTask(gemini_task, tab->GetHandle());
  EXPECT_TRUE(IsActorTaskSidePanelShowing(browser));
  EXPECT_EQ(side_panel_ui->GetLoadingEntryForTesting(), nullptr);
  histogram_tester.ExpectBucketCount(
      "Glic.Invoke.InvocationSource",
      glic::mojom::InvocationSource::kActorTaskTabAdded, 0);
}

IN_PROC_BROWSER_TEST_F(BrowserActuatorActorFlowDelegateActorTaskUiBrowserTest,
                       OpensActorTaskSidePanelForNonGeminiUnconsentedTask) {
  glic::GlicHistogramTester histogram_tester;
  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();
  ASSERT_TRUE(tab);
  BrowserWindowInterface* browser = tab->GetBrowserWindowInterface();
  ASSERT_TRUE(browser);

  glic::GlicTestEnvironment::GetService(GetProfile())
      ->SetFRECompletion(glic::prefs::FreStatus::kNotStarted);
  ASSERT_FALSE(glic::GlicEnabling::IsEnabledAndConsentForProfile(GetProfile()));

  TaskId non_gemini_task = CreateTaskWithGeminiConversation(std::nullopt);
  flow_delegate().OnTabAddedToTask(non_gemini_task, tab->GetHandle());
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return IsActorTaskSidePanelShowing(browser); }));
  EXPECT_EQ(GetInstanceForTab(tab), nullptr);
  histogram_tester.ExpectBucketCount(
      "Glic.Invoke.InvocationSource",
      glic::mojom::InvocationSource::kActorTaskTabAdded, 0);
}

IN_PROC_BROWSER_TEST_F(BrowserActuatorActorFlowDelegateActorTaskUiBrowserTest,
                       SkipsWithoutInvokingGlicWhenCoordinatorIsNull) {
  ::ui::UserDataFactory::ScopedOverride coordinator_override =
      BrowserWindowFeatures::GetUserDataFactoryForTesting()
          .AddOverrideForTesting(base::BindRepeating(
              [](BrowserWindowInterface&)
                  -> std::unique_ptr<ActorTaskSidePanelCoordinator> {
                return nullptr;
              }));
  auto [normal_browser, tab] = OpenWindowWithTab(
      GetProfile(), BrowserWindowInterface::Type::TYPE_NORMAL);
  ASSERT_TRUE(normal_browser);
  ASSERT_TRUE(tab);
  ASSERT_EQ(ActorTaskSidePanelCoordinator::From(normal_browser), nullptr);

  glic::GlicHistogramTester histogram_tester;
  TaskId gemini_task =
      CreateTaskWithGeminiConversation("gemini-conv-null-coordinator");
  flow_delegate().OnTabAddedToTask(gemini_task, tab->GetHandle());
  flow_delegate().OnTaskTakenOver(gemini_task, tab->GetHandle());

  SidePanelUI* side_panel_ui = SidePanelUI::From(normal_browser);
  ASSERT_TRUE(side_panel_ui);
  EXPECT_EQ(side_panel_ui->GetLoadingEntryForTesting(), nullptr);
  EXPECT_FALSE(glic::GlicSidePanelCoordinator::IsGlicSidePanelActive(tab));
  EXPECT_EQ(GetInstanceForTab(tab), nullptr);
  histogram_tester.ExpectBucketCount(
      "Glic.Invoke.InvocationSource",
      glic::mojom::InvocationSource::kActorTaskTabAdded, 0);
  histogram_tester.ExpectBucketCount(
      "Glic.Invoke.InvocationSource",
      glic::mojom::InvocationSource::kHandoffButton, 0);

  CloseBrowserSynchronously(normal_browser);
}

IN_PROC_BROWSER_TEST_F(BrowserActuatorActorFlowDelegateActorTaskUiBrowserTest,
                       BackgroundTabArmsAndOpensWithoutFocusWhenActivated) {
  glic::GlicHistogramTester histogram_tester;
  tabs::TabInterface* active_tab = GetTabListInterface()->GetActiveTab();
  ASSERT_TRUE(active_tab);
  tabs::TabInterface* background_tab =
      GetTabListInterface()->OpenTab(GURL("about:blank"), -1,
                                     /*foreground=*/false);
  ASSERT_TRUE(background_tab);
  ASSERT_FALSE(background_tab->IsActivated());

  BrowserWindowInterface* browser = background_tab->GetBrowserWindowInterface();
  ASSERT_TRUE(browser);
  SidePanelUI* side_panel_ui = SidePanelUI::From(browser);
  ASSERT_TRUE(side_panel_ui);
  // Restore normal load gating so `PopulateSidePanel()` runs after `ShowUI()`
  // makes the side panel WebView visible and focusable, matching production.
  side_panel_ui->SetNoDelaysForTesting(false);

  BrowserView* browser_view = BrowserView::GetBrowserViewForBrowser(browser);
  ASSERT_TRUE(browser_view);
  views::FocusManager* focus_manager = browser_view->GetFocusManager();
  ASSERT_TRUE(focus_manager);

  TaskId gemini_task =
      CreateTaskWithGeminiConversation("gemini-conv-background-tab");
  flow_delegate().OnTabAddedToTask(gemini_task, background_tab->GetHandle());

  // Does not pop open over the unrelated active tab while backgrounded.
  EXPECT_FALSE(IsActorTaskSidePanelShowing(browser));
  EXPECT_EQ(side_panel_ui->GetLoadingEntryForTesting(), nullptr);
  EXPECT_EQ(GetInstanceForTab(background_tab), nullptr);
  EXPECT_EQ(GetInstanceForTab(active_tab), nullptr);

  // Activating the armed background tab opens the actor task side panel without
  // stealing focus from the tab.
  TabListInterface::From(browser)->ActivateTab(background_tab->GetHandle());
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return IsActorTaskSidePanelShowing(browser); }));
  EXPECT_FALSE(browser_view->side_panel()->Contains(
      focus_manager->GetStoredFocusView()));
  EXPECT_FALSE(
      glic::GlicSidePanelCoordinator::IsGlicSidePanelActive(background_tab));
  EXPECT_EQ(GetInstanceForTab(background_tab), nullptr);

  // Arming is one-shot: closing the panel and re-activating the tab does not
  // automatically reopen it.
  side_panel_ui->Close();
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return !side_panel_ui->IsSidePanelShowing(); }));
  TabListInterface::From(browser)->ActivateTab(active_tab->GetHandle());
  TabListInterface::From(browser)->ActivateTab(background_tab->GetHandle());
  EXPECT_FALSE(IsActorTaskSidePanelShowing(browser));
  EXPECT_EQ(side_panel_ui->GetLoadingEntryForTesting(), nullptr);
  histogram_tester.ExpectBucketCount(
      "Glic.Invoke.InvocationSource",
      glic::mojom::InvocationSource::kActorTaskTabAdded, 0);
}

IN_PROC_BROWSER_TEST_F(
    BrowserActuatorActorFlowDelegateActorTaskUiBrowserTest,
    ArmedBackgroundTabPreservesOtherOpenSidePanelOnActivation) {
  glic::GlicHistogramTester histogram_tester;
  tabs::TabInterface* active_tab = GetTabListInterface()->GetActiveTab();
  ASSERT_TRUE(active_tab);
  tabs::TabInterface* background_tab =
      GetTabListInterface()->OpenTab(GURL("about:blank"), -1,
                                     /*foreground=*/false);
  ASSERT_TRUE(background_tab);
  ASSERT_FALSE(background_tab->IsActivated());

  BrowserWindowInterface* browser = background_tab->GetBrowserWindowInterface();
  ASSERT_TRUE(browser);
  SidePanelUI* side_panel_ui = SidePanelUI::From(browser);
  ASSERT_TRUE(side_panel_ui);

  TaskId gemini_task =
      CreateTaskWithGeminiConversation("gemini-conv-armed-preserve");
  flow_delegate().OnTabAddedToTask(gemini_task, background_tab->GetHandle());

  side_panel_ui->Show(SidePanelEntryId::kBookmarks);
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return side_panel_ui->GetCurrentEntryId() == SidePanelEntryId::kBookmarks;
  }));

  TabListInterface::From(browser)->ActivateTab(background_tab->GetHandle());
  EXPECT_EQ(side_panel_ui->GetCurrentEntryId(), SidePanelEntryId::kBookmarks);
  EXPECT_FALSE(IsActorTaskSidePanelShowing(browser));
  EXPECT_EQ(side_panel_ui->GetLoadingEntryForTesting(), nullptr);
  EXPECT_EQ(GetInstanceForTab(background_tab), nullptr);

  // Arming was consumed on first activation, so closing Bookmarks and
  // re-activating the tab does not open the actor task side panel.
  side_panel_ui->Close();
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return !side_panel_ui->IsSidePanelShowing(); }));
  TabListInterface::From(browser)->ActivateTab(active_tab->GetHandle());
  TabListInterface::From(browser)->ActivateTab(background_tab->GetHandle());
  EXPECT_FALSE(IsActorTaskSidePanelShowing(browser));
  EXPECT_EQ(side_panel_ui->GetLoadingEntryForTesting(), nullptr);
  histogram_tester.ExpectBucketCount(
      "Glic.Invoke.InvocationSource",
      glic::mojom::InvocationSource::kActorTaskTabAdded, 0);
}

IN_PROC_BROWSER_TEST_F(BrowserActuatorActorFlowDelegateActorTaskUiBrowserTest,
                       ArmedBackgroundTabDisarmsOnTakeOver) {
  tabs::TabInterface* background_tab =
      GetTabListInterface()->OpenTab(GURL("about:blank"), -1,
                                     /*foreground=*/false);
  ASSERT_TRUE(background_tab);
  ASSERT_FALSE(background_tab->IsActivated());

  BrowserWindowInterface* browser = background_tab->GetBrowserWindowInterface();
  ASSERT_TRUE(browser);
  SidePanelUI* side_panel_ui = SidePanelUI::From(browser);
  ASSERT_TRUE(side_panel_ui);

  TaskId gemini_task =
      CreateTaskWithGeminiConversation("gemini-conv-armed-takeover");
  flow_delegate().OnTabAddedToTask(gemini_task, background_tab->GetHandle());

  // User-initiated takeover opens the panel and clears any pending arming.
  flow_delegate().OnTaskTakenOver(gemini_task, background_tab->GetHandle());
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return IsActorTaskSidePanelShowing(browser); }));

  side_panel_ui->Close();
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return !side_panel_ui->IsSidePanelShowing(); }));
  TabListInterface::From(browser)->ActivateTab(background_tab->GetHandle());
  EXPECT_FALSE(IsActorTaskSidePanelShowing(browser));
  EXPECT_EQ(side_panel_ui->GetLoadingEntryForTesting(), nullptr);
}

IN_PROC_BROWSER_TEST_F(BrowserActuatorActorFlowDelegateActorTaskUiBrowserTest,
                       ArmedBackgroundTabSkipsOpenIfTaskStopsBeforeActivation) {
  tabs::TabInterface* background_tab =
      GetTabListInterface()->OpenTab(GURL("about:blank"), -1,
                                     /*foreground=*/false);
  ASSERT_TRUE(background_tab);
  ASSERT_FALSE(background_tab->IsActivated());

  BrowserWindowInterface* browser = background_tab->GetBrowserWindowInterface();
  ASSERT_TRUE(browser);
  SidePanelUI* side_panel_ui = SidePanelUI::From(browser);
  ASSERT_TRUE(side_panel_ui);

  TaskId gemini_task =
      CreateTaskWithGeminiConversation("gemini-conv-armed-stopped");
  flow_delegate().OnTabAddedToTask(gemini_task, background_tab->GetHandle());

  actor_keyed_service()->StopTask(gemini_task,
                                  ActorTask::StoppedReason::kTaskComplete);
  TabListInterface::From(browser)->ActivateTab(background_tab->GetHandle());
  EXPECT_FALSE(IsActorTaskSidePanelShowing(browser));
  EXPECT_EQ(side_panel_ui->GetLoadingEntryForTesting(), nullptr);
}

IN_PROC_BROWSER_TEST_F(BrowserActuatorActorFlowDelegateActorTaskUiBrowserTest,
                       PreservesOtherOpenSidePanelWithoutInvokingGlic) {
  glic::GlicHistogramTester histogram_tester;
  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();
  ASSERT_TRUE(tab);
  BrowserWindowInterface* browser = tab->GetBrowserWindowInterface();
  ASSERT_TRUE(browser);
  SidePanelUI* side_panel_ui = SidePanelUI::From(browser);
  ASSERT_TRUE(side_panel_ui);

  side_panel_ui->Show(SidePanelEntryId::kBookmarks);
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return side_panel_ui->GetCurrentEntryId() == SidePanelEntryId::kBookmarks;
  }));

  TaskId gemini_task =
      CreateTaskWithGeminiConversation("gemini-conv-existing-side-panel");
  flow_delegate().OnTabAddedToTask(gemini_task, tab->GetHandle());

  EXPECT_EQ(side_panel_ui->GetCurrentEntryId(), SidePanelEntryId::kBookmarks);
  EXPECT_FALSE(IsActorTaskSidePanelShowing(browser));
  EXPECT_EQ(side_panel_ui->GetLoadingEntryForTesting(), nullptr);
  EXPECT_EQ(GetInstanceForTab(tab), nullptr);
  histogram_tester.ExpectBucketCount(
      "Glic.Invoke.InvocationSource",
      glic::mojom::InvocationSource::kActorTaskTabAdded, 0);
}

IN_PROC_BROWSER_TEST_F(BrowserActuatorActorFlowDelegateActorTaskUiBrowserTest,
                       PassiveOpenPreservesInFlightLoadingSidePanel) {
  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();
  ASSERT_TRUE(tab);
  BrowserWindowInterface* browser = tab->GetBrowserWindowInterface();
  ASSERT_TRUE(browser);
  SidePanelUI* side_panel_ui = SidePanelUI::From(browser);
  ASSERT_TRUE(side_panel_ui);
  // Restore normal async entry loading so `Show()` enters the loading state
  // before the panel becomes visible.
  side_panel_ui->SetNoDelaysForTesting(false);

  side_panel_ui->Show(SidePanelEntryId::kReadingList);
  ASSERT_FALSE(side_panel_ui->IsSidePanelShowing());
  ASSERT_TRUE(side_panel_ui->IsSidePanelLoading());
  ASSERT_TRUE(side_panel_ui->GetLoadingEntryForTesting());
  ASSERT_EQ(side_panel_ui->GetLoadingEntryForTesting()->key().id(),
            SidePanelEntryId::kReadingList);

  TaskId gemini_task =
      CreateTaskWithGeminiConversation("gemini-conv-loading-side-panel");
  flow_delegate().OnTabAddedToTask(gemini_task, tab->GetHandle());

  // Passive open must not cancel the in-flight Reading List load.
  EXPECT_TRUE(side_panel_ui->IsSidePanelLoading());
  ASSERT_TRUE(side_panel_ui->GetLoadingEntryForTesting());
  EXPECT_EQ(side_panel_ui->GetLoadingEntryForTesting()->key().id(),
            SidePanelEntryId::kReadingList);

  ASSERT_TRUE(base::test::RunUntil([&]() {
    return side_panel_ui->GetCurrentEntryId() == SidePanelEntryId::kReadingList;
  }));
  EXPECT_FALSE(side_panel_ui->IsSidePanelLoading());
  EXPECT_FALSE(IsActorTaskSidePanelShowing(browser));
}

IN_PROC_BROWSER_TEST_F(BrowserActuatorActorFlowDelegateActorTaskUiBrowserTest,
                       OnTaskTakenOverSkipsInvalidCompletedAndNonNormalWindow) {
  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();
  ASSERT_TRUE(tab);
  BrowserWindowInterface* browser = tab->GetBrowserWindowInterface();
  ASSERT_TRUE(browser);
  SidePanelUI* side_panel_ui = SidePanelUI::From(browser);
  ASSERT_TRUE(side_panel_ui);

  auto expect_not_opened = [&]() {
    EXPECT_FALSE(IsActorTaskSidePanelShowing(browser));
    EXPECT_EQ(side_panel_ui->GetLoadingEntryForTesting(), nullptr);
    EXPECT_FALSE(glic::GlicSidePanelCoordinator::IsGlicSidePanelActive(tab));
    EXPECT_EQ(GetInstanceForTab(tab), nullptr);
  };

  flow_delegate().OnTaskTakenOver(TaskId(99999), tab->GetHandle());
  expect_not_opened();

  TaskId stopped_task =
      CreateTaskWithGeminiConversation("gemini-conv-takeover-stopped");
  actor_keyed_service()->StopTask(stopped_task,
                                  ActorTask::StoppedReason::kTaskComplete);
  flow_delegate().OnTaskTakenOver(stopped_task, tab->GetHandle());
  expect_not_opened();

  TaskId gemini_task =
      CreateTaskWithGeminiConversation("gemini-conv-takeover-invalid");
  flow_delegate().OnTaskTakenOver(gemini_task, tabs::TabHandle());
  expect_not_opened();

  auto [popup_browser, popup_tab] =
      OpenWindowWithTab(GetProfile(), BrowserWindowInterface::Type::TYPE_POPUP);
  ASSERT_TRUE(popup_browser);
  ASSERT_TRUE(popup_tab);
  flow_delegate().OnTaskTakenOver(gemini_task, popup_tab->GetHandle());
  expect_not_opened();
  EXPECT_EQ(GetInstanceForTab(popup_tab), nullptr);
  CloseBrowserSynchronously(popup_browser);
}

IN_PROC_BROWSER_TEST_F(
    BrowserActuatorActorFlowDelegateActorTaskUiBrowserTest,
    OnTaskTakenOverReopensActorTaskSidePanelWithoutInvokingGlic) {
  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();
  ASSERT_TRUE(tab);
  BrowserWindowInterface* browser = tab->GetBrowserWindowInterface();
  ASSERT_TRUE(browser);
  SidePanelUI* side_panel_ui = SidePanelUI::From(browser);
  ASSERT_TRUE(side_panel_ui);
  side_panel_ui->DisableAnimationsForTesting();

  TaskId gemini_task = CreateTaskWithGeminiConversation("gemini-conv-takeover");
  flow_delegate().OnTabAddedToTask(gemini_task, tab->GetHandle());
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return IsActorTaskSidePanelShowing(browser); }));

  // Taking over a paused task after closing the panel re-opens the actor task
  // side panel without opening Glic UI.
  side_panel_ui->Close();
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return !IsActorTaskSidePanelShowing(browser); }));
  actor_keyed_service()->GetTask(gemini_task)->Pause(/*from_actor=*/false);
  flow_delegate().OnTaskTakenOver(gemini_task, tab->GetHandle());
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return IsActorTaskSidePanelShowing(browser); }));

  // Taking over again while the panel is showing is a no-op.
  flow_delegate().OnTaskTakenOver(gemini_task, tab->GetHandle());
  EXPECT_TRUE(IsActorTaskSidePanelShowing(browser));
  EXPECT_EQ(side_panel_ui->GetLoadingEntryForTesting(), nullptr);
  EXPECT_FALSE(glic::GlicSidePanelCoordinator::IsGlicSidePanelActive(tab));
  EXPECT_EQ(GetInstanceForTab(tab), nullptr);
}

IN_PROC_BROWSER_TEST_F(
    BrowserActuatorActorFlowDelegateActorTaskUiBrowserTest,
    OnTaskTakenOverReplacesOtherOpenSidePanelWithoutInvokingGlic) {
  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();
  ASSERT_TRUE(tab);
  BrowserWindowInterface* browser = tab->GetBrowserWindowInterface();
  ASSERT_TRUE(browser);
  SidePanelUI* side_panel_ui = SidePanelUI::From(browser);
  ASSERT_TRUE(side_panel_ui);
  side_panel_ui->DisableAnimationsForTesting();

  side_panel_ui->Show(SidePanelEntryId::kBookmarks);
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return side_panel_ui->GetCurrentEntryId() == SidePanelEntryId::kBookmarks;
  }));
  ASSERT_FALSE(IsActorTaskSidePanelShowing(browser));

  TaskId gemini_task =
      CreateTaskWithGeminiConversation("gemini-conv-takeover-replace");
  flow_delegate().OnTaskTakenOver(gemini_task, tab->GetHandle());
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return IsActorTaskSidePanelShowing(browser); }));

  EXPECT_FALSE(glic::GlicSidePanelCoordinator::IsGlicSidePanelActive(tab));
  EXPECT_EQ(GetInstanceForTab(tab), nullptr);
}

// With the actor task side panel, transport tasks keep in-tab UI and stay out
// of Glic's task activity UI.
IN_PROC_BROWSER_TEST_F(BrowserActuatorActorFlowDelegateActorTaskUiBrowserTest,
                       TransportTaskStaysOutOfTaskActivityUi) {
  TaskId task_id = StartTransportTask("gemini-conv-task-activity");
  ActorTask* task = actor_keyed_service()->GetTask(task_id);
  ASSERT_TRUE(task);

  EXPECT_TRUE(task->ui_options().show_browser_ui);
  EXPECT_FALSE(task->ui_options().show_in_task_activity_ui);
}
#endif  // !BUILDFLAG(IS_ANDROID)

#if BUILDFLAG(IS_ANDROID)
IN_PROC_BROWSER_TEST_F(BrowserActuatorActorFlowDelegateBrowserTest,
                       OnTabAddedBindsAndroidOffscreenTabToGeminiConversation) {
  if (base::android::device_info::is_desktop()) {
    GTEST_SKIP() << "Offscreen background tab provisioning is not used on "
                    "Desktop Android.";
  }

  ScopedAndroidBackgroundStateForTesting background_state;
  TaskId task_id =
      CreateTaskWithGeminiConversation("gemini-conv-android-offscreen");
  base::test::TestFuture<tabs::TabInterface*> tab_future;
  actor_keyed_service()->CreateActorTab(
      task_id, /*open_in_background=*/true, tabs::TabHandle(),
      SessionID::InvalidValue(), tab_future.GetCallback());
  tabs::TabInterface* offscreen_tab = tab_future.Get();
  ASSERT_TRUE(offscreen_tab);
  ASSERT_TRUE(IsAndroidOffscreenTab(offscreen_tab));
  ASSERT_EQ(offscreen_tab->GetBrowserWindowInterface(), nullptr);

  const int previous_invoke_count = invoke_finished_count();
  flow_delegate().OnTabAddedToTask(task_id, offscreen_tab->GetHandle());
  ASSERT_TRUE(glic::RunUntil(
      [&]() { return invoke_finished_count() >= previous_invoke_count + 1; },
      "Timed out waiting for Glic invoke to finish."));

  glic::GlicInstanceImpl* instance = GetInstanceForTab(offscreen_tab);
  ASSERT_TRUE(instance);
  EXPECT_EQ(instance->conversation_id(), "gemini-conv-android-offscreen");
}

IN_PROC_BROWSER_TEST_F(BrowserActuatorActorFlowDelegateBrowserTest,
                       OnTaskTakenOverSkipsAndroidOffscreenTab) {
  if (base::android::device_info::is_desktop()) {
    GTEST_SKIP() << "Offscreen background tab provisioning is not used on "
                    "Desktop Android.";
  }

  ScopedAndroidBackgroundStateForTesting background_state;
  TaskId task_id = CreateTaskWithGeminiConversation(
      "gemini-conv-android-offscreen-takeover");
  base::test::TestFuture<tabs::TabInterface*> tab_future;
  actor_keyed_service()->CreateActorTab(
      task_id, /*open_in_background=*/true, tabs::TabHandle(),
      SessionID::InvalidValue(), tab_future.GetCallback());
  tabs::TabInterface* offscreen_tab = tab_future.Get();
  ASSERT_TRUE(offscreen_tab);
  ASSERT_TRUE(IsAndroidOffscreenTab(offscreen_tab));
  ASSERT_EQ(offscreen_tab->GetBrowserWindowInterface(), nullptr);

  flow_delegate().OnTaskTakenOver(task_id, offscreen_tab->GetHandle());

  EXPECT_EQ(GetInstanceForTab(offscreen_tab), nullptr);
}
#endif  // BUILDFLAG(IS_ANDROID)

// Without the actor task side panel, transport tasks fall back to Glic, so they
// show in Glic's task activity UI.
IN_PROC_BROWSER_TEST_F(BrowserActuatorActorFlowDelegateBrowserTest,
                       TransportTaskShowsInTaskActivityUi) {
  TaskId task_id = StartTransportTask("gemini-conv-task-activity");
  ActorTask* task = actor_keyed_service()->GetTask(task_id);
  ASSERT_TRUE(task);

  EXPECT_TRUE(task->ui_options().show_browser_ui);
  EXPECT_TRUE(task->ui_options().show_in_task_activity_ui);
}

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
