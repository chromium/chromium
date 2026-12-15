// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/actor/transport/actor_keyed_service_adapter.h"

#include <stdint.h>

#include <array>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/callback_list.h"
#include "base/check.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/location.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/run_loop.h"
#include "base/task/sequenced_task_runner.h"
#include "base/test/bind.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "base/time/time.h"
#include "base/uuid.h"
#include "chrome/browser/actor/actor_enterprise_policy_checker.h"
#include "chrome/browser/actor/actor_flow_delegate.h"
#include "chrome/browser/actor/actor_keyed_service.h"
#include "chrome/browser/actor/actor_proto_conversion.h"
#include "chrome/browser/actor/actor_surface_registry.h"
#include "chrome/browser/actor/actor_task.h"
#include "chrome/browser/actor/actor_task_delegate.h"
#include "chrome/browser/actor/actor_task_metadata.h"
#include "chrome/browser/actor/actor_test_util.h"
#include "chrome/browser/actor/actor_util.h"
#include "chrome/browser/actor/execution_engine.h"
#include "chrome/browser/actor/tab_observation_strategy.h"
#include "chrome/browser/actor/tools/fake_tool_request.h"
#include "chrome/browser/actor/tools/tool_callbacks.h"
#include "chrome/browser/actor/tools/tool_request.h"
#include "chrome/browser/actor/tools/wait_tool_request.h"
#include "chrome/browser/actor/transport/actuation_yield_coordinator.h"
#include "chrome/browser/actor/transport/tab_context_item_uploader.h"
#include "chrome/common/actor.mojom.h"
#include "chrome/common/actor/action_result.h"
#include "chrome/common/actor_webui.mojom.h"
#include "chrome/test/base/testing_profile.h"
#include "components/actor/core/actor_features.h"
#include "components/actor/core/actor_surface.h"
#include "components/actor/core/actor_surface_handle.h"
#include "components/actor/core/aggregated_journal.h"
#include "components/actor/core/task_id.h"
#include "components/actor/core/task_source_info.h"
#include "components/actor/transport/proto/actuation_transport.pb.h"
#include "components/actor/transport/proto/credential_selection_picker.pb.h"
#include "components/optimization_guide/proto/features/actions_data.pb.h"
#include "components/origin_gating/core/origin_gating_checker.h"
#include "components/origin_gating/core/task_policy_config_slot.h"
#include "components/password_manager/core/browser/actor_login/actor_login_types.h"
#include "components/sync/base/features.h"
#include "components/sync_tab_context/container_id.h"
#include "components/sync_tab_context/mock_tab_context_sync_service.h"
#include "components/sync_tab_context/upload_outcome.h"
#include "components/tabs/public/mock_tab_interface.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/test_renderer_host.h"
#include "google_apis/gaia/gaia_id.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace actor {

class ActorKeyedServiceAdapterTest : public testing::Test {
 public:
  static constexpr char kTransportSessionId[] = "transport-session-1";

  explicit ActorKeyedServiceAdapterTest(
      base::test::TaskEnvironment::TimeSource time_source =
          base::test::TaskEnvironment::TimeSource::DEFAULT,
      base::test::ScopedFeatureList feature_list = {})
      : feature_list_(std::move(feature_list)),
        task_environment_(time_source),
        profile_(TestingProfile::Builder().Build()),
        actor_service_(ActorKeyedService::Get(profile_.get())),
        enterprise_policy_checker_(profile_.get()),
        adapter_(actor_service_,
                 &enterprise_policy_checker_,
                 kTransportSessionId) {}
  ~ActorKeyedServiceAdapterTest() override = default;

  void TearDown() override { actor_service_->Shutdown(); }

  std::unique_ptr<tabs::MockTabInterface> CreateMockTab(
      content::WebContents* contents) {
    auto mock_tab = std::make_unique<tabs::MockTabInterface>();
    ON_CALL(*mock_tab, GetProfile)
        .WillByDefault(testing::Return(profile_.get()));
    ON_CALL(*mock_tab, GetContents).WillByDefault(testing::Return(contents));
    actor_service_->GetSurfaceRegistry().OnTabCreated(*mock_tab);
    return mock_tab;
  }

  static optimization_guide::proto::Actions BuildActionsProto(
      TaskId task_id,
      const proto::PerformActionsRequest& request) {
    return ActorKeyedServiceAdapter::BuildActionsProto(task_id, request);
  }

  static proto::PerformActionsResponse BuildPerformActionsResponse(
      optimization_guide::proto::ActionsResult result,
      const proto::ObservationConfig* observation_config) {
    return ActorKeyedServiceAdapter::BuildPerformActionsResponse(
        std::move(result), observation_config);
  }

  static proto::ResumeTaskResponse BuildResumeTaskResponse(
      optimization_guide::proto::ActionsResult result,
      const proto::ObservationConfig* observation_config) {
    return ActorKeyedServiceAdapter::BuildResumeTaskResponse(
        std::move(result), observation_config);
  }

  static base::WeakPtr<ActorFlowDelegate> GetFlowDelegate(
      ActorKeyedServiceAdapter& adapter) {
    return adapter.flow_delegate_.GetWeakPtr();
  }

  static base::WeakPtr<ActorTaskDelegate> GetTaskDelegate(
      ActorKeyedServiceAdapter& adapter) {
    return adapter.task_delegate_.GetWeakPtr();
  }

  TaskId StartTask() {
    base::test::TestFuture<TaskId, proto::StartTaskResponse> future;
    adapter_.StartTask(proto::StartTaskRequest(), future.GetCallback());
    return std::get<0>(future.Get());
  }

 protected:
  class TestPendingYieldHandler final
      : public ActuationYieldCoordinator::PendingYieldHandler {
   public:
    explicit TestPendingYieldHandler(bool accept_resolve = true,
                                     int* resolve_count = nullptr)
        : accept_resolve_(accept_resolve), resolve_count_(resolve_count) {}
    ~TestPendingYieldHandler() override = default;

    bool Resolve(const proto::ResolveYieldRequest&) override {
      if (resolve_count_) {
        ++(*resolve_count_);
      }
      return accept_resolve_;
    }

    void Cancel() override {}

   private:
    const bool accept_resolve_;
    raw_ptr<int> resolve_count_;
  };

  // TODO(crbug.com/584863288): Switch yield tests off the private coordinator
  // once the first production yield source calls `BeginYield()`.
  ActuationYieldCoordinator& yield_coordinator() {
    return adapter_.yield_coordinator_;
  }

  // Starts an in-flight wait `Act()` on `task_id`, puts it into a pending
  // yield, and returns the emitted `yield_id`.
  // TODO(crbug.com/584863288): Switch to the public yield path once the first
  // production yield source lands.
  std::string StartActAndBeginYield(
      TaskId task_id,
      int wait_time_ms,
      const proto::ObservationConfig* observation_config = nullptr,
      bool accept_resolve = true,
      int* resolve_count = nullptr) {
    proto::PerformActionsRequest request;
    request.add_actions()->mutable_wait()->set_wait_time_ms(wait_time_ms);
    if (observation_config) {
      *request.mutable_observation_config() = *observation_config;
    }
    base::test::TestFuture<proto::PerformActionsResponse> act_future;
    adapter_.Act(task_id, request, act_future.GetCallback());

    std::optional<uint64_t> generation =
        yield_coordinator().GetActiveActGeneration(task_id);
    EXPECT_TRUE(generation.has_value());
    if (!generation.has_value()) {
      return std::string();
    }
    EXPECT_TRUE(yield_coordinator().BeginYield(
        task_id, *generation, proto::UserYield(),
        base::Time::Now() + base::Minutes(5),
        std::make_unique<TestPendingYieldHandler>(accept_resolve,
                                                  resolve_count)));
    const proto::PerformActionsResponse& response = act_future.Get();
    EXPECT_EQ(response.status(),
              proto::PerformActionsResponse::STATUS_YIELDED_TO_USER);
    return response.user_yield().yield_id();
  }

  // Must be initialized before `task_environment_` starts thread-pool threads.
  // Default-constructed (uninitialized) unless a subclass passes overrides.
  base::test::ScopedFeatureList feature_list_;
  content::BrowserTaskEnvironment task_environment_;
  // Lets ActorKeyedService::CreateHeadlessActorSurface() create a WebContents
  // in this unit test.
  content::RenderViewHostTestEnabler rvh_test_enabler_;
  std::unique_ptr<TestingProfile> profile_;
  raw_ptr<ActorKeyedService> actor_service_;
  ActorEnterprisePolicyChecker enterprise_policy_checker_;
  ActorKeyedServiceAdapter adapter_;
};

namespace {

TEST_F(ActorKeyedServiceAdapterTest, StartTaskCreatesBrowserActuatorTask) {
  proto::StartTaskRequest request;
  base::test::TestFuture<TaskId, proto::StartTaskResponse> future;

  adapter_.StartTask(request, future.GetCallback());

  const auto& [task_id, response] = future.Get();
  EXPECT_EQ(response.status(), proto::StartTaskResponse::STATUS_OK);
  EXPECT_TRUE(task_id);
  EXPECT_TRUE(response.bound_surfaces().empty());

  ActorTask* task = actor_service_->GetTask(task_id);
  ASSERT_TRUE(task);
  EXPECT_EQ(task->source_info().type, TaskSourceInfo::Client::kBrowserActuator);
  EXPECT_FALSE(task->source_info().id.has_value());
  EXPECT_EQ(task->source_info().conversation, std::nullopt);
  EXPECT_EQ(&task->policy_checker(), &enterprise_policy_checker_);
  EXPECT_FALSE(task->can_interrupt_for_focus());
  EXPECT_EQ(task->delegate().get(), GetTaskDelegate(adapter_).get());
}

TEST_F(ActorKeyedServiceAdapterTest, StartTaskTagsTaskWithTransportSessionId) {
  base::test::TestFuture<TaskId, proto::StartTaskResponse> future;

  adapter_.StartTask(proto::StartTaskRequest(), future.GetCallback());

  const auto& [task_id, response] = future.Get();
  ASSERT_EQ(response.status(), proto::StartTaskResponse::STATUS_OK);
  ActorTask* task = actor_service_->GetTask(task_id);
  ASSERT_TRUE(task);
  EXPECT_EQ(task->transport_session_id(), kTransportSessionId);
}

TEST_F(ActorKeyedServiceAdapterTest, StartTaskSetsGeminiConversation) {
  proto::StartTaskRequest request;
  request.mutable_conversation_context()->mutable_gemini()->set_conversation_id(
      "conversation");
  base::test::TestFuture<TaskId, proto::StartTaskResponse> future;

  adapter_.StartTask(request, future.GetCallback());

  ActorTask* task = actor_service_->GetTask(std::get<0>(future.Get()));
  ASSERT_TRUE(task);
  EXPECT_EQ(task->source_info().type, TaskSourceInfo::Client::kBrowserActuator);
  EXPECT_FALSE(task->source_info().id.has_value());
  EXPECT_EQ(
      task->source_info().conversation,
      (TaskSourceInfo::Conversation{
          TaskSourceInfo::Conversation::Provider::kGemini, "conversation"}));
}

TEST_F(ActorKeyedServiceAdapterTest,
       StartTaskIgnoresEmptyGeminiConversationId) {
  proto::StartTaskRequest request;
  request.mutable_conversation_context()->mutable_gemini();
  base::test::TestFuture<TaskId, proto::StartTaskResponse> future;

  adapter_.StartTask(request, future.GetCallback());

  ActorTask* task = actor_service_->GetTask(std::get<0>(future.Get()));
  ASSERT_TRUE(task);
  EXPECT_FALSE(task->source_info().id.has_value());
  EXPECT_EQ(task->source_info().conversation, std::nullopt);
}

TEST_F(ActorKeyedServiceAdapterTest, StartTaskPopulatesTitleAndBoundSurfaces) {
  std::unique_ptr<tabs::MockTabInterface> mock_tab =
      CreateMockTab(/*contents=*/nullptr);
  const int32_t surface_id =
      ActorSurfaceHandle::From(mock_tab->GetHandle()).raw_value();

  proto::StartTaskRequest request;
  request.set_task_title("Book flight");
  proto::TargetSurface* surface = request.add_target_surfaces();
  surface->set_tab_id(surface_id);
  surface->set_execution_mode(proto::TargetSurface::HEADED);

  base::test::TestFuture<TaskId, proto::StartTaskResponse> future;
  adapter_.StartTask(request, future.GetCallback());

  const auto& [task_id, response] = future.Get();
  EXPECT_EQ(response.status(), proto::StartTaskResponse::STATUS_OK);
  ASSERT_EQ(response.bound_surfaces_size(), 1);
  EXPECT_EQ(response.bound_surfaces(0).tab_id(), surface_id);
  EXPECT_EQ(response.bound_surfaces(0).execution_mode(),
            proto::TargetSurface::HEADED);

  ActorTask* task = actor_service_->GetTask(task_id);
  ASSERT_TRUE(task);
  EXPECT_EQ(task->title(), "Book flight");
  EXPECT_TRUE(
      task->HasActorSurface(ActorSurfaceHandle::From(mock_tab->GetHandle())));
}

TEST_F(ActorKeyedServiceAdapterTest,
       StartTaskAssignsAndLocksAgentContainerConfigWhenPresent) {
  proto::StartTaskRequest start_request;
  optimization_guide::proto::Site* start_site =
      start_request.mutable_agent_container_config()
          ->add_location_rules()
          ->mutable_location()
          ->mutable_site();
  start_site->set_protocol(optimization_guide::proto::Protocol::PROTOCOL_HTTPS);
  start_site->set_domain("example.com");

  base::test::TestFuture<TaskId, proto::StartTaskResponse> start_future;
  adapter_.StartTask(start_request, start_future.GetCallback());

  const auto& [task_id, start_response] = start_future.Get();
  EXPECT_EQ(start_response.status(), proto::StartTaskResponse::STATUS_OK);

  ActorTask* task = actor_service_->GetTask(task_id);
  ASSERT_TRUE(task);
  const auto& slot = task->GetExecutionEngine()
                         .GetOriginGatingChecker()
                         .task_policy_config_slot();
  ASSERT_TRUE(slot.has_value());
  EXPECT_EQ(slot.value(), ConvertAgentContainerConfig(
                              start_request.agent_container_config()));

  proto::PerformActionsRequest act_request;
  act_request.add_actions()->mutable_wait()->set_wait_time_ms(0);
  optimization_guide::proto::Site* act_site =
      act_request.mutable_agent_container_config()
          ->add_location_rules()
          ->mutable_location()
          ->mutable_site();
  act_site->set_protocol(optimization_guide::proto::Protocol::PROTOCOL_HTTPS);
  act_site->set_domain("other.com");

  base::test::TestFuture<proto::PerformActionsResponse> act_future;
  adapter_.Act(task_id, act_request, act_future.GetCallback());
  EXPECT_EQ(act_future.Get().status(),
            proto::PerformActionsResponse::STATUS_OK);

  EXPECT_EQ(slot.value(), ConvertAgentContainerConfig(
                              start_request.agent_container_config()));
}

TEST_F(ActorKeyedServiceAdapterTest,
       StartTaskWithoutAgentContainerConfigLeavesSlotUnsetUntilAct) {
  proto::StartTaskRequest start_request;
  base::test::TestFuture<TaskId, proto::StartTaskResponse> start_future;
  adapter_.StartTask(start_request, start_future.GetCallback());

  const auto& [task_id, start_response] = start_future.Get();
  EXPECT_EQ(start_response.status(), proto::StartTaskResponse::STATUS_OK);

  ActorTask* task = actor_service_->GetTask(task_id);
  ASSERT_TRUE(task);
  const auto& slot = task->GetExecutionEngine()
                         .GetOriginGatingChecker()
                         .task_policy_config_slot();
  EXPECT_FALSE(slot.has_value());

  proto::PerformActionsRequest act_request;
  act_request.add_actions()->mutable_wait()->set_wait_time_ms(0);
  optimization_guide::proto::Site* act_site =
      act_request.mutable_agent_container_config()
          ->add_location_rules()
          ->mutable_location()
          ->mutable_site();
  act_site->set_protocol(optimization_guide::proto::Protocol::PROTOCOL_HTTPS);
  act_site->set_domain("example.com");

  base::test::TestFuture<proto::PerformActionsResponse> act_future;
  adapter_.Act(task_id, act_request, act_future.GetCallback());
  EXPECT_EQ(act_future.Get().status(),
            proto::PerformActionsResponse::STATUS_OK);

  ASSERT_TRUE(slot.has_value());
  EXPECT_EQ(slot.value(),
            ConvertAgentContainerConfig(act_request.agent_container_config()));
}

TEST_F(ActorKeyedServiceAdapterTest, StartTaskBindsHeadlessSurface) {
  // For every requested mode, StartTask() binds the headless surface and
  // reports HEADLESS.
  static constexpr auto kRequestedModes =
      std::to_array<proto::TargetSurface::ExecutionMode>(
          {proto::TargetSurface::EXECUTION_MODE_UNSPECIFIED,
           proto::TargetSurface::HEADED, proto::TargetSurface::HEADLESS});
  for (const proto::TargetSurface::ExecutionMode requested_mode :
       kRequestedModes) {
    SCOPED_TRACE(testing::PrintToString(requested_mode));
    ScopedHeadlessActorSurface headless =
        actor_service_->CreateHeadlessActorSurface();
    const ActorSurfaceHandle actor_surface_handle =
        headless.actor_surface_handle();

    proto::StartTaskRequest request;
    proto::TargetSurface* target = request.add_target_surfaces();
    target->set_tab_id(actor_surface_handle.raw_value());
    target->set_execution_mode(requested_mode);
    base::test::TestFuture<TaskId, proto::StartTaskResponse> future;
    adapter_.StartTask(request, future.GetCallback());

    const auto& [task_id, response] = future.Get();
    EXPECT_EQ(response.status(), proto::StartTaskResponse::STATUS_OK);
    ASSERT_EQ(response.bound_surfaces_size(), 1);
    EXPECT_EQ(response.bound_surfaces(0).tab_id(),
              actor_surface_handle.raw_value());
    EXPECT_EQ(response.bound_surfaces(0).execution_mode(),
              proto::TargetSurface::HEADLESS);
    ActorTask* task = actor_service_->GetTask(task_id);
    ASSERT_TRUE(task);
    EXPECT_TRUE(task->IsActingOnActorSurface(actor_surface_handle));
  }
}

TEST_F(ActorKeyedServiceAdapterTest, StartTaskReportsHeadedForTabTarget) {
  std::unique_ptr<tabs::MockTabInterface> mock_tab =
      CreateMockTab(/*contents=*/nullptr);
  const int32_t surface_id =
      ActorSurfaceHandle::From(mock_tab->GetHandle()).raw_value();

  proto::StartTaskRequest request;
  proto::TargetSurface* target = request.add_target_surfaces();
  target->set_tab_id(surface_id);
  target->set_execution_mode(proto::TargetSurface::HEADLESS);
  base::test::TestFuture<TaskId, proto::StartTaskResponse> future;
  adapter_.StartTask(request, future.GetCallback());

  const auto& [task_id, response] = future.Get();
  EXPECT_EQ(response.status(), proto::StartTaskResponse::STATUS_OK);
  ASSERT_EQ(response.bound_surfaces_size(), 1);
  EXPECT_EQ(response.bound_surfaces(0).tab_id(), surface_id);
  EXPECT_EQ(response.bound_surfaces(0).execution_mode(),
            proto::TargetSurface::HEADED);
}

// StartTask() fails without creating a task, and the owner task keeps the
// surface.
TEST_F(ActorKeyedServiceAdapterTest, StartTaskFailsWhenAnotherTaskOwnsSurface) {
  ScopedHeadlessActorSurface headless =
      actor_service_->CreateHeadlessActorSurface();
  const ActorSurfaceHandle actor_surface_handle =
      headless.actor_surface_handle();
  proto::StartTaskRequest request;
  proto::TargetSurface* target = request.add_target_surfaces();
  target->set_tab_id(actor_surface_handle.raw_value());
  target->set_execution_mode(proto::TargetSurface::HEADLESS);

  base::test::TestFuture<TaskId, proto::StartTaskResponse> owner_future;
  adapter_.StartTask(request, owner_future.GetCallback());
  ActorTask* owner_task = actor_service_->GetTask(owner_future.Get<TaskId>());
  ASSERT_TRUE(owner_task);
  ASSERT_TRUE(owner_task->HasActorSurface(actor_surface_handle));

  base::test::TestFuture<TaskId, proto::StartTaskResponse> future;
  adapter_.StartTask(request, future.GetCallback());

  const auto& [task_id, response] = future.Get();
  EXPECT_FALSE(task_id);
  EXPECT_EQ(response.status(),
            proto::StartTaskResponse::STATUS_TARGET_TAB_OWNED_BY_ANOTHER_TASK);
  EXPECT_TRUE(response.bound_surfaces().empty());
  EXPECT_EQ(actor_service_->GetActiveTasksCount(), 1u);
  EXPECT_TRUE(owner_task->HasActorSurface(actor_surface_handle));
}

TEST_F(ActorKeyedServiceAdapterTest,
       StartTaskCreatesHeadlessSurfaceForHeadlessTargetWithoutId) {
  auto allow_headless = SetSupportsHeadlessSurfaceCreationForTesting(true);
  const std::optional<int32_t> tab_ids[] = {std::nullopt, 0};
  for (const std::optional<int32_t>& tab_id : tab_ids) {
    SCOPED_TRACE(testing::PrintToString(tab_id));
    proto::StartTaskRequest request;
    proto::TargetSurface* target = request.add_target_surfaces();
    if (tab_id) {
      target->set_tab_id(*tab_id);
    }
    target->set_execution_mode(proto::TargetSurface::HEADLESS);

    base::test::TestFuture<TaskId, proto::StartTaskResponse> future;
    adapter_.StartTask(request, future.GetCallback());

    const auto& [task_id, response] = future.Get();
    EXPECT_EQ(response.status(), proto::StartTaskResponse::STATUS_OK);
    ASSERT_EQ(response.bound_surfaces_size(), 1);
    EXPECT_EQ(response.bound_surfaces(0).execution_mode(),
              proto::TargetSurface::HEADLESS);
    const ActorSurfaceHandle handle =
        ActorSurfaceHandle::FromRawValue(response.bound_surfaces(0).tab_id());
    ActorSurface* surface = actor_service_->GetSurfaceRegistry().Get(handle);
    ASSERT_TRUE(surface);
    EXPECT_FALSE(surface->IsTab());
    ActorTask* task = actor_service_->GetTask(task_id);
    ASSERT_TRUE(task);
    EXPECT_TRUE(task->IsActingOnActorSurface(handle));
  }
}

TEST_F(ActorKeyedServiceAdapterTest,
       StartTaskFailsHeadlessTargetWhenBackgroundActuationDisabled) {
  auto disallow_headless = SetSupportsHeadlessSurfaceCreationForTesting(false);
  proto::StartTaskRequest request;
  proto::TargetSurface* target = request.add_target_surfaces();
  target->set_execution_mode(proto::TargetSurface::HEADLESS);

  base::test::TestFuture<TaskId, proto::StartTaskResponse> future;
  adapter_.StartTask(request, future.GetCallback());

  const auto& [task_id, response] = future.Get();
  EXPECT_FALSE(task_id);
  EXPECT_EQ(response.status(),
            proto::StartTaskResponse::STATUS_TARGET_TAB_NOT_FOUND);
  EXPECT_TRUE(response.bound_surfaces().empty());
  EXPECT_EQ(actor_service_->GetActiveTasksCount(), 0u);
}

TEST_F(ActorKeyedServiceAdapterTest,
       StartTaskRejectsTabIdThatIsNotAnActorSurfaceId) {
  // ActorSurfaceRegistry::OnTabCreated() maps a tab that hosts a headless
  // surface's WebContents to that surface, so the tab ID differs from the
  // actor surface ID.
  ScopedHeadlessActorSurface headless =
      actor_service_->CreateHeadlessActorSurface();
  const ActorSurfaceHandle actor_surface_handle =
      headless.actor_surface_handle();
  ActorSurface* surface = actor_surface_handle.Get();
  ASSERT_TRUE(surface);
  std::unique_ptr<tabs::MockTabInterface> mock_tab =
      CreateMockTab(surface->GetWebContents());
  ASSERT_NE(mock_tab->GetHandle().raw_value(),
            actor_surface_handle.raw_value());

  proto::StartTaskRequest request;
  request.add_target_surfaces()->set_tab_id(mock_tab->GetHandle().raw_value());
  base::test::TestFuture<TaskId, proto::StartTaskResponse> future;
  adapter_.StartTask(request, future.GetCallback());

  const auto& [task_id, response] = future.Get();
  EXPECT_FALSE(task_id);
  EXPECT_EQ(response.status(),
            proto::StartTaskResponse::STATUS_TARGET_TAB_NOT_FOUND);

  // CreateMockTab() made the surface tab-backed. Demote it before `headless`
  // is destroyed, because ActorKeyedService::DestroyHeadlessActorSurface()
  // CHECKs that the surface is not tab-backed.
  actor_service_->GetSurfaceRegistry().OnSurfaceWillBeDemoted(
      actor_surface_handle);
}

TEST_F(ActorKeyedServiceAdapterTest,
       StartTaskReturnsTargetTabNotFoundForUnknownTab) {
  proto::StartTaskRequest request;
  proto::TargetSurface* surface = request.add_target_surfaces();
  surface->set_tab_id(9999);
  surface->set_execution_mode(proto::TargetSurface::HEADED);

  base::test::TestFuture<TaskId, proto::StartTaskResponse> future;
  adapter_.StartTask(request, future.GetCallback());

  const auto& [task_id, response] = future.Get();
  EXPECT_FALSE(task_id);
  EXPECT_EQ(response.status(),
            proto::StartTaskResponse::STATUS_TARGET_TAB_NOT_FOUND);
  EXPECT_TRUE(response.bound_surfaces().empty());
  EXPECT_EQ(actor_service_->GetActiveTasksCount(), 0u);
}

TEST_F(ActorKeyedServiceAdapterTest,
       StartTaskReturnsTargetTabNotFoundForUnresolvedSurfaceIds) {
  // StartTask() creates a surface only for a HEADLESS target whose ID is unset
  // or 0. CreateForTesting() mints a handle that resolves to no surface; it is
  // negative while kUseTabHandleAsSurfaceHandle is enabled.
  const int32_t unresolved_id =
      ActorSurfaceHandle::CreateForTesting().raw_value();
  const struct {
    std::optional<int32_t> tab_id;
    proto::TargetSurface::ExecutionMode execution_mode;
  } kTestCases[] = {
      {std::nullopt, proto::TargetSurface::EXECUTION_MODE_UNSPECIFIED},
      {0, proto::TargetSurface::EXECUTION_MODE_UNSPECIFIED},
      {std::nullopt, proto::TargetSurface::HEADED},
      {0, proto::TargetSurface::HEADED},
      {unresolved_id, proto::TargetSurface::EXECUTION_MODE_UNSPECIFIED},
      {unresolved_id, proto::TargetSurface::HEADLESS},
  };
  for (const auto& test_case : kTestCases) {
    SCOPED_TRACE(testing::Message()
                 << "tab_id=" << testing::PrintToString(test_case.tab_id)
                 << " execution_mode=" << test_case.execution_mode);
    proto::StartTaskRequest request;
    proto::TargetSurface* surface = request.add_target_surfaces();
    if (test_case.tab_id) {
      surface->set_tab_id(*test_case.tab_id);
    }
    surface->set_execution_mode(test_case.execution_mode);

    base::test::TestFuture<TaskId, proto::StartTaskResponse> future;
    adapter_.StartTask(request, future.GetCallback());

    const auto& [task_id, response] = future.Get();
    EXPECT_FALSE(task_id);
    EXPECT_EQ(response.status(),
              proto::StartTaskResponse::STATUS_TARGET_TAB_NOT_FOUND);
  }
  EXPECT_EQ(actor_service_->GetActiveTasksCount(), 0u);
}

// The surface ID comes from the server, so a surface that another profile owns
// must not resolve in this profile's registry.
TEST_F(ActorKeyedServiceAdapterTest,
       StartTaskReturnsTargetTabNotFoundForOtherProfileSurface) {
  std::unique_ptr<TestingProfile> other_profile =
      TestingProfile::Builder().Build();
  ScopedHeadlessActorSurface other_headless =
      ActorKeyedService::Get(other_profile.get())->CreateHeadlessActorSurface();

  proto::StartTaskRequest request;
  request.add_target_surfaces()->set_tab_id(
      other_headless.actor_surface_handle().raw_value());
  base::test::TestFuture<TaskId, proto::StartTaskResponse> future;
  adapter_.StartTask(request, future.GetCallback());

  const auto& [task_id, response] = future.Get();
  EXPECT_FALSE(task_id);
  EXPECT_EQ(response.status(),
            proto::StartTaskResponse::STATUS_TARGET_TAB_NOT_FOUND);
}

TEST_F(ActorKeyedServiceAdapterTest, StopTaskStopsExistingTaskAndReturnsTrue) {
  proto::StartTaskRequest start_request;
  base::test::TestFuture<TaskId, proto::StartTaskResponse> start_future;
  adapter_.StartTask(start_request, start_future.GetCallback());
  TaskId task_id = std::get<0>(start_future.Get());
  ASSERT_TRUE(actor_service_->GetTask(task_id));

  ActorTask::State observed_final_state = ActorTask::State::kCreated;
  base::CallbackListSubscription subscription =
      actor_service_->AddTaskStateChangedCallback(base::BindRepeating(
          [](ActorTask::State* out_state, ActorTask& task) {
            *out_state = task.GetState();
          },
          &observed_final_state));

  proto::StopTaskRequest stop_request;
  stop_request.set_reason(proto::StopTaskRequest::TASK_COMPLETED);
  base::test::TestFuture<bool> stop_future;
  adapter_.StopTask(task_id, stop_request, stop_future.GetCallback());
  EXPECT_TRUE(stop_future.Get());
  EXPECT_FALSE(actor_service_->GetTask(task_id));
  EXPECT_EQ(observed_final_state, ActorTask::State::kFinished);
}

TEST_F(ActorKeyedServiceAdapterTest, StopTaskMapsStoppedReasonsToTaskStates) {
  const struct {
    proto::StopTaskRequest::Reason proto_reason;
    ActorTask::StoppedReason expected_stopped_reason;
    ActorTask::State expected_state;
  } kTestCases[] = {
      {proto::StopTaskRequest::USER_CANCELLED,
       ActorTask::StoppedReason::kStoppedByUser, ActorTask::State::kCancelled},
      {proto::StopTaskRequest::TIMEOUT, ActorTask::StoppedReason::kTimeout,
       ActorTask::State::kCancelled},
      {proto::StopTaskRequest::POLICY_ABORT,
       ActorTask::StoppedReason::kAbortedByPolicy, ActorTask::State::kFailed},
  };

  for (const auto& test_case : kTestCases) {
    base::test::TestFuture<TaskId, proto::StartTaskResponse> start_future;
    adapter_.StartTask(proto::StartTaskRequest(), start_future.GetCallback());
    TaskId task_id = std::get<0>(start_future.Get());

    std::optional<ActorTask::StoppedReason> observed_stopped_reason;
    ActorTask::State observed_final_state = ActorTask::State::kCreated;
    base::CallbackListSubscription subscription =
        actor_service_->AddTaskStateChangedCallback(base::BindRepeating(
            [](std::optional<ActorTask::StoppedReason>* out_reason,
               ActorTask::State* out_state, ActorTask& task) {
              *out_reason = task.stopped_reason();
              *out_state = task.GetState();
            },
            &observed_stopped_reason, &observed_final_state));

    proto::StopTaskRequest stop_request;
    stop_request.set_reason(test_case.proto_reason);
    base::test::TestFuture<bool> stop_future;
    adapter_.StopTask(task_id, stop_request, stop_future.GetCallback());
    EXPECT_TRUE(stop_future.Get());
    EXPECT_EQ(observed_stopped_reason, test_case.expected_stopped_reason);
    EXPECT_EQ(observed_final_state, test_case.expected_state);
  }
}

TEST_F(ActorKeyedServiceAdapterTest, StopTaskReturnsFalseForUnknownTask) {
  base::test::TestFuture<bool> stop_future;
  adapter_.StopTask(TaskId(9999), proto::StopTaskRequest(),
                    stop_future.GetCallback());
  EXPECT_FALSE(stop_future.Get());
}

TEST_F(ActorKeyedServiceAdapterTest, StopTaskDestroysCreatedHeadlessSurface) {
  auto allow_headless = SetSupportsHeadlessSurfaceCreationForTesting(true);
  proto::StartTaskRequest request;
  request.add_target_surfaces()->set_execution_mode(
      proto::TargetSurface::HEADLESS);
  base::test::TestFuture<TaskId, proto::StartTaskResponse> start_future;
  adapter_.StartTask(request, start_future.GetCallback());
  const auto& [task_id, response] = start_future.Get();
  ASSERT_EQ(response.bound_surfaces_size(), 1);
  const ActorSurfaceHandle handle =
      ActorSurfaceHandle::FromRawValue(response.bound_surfaces(0).tab_id());
  ASSERT_TRUE(actor_service_->GetSurfaceRegistry().Get(handle));

  base::test::TestFuture<bool> stop_future;
  adapter_.StopTask(task_id, proto::StopTaskRequest(),
                    stop_future.GetCallback());
  // ActorKeyedService destroys the surface before StopTask() returns.
  EXPECT_FALSE(actor_service_->GetSurfaceRegistry().Get(handle));
  EXPECT_TRUE(stop_future.Get());
}

// Stopping task A destroys the headless surface that StartTask() created for
// it. Task A has released that surface and task B acts on it, so destroying it
// stops B. The nested
// NotifyTaskStateChanged() call for B destroys B's own headless surface while
// A's surface is still alive.
TEST_F(ActorKeyedServiceAdapterTest,
       StopTaskStopsOtherTaskActingOnItsHeadlessSurface) {
  auto allow_headless = SetSupportsHeadlessSurfaceCreationForTesting(true);
  auto start_headless_task = [this] {
    proto::StartTaskRequest request;
    request.add_target_surfaces()->set_execution_mode(
        proto::TargetSurface::HEADLESS);
    base::test::TestFuture<TaskId, proto::StartTaskResponse> future;
    adapter_.StartTask(request, future.GetCallback());
    return future.Take();
  };
  auto [task_a, response_a] = start_headless_task();
  auto [task_b, response_b] = start_headless_task();
  ASSERT_EQ(response_a.bound_surfaces_size(), 1);
  ASSERT_EQ(response_b.bound_surfaces_size(), 1);
  const ActorSurfaceHandle surface_a =
      ActorSurfaceHandle::FromRawValue(response_a.bound_surfaces(0).tab_id());
  const ActorSurfaceHandle surface_b =
      ActorSurfaceHandle::FromRawValue(response_b.bound_surfaces(0).tab_id());

  actor_service_->GetTask(task_a)->RemoveActorSurface(surface_a);

  // An action for task B that targets task A's surface. Act() adds that
  // surface to B.
  proto::PerformActionsRequest act_request;
  auto* navigate = act_request.add_actions()->mutable_navigate();
  navigate->set_tab_id(surface_a.raw_value());
  navigate->set_url("https://example.com/");
  adapter_.Act(task_b, act_request, base::DoNothing());
  ASSERT_TRUE(actor_service_->GetTask(task_b)->HasActorSurface(surface_a));

  std::optional<ActorTask::StoppedReason> task_b_stopped_reason;
  bool surface_a_alive_when_task_b_stopped = false;
  base::CallbackListSubscription subscription =
      actor_service_->AddTaskStateChangedCallback(
          base::BindLambdaForTesting([&, task_b_id = task_b](ActorTask& task) {
            if (task.id() != task_b_id || !task.IsCompleted()) {
              return;
            }
            task_b_stopped_reason = task.stopped_reason();
            surface_a_alive_when_task_b_stopped =
                actor_service_->GetSurfaceRegistry().Get(surface_a) != nullptr;
          }));

  proto::StopTaskRequest stop_request;
  stop_request.set_reason(proto::StopTaskRequest::TASK_COMPLETED);
  base::test::TestFuture<bool> stop_future;
  adapter_.StopTask(task_a, stop_request, stop_future.GetCallback());

  EXPECT_EQ(task_b_stopped_reason, ActorTask::StoppedReason::kTabDetached);
  EXPECT_TRUE(surface_a_alive_when_task_b_stopped);
  EXPECT_FALSE(actor_service_->GetTask(task_b));
  // Both surfaces are gone before StopTask() returns. Only the nested
  // NotifyTaskStateChanged() call for B destroys B's surface.
  EXPECT_FALSE(actor_service_->GetSurfaceRegistry().Get(surface_a));
  EXPECT_FALSE(actor_service_->GetSurfaceRegistry().Get(surface_b));
  EXPECT_TRUE(stop_future.Get());
}

TEST_F(ActorKeyedServiceAdapterTest, PauseTaskMapsReasonsToPausedStates) {
  const struct {
    const char* name;
    proto::PauseTaskRequest::Reason proto_reason;
    ActorTask::State expected_state;
    std::optional<ActorTask::InterruptReason> expected_interrupt_reason;
    bool expected_under_user_control;
  } kTestCases[] = {
      {"ReasonUnspecified", proto::PauseTaskRequest::REASON_UNSPECIFIED,
       ActorTask::State::kPausedByActor, std::nullopt, true},
      {"UserRequested", proto::PauseTaskRequest::USER_REQUESTED,
       ActorTask::State::kPausedByUser, std::nullopt, true},
      {"YieldToUser", proto::PauseTaskRequest::YIELD_TO_USER,
       ActorTask::State::kPausedByActor, std::nullopt, true},
      {"AwaitingUserConfirmation",
       proto::PauseTaskRequest::AWAITING_USER_CONFIRMATION,
       ActorTask::State::kWaitingOnUser,
       ActorTask::InterruptReason::kWaitingUserConfirmation, false},
  };

  for (const auto& test_case : kTestCases) {
    SCOPED_TRACE(test_case.name);
    base::test::TestFuture<TaskId, proto::StartTaskResponse> start_future;
    adapter_.StartTask(proto::StartTaskRequest(), start_future.GetCallback());
    TaskId task_id = std::get<0>(start_future.Get());

    proto::PauseTaskRequest pause_request;
    pause_request.set_reason(test_case.proto_reason);
    base::test::TestFuture<proto::PauseTaskResponse> pause_future;
    adapter_.PauseTask(task_id, pause_request, pause_future.GetCallback());
    EXPECT_EQ(pause_future.Get().status(), proto::PauseTaskResponse::STATUS_OK);

    ActorTask* task = actor_service_->GetTask(task_id);
    ASSERT_TRUE(task);
    EXPECT_EQ(task->GetState(), test_case.expected_state);
    EXPECT_EQ(task->GetInterruptReason(), test_case.expected_interrupt_reason);
    EXPECT_EQ(task->IsUnderUserControl(),
              test_case.expected_under_user_control);
  }
}

TEST_F(ActorKeyedServiceAdapterTest,
       PauseTaskRejectsDuplicateConfirmationWaitButAllowsUserPause) {
  base::test::TestFuture<TaskId, proto::StartTaskResponse> start_future;
  adapter_.StartTask(proto::StartTaskRequest(), start_future.GetCallback());
  TaskId task_id = std::get<0>(start_future.Get());

  proto::PauseTaskRequest confirm_pause;
  confirm_pause.set_reason(proto::PauseTaskRequest::AWAITING_USER_CONFIRMATION);
  base::test::TestFuture<proto::PauseTaskResponse> first_pause_future;
  adapter_.PauseTask(task_id, confirm_pause, first_pause_future.GetCallback());
  ASSERT_EQ(first_pause_future.Get().status(),
            proto::PauseTaskResponse::STATUS_OK);

  base::test::TestFuture<proto::PauseTaskResponse> second_pause_future;
  adapter_.PauseTask(task_id, confirm_pause, second_pause_future.GetCallback());
  EXPECT_EQ(second_pause_future.Get().status(),
            proto::PauseTaskResponse::STATUS_FAILED);
  EXPECT_EQ(actor_service_->GetTask(task_id)->GetState(),
            ActorTask::State::kWaitingOnUser);

  // A user-requested pause still pauses a task waiting on confirmation.
  proto::PauseTaskRequest user_pause;
  user_pause.set_reason(proto::PauseTaskRequest::USER_REQUESTED);
  base::test::TestFuture<proto::PauseTaskResponse> user_pause_future;
  adapter_.PauseTask(task_id, user_pause, user_pause_future.GetCallback());
  EXPECT_EQ(user_pause_future.Get().status(),
            proto::PauseTaskResponse::STATUS_OK);
  EXPECT_EQ(actor_service_->GetTask(task_id)->GetState(),
            ActorTask::State::kPausedByUser);

  // `Pause()` leaves `interrupt_reason_` populated as
  // `kWaitingUserConfirmation`; resuming must still go through `Resume()`
  // rather than `Uninterrupt()` (which no-ops outside `kWaitingOnUser`).
  proto::ResumeTaskRequest resume_request;
  resume_request.mutable_observation_config()->set_level(
      proto::ObservationConfig::OBSERVATION_LEVEL_STATUS_ONLY);
  base::test::TestFuture<proto::ResumeTaskResponse> resume_future;
  adapter_.ResumeTask(task_id, resume_request, resume_future.GetCallback());
  EXPECT_EQ(resume_future.Get().status(), proto::ResumeTaskResponse::STATUS_OK);
  EXPECT_EQ(actor_service_->GetTask(task_id)->GetState(),
            ActorTask::State::kReflecting);
}

TEST_F(ActorKeyedServiceAdapterTest,
       ActDuringConfirmationWaitReturnsTaskPausedByUser) {
  std::unique_ptr<tabs::MockTabInterface> mock_tab =
      CreateMockTab(/*contents=*/nullptr);
  proto::StartTaskRequest start_request;
  proto::TargetSurface* surface = start_request.add_target_surfaces();
  surface->set_tab_id(
      ActorSurfaceHandle::From(mock_tab->GetHandle()).raw_value());
  surface->set_execution_mode(proto::TargetSurface::HEADED);

  base::test::TestFuture<TaskId, proto::StartTaskResponse> start_future;
  adapter_.StartTask(start_request, start_future.GetCallback());
  const auto& [task_id, start_response] = start_future.Get();
  ASSERT_EQ(start_response.status(), proto::StartTaskResponse::STATUS_OK);

  proto::PauseTaskRequest confirm_pause;
  confirm_pause.set_reason(proto::PauseTaskRequest::AWAITING_USER_CONFIRMATION);
  base::test::TestFuture<proto::PauseTaskResponse> pause_future;
  adapter_.PauseTask(task_id, confirm_pause, pause_future.GetCallback());
  ASSERT_EQ(pause_future.Get().status(), proto::PauseTaskResponse::STATUS_OK);

  ActorJournalRecorder recorder(actor_service_->GetJournal());
  proto::PerformActionsRequest act_request;
  act_request.add_actions()->mutable_wait()->set_wait_time_ms(0);
  base::test::TestFuture<proto::PerformActionsResponse> act_future;
  adapter_.Act(task_id, act_request, act_future.GetCallback());
  const proto::PerformActionsResponse& act_response = act_future.Get();
  EXPECT_EQ(act_response.status(),
            proto::PerformActionsResponse::STATUS_TASK_PAUSED_BY_USER);
  EXPECT_FALSE(act_response.has_failed_action_index());
  EXPECT_TRUE(act_response.observations().empty());
  EXPECT_TRUE(recorder.GetEntries("TabObservationController").empty());
}

TEST_F(ActorKeyedServiceAdapterTest,
       ResumeTaskFailsForNonConfirmationInterrupt) {
  base::test::TestFuture<TaskId, proto::StartTaskResponse> start_future;
  adapter_.StartTask(proto::StartTaskRequest(), start_future.GetCallback());
  TaskId task_id = std::get<0>(start_future.Get());
  ActorTask* task = actor_service_->GetTask(task_id);
  ASSERT_TRUE(task);

  task->Interrupt(/*retain_user_control=*/false,
                  ActorTask::InterruptReason::kUnknownReason);
  ASSERT_EQ(task->GetState(), ActorTask::State::kWaitingOnUser);

  base::test::TestFuture<proto::ResumeTaskResponse> resume_future;
  adapter_.ResumeTask(task_id, proto::ResumeTaskRequest(),
                      resume_future.GetCallback());
  EXPECT_EQ(resume_future.Get().status(),
            proto::ResumeTaskResponse::STATUS_FAILED);
  EXPECT_EQ(task->GetState(), ActorTask::State::kWaitingOnUser);
}

TEST_F(ActorKeyedServiceAdapterTest, ResumeTaskFailsForUserControlInterrupt) {
  base::test::TestFuture<TaskId, proto::StartTaskResponse> start_future;
  adapter_.StartTask(proto::StartTaskRequest(), start_future.GetCallback());
  TaskId task_id = std::get<0>(start_future.Get());
  ActorTask* task = actor_service_->GetTask(task_id);
  ASSERT_TRUE(task);

  task->Interrupt(/*retain_user_control=*/true,
                  ActorTask::InterruptReason::kWaitingUserInput);
  ASSERT_EQ(task->GetState(), ActorTask::State::kWaitingOnUser);
  ASSERT_TRUE(task->IsUnderUserControl());

  base::test::TestFuture<proto::ResumeTaskResponse> resume_future;
  adapter_.ResumeTask(task_id, proto::ResumeTaskRequest(),
                      resume_future.GetCallback());
  EXPECT_EQ(resume_future.Get().status(),
            proto::ResumeTaskResponse::STATUS_FAILED);
  EXPECT_EQ(task->GetState(), ActorTask::State::kWaitingOnUser);
  EXPECT_TRUE(task->IsUnderUserControl());
  EXPECT_EQ(task->GetInterruptReason(),
            ActorTask::InterruptReason::kWaitingUserInput);
}

TEST_F(ActorKeyedServiceAdapterTest, ResumeTaskUninterruptsConfirmationWait) {
  base::test::TestFuture<TaskId, proto::StartTaskResponse> start_future;
  adapter_.StartTask(proto::StartTaskRequest(), start_future.GetCallback());
  TaskId task_id = std::get<0>(start_future.Get());

  proto::PauseTaskRequest confirm_pause;
  confirm_pause.set_reason(proto::PauseTaskRequest::AWAITING_USER_CONFIRMATION);
  base::test::TestFuture<proto::PauseTaskResponse> pause_future;
  adapter_.PauseTask(task_id, confirm_pause, pause_future.GetCallback());
  ASSERT_EQ(pause_future.Get().status(), proto::PauseTaskResponse::STATUS_OK);

  proto::ResumeTaskRequest resume_request;
  resume_request.mutable_observation_config()->set_level(
      proto::ObservationConfig::OBSERVATION_LEVEL_STATUS_ONLY);
  base::test::TestFuture<proto::ResumeTaskResponse> resume_future;
  adapter_.ResumeTask(task_id, resume_request, resume_future.GetCallback());

  EXPECT_EQ(resume_future.Get().status(), proto::ResumeTaskResponse::STATUS_OK);
  ActorTask* task = actor_service_->GetTask(task_id);
  ASSERT_TRUE(task);
  EXPECT_EQ(task->GetState(), ActorTask::State::kReflecting);
  EXPECT_FALSE(task->GetInterruptReason().has_value());
}

TEST_F(ActorKeyedServiceAdapterTest,
       ResumeTaskRestoresActingWhenActionInFlight) {
  base::test::TestFuture<TaskId, proto::StartTaskResponse> start_future;
  adapter_.StartTask(proto::StartTaskRequest(), start_future.GetCallback());
  TaskId task_id = std::get<0>(start_future.Get());
  ActorTask* task = actor_service_->GetTask(task_id);
  ASSERT_TRUE(task);

  std::vector<std::unique_ptr<ToolRequest>> actions;
  base::test::TestFuture<DeprecatedToolCallback> on_invoke_future;
  actions.push_back(std::make_unique<FakeToolRequest>(
      base::BindLambdaForTesting([&](DeprecatedToolCallback callback) {
        on_invoke_future.SetValue(std::move(callback));
      }),
      /*on_destroy=*/base::DoNothing()));

  ActResultFuture act_future;
  task->Act(std::move(actions), act_future.GetCallback());
  ASSERT_TRUE(on_invoke_future.Wait());
  ASSERT_TRUE(task->GetExecutionEngine().IsExecutingActCall());

  proto::PauseTaskRequest confirm_pause;
  confirm_pause.set_reason(proto::PauseTaskRequest::AWAITING_USER_CONFIRMATION);
  base::test::TestFuture<proto::PauseTaskResponse> pause_future;
  adapter_.PauseTask(task_id, confirm_pause, pause_future.GetCallback());
  ASSERT_EQ(pause_future.Get().status(), proto::PauseTaskResponse::STATUS_OK);
  ASSERT_EQ(task->GetState(), ActorTask::State::kWaitingOnUser);
  ASSERT_TRUE(task->GetExecutionEngine().IsExecutingActCall());

  proto::ResumeTaskRequest resume_request;
  resume_request.mutable_observation_config()->set_level(
      proto::ObservationConfig::OBSERVATION_LEVEL_STATUS_ONLY);
  base::test::TestFuture<proto::ResumeTaskResponse> resume_future;
  adapter_.ResumeTask(task_id, resume_request, resume_future.GetCallback());

  EXPECT_EQ(resume_future.Get().status(), proto::ResumeTaskResponse::STATUS_OK);
  EXPECT_EQ(task->GetState(), ActorTask::State::kActing);
  EXPECT_FALSE(task->GetInterruptReason().has_value());

  std::move(on_invoke_future.Take()).Run(MakeOkResult());
  ASSERT_TRUE(act_future.Wait());
}

TEST_F(ActorKeyedServiceAdapterTest,
       PauseTaskReturnsFalseForUnknownOrAlreadyPausedTask) {
  base::test::TestFuture<proto::PauseTaskResponse> unknown_future;
  adapter_.PauseTask(TaskId(9999), proto::PauseTaskRequest(),
                     unknown_future.GetCallback());
  EXPECT_EQ(unknown_future.Get().status(),
            proto::PauseTaskResponse::STATUS_FAILED);

  base::test::TestFuture<TaskId, proto::StartTaskResponse> start_future;
  adapter_.StartTask(proto::StartTaskRequest(), start_future.GetCallback());
  TaskId task_id = std::get<0>(start_future.Get());

  proto::PauseTaskRequest user_pause_request;
  user_pause_request.set_reason(proto::PauseTaskRequest::USER_REQUESTED);
  base::test::TestFuture<proto::PauseTaskResponse> first_pause_future;
  adapter_.PauseTask(task_id, user_pause_request,
                     first_pause_future.GetCallback());
  EXPECT_EQ(first_pause_future.Get().status(),
            proto::PauseTaskResponse::STATUS_OK);

  proto::PauseTaskRequest actor_pause_request;
  actor_pause_request.set_reason(proto::PauseTaskRequest::YIELD_TO_USER);
  base::test::TestFuture<proto::PauseTaskResponse> second_pause_future;
  adapter_.PauseTask(task_id, actor_pause_request,
                     second_pause_future.GetCallback());
  EXPECT_EQ(second_pause_future.Get().status(),
            proto::PauseTaskResponse::STATUS_FAILED);
  EXPECT_EQ(actor_service_->GetTask(task_id)->GetState(),
            ActorTask::State::kPausedByUser);
}

TEST_F(ActorKeyedServiceAdapterTest,
       ResumeTaskResumesPausedTaskClearsTakeoverResultAndObservesSurface) {
  ScopedHeadlessActorSurface headless =
      actor_service_->CreateHeadlessActorSurface();
  const ActorSurfaceHandle actor_surface_handle =
      headless.actor_surface_handle();

  proto::StartTaskRequest start_request;
  proto::TargetSurface* target = start_request.add_target_surfaces();
  target->set_tab_id(actor_surface_handle.raw_value());
  target->set_execution_mode(proto::TargetSurface::HEADLESS);
  base::test::TestFuture<TaskId, proto::StartTaskResponse> start_future;
  adapter_.StartTask(start_request, start_future.GetCallback());
  TaskId task_id = std::get<0>(start_future.Get());

  proto::PauseTaskRequest pause_request;
  pause_request.set_reason(proto::PauseTaskRequest::USER_REQUESTED);
  base::test::TestFuture<proto::PauseTaskResponse> pause_future;
  adapter_.PauseTask(task_id, pause_request, pause_future.GetCallback());
  ASSERT_EQ(pause_future.Get().status(), proto::PauseTaskResponse::STATUS_OK);

  ActorTask* task = actor_service_->GetTask(task_id);
  ASSERT_TRUE(task);
  task->GetExecutionEngine().set_user_take_over_result(
      mojom::ActionResultCode::kOk);
  ASSERT_TRUE(task->GetExecutionEngine().user_take_over_result().has_value());

  proto::ResumeTaskRequest resume_request;
  resume_request.mutable_observation_config()->set_level(
      proto::ObservationConfig::OBSERVATION_LEVEL_STATUS_ONLY);
  base::test::TestFuture<proto::ResumeTaskResponse> resume_future;
  adapter_.ResumeTask(task_id, resume_request, resume_future.GetCallback());

  const proto::ResumeTaskResponse& response = resume_future.Get();
  EXPECT_EQ(response.status(), proto::ResumeTaskResponse::STATUS_OK);
  EXPECT_EQ(task->GetState(), ActorTask::State::kReflecting);
  EXPECT_FALSE(task->GetExecutionEngine().user_take_over_result().has_value());
  ASSERT_EQ(response.observations_size(), 1);
  EXPECT_EQ(response.observations(0).tab_id(),
            actor_surface_handle.raw_value());
}

TEST_F(ActorKeyedServiceAdapterTest, ResumeTaskFailsForUnknownOrUnpausedTask) {
  base::test::TestFuture<proto::ResumeTaskResponse> unknown_future;
  adapter_.ResumeTask(TaskId(9999), proto::ResumeTaskRequest(),
                      unknown_future.GetCallback());
  EXPECT_EQ(unknown_future.Get().status(),
            proto::ResumeTaskResponse::STATUS_FAILED);

  base::test::TestFuture<TaskId, proto::StartTaskResponse> start_future;
  adapter_.StartTask(proto::StartTaskRequest(), start_future.GetCallback());
  TaskId task_id = std::get<0>(start_future.Get());

  base::test::TestFuture<proto::ResumeTaskResponse> unpaused_future;
  adapter_.ResumeTask(task_id, proto::ResumeTaskRequest(),
                      unpaused_future.GetCallback());
  EXPECT_EQ(unpaused_future.Get().status(),
            proto::ResumeTaskResponse::STATUS_FAILED);
}

TEST_F(ActorKeyedServiceAdapterTest,
       BuildResumeTaskResponseMapsStatusAndObservations) {
  optimization_guide::proto::ActionsResult failed_result;
  failed_result.set_action_result(
      static_cast<int32_t>(mojom::ActionResultCode::kTaskWentAway));
  proto::ResumeTaskResponse failed_response =
      BuildResumeTaskResponse(failed_result, nullptr);
  EXPECT_EQ(failed_response.status(), proto::ResumeTaskResponse::STATUS_FAILED);
  EXPECT_TRUE(failed_response.observations().empty());

  optimization_guide::proto::ActionsResult ok_result;
  ok_result.set_action_result(
      static_cast<int32_t>(mojom::ActionResultCode::kOk));
  optimization_guide::proto::TabObservation* tab_obs = ok_result.add_tabs();
  tab_obs->set_id(15);
  tab_obs->set_result(
      optimization_guide::proto::TabObservation::TAB_OBSERVATION_OK);
  tab_obs->set_screenshot("png_bytes");
  tab_obs->set_screenshot_mime_type("image/png");
  tab_obs->mutable_annotated_page_content()->mutable_main_frame_data()->set_url(
      "https://example.com/resumed");

  proto::ResumeTaskResponse full_response =
      BuildResumeTaskResponse(ok_result, nullptr);
  EXPECT_EQ(full_response.status(), proto::ResumeTaskResponse::STATUS_OK);
  ASSERT_EQ(full_response.observations_size(), 1);
  EXPECT_EQ(full_response.observations(0).tab_id(), 15);
  EXPECT_EQ(full_response.observations(0).current_url(),
            "https://example.com/resumed");
  EXPECT_EQ(full_response.observations(0).screenshot_data().inline_data(),
            "png_bytes");
  EXPECT_TRUE(
      full_response.observations(0).has_inline_annotated_page_content());

  proto::ObservationConfig none_config;
  none_config.set_level(proto::ObservationConfig::OBSERVATION_LEVEL_NONE);
  proto::ResumeTaskResponse none_response =
      BuildResumeTaskResponse(ok_result, &none_config);
  EXPECT_EQ(none_response.status(), proto::ResumeTaskResponse::STATUS_OK);
  EXPECT_TRUE(none_response.observations().empty());
}

TEST_F(ActorKeyedServiceAdapterTest, ActRejectsUnknownTask) {
  proto::PerformActionsRequest unknown_request;
  unknown_request.add_actions()->mutable_wait()->set_wait_time_ms(0);

  base::test::TestFuture<proto::PerformActionsResponse> unknown_future;
  adapter_.Act(TaskId(9999), unknown_request, unknown_future.GetCallback());
  EXPECT_EQ(unknown_future.Get().status(),
            proto::PerformActionsResponse::STATUS_TAB_DISCONNECTED);
  EXPECT_EQ(unknown_future.Get().action_status_code(),
            static_cast<int32_t>(mojom::ActionResultCode::kTaskWentAway));
}

TEST_F(ActorKeyedServiceAdapterTest, ActRejectsInvalidActionArguments) {
  proto::StartTaskRequest start_request;
  base::test::TestFuture<TaskId, proto::StartTaskResponse> start_future;
  adapter_.StartTask(start_request, start_future.GetCallback());
  TaskId task_id = std::get<0>(start_future.Get());

  proto::PerformActionsRequest request;
  request.add_actions()->mutable_click()->set_tab_id(1);

  base::test::TestFuture<proto::PerformActionsResponse> act_future;
  adapter_.Act(task_id, request, act_future.GetCallback());

  const auto& response = act_future.Get();
  EXPECT_EQ(response.status(),
            proto::PerformActionsResponse::STATUS_ACTION_FAILED);
  EXPECT_EQ(response.action_status_code(),
            static_cast<int32_t>(mojom::ActionResultCode::kClickMissingTarget));
  EXPECT_EQ(response.failed_action_index(), 0);
}

TEST_F(ActorKeyedServiceAdapterTest, ActExecutesWaitActionAndBuildsResult) {
  proto::StartTaskRequest start_request;
  base::test::TestFuture<TaskId, proto::StartTaskResponse> start_future;
  adapter_.StartTask(start_request, start_future.GetCallback());
  TaskId task_id = std::get<0>(start_future.Get());

  proto::PerformActionsRequest request;
  request.add_actions()->mutable_wait()->set_wait_time_ms(0);

  base::test::TestFuture<proto::PerformActionsResponse> act_future;
  adapter_.Act(task_id, request, act_future.GetCallback());

  const auto& response = act_future.Get();
  EXPECT_EQ(response.status(), proto::PerformActionsResponse::STATUS_OK);
  EXPECT_EQ(response.action_status_code(),
            static_cast<int32_t>(mojom::ActionResultCode::kOk));
  EXPECT_FALSE(response.has_failed_action_index());
}

TEST_F(ActorKeyedServiceAdapterTest,
       BuildActionsProtoMapsActionsAndAgentContainerConfig) {
  proto::PerformActionsRequest request;
  request.add_actions()->mutable_wait()->set_wait_time_ms(10);
  // Observation skipping is controlled dynamically by the post-action callback
  // in `Act()`, not via `Actions.skip_async_observation_collection`.
  request.mutable_observation_config()->set_level(
      proto::ObservationConfig::OBSERVATION_LEVEL_NONE);
  request.mutable_agent_container_config()
      ->add_location_rules()
      ->mutable_location()
      ->mutable_site()
      ->set_domain("example.com");

  optimization_guide::proto::Actions actions =
      BuildActionsProto(TaskId(8), request);
  EXPECT_EQ(actions.task_id(), 8);
  ASSERT_EQ(actions.actions_size(), 1);
  EXPECT_FALSE(actions.has_skip_async_observation_collection());
  EXPECT_EQ(actions.task_metadata()
                .security()
                .agent_container_config()
                .location_rules_size(),
            1);
}

TEST_F(ActorKeyedServiceAdapterTest,
       BuildPerformActionsResponseMapsStatusAndObservations) {
  optimization_guide::proto::ActionsResult result;
  result.set_action_result(
      static_cast<int32_t>(mojom::ActionResultCode::kUrlBlocked));
  result.set_index_of_failed_action(2);
  result.add_extra_information("step 0 ok");

  optimization_guide::proto::TabObservation* tab_obs = result.add_tabs();
  tab_obs->set_id(15);
  tab_obs->set_result(
      optimization_guide::proto::TabObservation::TAB_OBSERVATION_OK);
  tab_obs->set_screenshot("png_bytes");
  tab_obs->set_screenshot_mime_type("image/png");
  optimization_guide::proto::FrameData* main_frame =
      tab_obs->mutable_annotated_page_content()->mutable_main_frame_data();
  main_frame->set_url("https://example.com/checkout");

  proto::PerformActionsResponse full_response =
      BuildPerformActionsResponse(result, nullptr);
  EXPECT_EQ(full_response.status(),
            proto::PerformActionsResponse::STATUS_SECURITY_VIOLATION);
  ASSERT_TRUE(full_response.has_failed_action_index());
  EXPECT_EQ(full_response.failed_action_index(), 2);
  ASSERT_EQ(full_response.extra_information_size(), 1);
  EXPECT_EQ(full_response.extra_information(0), "step 0 ok");
  ASSERT_EQ(full_response.observations_size(), 1);
  EXPECT_EQ(full_response.observations(0).tab_id(), 15);
  EXPECT_EQ(full_response.observations(0).status(),
            proto::BrowserObservation::STATUS_OBSERVED);
  EXPECT_EQ(full_response.observations(0).current_url(),
            "https://example.com/checkout");
  ASSERT_TRUE(full_response.observations(0).has_screenshot_data());
  EXPECT_EQ(full_response.observations(0).screenshot_data().inline_data(),
            "png_bytes");
  EXPECT_EQ(full_response.observations(0).screenshot_data().mime_type(),
            "image/png");
  EXPECT_TRUE(
      full_response.observations(0).has_inline_annotated_page_content());

  proto::ObservationConfig screenshot_only_config;
  screenshot_only_config.set_level(
      proto::ObservationConfig::OBSERVATION_LEVEL_SCREENSHOT_ONLY);
  proto::PerformActionsResponse screenshot_only_response =
      BuildPerformActionsResponse(result, &screenshot_only_config);
  ASSERT_EQ(screenshot_only_response.observations_size(), 1);
  EXPECT_EQ(
      screenshot_only_response.observations(0).screenshot_data().inline_data(),
      "png_bytes");
  EXPECT_FALSE(screenshot_only_response.observations(0)
                   .has_inline_annotated_page_content());

  proto::ObservationConfig apc_only_config;
  apc_only_config.set_level(
      proto::ObservationConfig::OBSERVATION_LEVEL_APC_ONLY);
  proto::PerformActionsResponse apc_only_response =
      BuildPerformActionsResponse(result, &apc_only_config);
  ASSERT_EQ(apc_only_response.observations_size(), 1);
  EXPECT_FALSE(apc_only_response.observations(0).has_screenshot_data());
  EXPECT_TRUE(
      apc_only_response.observations(0).has_inline_annotated_page_content());

  proto::ObservationConfig status_only_config;
  status_only_config.set_level(
      proto::ObservationConfig::OBSERVATION_LEVEL_STATUS_ONLY);
  proto::PerformActionsResponse status_only_response =
      BuildPerformActionsResponse(result, &status_only_config);
  ASSERT_EQ(status_only_response.observations_size(), 1);
  EXPECT_EQ(status_only_response.observations(0).tab_id(), 15);
  EXPECT_EQ(status_only_response.observations(0).status(),
            proto::BrowserObservation::STATUS_OBSERVED);
  EXPECT_EQ(status_only_response.observations(0).current_url(),
            "https://example.com/checkout");
  EXPECT_EQ(status_only_response.observations(0).screenshot_case(),
            proto::BrowserObservation::SCREENSHOT_NOT_SET);
  EXPECT_EQ(status_only_response.observations(0).page_content_case(),
            proto::BrowserObservation::PAGE_CONTENT_NOT_SET);

  proto::ObservationConfig none_config;
  none_config.set_level(proto::ObservationConfig::OBSERVATION_LEVEL_NONE);
  proto::PerformActionsResponse none_response =
      BuildPerformActionsResponse(result, &none_config);
  EXPECT_TRUE(none_response.observations().empty());
}

TEST_F(ActorKeyedServiceAdapterTest,
       BuildPerformActionsResponseMapsObservationErrors) {
  optimization_guide::proto::ActionsResult result;
  result.set_action_result(static_cast<int32_t>(mojom::ActionResultCode::kOk));

  optimization_guide::proto::TabObservation* crashed_tab = result.add_tabs();
  crashed_tab->set_id(10);
  crashed_tab->set_result(
      optimization_guide::proto::TabObservation::TAB_OBSERVATION_PAGE_CRASHED);

  optimization_guide::proto::TabObservation* timeout_tab = result.add_tabs();
  timeout_tab->set_id(20);
  timeout_tab->set_result(
      optimization_guide::proto::TabObservation::TAB_OBSERVATION_FETCH_ERROR);
  timeout_tab->set_screenshot_result(
      optimization_guide::proto::TabObservation::SCREENSHOT_TIMEOUT);
  timeout_tab->set_annotated_page_content_result(
      optimization_guide::proto::TabObservation::ANNOTATED_PAGE_CONTENT_ERROR);

  optimization_guide::proto::TabObservation* unset_fetch_error_tab =
      result.add_tabs();
  unset_fetch_error_tab->set_id(30);
  unset_fetch_error_tab->set_result(
      optimization_guide::proto::TabObservation::TAB_OBSERVATION_FETCH_ERROR);

  proto::PerformActionsResponse response =
      BuildPerformActionsResponse(result, nullptr);
  ASSERT_EQ(response.observations_size(), 3);
  EXPECT_EQ(response.observations(0).tab_id(), 10);
  EXPECT_EQ(response.observations(0).status(),
            proto::BrowserObservation::STATUS_PAGE_CRASHED);
  EXPECT_FALSE(response.observations(0).has_screenshot_data());
  EXPECT_FALSE(response.observations(0).has_screenshot_error());

  EXPECT_EQ(response.observations(1).tab_id(), 20);
  EXPECT_EQ(response.observations(1).status(),
            proto::BrowserObservation::STATUS_OBSERVED);
  ASSERT_TRUE(response.observations(1).has_screenshot_error());
  EXPECT_EQ(response.observations(1).screenshot_error().code(),
            proto::ObservationError::CODE_TIMEOUT);
  ASSERT_TRUE(response.observations(1).has_page_content_error());
  EXPECT_EQ(response.observations(1).page_content_error().code(),
            proto::ObservationError::CODE_FAILED);

  EXPECT_EQ(response.observations(2).tab_id(), 30);
  EXPECT_EQ(response.observations(2).status(),
            proto::BrowserObservation::STATUS_OBSERVED);
  ASSERT_TRUE(response.observations(2).has_screenshot_error());
  EXPECT_EQ(response.observations(2).screenshot_error().code(),
            proto::ObservationError::CODE_FAILED);
  ASSERT_TRUE(response.observations(2).has_page_content_error());
  EXPECT_EQ(response.observations(2).page_content_error().code(),
            proto::ObservationError::CODE_FAILED);
}

TEST_F(ActorKeyedServiceAdapterTest,
       ResolveYieldReturnsNotFoundWithoutActiveYield) {
  TaskId task_id = StartTask();

  proto::ResolveYieldRequest request;
  request.set_yield_id("yield-uuid-1");
  request.mutable_credential_selection()->set_denied(true);

  base::test::TestFuture<proto::ResolveYieldResponse> future;
  adapter_.ResolveYield(task_id, request, future.GetCallback());

  ASSERT_TRUE(future.IsReady());
  const proto::ResolveYieldResponse& response = future.Get();
  EXPECT_EQ(response.status(),
            proto::ResolveYieldResponse::STATUS_YIELD_NOT_FOUND_OR_EXPIRED);
  EXPECT_FALSE(response.has_perform_actions());
  EXPECT_TRUE(actor_service_->GetTask(task_id));
}

TEST_F(ActorKeyedServiceAdapterTest,
       AdapterDestructionWithActiveTaskInvalidatesDelegates) {
  auto ephemeral_adapter = std::make_unique<ActorKeyedServiceAdapter>(
      actor_service_, &enterprise_policy_checker_, kTransportSessionId);
  proto::StartTaskRequest request;
  request.mutable_conversation_context()->mutable_gemini()->set_conversation_id(
      "conv-ephemeral");
  base::test::TestFuture<TaskId, proto::StartTaskResponse> start_future;
  ephemeral_adapter->StartTask(request, start_future.GetCallback());

  const auto& [task_id, response] = start_future.Get();
  ASSERT_EQ(response.status(), proto::StartTaskResponse::STATUS_OK);
  ActorTask* task = actor_service_->GetTask(task_id);
  ASSERT_TRUE(task);

  std::unique_ptr<tabs::MockTabInterface> mock_tab =
      CreateMockTab(/*contents=*/nullptr);
  base::WeakPtr<ActorFlowDelegate> flow_delegate =
      GetFlowDelegate(*ephemeral_adapter);
  base::WeakPtr<ActorTaskDelegate> task_delegate =
      GetTaskDelegate(*ephemeral_adapter);
  EXPECT_TRUE(flow_delegate);
  EXPECT_TRUE(task_delegate);
  EXPECT_EQ(task->delegate().get(), task_delegate.get());
  base::test::TestFuture<mojom::ActionResultPtr> add_future;
  task->AddActorSurface(ActorSurfaceHandle::From(mock_tab->GetHandle()),
                        /*stop_task_on_detach=*/true, add_future.GetCallback());
  ephemeral_adapter.reset();
  EXPECT_FALSE(flow_delegate);
  EXPECT_FALSE(task_delegate);
  EXPECT_FALSE(task->delegate());

  EXPECT_TRUE(
      task->HasActorSurface(ActorSurfaceHandle::From(mock_tab->GetHandle())));
  EXPECT_TRUE(add_future.Wait());
  base::RunLoop flush_loop;
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, flush_loop.QuitClosure());
  flush_loop.Run();
}

TEST_F(ActorKeyedServiceAdapterTest,
       ActAllowsFollowUpActAfterUnknownTaskRejection) {
  TaskId task_id = StartTask();

  // Unknown task completes synchronously without wedging future calls on either
  // the unknown ID or an active task.
  proto::PerformActionsRequest wait_request;
  wait_request.add_actions()->mutable_wait()->set_wait_time_ms(0);
  base::test::TestFuture<proto::PerformActionsResponse> first_unknown_future;
  adapter_.Act(TaskId(9999), wait_request, first_unknown_future.GetCallback());
  EXPECT_EQ(first_unknown_future.Get().status(),
            proto::PerformActionsResponse::STATUS_TAB_DISCONNECTED);

  base::test::TestFuture<proto::PerformActionsResponse> second_unknown_future;
  adapter_.Act(TaskId(9999), wait_request, second_unknown_future.GetCallback());
  EXPECT_EQ(second_unknown_future.Get().status(),
            proto::PerformActionsResponse::STATUS_TAB_DISCONNECTED);

  base::test::TestFuture<proto::PerformActionsResponse> ok_future;
  adapter_.Act(task_id, wait_request, ok_future.GetCallback());
  EXPECT_EQ(ok_future.Get().status(), proto::PerformActionsResponse::STATUS_OK);
}

TEST_F(ActorKeyedServiceAdapterTest,
       ActAllowsFollowUpActAfterInvalidActionRejection) {
  TaskId task_id = StartTask();

  // Malformed action completes synchronously without wedging `task_id`.
  proto::PerformActionsRequest invalid_request;
  invalid_request.add_actions()->mutable_click()->set_tab_id(1);
  base::test::TestFuture<proto::PerformActionsResponse> invalid_future;
  adapter_.Act(task_id, invalid_request, invalid_future.GetCallback());
  EXPECT_EQ(invalid_future.Get().status(),
            proto::PerformActionsResponse::STATUS_ACTION_FAILED);
  EXPECT_EQ(invalid_future.Get().action_status_code(),
            static_cast<int32_t>(mojom::ActionResultCode::kClickMissingTarget));

  proto::PerformActionsRequest wait_request;
  wait_request.add_actions()->mutable_wait()->set_wait_time_ms(0);
  base::test::TestFuture<proto::PerformActionsResponse> ok_future;
  adapter_.Act(task_id, wait_request, ok_future.GetCallback());
  EXPECT_EQ(ok_future.Get().status(), proto::PerformActionsResponse::STATUS_OK);
}

TEST_F(ActorKeyedServiceAdapterTest, ActAppliesObservationConfig) {
  ActorJournalRecorder recorder(actor_service_->GetJournal());
  TaskId task_id = StartTask();

  // `OBSERVATION_LEVEL_NONE` skips async observation collection.
  {
    proto::PerformActionsRequest request;
    request.add_actions()->mutable_wait()->set_wait_time_ms(0);
    request.mutable_observation_config()->set_level(
        proto::ObservationConfig::OBSERVATION_LEVEL_NONE);
    base::test::TestFuture<proto::PerformActionsResponse> future;
    adapter_.Act(task_id, request, future.GetCallback());
    EXPECT_EQ(future.Get().status(), proto::PerformActionsResponse::STATUS_OK);
  }

  // `OBSERVATION_LEVEL_FULL` collects async observations.
  {
    proto::PerformActionsRequest request;
    request.add_actions()->mutable_wait()->set_wait_time_ms(0);
    request.mutable_observation_config()->set_level(
        proto::ObservationConfig::OBSERVATION_LEVEL_FULL);
    base::test::TestFuture<proto::PerformActionsResponse> future;
    adapter_.Act(task_id, request, future.GetCallback());
    EXPECT_EQ(future.Get().status(), proto::PerformActionsResponse::STATUS_OK);
  }

  // Absent `observation_config` defaults to collecting async observations.
  {
    proto::PerformActionsRequest request;
    request.add_actions()->mutable_wait()->set_wait_time_ms(0);
    base::test::TestFuture<proto::PerformActionsResponse> future;
    adapter_.Act(task_id, request, future.GetCallback());
    EXPECT_EQ(future.Get().status(), proto::PerformActionsResponse::STATUS_OK);
  }

  std::vector<std::string> recorded_skip_values;
  for (const ActorJournalRecorder::Entry& entry :
       recorder.GetEntries("TabObservationController")) {
    auto it = entry.details.find("skip_async_observation_information");
    if (it != entry.details.end()) {
      recorded_skip_values.push_back(it->second);
    }
  }
  EXPECT_EQ(recorded_skip_values,
            (std::vector<std::string>{"true", "false", "false"}));
}

class ActorKeyedServiceAdapterYieldInvalidationTest
    : public ActorKeyedServiceAdapterTest,
      public testing::WithParamInterface<bool> {
 public:
  ActorKeyedServiceAdapterYieldInvalidationTest()
      : ActorKeyedServiceAdapterTest(
            base::test::TaskEnvironment::TimeSource::DEFAULT,
            GetParam() ? base::test::ScopedFeatureList(
                             kGlicPerformActionsReturnsBeforeStateChange)
                       : base::test::ScopedFeatureList(
                             /*enabled_features=*/{},
                             /*disabled_features=*/
                             {kGlicPerformActionsReturnsBeforeStateChange})) {}
};

TEST_P(ActorKeyedServiceAdapterYieldInvalidationTest,
       ExternalStopInvalidatesPendingYieldImmediately) {
  TaskId task_id = StartTask();
  int resolve_count = 0;
  const std::string yield_id = StartActAndBeginYield(
      task_id, /*wait_time_ms=*/60000, /*observation_config=*/nullptr,
      /*accept_resolve=*/true, &resolve_count);
  ASSERT_FALSE(yield_id.empty());

  actor_service_->StopTask(task_id, ActorTask::StoppedReason::kTabDetached);

  proto::ResolveYieldRequest resolve_request;
  resolve_request.set_yield_id(yield_id);
  base::test::TestFuture<proto::ResolveYieldResponse> resolve_future;
  adapter_.ResolveYield(task_id, resolve_request, resolve_future.GetCallback());
  ASSERT_TRUE(resolve_future.IsReady());
  EXPECT_EQ(resolve_future.Get().status(),
            proto::ResolveYieldResponse::STATUS_YIELD_NOT_FOUND_OR_EXPIRED);
  EXPECT_EQ(resolve_count, 0);
}

TEST_P(ActorKeyedServiceAdapterYieldInvalidationTest,
       ExternalPauseInvalidatesPendingYieldImmediately) {
  TaskId task_id = StartTask();
  int resolve_count = 0;
  const std::string yield_id = StartActAndBeginYield(
      task_id, /*wait_time_ms=*/60000, /*observation_config=*/nullptr,
      /*accept_resolve=*/true, &resolve_count);
  ASSERT_FALSE(yield_id.empty());

  ActorTask* task = actor_service_->GetTask(task_id);
  ASSERT_NE(task, nullptr);
  task->Pause(/*from_actor=*/false);

  proto::ResolveYieldRequest resolve_request;
  resolve_request.set_yield_id(yield_id);
  base::test::TestFuture<proto::ResolveYieldResponse> resolve_future;
  adapter_.ResolveYield(task_id, resolve_request, resolve_future.GetCallback());
  ASSERT_TRUE(resolve_future.IsReady());
  EXPECT_EQ(resolve_future.Get().status(),
            proto::ResolveYieldResponse::STATUS_YIELD_NOT_FOUND_OR_EXPIRED);
  EXPECT_EQ(resolve_count, 0);
}

INSTANTIATE_TEST_SUITE_P(All,
                         ActorKeyedServiceAdapterYieldInvalidationTest,
                         testing::Bool(),
                         [](const testing::TestParamInfo<bool>& info) {
                           return info.param ? "ReturnsBeforeStateChange"
                                             : "ReturnsAfterStateChange";
                         });

TEST_F(ActorKeyedServiceAdapterTest,
       DrainingYieldBypassesTabObservationController) {
  ActorJournalRecorder recorder(actor_service_->GetJournal());
  TaskId task_id = StartTask();

  proto::ObservationConfig full_config;
  full_config.set_level(proto::ObservationConfig::OBSERVATION_LEVEL_FULL);
  ASSERT_FALSE(StartActAndBeginYield(task_id, /*wait_time_ms=*/0, &full_config,
                                     /*accept_resolve=*/false)
                   .empty());

  // While yielded (and draining after invalidation) there is no live responder,
  // so `GetObservationPolicyForAct()` sets `skip_observations = true` and
  // `Act()` returns `PostActionObservationMode::kSkipAll`, bypassing
  // `TabObservationController` completely.
  yield_coordinator().InvalidatePendingYield(task_id);
  ASSERT_TRUE(base::test::RunUntil([&recorder]() {
    return !recorder.GetEntries("PerformActionsFinished").empty();
  }));

  EXPECT_EQ(recorder.GetEntries("PerformActionsFinished").size(), 1u);
  EXPECT_TRUE(recorder.GetEntries("TabObservationController").empty());
}

class ActorKeyedServiceAdapterMockTimeTest
    : public ActorKeyedServiceAdapterTest {
 public:
  ActorKeyedServiceAdapterMockTimeTest()
      : ActorKeyedServiceAdapterTest(
            base::test::TaskEnvironment::TimeSource::MOCK_TIME) {}
};

TEST_F(ActorKeyedServiceAdapterMockTimeTest,
       ResolvedYieldOverridesObservationConfig) {
  ActorJournalRecorder recorder(actor_service_->GetJournal());
  TaskId task_id = StartTask();

  proto::ObservationConfig full_config;
  full_config.set_level(proto::ObservationConfig::OBSERVATION_LEVEL_FULL);
  const std::string yield_id =
      StartActAndBeginYield(task_id, /*wait_time_ms=*/5000, &full_config);
  ASSERT_FALSE(yield_id.empty());

  // Resolving the yield with `OBSERVATION_LEVEL_NONE` dynamically overrides the
  // initial `OBSERVATION_LEVEL_FULL` config for post-action collection.
  proto::ResolveYieldRequest resolve_request;
  resolve_request.set_yield_id(yield_id);
  resolve_request.mutable_observation_config()->set_level(
      proto::ObservationConfig::OBSERVATION_LEVEL_NONE);
  base::test::TestFuture<proto::ResolveYieldResponse> resolve_future;
  adapter_.ResolveYield(task_id, resolve_request, resolve_future.GetCallback());
  EXPECT_FALSE(resolve_future.IsReady());

  task_environment_.FastForwardBy(base::Seconds(5));
  ASSERT_TRUE(resolve_future.Wait());
  EXPECT_EQ(resolve_future.Get().status(),
            proto::ResolveYieldResponse::STATUS_OK);
  EXPECT_EQ(resolve_future.Get().perform_actions().status(),
            proto::PerformActionsResponse::STATUS_OK);

  std::vector<std::string> recorded_skip_values;
  for (const ActorJournalRecorder::Entry& entry :
       recorder.GetEntries("TabObservationController")) {
    auto it = entry.details.find("skip_async_observation_information");
    if (it != entry.details.end()) {
      recorded_skip_values.push_back(it->second);
    }
  }
  EXPECT_EQ(recorded_skip_values, (std::vector<std::string>{"true"}));
}

TEST_F(ActorKeyedServiceAdapterMockTimeTest,
       OverlappingActIsRejectedWithoutClobberingInFlightAct) {
  TaskId task_id = StartTask();

  proto::PerformActionsRequest wait_request;
  wait_request.add_actions()->mutable_wait()->set_wait_time_ms(5000);

  base::test::TestFuture<proto::PerformActionsResponse> first_future;
  adapter_.Act(task_id, wait_request, first_future.GetCallback());
  EXPECT_FALSE(first_future.IsReady());

  base::test::TestFuture<proto::PerformActionsResponse> overlap_future;
  adapter_.Act(task_id, wait_request, overlap_future.GetCallback());
  ASSERT_TRUE(overlap_future.IsReady());
  EXPECT_EQ(overlap_future.Get().status(),
            proto::PerformActionsResponse::STATUS_ACTION_FAILED);
  EXPECT_EQ(
      overlap_future.Get().action_status_code(),
      static_cast<int32_t>(mojom::ActionResultCode::kInvalidTaskStateForAct));

  task_environment_.FastForwardBy(base::Seconds(5));
  ASSERT_TRUE(first_future.Wait());
  EXPECT_EQ(first_future.Get().status(),
            proto::PerformActionsResponse::STATUS_OK);
}

TEST_F(ActorKeyedServiceAdapterMockTimeTest,
       PauseTaskDeliversPausedActResponseAndAllowsResume) {
  TaskId task_id = StartTask();
  proto::PerformActionsRequest wait_request;
  wait_request.add_actions()->mutable_wait()->set_wait_time_ms(5000);
  base::test::TestFuture<proto::PerformActionsResponse> act_future;
  adapter_.Act(task_id, wait_request, act_future.GetCallback());
  task_environment_.FastForwardBy(base::Milliseconds(10));

  base::test::TestFuture<proto::PauseTaskResponse> pause_future;
  proto::PauseTaskRequest pause_request;
  pause_request.set_reason(proto::PauseTaskRequest::USER_REQUESTED);
  adapter_.PauseTask(task_id, pause_request, pause_future.GetCallback());
  EXPECT_EQ(pause_future.Get().status(), proto::PauseTaskResponse::STATUS_OK);

  ASSERT_TRUE(act_future.Wait());
  EXPECT_EQ(act_future.Get().status(),
            proto::PerformActionsResponse::STATUS_TASK_PAUSED_BY_USER);
  // Let the cancelled `ExecutionEngine` completion drain before resuming
  // (see `TODO(b/472322151)` in `ActorTask::OnFinishedAct()`).
  task_environment_.FastForwardBy(base::Milliseconds(10));

  base::test::TestFuture<proto::ResumeTaskResponse> resume_future;
  proto::ResumeTaskRequest resume_request;
  resume_request.mutable_observation_config()->set_level(
      proto::ObservationConfig::OBSERVATION_LEVEL_NONE);
  adapter_.ResumeTask(task_id, resume_request, resume_future.GetCallback());
  ASSERT_TRUE(resume_future.Wait());
  EXPECT_EQ(resume_future.Get().status(), proto::ResumeTaskResponse::STATUS_OK);

  proto::PerformActionsRequest short_wait;
  short_wait.add_actions()->mutable_wait()->set_wait_time_ms(0);
  base::test::TestFuture<proto::PerformActionsResponse> next_future;
  adapter_.Act(task_id, short_wait, next_future.GetCallback());
  ASSERT_TRUE(next_future.Wait());
  EXPECT_EQ(next_future.Get().status(),
            proto::PerformActionsResponse::STATUS_OK);
}

TEST_F(ActorKeyedServiceAdapterMockTimeTest,
       StopTaskDeliversTaskWentAwayActResponse) {
  TaskId task_id = StartTask();
  proto::PerformActionsRequest wait_request;
  wait_request.add_actions()->mutable_wait()->set_wait_time_ms(5000);
  base::test::TestFuture<proto::PerformActionsResponse> act_future;
  adapter_.Act(task_id, wait_request, act_future.GetCallback());
  task_environment_.FastForwardBy(base::Milliseconds(10));

  base::test::TestFuture<bool> stop_future;
  adapter_.StopTask(task_id, proto::StopTaskRequest(),
                    stop_future.GetCallback());
  EXPECT_TRUE(stop_future.Get());

  ASSERT_TRUE(act_future.Wait());
  EXPECT_EQ(act_future.Get().action_status_code(),
            static_cast<int32_t>(mojom::ActionResultCode::kTaskWentAway));
}

TEST_F(ActorKeyedServiceAdapterMockTimeTest,
       DroppedCompletionClosureFailsAndClearsInFlightAct) {
  TaskId task_id = StartTask();

  proto::PerformActionsRequest long_wait;
  long_wait.add_actions()->mutable_wait()->set_wait_time_ms(5000);
  base::test::TestFuture<proto::PerformActionsResponse> first_future;
  adapter_.Act(task_id, long_wait, first_future.GetCallback());
  task_environment_.FastForwardBy(base::Milliseconds(10));

  // Calling `ActorKeyedService::PerformActions()` directly supersedes the
  // adapter's `callback_for_act_` and destroys its completion closure unrun.
  std::vector<std::unique_ptr<ToolRequest>> direct_requests;
  direct_requests.push_back(
      std::make_unique<WaitToolRequest>(base::Milliseconds(0)));
  base::test::TestFuture<std::vector<ToolResultWithLatencyInfo>,
                         TabObservationStrategy>
      direct_future;
  actor_service_->PerformActions(task_id, std::move(direct_requests),
                                 ActorTaskMetadata(), base::OnceClosure(),
                                 direct_future.GetCallback());
  ASSERT_TRUE(direct_future.Wait());
  ASSERT_TRUE(first_future.IsReady());
  EXPECT_EQ(first_future.Get().status(),
            proto::PerformActionsResponse::STATUS_TASK_CANCELLED);
  EXPECT_EQ(first_future.Get().action_status_code(),
            static_cast<int32_t>(mojom::ActionResultCode::kActionsCancelled));
  // Let the superseded 5s wait finish inside `ExecutionEngine` so the
  // follow-up `Act()` proves `yield_coordinator_` cleared the dropped act.
  task_environment_.FastForwardBy(base::Seconds(5));

  proto::PerformActionsRequest short_wait;
  short_wait.add_actions()->mutable_wait()->set_wait_time_ms(0);
  base::test::TestFuture<proto::PerformActionsResponse> next_future;
  adapter_.Act(task_id, short_wait, next_future.GetCallback());
  ASSERT_TRUE(next_future.Wait());
  EXPECT_EQ(next_future.Get().status(),
            proto::PerformActionsResponse::STATUS_OK);
}

class ActorKeyedServiceAdapterCredentialSelectionTest
    : public ActorKeyedServiceAdapterTest {
 public:
  ActorKeyedServiceAdapterCredentialSelectionTest()
      : ActorKeyedServiceAdapterTest(
            base::test::TaskEnvironment::TimeSource::MOCK_TIME,
            MakeEnabledFeatures()) {
    EXPECT_CALL(mock_sync_service_, GetTrackedGaiaId())
        .WillRepeatedly([this]() { return tracked_gaia_id_; });
    yield_adapter_ = std::make_unique<ActorKeyedServiceAdapter>(
        actor_service_, &enterprise_policy_checker_, kTransportSessionId,
        std::make_unique<TabContextItemUploader>(&mock_sync_service_));
  }

  void TearDown() override {
    yield_adapter_.reset();
    ActorKeyedServiceAdapterTest::TearDown();
  }

 protected:
  static base::test::ScopedFeatureList MakeEnabledFeatures() {
    base::test::ScopedFeatureList features;
    features.InitAndEnableFeature(syncer::kSyncEncryptedTabContext);
    return features;
  }

  static std::vector<actor_login::Credential> MakeSampleCredentials() {
    const url::Origin origin = url::Origin::Create(GURL("https://example.com"));
    actor_login::Credential credential;
    credential.id = actor_login::Credential::Id(101);
    credential.username = u"alice@example.com";
    credential.source_site_or_app = u"example.com";
    credential.request_origin = origin;
    credential.type = actor_login::CredentialType::kPassword;
    return {credential};
  }

  TaskId StartYieldTask() {
    base::test::TestFuture<TaskId, proto::StartTaskResponse> future;
    yield_adapter_->StartTask(proto::StartTaskRequest(), future.GetCallback());
    return std::get<0>(future.Get());
  }

  void StartLongWaitAct(
      TaskId task_id,
      base::test::TestFuture<proto::PerformActionsResponse>& act_future,
      int wait_time_ms = 5000) {
    proto::PerformActionsRequest request;
    request.add_actions()->mutable_wait()->set_wait_time_ms(wait_time_ms);
    yield_adapter_->Act(task_id, request, act_future.GetCallback());
    task_environment_.FastForwardBy(base::Milliseconds(10));
  }

  ActorTaskDelegate* GetActiveTaskDelegate(TaskId task_id) {
    ActorTask* task = actor_service_->GetTask(task_id);
    CHECK(task);
    CHECK(task->delegate());
    return task->delegate().get();
  }

  GaiaId tracked_gaia_id_{"test-gaia-id"};
  testing::StrictMock<sync_tab_context::MockTabContextSyncService>
      mock_sync_service_;
  std::unique_ptr<ActorKeyedServiceAdapter> yield_adapter_;
};

TEST_F(ActorKeyedServiceAdapterCredentialSelectionTest,
       CredentialSelectionYieldAndResolveEndToEnd) {
  TaskId task_id = StartYieldTask();
  base::test::TestFuture<proto::PerformActionsResponse> act_future;
  StartLongWaitAct(task_id, act_future);

  const sync_tab_context::ContainerId container_id(
      base::Uuid::GenerateRandomV4());
  std::string uploaded_bytes;
  EXPECT_CALL(mock_sync_service_, CreateContainer())
      .WillOnce(testing::Return(container_id));
  EXPECT_CALL(mock_sync_service_, UploadPageContext(container_id, testing::_,
                                                    testing::_, testing::_))
      .WillOnce(
          [&](const sync_tab_context::ContainerId&, const std::string&,
              std::string payload,
              base::OnceCallback<void(sync_tab_context::UploadOutcome)> cb) {
            uploaded_bytes = std::move(payload);
            std::move(cb).Run(sync_tab_context::UploadOutcome::kSucceeded);
          });

  base::test::TestFuture<webui::mojom::SelectCredentialDialogResponsePtr>
      dialog_future;
  GetActiveTaskDelegate(task_id)->RequestToShowCredentialSelectionDialog(
      task_id, /*icons=*/{}, MakeSampleCredentials(),
      dialog_future.GetCallback());
  ASSERT_TRUE(act_future.Wait());
  EXPECT_EQ(act_future.Get().status(),
            proto::PerformActionsResponse::STATUS_YIELDED_TO_USER);

  proto::CredentialSelectionPicker picker;
  ASSERT_TRUE(picker.ParseFromString(uploaded_bytes));
  ASSERT_EQ(picker.choices_size(), 1);

  proto::ResolveYieldRequest resolve_request;
  resolve_request.set_yield_id(act_future.Get().user_yield().yield_id());
  resolve_request.mutable_credential_selection()->set_opaque_choice_id(
      picker.choices(0).allow_once_choice_id());
  base::test::TestFuture<proto::ResolveYieldResponse> resolve_future;
  yield_adapter_->ResolveYield(task_id, resolve_request,
                               resolve_future.GetCallback());
  ASSERT_TRUE(dialog_future.IsReady());
  EXPECT_EQ(dialog_future.Get()->selected_credential_id, 101);
  EXPECT_EQ(dialog_future.Get()->permission_duration,
            webui::mojom::UserGrantedPermissionDuration::kOneTime);

  task_environment_.FastForwardBy(base::Seconds(5));
  ASSERT_TRUE(resolve_future.Wait());
  EXPECT_EQ(resolve_future.Get().status(),
            proto::ResolveYieldResponse::STATUS_OK);
  EXPECT_EQ(resolve_future.Get().perform_actions().status(),
            proto::PerformActionsResponse::STATUS_OK);
}

TEST_F(ActorKeyedServiceAdapterCredentialSelectionTest,
       PauseTaskDuringUploadAndPendingYieldAllowsResumeAndNextAct) {
  // 1. Pause during in-flight upload.
  {
    TaskId task_id = StartYieldTask();
    base::test::TestFuture<proto::PerformActionsResponse> act_future;
    StartLongWaitAct(task_id, act_future);

    const sync_tab_context::ContainerId container_id(
        base::Uuid::GenerateRandomV4());
    base::OnceCallback<void(sync_tab_context::UploadOutcome)> upload_cb;
    EXPECT_CALL(mock_sync_service_, CreateContainer())
        .WillOnce(testing::Return(container_id));
    EXPECT_CALL(mock_sync_service_, UploadPageContext(container_id, testing::_,
                                                      testing::_, testing::_))
        .WillOnce(
            [&](const sync_tab_context::ContainerId&, const std::string&,
                std::string,
                base::OnceCallback<void(sync_tab_context::UploadOutcome)> cb) {
              upload_cb = std::move(cb);
            });

    base::test::TestFuture<webui::mojom::SelectCredentialDialogResponsePtr>
        dialog_future;
    GetActiveTaskDelegate(task_id)->RequestToShowCredentialSelectionDialog(
        task_id, /*icons=*/{}, MakeSampleCredentials(),
        dialog_future.GetCallback());
    ASSERT_TRUE(upload_cb);

    base::test::TestFuture<proto::PauseTaskResponse> pause_future;
    proto::PauseTaskRequest pause_req;
    pause_req.set_reason(proto::PauseTaskRequest::USER_REQUESTED);
    yield_adapter_->PauseTask(task_id, pause_req, pause_future.GetCallback());
    EXPECT_EQ(pause_future.Get().status(), proto::PauseTaskResponse::STATUS_OK);
    ASSERT_TRUE(act_future.Wait());
    EXPECT_EQ(act_future.Get().status(),
              proto::PerformActionsResponse::STATUS_TASK_PAUSED_BY_USER);

    // Late upload completion after pause declines cleanly without yielding.
    std::move(upload_cb).Run(sync_tab_context::UploadOutcome::kSucceeded);
    ASSERT_TRUE(dialog_future.Wait());
    EXPECT_FALSE(dialog_future.Get()->selected_credential_id.has_value());
    task_environment_.FastForwardBy(base::Milliseconds(10));

    base::test::TestFuture<proto::ResumeTaskResponse> resume_future;
    proto::ResumeTaskRequest resume_req;
    resume_req.mutable_observation_config()->set_level(
        proto::ObservationConfig::OBSERVATION_LEVEL_NONE);
    yield_adapter_->ResumeTask(task_id, resume_req,
                               resume_future.GetCallback());
    ASSERT_TRUE(resume_future.Wait());
    EXPECT_EQ(resume_future.Get().status(),
              proto::ResumeTaskResponse::STATUS_OK);

    proto::PerformActionsRequest short_wait;
    short_wait.add_actions()->mutable_wait()->set_wait_time_ms(0);
    base::test::TestFuture<proto::PerformActionsResponse> next_future;
    yield_adapter_->Act(task_id, short_wait, next_future.GetCallback());
    ASSERT_TRUE(next_future.Wait());
    EXPECT_EQ(next_future.Get().status(),
              proto::PerformActionsResponse::STATUS_OK);
  }

  // 2. Pause during pending yield invalidates the yield and allows Resume+Act.
  {
    TaskId task_id = StartYieldTask();
    base::test::TestFuture<proto::PerformActionsResponse> act_future;
    StartLongWaitAct(task_id, act_future);

    const sync_tab_context::ContainerId container_id(
        base::Uuid::GenerateRandomV4());
    EXPECT_CALL(mock_sync_service_, CreateContainer())
        .WillOnce(testing::Return(container_id));
    EXPECT_CALL(mock_sync_service_, UploadPageContext(container_id, testing::_,
                                                      testing::_, testing::_))
        .WillOnce(
            [](const sync_tab_context::ContainerId&, const std::string&,
               std::string,
               base::OnceCallback<void(sync_tab_context::UploadOutcome)> cb) {
              std::move(cb).Run(sync_tab_context::UploadOutcome::kSucceeded);
            });

    bool dialog_invoked = false;
    GetActiveTaskDelegate(task_id)->RequestToShowCredentialSelectionDialog(
        task_id, /*icons=*/{}, MakeSampleCredentials(),
        base::BindLambdaForTesting(
            [&](webui::mojom::SelectCredentialDialogResponsePtr) {
              dialog_invoked = true;
            }));
    ASSERT_TRUE(act_future.Wait());
    const std::string yield_id = act_future.Get().user_yield().yield_id();

    base::test::TestFuture<proto::PauseTaskResponse> pause_future;
    proto::PauseTaskRequest pause_req;
    pause_req.set_reason(proto::PauseTaskRequest::USER_REQUESTED);
    yield_adapter_->PauseTask(task_id, pause_req, pause_future.GetCallback());
    EXPECT_EQ(pause_future.Get().status(), proto::PauseTaskResponse::STATUS_OK);
    EXPECT_FALSE(dialog_invoked);

    proto::ResolveYieldRequest stale_resolve;
    stale_resolve.set_yield_id(yield_id);
    stale_resolve.mutable_credential_selection()->set_denied(true);
    base::test::TestFuture<proto::ResolveYieldResponse> resolve_future;
    yield_adapter_->ResolveYield(task_id, stale_resolve,
                                 resolve_future.GetCallback());
    ASSERT_TRUE(resolve_future.IsReady());
    EXPECT_EQ(resolve_future.Get().status(),
              proto::ResolveYieldResponse::STATUS_YIELD_NOT_FOUND_OR_EXPIRED);

    task_environment_.FastForwardBy(base::Milliseconds(10));
    base::test::TestFuture<proto::ResumeTaskResponse> resume_future;
    proto::ResumeTaskRequest resume_req;
    resume_req.mutable_observation_config()->set_level(
        proto::ObservationConfig::OBSERVATION_LEVEL_NONE);
    yield_adapter_->ResumeTask(task_id, resume_req,
                               resume_future.GetCallback());
    ASSERT_TRUE(resume_future.Wait());
    EXPECT_EQ(resume_future.Get().status(),
              proto::ResumeTaskResponse::STATUS_OK);

    proto::PerformActionsRequest short_wait;
    short_wait.add_actions()->mutable_wait()->set_wait_time_ms(0);
    base::test::TestFuture<proto::PerformActionsResponse> next_future;
    yield_adapter_->Act(task_id, short_wait, next_future.GetCallback());
    ASSERT_TRUE(next_future.Wait());
    EXPECT_EQ(next_future.Get().status(),
              proto::PerformActionsResponse::STATUS_OK);
  }
}

TEST_F(ActorKeyedServiceAdapterCredentialSelectionTest,
       StopTaskDuringUploadAndPendingYieldCleanlyUnwinds) {
  // 1. Stop during in-flight upload.
  {
    TaskId task_id = StartYieldTask();
    base::test::TestFuture<proto::PerformActionsResponse> act_future;
    StartLongWaitAct(task_id, act_future);

    const sync_tab_context::ContainerId container_id(
        base::Uuid::GenerateRandomV4());
    base::OnceCallback<void(sync_tab_context::UploadOutcome)> upload_cb;
    EXPECT_CALL(mock_sync_service_, CreateContainer())
        .WillOnce(testing::Return(container_id));
    EXPECT_CALL(mock_sync_service_, UploadPageContext(container_id, testing::_,
                                                      testing::_, testing::_))
        .WillOnce(
            [&](const sync_tab_context::ContainerId&, const std::string&,
                std::string,
                base::OnceCallback<void(sync_tab_context::UploadOutcome)> cb) {
              upload_cb = std::move(cb);
            });

    base::test::TestFuture<webui::mojom::SelectCredentialDialogResponsePtr>
        dialog_future;
    GetActiveTaskDelegate(task_id)->RequestToShowCredentialSelectionDialog(
        task_id, /*icons=*/{}, MakeSampleCredentials(),
        dialog_future.GetCallback());
    ASSERT_TRUE(upload_cb);

    base::test::TestFuture<bool> stop_future;
    yield_adapter_->StopTask(task_id, proto::StopTaskRequest(),
                             stop_future.GetCallback());
    EXPECT_TRUE(stop_future.Get());
    ASSERT_TRUE(act_future.Wait());

    std::move(upload_cb).Run(sync_tab_context::UploadOutcome::kSucceeded);
    ASSERT_TRUE(dialog_future.Wait());
    EXPECT_FALSE(dialog_future.Get()->selected_credential_id.has_value());
  }

  // 2. Stop during pending yield.
  {
    TaskId task_id = StartYieldTask();
    base::test::TestFuture<proto::PerformActionsResponse> act_future;
    StartLongWaitAct(task_id, act_future);

    const sync_tab_context::ContainerId container_id(
        base::Uuid::GenerateRandomV4());
    EXPECT_CALL(mock_sync_service_, CreateContainer())
        .WillOnce(testing::Return(container_id));
    EXPECT_CALL(mock_sync_service_, UploadPageContext(container_id, testing::_,
                                                      testing::_, testing::_))
        .WillOnce(
            [](const sync_tab_context::ContainerId&, const std::string&,
               std::string,
               base::OnceCallback<void(sync_tab_context::UploadOutcome)> cb) {
              std::move(cb).Run(sync_tab_context::UploadOutcome::kSucceeded);
            });

    bool dialog_invoked = false;
    GetActiveTaskDelegate(task_id)->RequestToShowCredentialSelectionDialog(
        task_id, /*icons=*/{}, MakeSampleCredentials(),
        base::BindLambdaForTesting(
            [&](webui::mojom::SelectCredentialDialogResponsePtr) {
              dialog_invoked = true;
            }));
    ASSERT_TRUE(act_future.Wait());
    const std::string yield_id = act_future.Get().user_yield().yield_id();

    base::test::TestFuture<bool> stop_future;
    yield_adapter_->StopTask(task_id, proto::StopTaskRequest(),
                             stop_future.GetCallback());
    EXPECT_TRUE(stop_future.Get());
    EXPECT_FALSE(dialog_invoked);

    proto::ResolveYieldRequest stale_resolve;
    stale_resolve.set_yield_id(yield_id);
    stale_resolve.mutable_credential_selection()->set_denied(true);
    base::test::TestFuture<proto::ResolveYieldResponse> resolve_future;
    yield_adapter_->ResolveYield(task_id, stale_resolve,
                                 resolve_future.GetCallback());
    ASSERT_TRUE(resolve_future.IsReady());
    EXPECT_EQ(resolve_future.Get().status(),
              proto::ResolveYieldResponse::STATUS_YIELD_NOT_FOUND_OR_EXPIRED);
  }
}

TEST_F(ActorKeyedServiceAdapterCredentialSelectionTest,
       AdapterDestructionMidUploadAndMidYieldDoesNotInvokeCallback) {
  // 1. Destroy adapter mid-upload.
  {
    TaskId task_id = StartYieldTask();
    base::test::TestFuture<proto::PerformActionsResponse> act_future;
    StartLongWaitAct(task_id, act_future);

    const sync_tab_context::ContainerId container_id(
        base::Uuid::GenerateRandomV4());
    base::OnceCallback<void(sync_tab_context::UploadOutcome)> upload_cb;
    EXPECT_CALL(mock_sync_service_, CreateContainer())
        .WillOnce(testing::Return(container_id));
    EXPECT_CALL(mock_sync_service_, UploadPageContext(container_id, testing::_,
                                                      testing::_, testing::_))
        .WillOnce(
            [&](const sync_tab_context::ContainerId&, const std::string&,
                std::string,
                base::OnceCallback<void(sync_tab_context::UploadOutcome)> cb) {
              upload_cb = std::move(cb);
            });

    bool dialog_invoked = false;
    GetActiveTaskDelegate(task_id)->RequestToShowCredentialSelectionDialog(
        task_id, /*icons=*/{}, MakeSampleCredentials(),
        base::BindLambdaForTesting(
            [&](webui::mojom::SelectCredentialDialogResponsePtr) {
              dialog_invoked = true;
            }));
    ASSERT_TRUE(upload_cb);

    yield_adapter_.reset();
    std::move(upload_cb).Run(sync_tab_context::UploadOutcome::kSucceeded);
    task_environment_.FastForwardBy(base::TimeDelta());
    EXPECT_FALSE(dialog_invoked);
  }

  // 2. Recreate adapter and destroy mid-pending-yield.
  {
    yield_adapter_ = std::make_unique<ActorKeyedServiceAdapter>(
        actor_service_, &enterprise_policy_checker_, kTransportSessionId,
        std::make_unique<TabContextItemUploader>(&mock_sync_service_));
    TaskId task_id = StartYieldTask();
    base::test::TestFuture<proto::PerformActionsResponse> act_future;
    StartLongWaitAct(task_id, act_future);

    const sync_tab_context::ContainerId container_id(
        base::Uuid::GenerateRandomV4());
    EXPECT_CALL(mock_sync_service_, CreateContainer())
        .WillOnce(testing::Return(container_id));
    EXPECT_CALL(mock_sync_service_, UploadPageContext(container_id, testing::_,
                                                      testing::_, testing::_))
        .WillOnce(
            [](const sync_tab_context::ContainerId&, const std::string&,
               std::string,
               base::OnceCallback<void(sync_tab_context::UploadOutcome)> cb) {
              std::move(cb).Run(sync_tab_context::UploadOutcome::kSucceeded);
            });

    bool dialog_invoked = false;
    GetActiveTaskDelegate(task_id)->RequestToShowCredentialSelectionDialog(
        task_id, /*icons=*/{}, MakeSampleCredentials(),
        base::BindLambdaForTesting(
            [&](webui::mojom::SelectCredentialDialogResponsePtr) {
              dialog_invoked = true;
            }));
    ASSERT_TRUE(act_future.Wait());

    yield_adapter_.reset();
    task_environment_.FastForwardBy(base::Hours(25));
    EXPECT_FALSE(dialog_invoked);
  }
}

}  // namespace
}  // namespace actor
