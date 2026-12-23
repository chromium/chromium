// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/actor/transport/actor_keyed_service_adapter.h"

#include <stdint.h>

#include <array>
#include <initializer_list>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/auto_reset.h"
#include "base/callback_list.h"
#include "base/check.h"
#include "base/files/file_path.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/location.h"
#include "base/memory/ptr_util.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/run_loop.h"
#include "base/strings/string_number_conversions.h"
#include "base/task/sequenced_task_runner.h"
#include "base/task/thread_pool.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "base/time/time.h"
#include "base/types/expected.h"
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
#include "chrome/browser/actor/actuation_flow_logger.h"
#include "chrome/browser/actor/actuation_flow_test_util.h"
#include "chrome/browser/actor/autofill_selection_dialog_event_handler.h"
#include "chrome/browser/actor/execution_engine.h"
#include "chrome/browser/actor/tab_observation_strategy.h"
#include "chrome/browser/actor/tools/fake_tool_request.h"
#include "chrome/browser/actor/tools/tool_callbacks.h"
#include "chrome/browser/actor/tools/tool_request.h"
#include "chrome/browser/actor/tools/wait_tool_request.h"
#include "chrome/browser/actor/transport/actuation_yield_coordinator.h"
#include "chrome/browser/actor/transport/tab_context_item_uploader.h"
#include "chrome/browser/actor/transport/yield_screenshot_capturer.h"
#include "chrome/browser/critical_actions/critical_action_factory.h"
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
#include "components/autofill/core/browser/integrators/actor/actor_form_filling_types.h"
#include "components/browser_actuator/public/features.h"
#include "components/browser_actuator/public/proto/browser_actuator_flow.pb.h"
#include "components/browser_actuator/public/proto/logging_service.pb.h"
#include "components/critical_actions/core/browser/critical_action_service.h"
#include "components/keyed_service/core/keyed_service.h"
#include "components/optimization_guide/proto/features/actions_data.pb.h"
#include "components/origin_gating/core/origin_gating_checker.h"
#include "components/origin_gating/core/task_policy_config_slot.h"
#include "components/page_content_annotations/content/page_context_fetcher.h"
#include "components/page_content_annotations/content/page_context_fetcher_options.h"
#include "components/password_manager/core/browser/actor_login/actor_login_types.h"
#include "components/sync/base/features.h"
#include "components/sync_tab_context/container_id.h"
#include "components/sync_tab_context/mock_tab_context_sync_service.h"
#include "components/sync_tab_context/upload_outcome.h"
#include "components/tabs/public/mock_tab_interface.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/global_routing_id.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/navigation_simulator.h"
#include "content/public/test/test_renderer_host.h"
#include "google_apis/gaia/gaia_id.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/receiver_set.h"
#include "mojo/public/cpp/system/message_pipe.h"
#include "services/service_manager/public/cpp/interface_provider.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/tokens/tokens.h"
#include "third_party/blink/public/mojom/content_extraction/ai_page_content.mojom.h"
#include "ui/gfx/geometry/size.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace actor {
namespace {

// A TestFuture for an ActuationDelegate callback that must receive a response
// rather than a TaskStopped.
template <typename Response>
class ResponseFuture : public base::test::TestFuture<Response> {
 public:
  base::OnceCallback<void(base::expected<Response, proto::TaskStopped>)>
  GetCallback() {
    return base::BindOnce(
        [](base::OnceCallback<void(Response)> callback,
           base::expected<Response, proto::TaskStopped> result) {
          EXPECT_TRUE(result.has_value());
          std::move(callback).Run(result.has_value() ? std::move(*result)
                                                     : Response());
        },
        base::test::TestFuture<Response>::GetCallback());
  }
};

// A TestFuture for an ActuationDelegate callback that may receive a
// TaskStopped.
template <typename Response>
using TaskStoppedFuture =
    base::test::TestFuture<base::expected<Response, proto::TaskStopped>>;

proto::PerformActionsRequest MakeLongWaitRequest() {
  proto::PerformActionsRequest request;
  request.add_actions()->mutable_wait()->set_wait_time_ms(60000);
  return request;
}

}  // namespace

class ActorKeyedServiceAdapterTest : public testing::Test {
 public:
  static constexpr char kTransportSessionId[] = "transport-session-1";

  explicit ActorKeyedServiceAdapterTest(
      base::test::TaskEnvironment::TimeSource time_source =
          base::test::TaskEnvironment::TimeSource::DEFAULT,
      base::test::ScopedFeatureList feature_list = {},
      std::string transport_session_id = kTransportSessionId)
      : feature_list_(std::move(feature_list)),
        task_environment_(time_source),
        profile_(TestingProfile::Builder().Build()),
        actor_service_(ActorKeyedService::Get(profile_.get())),
        enterprise_policy_checker_(profile_.get()),
        adapter_(actor_service_,
                 &enterprise_policy_checker_,
                 std::move(transport_session_id),
                 flow_recorder_.GetSink()) {}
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

  std::unique_ptr<ActorKeyedServiceAdapter> CreateAdapterForYieldScreenshot(
      std::unique_ptr<TabContextItemUploader> uploader,
      YieldScreenshotCapturer::FetchScreenshotCallback fetch_screenshot) {
    return base::WrapUnique(new ActorKeyedServiceAdapter(
        actor_service_, &enterprise_policy_checker_, kTransportSessionId,
        flow_recorder_.GetSink(), std::move(uploader),
        std::move(fetch_screenshot)));
  }

  static bool HasYieldScreenshotOptIn(const ActorKeyedServiceAdapter& adapter,
                                      TaskId task_id) {
    return adapter.yield_screenshot_enabled_tasks_.contains(task_id);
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

    base::OnceClosure Resolve(const proto::ResolveYieldRequest&) override {
      if (resolve_count_) {
        ++(*resolve_count_);
      }
      return accept_resolve_ ? base::DoNothing() : base::OnceClosure();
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

  // Starts an in-flight wait `Act()` on `task_id` and returns its active
  // generation.
  std::optional<uint64_t> StartWaitActForYield(
      TaskId task_id,
      int wait_time_ms,
      const proto::ObservationConfig* observation_config,
      base::TimeDelta pre_yield_delay,
      ResponseFuture<proto::PerformActionsResponse>& act_future) {
    proto::PerformActionsRequest request;
    request.add_actions()->mutable_wait()->set_wait_time_ms(wait_time_ms);
    if (observation_config) {
      *request.mutable_observation_config() = *observation_config;
    }
    adapter_.Act(task_id, request, act_future.GetCallback());
    if (!pre_yield_delay.is_zero()) {
      task_environment_.FastForwardBy(pre_yield_delay);
    }

    std::optional<uint64_t> generation =
        yield_coordinator().GetActiveActGeneration(task_id);
    EXPECT_TRUE(generation.has_value());
    return generation;
  }

  // Starts an in-flight wait `Act()` on `task_id`, puts it into a pending user
  // yield, and returns the emitted `yield_id`.
  // TODO(crbug.com/584863288): Switch to the public yield path once the first
  // production yield source lands.
  std::string StartActAndBeginYield(
      TaskId task_id,
      int wait_time_ms,
      const proto::ObservationConfig* observation_config = nullptr,
      bool accept_resolve = true,
      int* resolve_count = nullptr,
      base::TimeDelta pre_yield_delay = base::TimeDelta()) {
    ResponseFuture<proto::PerformActionsResponse> act_future;
    std::optional<uint64_t> generation = StartWaitActForYield(
        task_id, wait_time_ms, observation_config, pre_yield_delay, act_future);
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

  // Starts an in-flight wait `Act()` on `task_id`, puts it into a pending
  // agent yield, and returns the emitted `yield_id`.
  std::string StartActAndBeginAgentYield(
      TaskId task_id,
      int wait_time_ms,
      const proto::ObservationConfig* observation_config = nullptr,
      bool accept_resolve = true,
      int* resolve_count = nullptr,
      base::TimeDelta pre_yield_delay = base::TimeDelta()) {
    ResponseFuture<proto::PerformActionsResponse> act_future;
    std::optional<uint64_t> generation = StartWaitActForYield(
        task_id, wait_time_ms, observation_config, pre_yield_delay, act_future);
    if (!generation.has_value()) {
      return std::string();
    }
    EXPECT_TRUE(yield_coordinator().BeginYield(
        task_id, *generation, proto::AgentYield(),
        base::Time::Now() + base::Minutes(5),
        std::make_unique<TestPendingYieldHandler>(accept_resolve,
                                                  resolve_count)));
    const proto::PerformActionsResponse& response = act_future.Get();
    EXPECT_EQ(response.status(),
              proto::PerformActionsResponse::STATUS_YIELDED_TO_AGENT);
    return response.agent_yield().yield_id();
  }

  // Must be initialized before `task_environment_` starts thread-pool threads.
  // Default-constructed (uninitialized) unless a subclass passes overrides.
  base::test::ScopedFeatureList feature_list_;
  content::BrowserTaskEnvironment task_environment_;
  // Lets ActorKeyedService::CreateHeadlessActorSurface() create a WebContents
  // in this unit test.
  content::RenderViewHostTestEnabler rvh_test_enabler_;
  // Declared before `adapter_`, which receives its sink.
  FlowRecorder flow_recorder_;
  std::unique_ptr<TestingProfile> profile_;
  raw_ptr<ActorKeyedService> actor_service_;
  ActorEnterprisePolicyChecker enterprise_policy_checker_;
  ActorKeyedServiceAdapter adapter_;
};

namespace {

using testing::AllOf;
using testing::ElementsAre;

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
  EXPECT_EQ(task->source_info().conversation, std::nullopt);
}

// Records the conversation anchor set for each actor task.
class FakeCriticalActionService
    : public critical_actions::CriticalActionService {
 public:
  explicit FakeCriticalActionService(const base::FilePath& db_path)
      : critical_actions::CriticalActionService(
            db_path,
            base::ThreadPool::CreateSequencedTaskRunner({base::MayBlock()})) {}
  ~FakeCriticalActionService() override = default;

  void SetActorTaskConversationAnchorId(
      std::string_view actor_task_id,
      std::string_view conversation_anchor_id) override {
    conversation_anchor_ids_[std::string(actor_task_id)] =
        std::string(conversation_anchor_id);
  }

  const std::map<std::string, std::string>& conversation_anchor_ids() const {
    return conversation_anchor_ids_;
  }

 private:
  std::map<std::string, std::string> conversation_anchor_ids_;
};

class ActorKeyedServiceAdapterConversationAnchorTest
    : public ActorKeyedServiceAdapterTest {
 public:
  void SetUp() override {
    ActorKeyedServiceAdapterTest::SetUp();
    critical_action_service_ = static_cast<FakeCriticalActionService*>(
        critical_actions::CriticalActionFactory::GetInstance()
            ->SetTestingFactoryAndUse(
                profile_.get(),
                base::BindOnce([](content::BrowserContext* context)
                                   -> std::unique_ptr<KeyedService> {
                  return std::make_unique<FakeCriticalActionService>(
                      context->GetPath().AppendASCII("TestCriticalActions"));
                })));
  }

  void TearDown() override {
    critical_action_service_ = nullptr;
    ActorKeyedServiceAdapterTest::TearDown();
  }

 protected:
  raw_ptr<FakeCriticalActionService> critical_action_service_;
};

TEST_F(ActorKeyedServiceAdapterConversationAnchorTest,
       StartTaskSetsConversationAnchorToGeminiTurnId) {
  proto::StartTaskRequest request;
  proto::ConversationContext::GeminiConversation* gemini_conversation =
      request.mutable_conversation_context()->mutable_gemini();
  gemini_conversation->set_conversation_id("conversation");
  gemini_conversation->set_turn_id("turn");
  base::test::TestFuture<TaskId, proto::StartTaskResponse> future;

  adapter_.StartTask(request, future.GetCallback());

  const TaskId task_id = future.Get<0>();
  EXPECT_THAT(critical_action_service_->conversation_anchor_ids(),
              testing::ElementsAre(testing::Pair(
                  base::NumberToString(task_id.value()), "turn")));
}

TEST_F(ActorKeyedServiceAdapterConversationAnchorTest,
       StartTaskSkipsConversationAnchorWithoutTurnId) {
  proto::StartTaskRequest request;
  request.mutable_conversation_context()->mutable_gemini()->set_conversation_id(
      "conversation");
  base::test::TestFuture<TaskId, proto::StartTaskResponse> future;

  adapter_.StartTask(request, future.GetCallback());

  ASSERT_EQ(future.Get<1>().status(), proto::StartTaskResponse::STATUS_OK);
  EXPECT_TRUE(critical_action_service_->conversation_anchor_ids().empty());
}

TEST_F(ActorKeyedServiceAdapterConversationAnchorTest,
       StartTaskSkipsConversationAnchorWithoutConversationId) {
  proto::StartTaskRequest request;
  request.mutable_conversation_context()->mutable_gemini()->set_turn_id("turn");
  base::test::TestFuture<TaskId, proto::StartTaskResponse> future;

  adapter_.StartTask(request, future.GetCallback());

  ASSERT_EQ(future.Get<1>().status(), proto::StartTaskResponse::STATUS_OK);
  EXPECT_TRUE(critical_action_service_->conversation_anchor_ids().empty());
}

TEST_F(ActorKeyedServiceAdapterConversationAnchorTest,
       StartTaskSkipsConversationAnchorWithoutGeminiContext) {
  proto::StartTaskRequest request;
  base::test::TestFuture<TaskId, proto::StartTaskResponse> future;

  adapter_.StartTask(request, future.GetCallback());

  ASSERT_EQ(future.Get<1>().status(), proto::StartTaskResponse::STATUS_OK);
  EXPECT_TRUE(critical_action_service_->conversation_anchor_ids().empty());
}

TEST_F(ActorKeyedServiceAdapterConversationAnchorTest,
       StartTaskSkipsConversationAnchorWhenStartFails) {
  proto::StartTaskRequest request;
  proto::ConversationContext::GeminiConversation* gemini_conversation =
      request.mutable_conversation_context()->mutable_gemini();
  gemini_conversation->set_conversation_id("conversation");
  gemini_conversation->set_turn_id("turn");
  proto::TargetSurface* surface = request.add_target_surfaces();
  surface->set_tab_id(9999);
  surface->set_execution_mode(proto::TargetSurface::HEADED);
  base::test::TestFuture<TaskId, proto::StartTaskResponse> future;

  adapter_.StartTask(request, future.GetCallback());

  ASSERT_EQ(future.Get<1>().status(),
            proto::StartTaskResponse::STATUS_TARGET_TAB_NOT_FOUND);
  ASSERT_FALSE(future.Get<0>());
  EXPECT_TRUE(critical_action_service_->conversation_anchor_ids().empty());
}

TEST_F(ActorKeyedServiceAdapterTest,
       StartTaskSucceedsWithoutCriticalActionService) {
  critical_actions::CriticalActionFactory::GetInstance()->SetTestingFactory(
      profile_.get(),
      base::BindOnce([](content::BrowserContext* context)
                         -> std::unique_ptr<KeyedService> { return nullptr; }));
  proto::StartTaskRequest request;
  proto::ConversationContext::GeminiConversation* gemini_conversation =
      request.mutable_conversation_context()->mutable_gemini();
  gemini_conversation->set_conversation_id("conversation");
  gemini_conversation->set_turn_id("turn");
  base::test::TestFuture<TaskId, proto::StartTaskResponse> future;

  adapter_.StartTask(request, future.GetCallback());

  EXPECT_EQ(future.Get<1>().status(), proto::StartTaskResponse::STATUS_OK);
}

TEST_F(ActorKeyedServiceAdapterTest,
       StartTaskSkipsHistoryRecordingWhenRequested) {
  proto::StartTaskRequest request;
  request.set_skip_history_recording(true);
  base::test::TestFuture<TaskId, proto::StartTaskResponse> future;

  adapter_.StartTask(request, future.GetCallback());

  ActorTask* task = actor_service_->GetTask(std::get<0>(future.Get()));
  ASSERT_TRUE(task);
  EXPECT_TRUE(task->skip_history_recording());
}

TEST_F(ActorKeyedServiceAdapterTest, StartTaskRecordsHistoryByDefault) {
  base::test::TestFuture<TaskId, proto::StartTaskResponse> future;

  adapter_.StartTask(proto::StartTaskRequest(), future.GetCallback());

  ActorTask* task = actor_service_->GetTask(std::get<0>(future.Get()));
  ASSERT_TRUE(task);
  EXPECT_FALSE(task->skip_history_recording());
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

  ResponseFuture<proto::PerformActionsResponse> act_future;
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

  ResponseFuture<proto::PerformActionsResponse> act_future;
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
    ResponseFuture<proto::PauseTaskResponse> pause_future;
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
  ResponseFuture<proto::PauseTaskResponse> first_pause_future;
  adapter_.PauseTask(task_id, confirm_pause, first_pause_future.GetCallback());
  ASSERT_EQ(first_pause_future.Get().status(),
            proto::PauseTaskResponse::STATUS_OK);

  ResponseFuture<proto::PauseTaskResponse> second_pause_future;
  adapter_.PauseTask(task_id, confirm_pause, second_pause_future.GetCallback());
  EXPECT_EQ(second_pause_future.Get().status(),
            proto::PauseTaskResponse::STATUS_FAILED);
  EXPECT_EQ(actor_service_->GetTask(task_id)->GetState(),
            ActorTask::State::kWaitingOnUser);

  // A user-requested pause still pauses a task waiting on confirmation.
  proto::PauseTaskRequest user_pause;
  user_pause.set_reason(proto::PauseTaskRequest::USER_REQUESTED);
  ResponseFuture<proto::PauseTaskResponse> user_pause_future;
  adapter_.PauseTask(task_id, user_pause, user_pause_future.GetCallback());
  EXPECT_EQ(user_pause_future.Get().status(),
            proto::PauseTaskResponse::STATUS_OK);
  EXPECT_EQ(actor_service_->GetTask(task_id)->GetState(),
            ActorTask::State::kPausedByUser);
  EXPECT_FALSE(
      actor_service_->GetTask(task_id)->GetInterruptReason().has_value());

  // `Pause()` clears `interrupt_reason_` when leaving `kWaitingOnUser`;
  // resuming from `kPausedByUser` goes through `Resume()` rather than
  // `Uninterrupt()` (which no-ops outside `kWaitingOnUser`).
  proto::ResumeTaskRequest resume_request;
  resume_request.mutable_observation_config()->set_level(
      proto::ObservationConfig::OBSERVATION_LEVEL_STATUS_ONLY);
  ResponseFuture<proto::ResumeTaskResponse> resume_future;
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
  ResponseFuture<proto::PauseTaskResponse> pause_future;
  adapter_.PauseTask(task_id, confirm_pause, pause_future.GetCallback());
  ASSERT_EQ(pause_future.Get().status(), proto::PauseTaskResponse::STATUS_OK);

  ActorJournalRecorder recorder(actor_service_->GetJournal());
  proto::PerformActionsRequest act_request;
  act_request.add_actions()->mutable_wait()->set_wait_time_ms(0);
  ResponseFuture<proto::PerformActionsResponse> act_future;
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

  ResponseFuture<proto::ResumeTaskResponse> resume_future;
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

  ResponseFuture<proto::ResumeTaskResponse> resume_future;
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
  ResponseFuture<proto::PauseTaskResponse> pause_future;
  adapter_.PauseTask(task_id, confirm_pause, pause_future.GetCallback());
  ASSERT_EQ(pause_future.Get().status(), proto::PauseTaskResponse::STATUS_OK);

  proto::ResumeTaskRequest resume_request;
  resume_request.mutable_observation_config()->set_level(
      proto::ObservationConfig::OBSERVATION_LEVEL_STATUS_ONLY);
  ResponseFuture<proto::ResumeTaskResponse> resume_future;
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
  ResponseFuture<proto::PauseTaskResponse> pause_future;
  adapter_.PauseTask(task_id, confirm_pause, pause_future.GetCallback());
  ASSERT_EQ(pause_future.Get().status(), proto::PauseTaskResponse::STATUS_OK);
  ASSERT_EQ(task->GetState(), ActorTask::State::kWaitingOnUser);
  ASSERT_TRUE(task->GetExecutionEngine().IsExecutingActCall());

  proto::ResumeTaskRequest resume_request;
  resume_request.mutable_observation_config()->set_level(
      proto::ObservationConfig::OBSERVATION_LEVEL_STATUS_ONLY);
  ResponseFuture<proto::ResumeTaskResponse> resume_future;
  adapter_.ResumeTask(task_id, resume_request, resume_future.GetCallback());

  EXPECT_EQ(resume_future.Get().status(), proto::ResumeTaskResponse::STATUS_OK);
  EXPECT_EQ(task->GetState(), ActorTask::State::kActing);
  EXPECT_FALSE(task->GetInterruptReason().has_value());

  std::move(on_invoke_future.Take()).Run(MakeOkResult());
  ASSERT_TRUE(act_future.Wait());
}

TEST_F(ActorKeyedServiceAdapterTest,
       PauseTaskReturnsFalseForUnknownOrAlreadyPausedTask) {
  ResponseFuture<proto::PauseTaskResponse> unknown_future;
  adapter_.PauseTask(TaskId(9999), proto::PauseTaskRequest(),
                     unknown_future.GetCallback());
  EXPECT_EQ(unknown_future.Get().status(),
            proto::PauseTaskResponse::STATUS_FAILED);

  base::test::TestFuture<TaskId, proto::StartTaskResponse> start_future;
  adapter_.StartTask(proto::StartTaskRequest(), start_future.GetCallback());
  TaskId task_id = std::get<0>(start_future.Get());

  proto::PauseTaskRequest user_pause_request;
  user_pause_request.set_reason(proto::PauseTaskRequest::USER_REQUESTED);
  ResponseFuture<proto::PauseTaskResponse> first_pause_future;
  adapter_.PauseTask(task_id, user_pause_request,
                     first_pause_future.GetCallback());
  EXPECT_EQ(first_pause_future.Get().status(),
            proto::PauseTaskResponse::STATUS_OK);

  proto::PauseTaskRequest actor_pause_request;
  actor_pause_request.set_reason(proto::PauseTaskRequest::YIELD_TO_USER);
  ResponseFuture<proto::PauseTaskResponse> second_pause_future;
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
  ResponseFuture<proto::PauseTaskResponse> pause_future;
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
  ResponseFuture<proto::ResumeTaskResponse> resume_future;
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
  ResponseFuture<proto::ResumeTaskResponse> unknown_future;
  adapter_.ResumeTask(TaskId(9999), proto::ResumeTaskRequest(),
                      unknown_future.GetCallback());
  EXPECT_EQ(unknown_future.Get().status(),
            proto::ResumeTaskResponse::STATUS_FAILED);

  base::test::TestFuture<TaskId, proto::StartTaskResponse> start_future;
  adapter_.StartTask(proto::StartTaskRequest(), start_future.GetCallback());
  TaskId task_id = std::get<0>(start_future.Get());

  ResponseFuture<proto::ResumeTaskResponse> unpaused_future;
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

  ResponseFuture<proto::PerformActionsResponse> unknown_future;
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

  ResponseFuture<proto::PerformActionsResponse> act_future;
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

  ResponseFuture<proto::PerformActionsResponse> act_future;
  adapter_.Act(task_id, request, act_future.GetCallback());

  const auto& response = act_future.Get();
  EXPECT_EQ(response.status(), proto::PerformActionsResponse::STATUS_OK);
  EXPECT_EQ(response.action_status_code(),
            static_cast<int32_t>(mojom::ActionResultCode::kOk));
  EXPECT_FALSE(response.has_failed_action_index());
}

TEST_F(ActorKeyedServiceAdapterTest,
       BuildActionsProtoMapsActionsAndAgentContainerConfig) {
  proto::PerformActionsRequest empty_request;
  empty_request.add_actions()->mutable_wait()->set_wait_time_ms(0);
  EXPECT_FALSE(BuildActionsProto(TaskId(6), empty_request).has_task_metadata());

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
  request.add_added_writable_mainframe_origins("https://example.com");
  request.add_added_writable_mainframe_origins("https://partner.example.org");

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
  EXPECT_THAT(
      actions.task_metadata().security().added_writable_mainframe_origins(),
      testing::ElementsAre("https://example.com",
                           "https://partner.example.org"));
}

TEST_F(ActorKeyedServiceAdapterTest,
       ActForwardsAddedWritableMainframeOriginsToOriginGatingChecker) {
  proto::StartTaskRequest start_request;
  base::test::TestFuture<TaskId, proto::StartTaskResponse> start_future;
  adapter_.StartTask(start_request, start_future.GetCallback());
  const auto& [task_id, start_response] = start_future.Get();
  ASSERT_EQ(start_response.status(), proto::StartTaskResponse::STATUS_OK);

  ActorTask* task = actor_service_->GetTask(task_id);
  ASSERT_TRUE(task);
  const auto& checker = task->GetExecutionEngine().GetOriginGatingChecker();
  EXPECT_EQ(checker.GetCacheSizeMetrics().allow_list_size, 0u);

  proto::PerformActionsRequest act_request;
  act_request.add_actions()->mutable_wait()->set_wait_time_ms(0);
  act_request.add_added_writable_mainframe_origins("https://example.com");
  act_request.add_added_writable_mainframe_origins(
      "https://partner.example.org");
  act_request.add_added_writable_mainframe_origins("https://example.com");
  act_request.add_added_writable_mainframe_origins("not-a-valid-origin");

  ResponseFuture<proto::PerformActionsResponse> act_future;
  adapter_.Act(task_id, act_request, act_future.GetCallback());
  EXPECT_EQ(act_future.Get().status(),
            proto::PerformActionsResponse::STATUS_OK);

  EXPECT_EQ(checker.GetCacheSizeMetrics().allow_list_size, 2u);
  EXPECT_EQ(checker.GetCacheSizeMetrics().confirmed_list_size, 0u);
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

  ResponseFuture<proto::ResolveYieldResponse> future;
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
      actor_service_, &enterprise_policy_checker_, kTransportSessionId,
      ActuationFlowLogger::FlowSink());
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
  ResponseFuture<proto::PerformActionsResponse> first_unknown_future;
  adapter_.Act(TaskId(9999), wait_request, first_unknown_future.GetCallback());
  EXPECT_EQ(first_unknown_future.Get().status(),
            proto::PerformActionsResponse::STATUS_TAB_DISCONNECTED);

  ResponseFuture<proto::PerformActionsResponse> second_unknown_future;
  adapter_.Act(TaskId(9999), wait_request, second_unknown_future.GetCallback());
  EXPECT_EQ(second_unknown_future.Get().status(),
            proto::PerformActionsResponse::STATUS_TAB_DISCONNECTED);

  ResponseFuture<proto::PerformActionsResponse> ok_future;
  adapter_.Act(task_id, wait_request, ok_future.GetCallback());
  EXPECT_EQ(ok_future.Get().status(), proto::PerformActionsResponse::STATUS_OK);
}

TEST_F(ActorKeyedServiceAdapterTest,
       ActAllowsFollowUpActAfterInvalidActionRejection) {
  TaskId task_id = StartTask();

  // Malformed action completes synchronously without wedging `task_id`.
  proto::PerformActionsRequest invalid_request;
  invalid_request.add_actions()->mutable_click()->set_tab_id(1);
  ResponseFuture<proto::PerformActionsResponse> invalid_future;
  adapter_.Act(task_id, invalid_request, invalid_future.GetCallback());
  EXPECT_EQ(invalid_future.Get().status(),
            proto::PerformActionsResponse::STATUS_ACTION_FAILED);
  EXPECT_EQ(invalid_future.Get().action_status_code(),
            static_cast<int32_t>(mojom::ActionResultCode::kClickMissingTarget));

  proto::PerformActionsRequest wait_request;
  wait_request.add_actions()->mutable_wait()->set_wait_time_ms(0);
  ResponseFuture<proto::PerformActionsResponse> ok_future;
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
    ResponseFuture<proto::PerformActionsResponse> future;
    adapter_.Act(task_id, request, future.GetCallback());
    EXPECT_EQ(future.Get().status(), proto::PerformActionsResponse::STATUS_OK);
  }

  // `OBSERVATION_LEVEL_FULL` collects async observations.
  {
    proto::PerformActionsRequest request;
    request.add_actions()->mutable_wait()->set_wait_time_ms(0);
    request.mutable_observation_config()->set_level(
        proto::ObservationConfig::OBSERVATION_LEVEL_FULL);
    ResponseFuture<proto::PerformActionsResponse> future;
    adapter_.Act(task_id, request, future.GetCallback());
    EXPECT_EQ(future.Get().status(), proto::PerformActionsResponse::STATUS_OK);
  }

  // Absent `observation_config` defaults to collecting async observations.
  {
    proto::PerformActionsRequest request;
    request.add_actions()->mutable_wait()->set_wait_time_ms(0);
    ResponseFuture<proto::PerformActionsResponse> future;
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

TEST_F(ActorKeyedServiceAdapterTest,
       ActInterruptedByUserStopReturnsTaskStopped) {
  TaskId task_id = StartTask();
  TaskStoppedFuture<proto::PerformActionsResponse> act_future;
  adapter_.Act(task_id, MakeLongWaitRequest(), act_future.GetCallback());

  actor_service_->StopTask(task_id, ActorTask::StoppedReason::kStoppedByUser);

  ASSERT_FALSE(act_future.Get().has_value());
  EXPECT_EQ(act_future.Get().error().reason(),
            proto::TaskStopped::STOPPED_BY_USER);
}

TEST_F(ActorKeyedServiceAdapterTest, ActAfterIdleUserStopReturnsTaskStopped) {
  TaskId task_id = StartTask();
  actor_service_->StopTask(task_id, ActorTask::StoppedReason::kStoppedByUser);

  TaskStoppedFuture<proto::PerformActionsResponse> act_future;
  adapter_.Act(task_id, MakeLongWaitRequest(), act_future.GetCallback());

  ASSERT_FALSE(act_future.Get().has_value());
  EXPECT_EQ(act_future.Get().error().reason(),
            proto::TaskStopped::STOPPED_BY_USER);
}

TEST_F(ActorKeyedServiceAdapterTest,
       ResumeTaskAfterUserStopWhilePausedReturnsTaskStopped) {
  TaskId task_id = StartTask();
  ResponseFuture<proto::PauseTaskResponse> pause_future;
  adapter_.PauseTask(task_id, proto::PauseTaskRequest(),
                     pause_future.GetCallback());
  ASSERT_EQ(pause_future.Get().status(), proto::PauseTaskResponse::STATUS_OK);
  actor_service_->StopTask(task_id, ActorTask::StoppedReason::kStoppedByUser);

  TaskStoppedFuture<proto::ResumeTaskResponse> resume_future;
  adapter_.ResumeTask(task_id, proto::ResumeTaskRequest(),
                      resume_future.GetCallback());

  ASSERT_FALSE(resume_future.Get().has_value());
  EXPECT_EQ(resume_future.Get().error().reason(),
            proto::TaskStopped::STOPPED_BY_USER);
}

TEST_F(ActorKeyedServiceAdapterTest,
       ResolveYieldAfterUserStopDuringYieldReturnsTaskStopped) {
  TaskId task_id = StartTask();
  const std::string yield_id =
      StartActAndBeginYield(task_id, /*wait_time_ms=*/60000);
  ASSERT_FALSE(yield_id.empty());
  actor_service_->StopTask(task_id, ActorTask::StoppedReason::kStoppedByUser);

  proto::ResolveYieldRequest resolve_request;
  resolve_request.set_yield_id(yield_id);
  TaskStoppedFuture<proto::ResolveYieldResponse> resolve_future;
  adapter_.ResolveYield(task_id, resolve_request, resolve_future.GetCallback());

  ASSERT_FALSE(resolve_future.Get().has_value());
  EXPECT_EQ(resolve_future.Get().error().reason(),
            proto::TaskStopped::STOPPED_BY_USER);
}

TEST_F(ActorKeyedServiceAdapterTest,
       ActAfterUserNavigatedAwayReturnsTaskStopped) {
  TaskId task_id = StartTask();
  actor_service_->StopTask(task_id,
                           ActorTask::StoppedReason::kUserNavigatedAway);

  TaskStoppedFuture<proto::PerformActionsResponse> act_future;
  adapter_.Act(task_id, MakeLongWaitRequest(), act_future.GetCallback());

  ASSERT_FALSE(act_future.Get().has_value());
  EXPECT_EQ(act_future.Get().error().reason(),
            proto::TaskStopped::USER_NAVIGATED_AWAY);
}

TEST_F(ActorKeyedServiceAdapterTest, TaskStoppedIsReportedOnce) {
  TaskId task_id = StartTask();
  actor_service_->StopTask(task_id, ActorTask::StoppedReason::kStoppedByUser);
  TaskStoppedFuture<proto::PerformActionsResponse> first_act_future;
  adapter_.Act(task_id, MakeLongWaitRequest(), first_act_future.GetCallback());
  ASSERT_FALSE(first_act_future.Get().has_value());

  TaskStoppedFuture<proto::PerformActionsResponse> second_act_future;
  adapter_.Act(task_id, MakeLongWaitRequest(), second_act_future.GetCallback());

  EXPECT_TRUE(second_act_future.Get().has_value());
}

TEST_F(ActorKeyedServiceAdapterTest, ServerStopIsNotReportedAsTaskStopped) {
  TaskId task_id = StartTask();
  base::test::TestFuture<bool> stop_future;
  adapter_.StopTask(task_id, proto::StopTaskRequest(),
                    stop_future.GetCallback());
  ASSERT_TRUE(stop_future.Get());

  TaskStoppedFuture<proto::PerformActionsResponse> act_future;
  adapter_.Act(task_id, MakeLongWaitRequest(), act_future.GetCallback());

  EXPECT_TRUE(act_future.Get().has_value());
}

TEST_F(ActorKeyedServiceAdapterTest, InterruptedActTaskStoppedIsReportedOnce) {
  TaskId task_id = StartTask();
  TaskStoppedFuture<proto::PerformActionsResponse> first_act_future;
  adapter_.Act(task_id, MakeLongWaitRequest(), first_act_future.GetCallback());
  actor_service_->StopTask(task_id, ActorTask::StoppedReason::kStoppedByUser);
  ASSERT_FALSE(first_act_future.Get().has_value());

  TaskStoppedFuture<proto::PerformActionsResponse> second_act_future;
  adapter_.Act(task_id, MakeLongWaitRequest(), second_act_future.GetCallback());

  EXPECT_TRUE(second_act_future.Get().has_value());
}

TEST_F(ActorKeyedServiceAdapterTest,
       ServerStopDuringActIsNotReportedAsTaskStopped) {
  TaskId task_id = StartTask();
  TaskStoppedFuture<proto::PerformActionsResponse> act_future;
  adapter_.Act(task_id, MakeLongWaitRequest(), act_future.GetCallback());

  base::test::TestFuture<bool> stop_future;
  adapter_.StopTask(task_id, proto::StopTaskRequest(),
                    stop_future.GetCallback());

  EXPECT_TRUE(act_future.Get().has_value());
}

TEST_F(ActorKeyedServiceAdapterTest,
       ResumeTaskInterruptedByObserverStopReturnsTaskStopped) {
  TaskId task_id = StartTask();
  ResponseFuture<proto::PauseTaskResponse> pause_future;
  adapter_.PauseTask(task_id, proto::PauseTaskRequest(),
                     pause_future.GetCallback());
  ASSERT_EQ(pause_future.Get().status(), proto::PauseTaskResponse::STATUS_OK);
  base::CallbackListSubscription subscription =
      actor_service_->AddTaskStateChangedCallback(
          base::BindLambdaForTesting([&](ActorTask& task) {
            if (task.id() == task_id && !task.IsCompleted() &&
                task.GetState() != ActorTask::State::kPausedByActor &&
                task.GetState() != ActorTask::State::kPausedByUser) {
              actor_service_->StopTask(
                  task_id, ActorTask::StoppedReason::kStoppedByUser);
            }
          }));

  proto::ResumeTaskRequest resume_request;
  resume_request.mutable_observation_config()->set_level(
      proto::ObservationConfig::OBSERVATION_LEVEL_STATUS_ONLY);
  TaskStoppedFuture<proto::ResumeTaskResponse> resume_future;
  adapter_.ResumeTask(task_id, resume_request, resume_future.GetCallback());

  ASSERT_FALSE(resume_future.Get().has_value());
  EXPECT_EQ(resume_future.Get().error().reason(),
            proto::TaskStopped::STOPPED_BY_USER);
}

TEST_F(ActorKeyedServiceAdapterTest, PauseTaskAfterUserStopReturnsTaskStopped) {
  TaskId task_id = StartTask();
  actor_service_->StopTask(task_id, ActorTask::StoppedReason::kStoppedByUser);

  TaskStoppedFuture<proto::PauseTaskResponse> pause_future;
  adapter_.PauseTask(task_id, proto::PauseTaskRequest(),
                     pause_future.GetCallback());

  ASSERT_FALSE(pause_future.Get().has_value());
  EXPECT_EQ(pause_future.Get().error().reason(),
            proto::TaskStopped::STOPPED_BY_USER);
}

TEST_F(ActorKeyedServiceAdapterTest, OldestStopIsDroppedPastCap) {
  std::vector<TaskId> task_ids;
  for (int i = 0; i < 65; ++i) {
    task_ids.push_back(StartTask());
  }
  for (TaskId task_id : task_ids) {
    actor_service_->StopTask(task_id, ActorTask::StoppedReason::kStoppedByUser);
  }

  TaskStoppedFuture<proto::PerformActionsResponse> act_future;
  adapter_.Act(task_ids.front(), MakeLongWaitRequest(),
               act_future.GetCallback());

  EXPECT_TRUE(act_future.Get().has_value());
}

TEST_F(ActorKeyedServiceAdapterTest, NewestStopIsKeptPastCap) {
  std::vector<TaskId> task_ids;
  for (int i = 0; i < 65; ++i) {
    task_ids.push_back(StartTask());
  }
  for (TaskId task_id : task_ids) {
    actor_service_->StopTask(task_id, ActorTask::StoppedReason::kStoppedByUser);
  }

  TaskStoppedFuture<proto::PerformActionsResponse> act_future;
  adapter_.Act(task_ids.back(), MakeLongWaitRequest(),
               act_future.GetCallback());

  ASSERT_FALSE(act_future.Get().has_value());
  EXPECT_EQ(act_future.Get().error().reason(),
            proto::TaskStopped::STOPPED_BY_USER);
}

TEST_F(ActorKeyedServiceAdapterTest, SecondOldestStopIsKeptPastCap) {
  std::vector<TaskId> task_ids;
  for (int i = 0; i < 65; ++i) {
    task_ids.push_back(StartTask());
  }
  for (TaskId task_id : task_ids) {
    actor_service_->StopTask(task_id, ActorTask::StoppedReason::kStoppedByUser);
  }

  TaskStoppedFuture<proto::PerformActionsResponse> act_future;
  adapter_.Act(task_ids[1], MakeLongWaitRequest(), act_future.GetCallback());

  EXPECT_FALSE(act_future.Get().has_value());
}

TEST_F(ActorKeyedServiceAdapterTest,
       PauseTaskDestroyingAdapterInObserverDoesNotInvokeCallback) {
  auto ephemeral_adapter = std::make_unique<ActorKeyedServiceAdapter>(
      actor_service_, &enterprise_policy_checker_, kTransportSessionId,
      flow_recorder_.GetSink());
  base::test::TestFuture<TaskId, proto::StartTaskResponse> start_future;
  ephemeral_adapter->StartTask(proto::StartTaskRequest(),
                               start_future.GetCallback());
  TaskId task_id = std::get<0>(start_future.Get());
  ASSERT_TRUE(task_id);

  base::CallbackListSubscription sub =
      actor_service_->AddTaskStateChangedCallback(
          base::BindLambdaForTesting([&](ActorTask& task) {
            if (task.id() == task_id && task.IsPaused()) {
              ephemeral_adapter.reset();
            }
          }));

  bool callback_invoked = false;
  ephemeral_adapter->PauseTask(
      task_id, proto::PauseTaskRequest(),
      base::BindLambdaForTesting(
          [&](base::expected<proto::PauseTaskResponse, proto::TaskStopped>) {
            callback_invoked = true;
          }));

  EXPECT_FALSE(callback_invoked);
}

TEST_F(ActorKeyedServiceAdapterTest,
       ResolveYieldStoppedInFlightReturnsTaskStopped) {
  TaskId task_id = StartTask();
  const std::string yield_id =
      StartActAndBeginYield(task_id, /*wait_time_ms=*/60000);
  ASSERT_FALSE(yield_id.empty());

  proto::ResolveYieldRequest resolve_request;
  resolve_request.set_yield_id(yield_id);
  TaskStoppedFuture<proto::ResolveYieldResponse> resolve_future;
  adapter_.ResolveYield(task_id, resolve_request, resolve_future.GetCallback());
  ASSERT_FALSE(resolve_future.IsReady());

  actor_service_->StopTask(task_id, ActorTask::StoppedReason::kStoppedByUser);

  ASSERT_FALSE(resolve_future.Get().has_value());
  EXPECT_EQ(resolve_future.Get().error().reason(),
            proto::TaskStopped::STOPPED_BY_USER);
}

TEST_F(ActorKeyedServiceAdapterTest, ServerStopClearsRecordedBrowserStop) {
  TaskId task_id = StartTask();
  actor_service_->StopTask(task_id, ActorTask::StoppedReason::kStoppedByUser);
  base::test::TestFuture<bool> stop_future;
  adapter_.StopTask(task_id, proto::StopTaskRequest(),
                    stop_future.GetCallback());
  ASSERT_FALSE(stop_future.Get());

  TaskStoppedFuture<proto::PerformActionsResponse> act_future;
  adapter_.Act(task_id, MakeLongWaitRequest(), act_future.GetCallback());

  EXPECT_TRUE(act_future.Get().has_value());
}

TEST_F(ActorKeyedServiceAdapterTest,
       ActAfterBrowserShutdownReturnsBrowserShutdownTaskStopped) {
  TaskId task_id = StartTask();
  actor_service_->StopTask(task_id, ActorTask::StoppedReason::kShutdown);

  TaskStoppedFuture<proto::PerformActionsResponse> act_future;
  adapter_.Act(task_id, MakeLongWaitRequest(), act_future.GetCallback());

  ASSERT_FALSE(act_future.Get().has_value());
  EXPECT_EQ(act_future.Get().error().reason(),
            proto::TaskStopped::BROWSER_SHUTDOWN);
}

TEST_F(ActorKeyedServiceAdapterTest,
       ActAfterUnmappedStopReasonReturnsUnspecifiedTaskStopped) {
  TaskId task_id = StartTask();
  actor_service_->StopTask(task_id, ActorTask::StoppedReason::kModelError);

  TaskStoppedFuture<proto::PerformActionsResponse> act_future;
  adapter_.Act(task_id, MakeLongWaitRequest(), act_future.GetCallback());

  ASSERT_FALSE(act_future.Get().has_value());
  EXPECT_EQ(act_future.Get().error().reason(),
            proto::TaskStopped::REASON_UNSPECIFIED);
}

TEST_F(ActorKeyedServiceAdapterTest,
       ExternalTaskStopIsNotReportedAsTaskStopped) {
  TaskId external_task_id =
      actor_service_->CreateTask(TaskSourceInfo(TaskSourceInfo::Client::kGlic),
                                 &enterprise_policy_checker_);
  actor_service_->StopTask(external_task_id,
                           ActorTask::StoppedReason::kStoppedByUser);

  TaskStoppedFuture<proto::PerformActionsResponse> act_future;
  adapter_.Act(external_task_id, MakeLongWaitRequest(),
               act_future.GetCallback());

  EXPECT_TRUE(act_future.Get().has_value());
}

TEST_F(ActorKeyedServiceAdapterTest,
       ExternalTaskStopsDoNotEvictAdapterStoppedTask) {
  TaskId task_id = StartTask();
  actor_service_->StopTask(task_id, ActorTask::StoppedReason::kStoppedByUser);
  for (int i = 0; i < 64; ++i) {
    TaskId external_task_id = actor_service_->CreateTask(
        TaskSourceInfo(TaskSourceInfo::Client::kGlic),
        &enterprise_policy_checker_);
    actor_service_->StopTask(external_task_id,
                             ActorTask::StoppedReason::kStoppedByUser);
  }

  TaskStoppedFuture<proto::PerformActionsResponse> act_future;
  adapter_.Act(task_id, MakeLongWaitRequest(), act_future.GetCallback());

  ASSERT_FALSE(act_future.Get().has_value());
  EXPECT_EQ(act_future.Get().error().reason(),
            proto::TaskStopped::STOPPED_BY_USER);
}

class ActorKeyedServiceAdapterReturnsBeforeStateChangeTest
    : public ActorKeyedServiceAdapterTest {
 public:
  ActorKeyedServiceAdapterReturnsBeforeStateChangeTest()
      : ActorKeyedServiceAdapterTest(
            base::test::TaskEnvironment::TimeSource::MOCK_TIME,
            MakeEnabledFeatures()) {}

 private:
  static base::test::ScopedFeatureList MakeEnabledFeatures() {
    base::test::ScopedFeatureList features;
    features.InitWithFeatures({kGlicPerformActionsReturnsBeforeStateChange,
                               browser_actuator::kBrowserActuatorFlowLogging},
                              {});
    return features;
  }
};

TEST_F(ActorKeyedServiceAdapterReturnsBeforeStateChangeTest,
       ActInterruptedByUserNavigatedAwayBeforeStateChangeReturnsTaskStopped) {
  TaskId task_id = StartTask();
  TaskStoppedFuture<proto::PerformActionsResponse> act_future;
  adapter_.Act(task_id, MakeLongWaitRequest(), act_future.GetCallback());

  actor_service_->StopTask(task_id,
                           ActorTask::StoppedReason::kUserNavigatedAway);

  ASSERT_FALSE(act_future.Get().has_value());
  EXPECT_EQ(act_future.Get().error().reason(),
            proto::TaskStopped::USER_NAVIGATED_AWAY);
}

TEST_F(ActorKeyedServiceAdapterReturnsBeforeStateChangeTest,
       ActInterruptedByUserNavigatedAwayBeforeStateChangeSkipsObservations) {
  ActorJournalRecorder recorder(actor_service_->GetJournal());
  ScopedHeadlessActorSurface headless =
      actor_service_->CreateHeadlessActorSurface();
  proto::StartTaskRequest start_request;
  proto::TargetSurface* target = start_request.add_target_surfaces();
  target->set_tab_id(headless.actor_surface_handle().raw_value());
  target->set_execution_mode(proto::TargetSurface::HEADLESS);
  base::test::TestFuture<TaskId, proto::StartTaskResponse> start_future;
  adapter_.StartTask(start_request, start_future.GetCallback());
  ASSERT_EQ(std::get<1>(start_future.Get()).status(),
            proto::StartTaskResponse::STATUS_OK);
  TaskId task_id = std::get<0>(start_future.Get());
  TaskStoppedFuture<proto::PerformActionsResponse> act_future;
  adapter_.Act(task_id, MakeLongWaitRequest(), act_future.GetCallback());

  actor_service_->StopTask(task_id,
                           ActorTask::StoppedReason::kUserNavigatedAway);
  ASSERT_TRUE(act_future.IsReady());

  EXPECT_TRUE(recorder.GetEntries("TabObservationController").empty());
}

TEST_F(
    ActorKeyedServiceAdapterReturnsBeforeStateChangeTest,
    ActInterruptedByUserNavigatedAwayBeforeStateChangeDoesNotRecordDuplicateStop) {
  TaskId task_id = StartTask();
  TaskStoppedFuture<proto::PerformActionsResponse> first_act_future;
  adapter_.Act(task_id, MakeLongWaitRequest(), first_act_future.GetCallback());
  actor_service_->StopTask(task_id,
                           ActorTask::StoppedReason::kUserNavigatedAway);
  ASSERT_FALSE(first_act_future.Get().has_value());

  TaskStoppedFuture<proto::PerformActionsResponse> second_act_future;
  adapter_.Act(task_id, MakeLongWaitRequest(), second_act_future.GetCallback());

  EXPECT_TRUE(second_act_future.Get().has_value());
}

TEST_F(
    ActorKeyedServiceAdapterReturnsBeforeStateChangeTest,
    ActInterruptedByUserNavigatedAwayBeforeStateChangeSkipsFlowFailureStaging) {
  TaskId task_id = StartTask();
  bool observed_completed = false;
  bool has_pending_failure = false;
  base::CallbackListSubscription sub =
      actor_service_->AddTaskStateChangedCallback(
          base::BindLambdaForTesting([&](ActorTask& task) {
            if (task.id() == task_id && task.IsCompleted()) {
              observed_completed = true;
              has_pending_failure =
                  task.flow_logger() &&
                  task.flow_logger()->pending_failure().has_value();
            }
          }));
  TaskStoppedFuture<proto::PerformActionsResponse> act_future;
  adapter_.Act(task_id, MakeLongWaitRequest(), act_future.GetCallback());

  actor_service_->StopTask(task_id,
                           ActorTask::StoppedReason::kUserNavigatedAway);
  ASSERT_TRUE(observed_completed);

  EXPECT_FALSE(has_pending_failure);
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
  TaskStoppedFuture<proto::ResolveYieldResponse> resolve_future;
  adapter_.ResolveYield(task_id, resolve_request, resolve_future.GetCallback());
  ASSERT_TRUE(resolve_future.IsReady());
  ASSERT_FALSE(resolve_future.Get().has_value());
  EXPECT_EQ(resolve_future.Get().error().reason(),
            proto::TaskStopped::TAB_DETACHED);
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
  ResponseFuture<proto::ResolveYieldResponse> resolve_future;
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
  ResponseFuture<proto::ResolveYieldResponse> resolve_future;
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

  ResponseFuture<proto::PerformActionsResponse> first_future;
  adapter_.Act(task_id, wait_request, first_future.GetCallback());
  EXPECT_FALSE(first_future.IsReady());

  ResponseFuture<proto::PerformActionsResponse> overlap_future;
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
  ResponseFuture<proto::PerformActionsResponse> act_future;
  adapter_.Act(task_id, wait_request, act_future.GetCallback());
  task_environment_.FastForwardBy(base::Milliseconds(10));

  ResponseFuture<proto::PauseTaskResponse> pause_future;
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

  ResponseFuture<proto::ResumeTaskResponse> resume_future;
  proto::ResumeTaskRequest resume_request;
  resume_request.mutable_observation_config()->set_level(
      proto::ObservationConfig::OBSERVATION_LEVEL_NONE);
  adapter_.ResumeTask(task_id, resume_request, resume_future.GetCallback());
  ASSERT_TRUE(resume_future.Wait());
  EXPECT_EQ(resume_future.Get().status(), proto::ResumeTaskResponse::STATUS_OK);

  proto::PerformActionsRequest short_wait;
  short_wait.add_actions()->mutable_wait()->set_wait_time_ms(0);
  ResponseFuture<proto::PerformActionsResponse> next_future;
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
  ResponseFuture<proto::PerformActionsResponse> act_future;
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
  ResponseFuture<proto::PerformActionsResponse> first_future;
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
  ResponseFuture<proto::PerformActionsResponse> next_future;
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
        ActuationFlowLogger::FlowSink(),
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
      ResponseFuture<proto::PerformActionsResponse>& act_future,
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
  ResponseFuture<proto::PerformActionsResponse> act_future;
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
  ResponseFuture<proto::ResolveYieldResponse> resolve_future;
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
    ResponseFuture<proto::PerformActionsResponse> act_future;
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

    ResponseFuture<proto::PauseTaskResponse> pause_future;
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

    ResponseFuture<proto::ResumeTaskResponse> resume_future;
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
    ResponseFuture<proto::PerformActionsResponse> next_future;
    yield_adapter_->Act(task_id, short_wait, next_future.GetCallback());
    ASSERT_TRUE(next_future.Wait());
    EXPECT_EQ(next_future.Get().status(),
              proto::PerformActionsResponse::STATUS_OK);
  }

  // 2. Pause during pending yield invalidates the yield and allows Resume+Act.
  {
    TaskId task_id = StartYieldTask();
    ResponseFuture<proto::PerformActionsResponse> act_future;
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

    ResponseFuture<proto::PauseTaskResponse> pause_future;
    proto::PauseTaskRequest pause_req;
    pause_req.set_reason(proto::PauseTaskRequest::USER_REQUESTED);
    yield_adapter_->PauseTask(task_id, pause_req, pause_future.GetCallback());
    EXPECT_EQ(pause_future.Get().status(), proto::PauseTaskResponse::STATUS_OK);
    EXPECT_FALSE(dialog_invoked);

    proto::ResolveYieldRequest stale_resolve;
    stale_resolve.set_yield_id(yield_id);
    stale_resolve.mutable_credential_selection()->set_denied(true);
    ResponseFuture<proto::ResolveYieldResponse> resolve_future;
    yield_adapter_->ResolveYield(task_id, stale_resolve,
                                 resolve_future.GetCallback());
    ASSERT_TRUE(resolve_future.IsReady());
    EXPECT_EQ(resolve_future.Get().status(),
              proto::ResolveYieldResponse::STATUS_YIELD_NOT_FOUND_OR_EXPIRED);

    task_environment_.FastForwardBy(base::Milliseconds(10));
    ResponseFuture<proto::ResumeTaskResponse> resume_future;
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
    ResponseFuture<proto::PerformActionsResponse> next_future;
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
    ResponseFuture<proto::PerformActionsResponse> act_future;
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
    ResponseFuture<proto::PerformActionsResponse> act_future;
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
    ResponseFuture<proto::ResolveYieldResponse> resolve_future;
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
    ResponseFuture<proto::PerformActionsResponse> act_future;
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
        ActuationFlowLogger::FlowSink(),
        std::make_unique<TabContextItemUploader>(&mock_sync_service_));
    TaskId task_id = StartYieldTask();
    ResponseFuture<proto::PerformActionsResponse> act_future;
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

class ActorKeyedServiceAdapterNavigationConfirmationTest
    : public ActorKeyedServiceAdapterTest {
 public:
  ActorKeyedServiceAdapterNavigationConfirmationTest()
      : ActorKeyedServiceAdapterTest(
            base::test::TaskEnvironment::TimeSource::MOCK_TIME,
            MakeEnabledFeatures()) {}

 protected:
  using Step = browser_actuator::BrowserActuatorFlow::Step;

  static base::test::ScopedFeatureList MakeEnabledFeatures() {
    base::test::ScopedFeatureList features;
    features.InitWithFeatures(
        /*enabled_features=*/{kActorTransportNavigationConfirmationYield,
                              browser_actuator::kBrowserActuatorFlowLogging},
        /*disabled_features=*/{});
    return features;
  }

  void StartLongWaitAct(
      TaskId task_id,
      ResponseFuture<proto::PerformActionsResponse>& act_future,
      int wait_time_ms = 5000) {
    proto::PerformActionsRequest request;
    request.add_actions()->mutable_wait()->set_wait_time_ms(wait_time_ms);
    request.mutable_observation_config()->set_level(
        proto::ObservationConfig::OBSERVATION_LEVEL_NONE);
    adapter_.Act(task_id, request, act_future.GetCallback());
    task_environment_.FastForwardBy(base::Milliseconds(10));
  }

  ActorTaskDelegate* GetActiveTaskDelegate(TaskId task_id) {
    ActorTask* task = actor_service_->GetTask(task_id);
    CHECK(task);
    CHECK(task->delegate());
    return task->delegate().get();
  }

  bool Stop(TaskId task_id, proto::StopTaskRequest::Reason reason) {
    proto::StopTaskRequest request;
    request.set_reason(reason);
    base::test::TestFuture<bool> future;
    adapter_.StopTask(task_id, request, future.GetCallback());
    return future.Get();
  }
};

TEST_F(ActorKeyedServiceAdapterNavigationConfirmationTest,
       NavigationConfirmationYieldAndResolveEndToEnd) {
  TaskId task_id = StartTask();
  ResponseFuture<proto::PerformActionsResponse> act_future;
  StartLongWaitAct(task_id, act_future);

  base::test::TestFuture<webui::mojom::NavigationConfirmationResponsePtr>
      confirm_future;
  GetActiveTaskDelegate(task_id)->RequestToConfirmNavigation(
      task_id, url::Origin::Create(GURL("https://example.com")),
      confirm_future.GetCallback());
  ASSERT_TRUE(act_future.Wait());
  EXPECT_EQ(act_future.Get().status(),
            proto::PerformActionsResponse::STATUS_YIELDED_TO_AGENT);
  EXPECT_EQ(act_future.Get()
                .agent_yield()
                .navigation_confirmation()
                .navigation_origin(),
            "https://example.com");

  ActorTask* task = actor_service_->GetTask(task_id);
  ASSERT_TRUE(task);
  EXPECT_EQ(task->GetState(), ActorTask::State::kActing);
  ASSERT_TRUE(task->flow_logger());
  EXPECT_FALSE(task->flow_logger()->is_awaiting_user_confirmation());
  EXPECT_TRUE(flow_recorder_.batches().empty());

  proto::ResolveYieldRequest resolve_request;
  resolve_request.set_yield_id(act_future.Get().agent_yield().yield_id());
  resolve_request.mutable_observation_config()->set_level(
      proto::ObservationConfig::OBSERVATION_LEVEL_NONE);
  resolve_request.mutable_navigation_confirmation()->set_permission_granted(
      true);
  ResponseFuture<proto::ResolveYieldResponse> resolve_future;
  adapter_.ResolveYield(task_id, resolve_request, resolve_future.GetCallback());
  ASSERT_TRUE(confirm_future.IsReady());
  ASSERT_TRUE(confirm_future.Get()->result->is_permission_granted());
  EXPECT_TRUE(confirm_future.Get()->result->get_permission_granted());

  task_environment_.FastForwardBy(base::Seconds(5));
  ASSERT_TRUE(resolve_future.Wait());
  EXPECT_EQ(resolve_future.Get().status(),
            proto::ResolveYieldResponse::STATUS_OK);
  EXPECT_EQ(resolve_future.Get().perform_actions().status(),
            proto::PerformActionsResponse::STATUS_OK);

  EXPECT_TRUE(Stop(task_id, proto::StopTaskRequest::TASK_COMPLETED));
  ASSERT_EQ(flow_recorder_.batches().size(), 1u);
  EXPECT_THAT(
      StepTypes(flow_recorder_.flow(0)),
      AllOf(testing::Not(testing::Contains(
                Step::ACTUATION_TURN_USER_CONFIRMATION_RESPONSE_RECEIVED)),
            testing::Not(testing::Contains(
                Step::ACTUATION_TURN_USER_PROVIDED_RESPONSE))));
}

TEST_F(ActorKeyedServiceAdapterNavigationConfirmationTest,
       PauseTaskAndStopTaskMidYieldInvalidateAndDropCallback) {
  // 1. PauseTask mid-yield invalidates the yield and drops the callback.
  {
    TaskId task_id = StartTask();
    ResponseFuture<proto::PerformActionsResponse> act_future;
    StartLongWaitAct(task_id, act_future);

    bool callback_invoked = false;
    bool drop_guard_ran = false;
    base::ScopedClosureRunner drop_guard(
        base::BindLambdaForTesting([&]() { drop_guard_ran = true; }));
    GetActiveTaskDelegate(task_id)->RequestToConfirmNavigation(
        task_id, url::Origin::Create(GURL("https://example.com")),
        base::BindOnce(
            [](bool* invoked, base::ScopedClosureRunner /*guard*/,
               webui::mojom::NavigationConfirmationResponsePtr) {
              *invoked = true;
            },
            &callback_invoked, std::move(drop_guard)));
    ASSERT_TRUE(act_future.Wait());
    const std::string yield_id = act_future.Get().agent_yield().yield_id();
    EXPECT_FALSE(drop_guard_ran);

    ResponseFuture<proto::PauseTaskResponse> pause_future;
    proto::PauseTaskRequest pause_req;
    pause_req.set_reason(proto::PauseTaskRequest::USER_REQUESTED);
    adapter_.PauseTask(task_id, pause_req, pause_future.GetCallback());
    EXPECT_EQ(pause_future.Get().status(), proto::PauseTaskResponse::STATUS_OK);
    EXPECT_TRUE(drop_guard_ran);
    EXPECT_FALSE(callback_invoked);

    proto::ResolveYieldRequest stale_resolve;
    stale_resolve.set_yield_id(yield_id);
    stale_resolve.mutable_navigation_confirmation()->set_permission_granted(
        true);
    ResponseFuture<proto::ResolveYieldResponse> resolve_future;
    adapter_.ResolveYield(task_id, stale_resolve, resolve_future.GetCallback());
    ASSERT_TRUE(resolve_future.IsReady());
    EXPECT_EQ(resolve_future.Get().status(),
              proto::ResolveYieldResponse::STATUS_YIELD_NOT_FOUND_OR_EXPIRED);

    task_environment_.FastForwardBy(base::Milliseconds(10));
    ResponseFuture<proto::ResumeTaskResponse> resume_future;
    proto::ResumeTaskRequest resume_req;
    resume_req.mutable_observation_config()->set_level(
        proto::ObservationConfig::OBSERVATION_LEVEL_NONE);
    adapter_.ResumeTask(task_id, resume_req, resume_future.GetCallback());
    ASSERT_TRUE(resume_future.Wait());
    EXPECT_EQ(resume_future.Get().status(),
              proto::ResumeTaskResponse::STATUS_OK);

    proto::PerformActionsRequest short_wait;
    short_wait.add_actions()->mutable_wait()->set_wait_time_ms(0);
    short_wait.mutable_observation_config()->set_level(
        proto::ObservationConfig::OBSERVATION_LEVEL_NONE);
    ResponseFuture<proto::PerformActionsResponse> next_future;
    adapter_.Act(task_id, short_wait, next_future.GetCallback());
    ASSERT_TRUE(next_future.Wait());
    EXPECT_EQ(next_future.Get().status(),
              proto::PerformActionsResponse::STATUS_OK);
  }

  // 2. StopTask mid-yield invalidates the yield and drops the callback.
  {
    TaskId task_id = StartTask();
    ResponseFuture<proto::PerformActionsResponse> act_future;
    StartLongWaitAct(task_id, act_future);

    bool callback_invoked = false;
    bool drop_guard_ran = false;
    base::ScopedClosureRunner drop_guard(
        base::BindLambdaForTesting([&]() { drop_guard_ran = true; }));
    GetActiveTaskDelegate(task_id)->RequestToConfirmNavigation(
        task_id, url::Origin::Create(GURL("https://example.com")),
        base::BindOnce(
            [](bool* invoked, base::ScopedClosureRunner /*guard*/,
               webui::mojom::NavigationConfirmationResponsePtr) {
              *invoked = true;
            },
            &callback_invoked, std::move(drop_guard)));
    ASSERT_TRUE(act_future.Wait());
    const std::string yield_id = act_future.Get().agent_yield().yield_id();
    EXPECT_FALSE(drop_guard_ran);

    EXPECT_TRUE(Stop(task_id, proto::StopTaskRequest::USER_CANCELLED));
    EXPECT_TRUE(drop_guard_ran);
    EXPECT_FALSE(callback_invoked);

    proto::ResolveYieldRequest stale_resolve;
    stale_resolve.set_yield_id(yield_id);
    stale_resolve.mutable_navigation_confirmation()->set_permission_granted(
        true);
    ResponseFuture<proto::ResolveYieldResponse> resolve_future;
    adapter_.ResolveYield(task_id, stale_resolve, resolve_future.GetCallback());
    ASSERT_TRUE(resolve_future.IsReady());
    EXPECT_EQ(resolve_future.Get().status(),
              proto::ResolveYieldResponse::STATUS_YIELD_NOT_FOUND_OR_EXPIRED);
  }
}

class ActorKeyedServiceAdapterFlowLoggingTest
    : public ActorKeyedServiceAdapterTest {
 public:
  ActorKeyedServiceAdapterFlowLoggingTest()
      : ActorKeyedServiceAdapterTest(
            base::test::TaskEnvironment::TimeSource::MOCK_TIME,
            MakeEnabledFeatureList(),
            kFlowSessionId) {}

 protected:
  using Step = browser_actuator::BrowserActuatorFlow::Step;
  using ActuationTurnMetadata = Step::ActuationTurnMetadata;

  static constexpr char kFlowSessionId[] = "flow-session-1";

  static base::test::ScopedFeatureList MakeEnabledFeatureList() {
    base::test::ScopedFeatureList features;
    features.InitAndEnableFeature(
        browser_actuator::kBrowserActuatorFlowLogging);
    return features;
  }

  TaskId StartTask() {
    base::test::TestFuture<TaskId, proto::StartTaskResponse> future;
    adapter_.StartTask(proto::StartTaskRequest(), future.GetCallback());
    EXPECT_EQ(std::get<1>(future.Get()).status(),
              proto::StartTaskResponse::STATUS_OK);
    return std::get<0>(future.Get());
  }

  // Performs one wait action per entry of `wait_times_ms` without collecting
  // observations, and returns the response status.
  proto::PerformActionsResponse::Status ActWithWaits(
      TaskId task_id,
      std::initializer_list<int> wait_times_ms) {
    proto::PerformActionsRequest request;
    int total_wait_ms = 0;
    for (int wait_time_ms : wait_times_ms) {
      request.add_actions()->mutable_wait()->set_wait_time_ms(wait_time_ms);
      total_wait_ms += wait_time_ms;
    }
    request.mutable_observation_config()->set_level(
        proto::ObservationConfig::OBSERVATION_LEVEL_NONE);
    ResponseFuture<proto::PerformActionsResponse> future;
    adapter_.Act(task_id, request, future.GetCallback());
    task_environment_.FastForwardBy(base::Milliseconds(total_wait_ms));
    if (!future.Wait()) {
      ADD_FAILURE() << "Act() did not respond.";
      return proto::PerformActionsResponse::Status();
    }
    return future.Get().status();
  }

  proto::PauseTaskResponse::Status Pause(
      TaskId task_id,
      proto::PauseTaskRequest::Reason reason) {
    proto::PauseTaskRequest request;
    request.set_reason(reason);
    ResponseFuture<proto::PauseTaskResponse> future;
    adapter_.PauseTask(task_id, request, future.GetCallback());
    return future.Get().status();
  }

  proto::ResumeTaskResponse::Status ResumeWithoutObservations(TaskId task_id) {
    proto::ResumeTaskRequest request;
    request.mutable_observation_config()->set_level(
        proto::ObservationConfig::OBSERVATION_LEVEL_NONE);
    ResponseFuture<proto::ResumeTaskResponse> future;
    adapter_.ResumeTask(task_id, request, future.GetCallback());
    return future.Get().status();
  }

  static proto::ObservationConfig MakeNoObservationConfig() {
    proto::ObservationConfig config;
    config.set_level(proto::ObservationConfig::OBSERVATION_LEVEL_NONE);
    return config;
  }

  static proto::ResolveYieldRequest MakeResolveYieldRequest(
      const std::string& yield_id) {
    proto::ResolveYieldRequest request;
    request.set_yield_id(yield_id);
    *request.mutable_observation_config() = MakeNoObservationConfig();
    return request;
  }

  bool Stop(TaskId task_id, proto::StopTaskRequest::Reason reason) {
    proto::StopTaskRequest request;
    request.set_reason(reason);
    base::test::TestFuture<bool> future;
    adapter_.StopTask(task_id, request, future.GetCallback());
    return future.Get();
  }
};

TEST_F(ActorKeyedServiceAdapterFlowLoggingTest,
       LogsMultiTurnActionsSkippingZeroMsWaitAndCompletion) {
  TaskId task_id = StartTask();

  // Turn 0: a 0 ms wait (omitted) and a 100 ms wait.
  EXPECT_EQ(ActWithWaits(task_id, {0, 100}),
            proto::PerformActionsResponse::STATUS_OK);
  EXPECT_TRUE(flow_recorder_.batches().empty());

  // Turn 1 closes the turn 0 flow with ACTION_RESPONSE_RECEIVED, which keeps
  // turn 0's `turn_index`, and starts task step 2. `ActWithWaits()` requests
  // no observations, so no upload steps are logged.
  EXPECT_EQ(ActWithWaits(task_id, {50}),
            proto::PerformActionsResponse::STATUS_OK);
  ASSERT_EQ(flow_recorder_.batches().size(), 1u);
  EXPECT_EQ(flow_recorder_.batches()[0].session_id, kFlowSessionId);
  EXPECT_EQ(flow_recorder_.batches()[0].task_id, task_id.value());
  EXPECT_THAT(
      flow_recorder_.flow(0).steps(),
      ElementsAre(
          AllOf(HasType(Step::ACTUATION_TURN_FLOW_START), HasTaskStepIndex(1)),
          AllOf(HasType(Step::ACTUATION_TURN_FLOW_START), HasTaskStepIndex(1),
                HasActionCount(2)),
          AllOf(HasType(Step::ACTUATION_TURN_ACTION_EXECUTION_START),
                HasActionIndex(1),
                HasActionCase(optimization_guide::proto::Action::kWait)),
          HasType(Step::ACTUATION_TURN_ACTION_EXECUTION_END),
          AllOf(HasType(Step::ACTUATION_TURN_ACTION_RESPONSE_RECEIVED),
                HasTaskStepIndex(1), HasTurnIndex(0))));

  EXPECT_TRUE(Stop(task_id, proto::StopTaskRequest::TASK_COMPLETED));
  ASSERT_EQ(flow_recorder_.batches().size(), 2u);
  EXPECT_THAT(
      flow_recorder_.flow(1).steps(),
      ElementsAre(
          AllOf(HasType(Step::ACTUATION_TURN_FLOW_START), HasTaskStepIndex(2),
                HasTurnIndex(1), HasActionCount(1)),
          AllOf(HasType(Step::ACTUATION_TURN_ACTION_EXECUTION_START),
                HasActionIndex(0)),
          HasType(Step::ACTUATION_TURN_ACTION_EXECUTION_END),
          AllOf(HasType(Step::ACTUATION_TURN_TASK_COMPLETED_RESPONSE_RECEIVED),
                HasTaskStepIndex(2))));
}

// `Act()` logs the upload steps only when its response carries observations,
// even if the actions fail.
TEST_F(ActorKeyedServiceAdapterFlowLoggingTest,
       ActLogsUploadStepsOnlyWhenResponseCarriesObservations) {
  struct TestCase {
    proto::ObservationConfig::ObservationLevel level;
    bool use_surface;
    bool expect_upload;
  };
  const auto kTestCases = std::to_array<TestCase>({
      {proto::ObservationConfig::OBSERVATION_LEVEL_NONE, /*use_surface=*/true,
       /*expect_upload=*/false},
      {proto::ObservationConfig::OBSERVATION_LEVEL_FULL, /*use_surface=*/false,
       /*expect_upload=*/false},
      {proto::ObservationConfig::OBSERVATION_LEVEL_APC_ONLY,
       /*use_surface=*/false, /*expect_upload=*/false},
      {proto::ObservationConfig::OBSERVATION_LEVEL_STATUS_ONLY,
       /*use_surface=*/true, /*expect_upload=*/true},
      {proto::ObservationConfig::OBSERVATION_LEVEL_APC_ONLY,
       /*use_surface=*/true, /*expect_upload=*/true},
      {proto::ObservationConfig::OBSERVATION_LEVEL_FULL, /*use_surface=*/true,
       /*expect_upload=*/true},
  });
  for (const TestCase& test_case : kTestCases) {
    SCOPED_TRACE(testing::Message()
                 << "level=" << test_case.level
                 << " use_surface=" << test_case.use_surface);
    std::optional<ScopedHeadlessActorSurface> headless;
    proto::StartTaskRequest start_request;
    if (test_case.use_surface) {
      headless.emplace(actor_service_->CreateHeadlessActorSurface());
      proto::TargetSurface* target = start_request.add_target_surfaces();
      target->set_tab_id(headless->actor_surface_handle().raw_value());
      target->set_execution_mode(proto::TargetSurface::HEADLESS);
    }
    base::test::TestFuture<TaskId, proto::StartTaskResponse> start_future;
    adapter_.StartTask(start_request, start_future.GetCallback());
    ASSERT_EQ(std::get<1>(start_future.Get()).status(),
              proto::StartTaskResponse::STATUS_OK);
    TaskId task_id = std::get<0>(start_future.Get());

    proto::PerformActionsRequest request;
    request.add_actions()->mutable_wait()->set_wait_time_ms(0);
    request.mutable_observation_config()->set_level(test_case.level);
    ResponseFuture<proto::PerformActionsResponse> act_future;
    adapter_.Act(task_id, request, act_future.GetCallback());
    ASSERT_TRUE(act_future.Wait());
    EXPECT_EQ(act_future.Get().observations().empty(),
              !test_case.expect_upload);

    const size_t batch_count = flow_recorder_.batches().size();
    EXPECT_TRUE(Stop(task_id, proto::StopTaskRequest::TASK_COMPLETED));
    ASSERT_EQ(flow_recorder_.batches().size(), batch_count + 1);
    const browser_actuator::BrowserActuatorFlow& flow =
        flow_recorder_.flow(batch_count);
    if (test_case.expect_upload) {
      EXPECT_THAT(StepTypes(flow),
                  testing::IsSupersetOf(
                      {Step::ACTUATION_TURN_APC_SCREENSHOT_UPLOAD_START,
                       Step::ACTUATION_TURN_APC_SCREENSHOT_UPLOAD_END}));
    } else {
      EXPECT_THAT(StepTypes(flow),
                  AllOf(testing::Not(testing::Contains(
                            Step::ACTUATION_TURN_APC_SCREENSHOT_UPLOAD_START)),
                        testing::Not(testing::Contains(
                            Step::ACTUATION_TURN_APC_SCREENSHOT_UPLOAD_END))));
    }
  }
}

TEST_F(ActorKeyedServiceAdapterFlowLoggingTest,
       LogsPauseResumeAndUserStopDisposition) {
  TaskId task_id = StartTask();

  EXPECT_EQ(Pause(task_id, proto::PauseTaskRequest::USER_REQUESTED),
            proto::PauseTaskResponse::STATUS_OK);
  ASSERT_EQ(flow_recorder_.batches().size(), 1u);
  EXPECT_THAT(StepTypes(flow_recorder_.flow(0)),
              ElementsAre(Step::ACTUATION_TURN_FLOW_START,
                          Step::ACTUATION_TURN_TASK_PAUSED_BY_USER));

  EXPECT_EQ(ResumeWithoutObservations(task_id),
            proto::ResumeTaskResponse::STATUS_OK);
  EXPECT_TRUE(Stop(task_id, proto::StopTaskRequest::USER_CANCELLED));

  ASSERT_EQ(flow_recorder_.batches().size(), 2u);
  EXPECT_THAT(
      flow_recorder_.flow(1).steps(),
      ElementsAre(
          HasType(Step::ACTUATION_TURN_FLOW_START),
          HasType(Step::ACTUATION_TURN_TASK_RESUMED_BY_USER),
          AllOf(HasType(Step::ACTUATION_TURN_TASK_STOPPED_BY_USER),
                HasTaskDisposition(ActuationTurnMetadata::USER_STOP_BUTTON),
                HasTaskStepIndex(2))));
}

TEST_F(ActorKeyedServiceAdapterFlowLoggingTest,
       LogsUserConfirmationPauseAndResumeResponse) {
  TaskId task_id = StartTask();

  EXPECT_EQ(Pause(task_id, proto::PauseTaskRequest::AWAITING_USER_CONFIRMATION),
            proto::PauseTaskResponse::STATUS_OK);
  ASSERT_EQ(flow_recorder_.batches().size(), 1u);
  EXPECT_THAT(
      StepTypes(flow_recorder_.flow(0)),
      ElementsAre(Step::ACTUATION_TURN_FLOW_START,
                  Step::ACTUATION_TURN_USER_CONFIRMATION_RESPONSE_RECEIVED));

  EXPECT_EQ(ResumeWithoutObservations(task_id),
            proto::ResumeTaskResponse::STATUS_OK);
  EXPECT_TRUE(Stop(task_id, proto::StopTaskRequest::TASK_COMPLETED));

  ASSERT_EQ(flow_recorder_.batches().size(), 2u);
  EXPECT_THAT(
      StepTypes(flow_recorder_.flow(1)),
      ElementsAre(Step::ACTUATION_TURN_FLOW_START,
                  Step::ACTUATION_TURN_USER_PROVIDED_RESPONSE,
                  Step::ACTUATION_TURN_TASK_COMPLETED_RESPONSE_RECEIVED));
}

// Verifies that a confirmation pause during an active act interrupts into
// `kWaitingOnUser` and leaves `pending_failure` empty.
TEST_F(ActorKeyedServiceAdapterFlowLoggingTest,
       ConfirmationPauseDuringActiveActLeavesPendingFailureEmpty) {
  TaskId task_id = StartTask();
  proto::PerformActionsRequest request;
  request.add_actions()->mutable_wait()->set_wait_time_ms(5000);
  request.mutable_observation_config()->set_level(
      proto::ObservationConfig::OBSERVATION_LEVEL_NONE);
  TaskStoppedFuture<proto::PerformActionsResponse> act_future;
  adapter_.Act(task_id, request, act_future.GetCallback());

  EXPECT_EQ(Pause(task_id, proto::PauseTaskRequest::AWAITING_USER_CONFIRMATION),
            proto::PauseTaskResponse::STATUS_OK);

  ActorTask* task = actor_service_->GetTask(task_id);
  ASSERT_TRUE(task);
  EXPECT_EQ(task->GetState(), ActorTask::State::kWaitingOnUser);
  ASSERT_TRUE(task->flow_logger());
  EXPECT_TRUE(task->flow_logger()->is_awaiting_user_confirmation());
  EXPECT_FALSE(task->flow_logger()->pending_failure().has_value());

  ASSERT_EQ(flow_recorder_.batches().size(), 1u);
  EXPECT_THAT(
      StepTypes(flow_recorder_.flow(0)),
      ElementsAre(Step::ACTUATION_TURN_FLOW_START,
                  Step::ACTUATION_TURN_FLOW_START,
                  Step::ACTUATION_TURN_USER_CONFIRMATION_RESPONSE_RECEIVED));

  // A subsequent task failure must not inherit a stale error from the paused
  // act.
  actor_service_->StopTask(task_id, ActorTask::StoppedReason::kChromeFailure);
  ASSERT_FALSE(act_future.Get().has_value());
  EXPECT_EQ(act_future.Get().error().reason(),
            proto::TaskStopped::CHROME_FAILURE);
  ASSERT_EQ(flow_recorder_.batches().size(), 2u);
  EXPECT_THAT(
      flow_recorder_.flow(1).steps(),
      ElementsAre(
          HasType(Step::ACTUATION_TURN_FLOW_START),
          AllOf(HasType(Step::ACTUATION_TURN_FAILED),
                HasFailureReason(ActuationTurnMetadata::UNKNOWN_FAILURE_REASON),
                HasFailureCode("UNKNOWN"), HasNoActionResultCode())));
}

TEST_F(ActorKeyedServiceAdapterFlowLoggingTest,
       YieldToUserPauseAfterPendingYieldClearsConfirmationState) {
  TaskId task_id = StartTask();
  const proto::ObservationConfig none_config = MakeNoObservationConfig();
  const std::string yield_id =
      StartActAndBeginYield(task_id, /*wait_time_ms=*/200, &none_config);
  ASSERT_FALSE(yield_id.empty());
  ASSERT_EQ(flow_recorder_.batches().size(), 1u);

  ActorTask* task = actor_service_->GetTask(task_id);
  ASSERT_TRUE(task);
  ASSERT_TRUE(task->flow_logger());
  ASSERT_TRUE(task->flow_logger()->is_awaiting_user_confirmation());

  // YIELD_TO_USER pauses into kPausedByActor and invalidates the pending yield,
  // clearing awaiting_user_confirmation_ so resume does not falsely log
  // USER_PROVIDED_RESPONSE.
  EXPECT_EQ(Pause(task_id, proto::PauseTaskRequest::YIELD_TO_USER),
            proto::PauseTaskResponse::STATUS_OK);
  EXPECT_FALSE(task->flow_logger()->is_awaiting_user_confirmation());

  EXPECT_EQ(ResumeWithoutObservations(task_id),
            proto::ResumeTaskResponse::STATUS_OK);
  EXPECT_TRUE(Stop(task_id, proto::StopTaskRequest::TASK_COMPLETED));

  ASSERT_EQ(flow_recorder_.batches().size(), 2u);
  EXPECT_THAT(
      StepTypes(flow_recorder_.flow(1)),
      ElementsAre(Step::ACTUATION_TURN_FLOW_START,
                  Step::ACTUATION_TURN_TASK_COMPLETED_RESPONSE_RECEIVED));
}

TEST_F(ActorKeyedServiceAdapterFlowLoggingTest,
       OverlappingConfirmationPauseAfterYieldDoesNotDuplicateConfirmationFlow) {
  TaskId task_id = StartTask();
  const proto::ObservationConfig none_config = MakeNoObservationConfig();
  const std::string yield_id =
      StartActAndBeginYield(task_id, /*wait_time_ms=*/200, &none_config);
  ASSERT_FALSE(yield_id.empty());
  ASSERT_EQ(flow_recorder_.batches().size(), 1u);

  // Overlapping confirmation pause must not emit a duplicate confirmation flow.
  EXPECT_EQ(Pause(task_id, proto::PauseTaskRequest::AWAITING_USER_CONFIRMATION),
            proto::PauseTaskResponse::STATUS_OK);
  EXPECT_EQ(flow_recorder_.batches().size(), 1u);

  EXPECT_EQ(ResumeWithoutObservations(task_id),
            proto::ResumeTaskResponse::STATUS_OK);
  EXPECT_TRUE(Stop(task_id, proto::StopTaskRequest::TASK_COMPLETED));

  ASSERT_EQ(flow_recorder_.batches().size(), 2u);
  EXPECT_THAT(
      StepTypes(flow_recorder_.flow(1)),
      ElementsAre(Step::ACTUATION_TURN_FLOW_START,
                  Step::ACTUATION_TURN_USER_PROVIDED_RESPONSE,
                  Step::ACTUATION_TURN_TASK_COMPLETED_RESPONSE_RECEIVED));
}

// The confirmation interrupt runs on the task, so it still logs the
// confirmation when a reentrant observer destroys the adapter.
TEST_F(ActorKeyedServiceAdapterFlowLoggingTest,
       ConfirmationPauseLogsWhenObserverDestroysAdapter) {
  FlowRecorder local_recorder;
  auto ephemeral_adapter = std::make_unique<ActorKeyedServiceAdapter>(
      actor_service_, &enterprise_policy_checker_, kFlowSessionId,
      local_recorder.GetSink());
  base::test::TestFuture<TaskId, proto::StartTaskResponse> start_future;
  ephemeral_adapter->StartTask(proto::StartTaskRequest(),
                               start_future.GetCallback());
  TaskId task_id = std::get<0>(start_future.Get());
  ASSERT_TRUE(task_id);

  base::CallbackListSubscription subscription =
      actor_service_->AddTaskStateChangedCallback(
          base::BindLambdaForTesting([&ephemeral_adapter](ActorTask& task) {
            if (task.GetState() == ActorTask::State::kWaitingOnUser) {
              ephemeral_adapter.reset();
            }
          }));

  proto::PauseTaskRequest pause_request;
  pause_request.set_reason(proto::PauseTaskRequest::AWAITING_USER_CONFIRMATION);
  bool pause_called = false;
  ephemeral_adapter->PauseTask(
      task_id, pause_request,
      base::BindLambdaForTesting(
          [&](base::expected<proto::PauseTaskResponse, proto::TaskStopped>) {
            pause_called = true;
          }));
  EXPECT_FALSE(pause_called);
  EXPECT_EQ(ephemeral_adapter, nullptr);
  subscription = {};

  ActorTask* task = actor_service_->GetTask(task_id);
  ASSERT_TRUE(task);
  EXPECT_EQ(task->GetState(), ActorTask::State::kWaitingOnUser);
  ASSERT_TRUE(task->flow_logger());
  EXPECT_TRUE(task->flow_logger()->is_awaiting_user_confirmation());
  ASSERT_EQ(local_recorder.batches().size(), 1u);
  EXPECT_THAT(
      StepTypes(local_recorder.flow(0)),
      ElementsAre(Step::ACTUATION_TURN_FLOW_START,
                  Step::ACTUATION_TURN_USER_CONFIRMATION_RESPONSE_RECEIVED));
  actor_service_->StopTask(task_id, ActorTask::StoppedReason::kTaskComplete);
}

TEST_F(ActorKeyedServiceAdapterFlowLoggingTest, LogsYieldBeginAndResolveSteps) {
  TaskId task_id = StartTask();
  const proto::ObservationConfig none_config = MakeNoObservationConfig();
  int resolve_count = 0;
  const std::string yield_id =
      StartActAndBeginYield(task_id, /*wait_time_ms=*/200, &none_config,
                            /*accept_resolve=*/true, &resolve_count,
                            /*pre_yield_delay=*/base::Milliseconds(50));
  ASSERT_FALSE(yield_id.empty());

  // The yield closes flow 1 with USER_CONFIRMATION_RESPONSE_RECEIVED.
  ASSERT_EQ(flow_recorder_.batches().size(), 1u);
  EXPECT_EQ(StepTypes(flow_recorder_.flow(0)).back(),
            Step::ACTUATION_TURN_USER_CONFIRMATION_RESPONSE_RECEIVED);

  // The user takes 30 seconds to respond. `AdvanceClock()` keeps the wait
  // timer from firing before the yield resolves.
  task_environment_.AdvanceClock(base::Seconds(30));
  ResponseFuture<proto::ResolveYieldResponse> resolve_future;
  adapter_.ResolveYield(task_id, MakeResolveYieldRequest(yield_id),
                        resolve_future.GetCallback());
  EXPECT_EQ(resolve_count, 1);
  task_environment_.FastForwardBy(base::Milliseconds(200));
  ASSERT_TRUE(resolve_future.Wait());
  EXPECT_EQ(resolve_future.Get().status(),
            proto::ResolveYieldResponse::STATUS_OK);

  EXPECT_TRUE(Stop(task_id, proto::StopTaskRequest::TASK_COMPLETED));
  ASSERT_EQ(flow_recorder_.batches().size(), 2u);
  // The act and the resolution request no observations, so no upload steps are
  // logged.
  EXPECT_THAT(
      StepTypes(flow_recorder_.flow(1)),
      ElementsAre(Step::ACTUATION_TURN_FLOW_START,
                  Step::ACTUATION_TURN_USER_PROVIDED_RESPONSE,
                  Step::ACTUATION_TURN_ACTION_EXECUTION_START,
                  Step::ACTUATION_TURN_ACTION_EXECUTION_END,
                  Step::ACTUATION_TURN_TASK_COMPLETED_RESPONSE_RECEIVED));

  // The action started before the yield opened flow 2. Its steps are clamped,
  // so `time_offset` values stay monotonic after the user response.
  const auto& steps = flow_recorder_.flow(1).steps();
  auto offset_ms = [&steps](int index) {
    const auto& offset = steps[index].time_offset();
    return offset.seconds() * 1000 + offset.nanos() / 1000000;
  };
  for (int i = 1; i < steps.size(); ++i) {
    EXPECT_GE(offset_ms(i), offset_ms(i - 1)) << "step " << i;
  }
  EXPECT_EQ(offset_ms(1), 30000);
  EXPECT_GE(offset_ms(2), 30000);
}

TEST_F(ActorKeyedServiceAdapterFlowLoggingTest,
       FailedYieldResolutionDoesNotEmitUserProvidedResponse) {
  TaskId task_id = StartTask();
  const proto::ObservationConfig none_config = MakeNoObservationConfig();
  int resolve_count = 0;
  const std::string yield_id =
      StartActAndBeginYield(task_id, /*wait_time_ms=*/200, &none_config,
                            /*accept_resolve=*/false, &resolve_count);
  ASSERT_FALSE(yield_id.empty());
  ASSERT_EQ(flow_recorder_.batches().size(), 1u);

  ResponseFuture<proto::ResolveYieldResponse> resolve_future;
  adapter_.ResolveYield(task_id, MakeResolveYieldRequest(yield_id),
                        resolve_future.GetCallback());
  ASSERT_TRUE(resolve_future.Wait());
  EXPECT_EQ(resolve_count, 1);
  EXPECT_EQ(resolve_future.Get().status(),
            proto::ResolveYieldResponse::STATUS_INVALID_ANSWER);

  EXPECT_TRUE(Stop(task_id, proto::StopTaskRequest::USER_CANCELLED));
  ASSERT_EQ(flow_recorder_.batches().size(), 2u);
  EXPECT_THAT(StepTypes(flow_recorder_.flow(1)),
              ElementsAre(Step::ACTUATION_TURN_FLOW_START,
                          Step::ACTUATION_TURN_TASK_STOPPED_BY_USER));
}

TEST_F(ActorKeyedServiceAdapterFlowLoggingTest,
       AgentYieldDoesNotEmitUserConfirmationFlowSteps) {
  const proto::ObservationConfig none_config = MakeNoObservationConfig();

  // Case 1: Begin + resolve an AgentYield does not emit user confirmation
  // steps or set awaiting-user-confirmation state.
  {
    TaskId task_id = StartTask();
    int resolve_count = 0;
    const std::string yield_id =
        StartActAndBeginAgentYield(task_id, /*wait_time_ms=*/200, &none_config,
                                   /*accept_resolve=*/true, &resolve_count);
    ASSERT_FALSE(yield_id.empty());
    EXPECT_TRUE(flow_recorder_.batches().empty());

    ActorTask* task = actor_service_->GetTask(task_id);
    ASSERT_TRUE(task);
    ASSERT_TRUE(task->flow_logger());
    EXPECT_FALSE(task->flow_logger()->is_awaiting_user_confirmation());

    ResponseFuture<proto::ResolveYieldResponse> resolve_future;
    adapter_.ResolveYield(task_id, MakeResolveYieldRequest(yield_id),
                          resolve_future.GetCallback());
    EXPECT_EQ(resolve_count, 1);
    task_environment_.FastForwardBy(base::Milliseconds(200));
    ASSERT_TRUE(resolve_future.Wait());
    EXPECT_EQ(resolve_future.Get().status(),
              proto::ResolveYieldResponse::STATUS_OK);
    EXPECT_TRUE(flow_recorder_.batches().empty());

    EXPECT_TRUE(Stop(task_id, proto::StopTaskRequest::TASK_COMPLETED));
    ASSERT_EQ(flow_recorder_.batches().size(), 1u);
    EXPECT_THAT(
        StepTypes(flow_recorder_.flow(0)),
        AllOf(testing::Not(testing::Contains(
                  Step::ACTUATION_TURN_USER_CONFIRMATION_RESPONSE_RECEIVED)),
              testing::Not(testing::Contains(
                  Step::ACTUATION_TURN_USER_PROVIDED_RESPONSE))));
  }

  // Case 2: Begin + invalidate/expire an AgentYield does not emit user
  // confirmation steps.
  {
    TaskId task_id = StartTask();
    const std::string yield_id =
        StartActAndBeginAgentYield(task_id, /*wait_time_ms=*/200, &none_config);
    ASSERT_FALSE(yield_id.empty());
    EXPECT_EQ(flow_recorder_.batches().size(), 1u);

    yield_coordinator().InvalidatePendingYield(task_id);
    task_environment_.FastForwardBy(base::Milliseconds(200));
    EXPECT_EQ(flow_recorder_.batches().size(), 1u);

    EXPECT_TRUE(Stop(task_id, proto::StopTaskRequest::USER_CANCELLED));
    ASSERT_EQ(flow_recorder_.batches().size(), 2u);
    EXPECT_THAT(
        StepTypes(flow_recorder_.flow(1)),
        AllOf(testing::Not(testing::Contains(
                  Step::ACTUATION_TURN_USER_CONFIRMATION_RESPONSE_RECEIVED)),
              testing::Not(testing::Contains(
                  Step::ACTUATION_TURN_USER_PROVIDED_RESPONSE))));
  }

  // Case 3: Begin + timer expiry of an AgentYield does not emit user
  // confirmation steps.
  {
    TaskId task_id = StartTask();
    const std::string yield_id = StartActAndBeginAgentYield(
        task_id, /*wait_time_ms=*/600000, &none_config);
    ASSERT_FALSE(yield_id.empty());
    EXPECT_EQ(flow_recorder_.batches().size(), 2u);

    task_environment_.FastForwardBy(base::Minutes(5));
    EXPECT_EQ(flow_recorder_.batches().size(), 2u);

    EXPECT_TRUE(Stop(task_id, proto::StopTaskRequest::USER_CANCELLED));
    ASSERT_EQ(flow_recorder_.batches().size(), 3u);
    EXPECT_THAT(
        StepTypes(flow_recorder_.flow(2)),
        AllOf(testing::Not(testing::Contains(
                  Step::ACTUATION_TURN_USER_CONFIRMATION_RESPONSE_RECEIVED)),
              testing::Not(testing::Contains(
                  Step::ACTUATION_TURN_USER_PROVIDED_RESPONSE))));
  }
}

TEST_F(ActorKeyedServiceAdapterFlowLoggingTest,
       LogsCreateTaskFailedWhenTargetSurfaceNotFound) {
  proto::StartTaskRequest request;
  request.add_target_surfaces()->set_tab_id(99999);
  base::test::TestFuture<TaskId, proto::StartTaskResponse> future;
  adapter_.StartTask(request, future.GetCallback());

  EXPECT_EQ(std::get<1>(future.Get()).status(),
            proto::StartTaskResponse::STATUS_TARGET_TAB_NOT_FOUND);
  ASSERT_EQ(flow_recorder_.batches().size(), 1u);
  EXPECT_EQ(flow_recorder_.batches()[0].task_id, std::nullopt);
  EXPECT_THAT(
      flow_recorder_.flow(0).steps(),
      ElementsAre(
          AllOf(HasType(Step::ACTUATION_TURN_FLOW_START), HasTurnIndex(0)),
          AllOf(HasType(Step::ACTUATION_TURN_FAILED),
                HasFailureReason(ActuationTurnMetadata::CREATE_TASK_FAILED),
                HasFailureCode("ACT_12"))));
}

TEST_F(ActorKeyedServiceAdapterFlowLoggingTest,
       LogsActuationFailedOnUnsupportedDelegateRequest) {
  TaskId task_id = StartTask();
  base::test::TestFuture<webui::mojom::UserConfirmationDialogResponsePtr>
      confirm_future;
  GetTaskDelegate(adapter_)->RequestToShowUserConfirmationDialog(
      task_id, url::Origin::Create(GURL("https://example.com")),
      /*for_blocklisted_origin=*/false, confirm_future.GetCallback());
  ASSERT_TRUE(confirm_future.Wait());

  ASSERT_EQ(flow_recorder_.batches().size(), 1u);
  EXPECT_THAT(
      flow_recorder_.flow(0).steps(),
      ElementsAre(
          testing::_,
          AllOf(HasType(Step::ACTUATION_TURN_FAILED),
                HasFailureReason(ActuationTurnMetadata::PERFORM_ACTIONS_FAILED),
                HasFailureCode("ACT_18"))));
}

TEST_F(ActorKeyedServiceAdapterFlowLoggingTest,
       MultiplexedTasksPreserveInitialTurnIndex) {
  TaskId task1 = StartTask();
  TaskId task2 = StartTask();

  ActWithWaits(task1, {10});
  // Task 1's first Act() stays on its creation flow (step 1, turn 0), even
  // though task 2 started turn 1 before that Act() arrived.
  EXPECT_TRUE(flow_recorder_.batches().empty());

  EXPECT_TRUE(Stop(task1, proto::StopTaskRequest::TASK_COMPLETED));
  ASSERT_EQ(flow_recorder_.batches().size(), 1u);
  EXPECT_EQ(flow_recorder_.batches()[0].task_id, task1.value());
  const browser_actuator::BrowserActuatorFlow& flow1 = flow_recorder_.flow(0);
  ASSERT_GE(flow1.steps_size(), 2);
  EXPECT_THAT(flow1.steps(0), AllOf(HasType(Step::ACTUATION_TURN_FLOW_START),
                                    HasTurnIndex(0), HasTaskStepIndex(1)));
  EXPECT_THAT(flow1.steps(1), AllOf(HasType(Step::ACTUATION_TURN_FLOW_START),
                                    HasTurnIndex(0), HasTaskStepIndex(1)));

  EXPECT_TRUE(Stop(task2, proto::StopTaskRequest::TASK_COMPLETED));
  ASSERT_EQ(flow_recorder_.batches().size(), 2u);
  EXPECT_EQ(flow_recorder_.batches()[1].task_id, task2.value());
  EXPECT_THAT(flow_recorder_.flow(1).steps(0), HasTurnIndex(1));
}

TEST_F(ActorKeyedServiceAdapterFlowLoggingTest,
       ActWhilePausedEmitsNoOrphanOrBogusFlow) {
  TaskId task_id = StartTask();
  ASSERT_EQ(Pause(task_id, proto::PauseTaskRequest::USER_REQUESTED),
            proto::PauseTaskResponse::STATUS_OK);
  ASSERT_EQ(flow_recorder_.batches().size(), 1u);

  // ActorTask rejects Act() while paused, so no orphan flow is emitted and no
  // bogus turn flow is opened.
  EXPECT_EQ(ActWithWaits(task_id, {10}),
            proto::PerformActionsResponse::STATUS_TASK_PAUSED_BY_USER);
  EXPECT_EQ(flow_recorder_.batches().size(), 1u);

  // Stopping the paused task logs TASK_STOPPED_BY_USER on step 1.
  EXPECT_TRUE(Stop(task_id, proto::StopTaskRequest::USER_CANCELLED));
  ASSERT_EQ(flow_recorder_.batches().size(), 2u);
  EXPECT_THAT(
      flow_recorder_.flow(1).steps(),
      ElementsAre(AllOf(HasType(Step::ACTUATION_TURN_TASK_STOPPED_BY_USER),
                        HasTaskStepIndex(1))));
}

// An act whose yield is invalidated keeps running without a responder.
// `CompleteAct()` then drops its response, so no latency, failure, or upload
// steps are logged for it.
TEST_F(ActorKeyedServiceAdapterFlowLoggingTest,
       DroppedActAfterYieldInvalidationLogsNoLatencyOrUploadSteps) {
  TaskId task_id = StartTask();
  proto::ObservationConfig no_observations;
  no_observations.set_level(proto::ObservationConfig::OBSERVATION_LEVEL_NONE);
  ASSERT_FALSE(StartActAndBeginYield(task_id, /*wait_time_ms=*/200,
                                     &no_observations,
                                     /*accept_resolve=*/false)
                   .empty());

  yield_coordinator().InvalidatePendingYield(task_id);
  task_environment_.FastForwardBy(base::Milliseconds(200));
  ActorTask* task = actor_service_->GetTask(task_id);
  ASSERT_TRUE(task);
  ASSERT_TRUE(task->flow_logger());
  EXPECT_FALSE(task->flow_logger()->pending_failure().has_value());

  EXPECT_TRUE(Stop(task_id, proto::StopTaskRequest::TASK_COMPLETED));
  ASSERT_FALSE(flow_recorder_.batches().empty());
  for (size_t i = 0; i < flow_recorder_.batches().size(); ++i) {
    EXPECT_THAT(
        StepTypes(flow_recorder_.flow(i)),
        testing::Not(testing::AnyOf(
            testing::Contains(Step::ACTUATION_TURN_ACTION_EXECUTION_START),
            testing::Contains(Step::ACTUATION_TURN_ACTION_EXECUTION_END),
            testing::Contains(Step::ACTUATION_TURN_APC_SCREENSHOT_UPLOAD_START),
            testing::Contains(
                Step::ACTUATION_TURN_APC_SCREENSHOT_UPLOAD_END))));
  }
}

TEST_F(ActorKeyedServiceAdapterFlowLoggingTest,
       PolicyAbortIgnoresStalePendingFailure) {
  TaskId task_id = StartTask();
  ActorTask* task = actor_service_->GetTask(task_id);
  ASSERT_TRUE(task);
  ASSERT_TRUE(task->flow_logger());
  task->flow_logger()->SetPendingFailure(ActuationFlowLogger::FailureDetails{
      ActuationTurnMetadata::PERFORM_ACTIONS_RESULT_PAGE_CRASHED,
      static_cast<int32_t>(mojom::ActionResultCode::kOk)});

  EXPECT_TRUE(Stop(task_id, proto::StopTaskRequest::POLICY_ABORT));

  ASSERT_EQ(flow_recorder_.batches().size(), 1u);
  EXPECT_THAT(
      flow_recorder_.flow(0).steps(),
      ElementsAre(
          testing::_,
          AllOf(HasType(Step::ACTUATION_TURN_FAILED),
                HasFailureReason(ActuationTurnMetadata::UNKNOWN_FAILURE_REASON),
                HasFailureCode("UNKNOWN"), HasNoActionResultCode())));
}

TEST_F(ActorKeyedServiceAdapterFlowLoggingTest,
       ResumeWithObservedSurfaceLogsObservationUpload) {
  ScopedHeadlessActorSurface headless =
      actor_service_->CreateHeadlessActorSurface();
  proto::StartTaskRequest start_request;
  proto::TargetSurface* target = start_request.add_target_surfaces();
  target->set_tab_id(headless.actor_surface_handle().raw_value());
  target->set_execution_mode(proto::TargetSurface::HEADLESS);
  base::test::TestFuture<TaskId, proto::StartTaskResponse> start_future;
  adapter_.StartTask(start_request, start_future.GetCallback());
  ASSERT_EQ(std::get<1>(start_future.Get()).status(),
            proto::StartTaskResponse::STATUS_OK);
  TaskId task_id = std::get<0>(start_future.Get());

  ASSERT_EQ(Pause(task_id, proto::PauseTaskRequest::USER_REQUESTED),
            proto::PauseTaskResponse::STATUS_OK);
  ASSERT_EQ(flow_recorder_.batches().size(), 1u);

  proto::ResumeTaskRequest resume_request;
  resume_request.mutable_observation_config()->set_level(
      proto::ObservationConfig::OBSERVATION_LEVEL_STATUS_ONLY);
  ResponseFuture<proto::ResumeTaskResponse> resume_future;
  adapter_.ResumeTask(task_id, resume_request, resume_future.GetCallback());
  ASSERT_EQ(resume_future.Get().status(), proto::ResumeTaskResponse::STATUS_OK);
  ASSERT_EQ(resume_future.Get().observations_size(), 1);

  EXPECT_TRUE(Stop(task_id, proto::StopTaskRequest::TASK_COMPLETED));
  ASSERT_EQ(flow_recorder_.batches().size(), 2u);
  EXPECT_THAT(StepTypes(flow_recorder_.flow(1)),
              testing::IsSupersetOf({
                  Step::ACTUATION_TURN_FLOW_START,
                  Step::ACTUATION_TURN_TASK_RESUMED_BY_USER,
                  Step::ACTUATION_TURN_APC_SCREENSHOT_UPLOAD_START,
                  Step::ACTUATION_TURN_APC_SCREENSHOT_UPLOAD_END,
                  Step::ACTUATION_TURN_TASK_COMPLETED_RESPONSE_RECEIVED,
              }));
}

TEST_F(ActorKeyedServiceAdapterFlowLoggingTest,
       AdapterDestructionInsideResumeCallbackIsSafe) {
  FlowRecorder local_recorder;
  auto ephemeral_adapter = std::make_unique<ActorKeyedServiceAdapter>(
      actor_service_, &enterprise_policy_checker_, kFlowSessionId,
      local_recorder.GetSink());
  ScopedHeadlessActorSurface headless =
      actor_service_->CreateHeadlessActorSurface();
  proto::StartTaskRequest start_request;
  proto::TargetSurface* target = start_request.add_target_surfaces();
  target->set_tab_id(headless.actor_surface_handle().raw_value());
  target->set_execution_mode(proto::TargetSurface::HEADLESS);
  base::test::TestFuture<TaskId, proto::StartTaskResponse> start_future;
  ephemeral_adapter->StartTask(start_request, start_future.GetCallback());
  TaskId task_id = std::get<0>(start_future.Get());
  ASSERT_TRUE(task_id);

  proto::PauseTaskRequest pause_request;
  pause_request.set_reason(proto::PauseTaskRequest::USER_REQUESTED);
  ResponseFuture<proto::PauseTaskResponse> pause_future;
  ephemeral_adapter->PauseTask(task_id, pause_request,
                               pause_future.GetCallback());
  ASSERT_EQ(pause_future.Get().status(), proto::PauseTaskResponse::STATUS_OK);

  proto::ResumeTaskRequest resume_request;
  resume_request.mutable_observation_config()->set_level(
      proto::ObservationConfig::OBSERVATION_LEVEL_STATUS_ONLY);
  base::RunLoop run_loop;
  proto::ResumeTaskResponse::Status resume_status =
      proto::ResumeTaskResponse::STATUS_FAILED;
  ephemeral_adapter->ResumeTask(
      task_id, resume_request,
      base::BindLambdaForTesting(
          [&](base::expected<proto::ResumeTaskResponse, proto::TaskStopped>
                  response) {
            resume_status = response.value().status();
            ephemeral_adapter.reset();
            run_loop.Quit();
          }));
  run_loop.Run();
  EXPECT_EQ(resume_status, proto::ResumeTaskResponse::STATUS_OK);
  EXPECT_EQ(ephemeral_adapter, nullptr);
  actor_service_->StopTask(task_id, ActorTask::StoppedReason::kTaskComplete);
  ASSERT_EQ(local_recorder.batches().size(), 2u);
  EXPECT_THAT(
      StepTypes(local_recorder.flow(1)),
      AllOf(testing::Contains(Step::ACTUATION_TURN_APC_SCREENSHOT_UPLOAD_START),
            testing::Not(testing::Contains(
                Step::ACTUATION_TURN_APC_SCREENSHOT_UPLOAD_END))));
}

TEST_F(ActorKeyedServiceAdapterFlowLoggingTest,
       AdapterDestructionInsideActCallbackIsSafe) {
  FlowRecorder local_recorder;
  auto ephemeral_adapter = std::make_unique<ActorKeyedServiceAdapter>(
      actor_service_, &enterprise_policy_checker_, kFlowSessionId,
      local_recorder.GetSink());
  // The response must carry observations for the upload start to be logged.
  ScopedHeadlessActorSurface headless =
      actor_service_->CreateHeadlessActorSurface();
  proto::StartTaskRequest start_request;
  proto::TargetSurface* target = start_request.add_target_surfaces();
  target->set_tab_id(headless.actor_surface_handle().raw_value());
  target->set_execution_mode(proto::TargetSurface::HEADLESS);
  base::test::TestFuture<TaskId, proto::StartTaskResponse> start_future;
  ephemeral_adapter->StartTask(start_request, start_future.GetCallback());
  TaskId task_id = std::get<0>(start_future.Get());
  ASSERT_TRUE(task_id);

  proto::PerformActionsRequest request;
  request.add_actions()->mutable_wait()->set_wait_time_ms(0);
  request.mutable_observation_config()->set_level(
      proto::ObservationConfig::OBSERVATION_LEVEL_STATUS_ONLY);
  base::RunLoop run_loop;
  proto::PerformActionsResponse::Status act_status =
      proto::PerformActionsResponse::STATUS_ACTION_FAILED;
  ephemeral_adapter->Act(task_id, request,
                         base::BindLambdaForTesting(
                             [&](base::expected<proto::PerformActionsResponse,
                                                proto::TaskStopped> response) {
                               act_status = response.value().status();
                               ephemeral_adapter.reset();
                               run_loop.Quit();
                             }));
  run_loop.Run();
  EXPECT_EQ(act_status, proto::PerformActionsResponse::STATUS_OK);
  EXPECT_EQ(ephemeral_adapter, nullptr);
  actor_service_->StopTask(task_id, ActorTask::StoppedReason::kTaskComplete);
  ASSERT_EQ(local_recorder.batches().size(), 1u);
  EXPECT_THAT(
      StepTypes(local_recorder.flow(0)),
      AllOf(testing::Contains(Step::ACTUATION_TURN_APC_SCREENSHOT_UPLOAD_START),
            testing::Not(testing::Contains(
                Step::ACTUATION_TURN_APC_SCREENSHOT_UPLOAD_END))));
}

class FakeResumeAIPageContentAgent : public blink::mojom::AIPageContentAgent {
 public:
  explicit FakeResumeAIPageContentAgent(
      content::RenderFrameHost* render_frame_host)
      : frame_token_(render_frame_host->GetGlobalFrameToken()) {
    service_manager::InterfaceProvider::TestApi(
        render_frame_host->GetRemoteInterfaces())
        .SetBinderForName(
            blink::mojom::AIPageContentAgent::Name_,
            base::BindRepeating(&FakeResumeAIPageContentAgent::Bind,
                                base::Unretained(this)));
  }

  ~FakeResumeAIPageContentAgent() override {
    receivers_.Clear();
    if (content::RenderFrameHost* rfh =
            content::RenderFrameHost::FromFrameToken(frame_token_)) {
      service_manager::InterfaceProvider::TestApi test_api(
          rfh->GetRemoteInterfaces());
      if (test_api.HasBinderForName(blink::mojom::AIPageContentAgent::Name_)) {
        test_api.ClearBinderForName(blink::mojom::AIPageContentAgent::Name_);
      }
    }
  }

  void GetAIPageContent(blink::mojom::AIPageContentOptionsPtr options,
                        GetAIPageContentCallback callback) override {
    saved_callbacks_.push_back(std::move(callback));
    if (on_request_) {
      std::move(on_request_).Run();
    }
  }

  void GetImageBytes(int32_t dom_node_id,
                     const blink::DocumentToken& document_token,
                     GetImageBytesCallback callback) override {
    std::move(callback).Run(nullptr);
  }

  void WaitForRequest() {
    if (!saved_callbacks_.empty()) {
      return;
    }
    base::RunLoop run_loop;
    on_request_ = run_loop.QuitClosure();
    run_loop.Run();
  }

  void RespondWithValidContent() {
    for (GetAIPageContentCallback& callback :
         std::exchange(saved_callbacks_, {})) {
      auto page_content = blink::mojom::AIPageContent::New();
      page_content->root_node = blink::mojom::AIPageContentNode::New();
      page_content->root_node->content_attributes =
          blink::mojom::AIPageContentAttributes::New();
      page_content->root_node->content_attributes->attribute_type =
          blink::mojom::AIPageContentAttributeType::kRoot;
      page_content->frame_data = blink::mojom::AIPageContentFrameData::New();
      page_content->frame_data->frame_interaction_info =
          blink::mojom::AIPageContentFrameInteractionInfo::New();
      page_content->frame_data->default_line_height_px = 16;
      std::move(callback).Run(std::move(page_content));
    }
  }

 private:
  void Bind(mojo::ScopedMessagePipeHandle handle) {
    receivers_.Add(this,
                   mojo::PendingReceiver<blink::mojom::AIPageContentAgent>(
                       std::move(handle)));
  }

  content::GlobalRenderFrameHostToken frame_token_;
  std::vector<GetAIPageContentCallback> saved_callbacks_;
  base::OnceClosure on_request_;
  mojo::ReceiverSet<blink::mojom::AIPageContentAgent> receivers_;
};

TEST_F(ActorKeyedServiceAdapterFlowLoggingTest,
       AdapterDestructionCancelsInFlightResumeObservationSafely) {
  FlowRecorder local_recorder;
  auto ephemeral_adapter = std::make_unique<ActorKeyedServiceAdapter>(
      actor_service_, &enterprise_policy_checker_, kFlowSessionId,
      local_recorder.GetSink());
  ScopedHeadlessActorSurface headless =
      actor_service_->CreateHeadlessActorSurface();
  ActorSurface* surface = headless.actor_surface_handle().Get();
  ASSERT_TRUE(surface);
  content::WebContents* wc = surface->GetWebContents();
  ASSERT_TRUE(wc);
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      wc, GURL("https://example.com/"));
  FakeResumeAIPageContentAgent page_content_agent(wc->GetPrimaryMainFrame());

  proto::StartTaskRequest start_request;
  proto::TargetSurface* target = start_request.add_target_surfaces();
  target->set_tab_id(headless.actor_surface_handle().raw_value());
  target->set_execution_mode(proto::TargetSurface::HEADLESS);
  base::test::TestFuture<TaskId, proto::StartTaskResponse> start_future;
  ephemeral_adapter->StartTask(start_request, start_future.GetCallback());
  TaskId task_id = std::get<0>(start_future.Get());
  ASSERT_TRUE(task_id);

  proto::PauseTaskRequest pause_request;
  pause_request.set_reason(proto::PauseTaskRequest::USER_REQUESTED);
  ResponseFuture<proto::PauseTaskResponse> pause_future;
  ephemeral_adapter->PauseTask(task_id, pause_request,
                               pause_future.GetCallback());
  ASSERT_EQ(pause_future.Get().status(), proto::PauseTaskResponse::STATUS_OK);

  proto::ResumeTaskRequest resume_request;
  resume_request.mutable_observation_config()->set_level(
      proto::ObservationConfig::OBSERVATION_LEVEL_FULL);
  bool resume_callback_invoked = false;
  ephemeral_adapter->ResumeTask(
      task_id, resume_request,
      base::BindLambdaForTesting(
          [&](base::expected<proto::ResumeTaskResponse, proto::TaskStopped>) {
            resume_callback_invoked = true;
          }));

  page_content_agent.WaitForRequest();
  ephemeral_adapter.reset();
  page_content_agent.RespondWithValidContent();
  task_environment_.FastForwardBy(base::Seconds(5));

  EXPECT_FALSE(resume_callback_invoked);
  actor_service_->StopTask(task_id, ActorTask::StoppedReason::kTaskComplete);
  ASSERT_EQ(local_recorder.batches().size(), 2u);
  EXPECT_THAT(StepTypes(local_recorder.flow(1)),
              AllOf(testing::Not(testing::Contains(
                        Step::ACTUATION_TURN_APC_SCREENSHOT_UPLOAD_START)),
                    testing::Not(testing::Contains(
                        Step::ACTUATION_TURN_APC_SCREENSHOT_UPLOAD_END))));
}

TEST_F(
    ActorKeyedServiceAdapterFlowLoggingTest,
    ResumeWithMissingTabObservationStagesPendingFailureForChromeFailureStop) {
  TaskId task_id = StartTask();
  ASSERT_EQ(Pause(task_id, proto::PauseTaskRequest::USER_REQUESTED),
            proto::PauseTaskResponse::STATUS_OK);

  proto::ResumeTaskRequest resume_request;
  resume_request.mutable_observation_config()->set_level(
      proto::ObservationConfig::OBSERVATION_LEVEL_FULL);
  ResponseFuture<proto::ResumeTaskResponse> resume_future;
  adapter_.ResumeTask(task_id, resume_request, resume_future.GetCallback());
  ASSERT_EQ(resume_future.Get().status(), proto::ResumeTaskResponse::STATUS_OK);
  EXPECT_TRUE(resume_future.Get().observations().empty());

  actor_service_->StopTask(task_id, ActorTask::StoppedReason::kChromeFailure);
  ASSERT_EQ(flow_recorder_.batches().size(), 2u);
  EXPECT_THAT(
      flow_recorder_.flow(1).steps(),
      ElementsAre(HasType(Step::ACTUATION_TURN_FLOW_START),
                  HasType(Step::ACTUATION_TURN_TASK_RESUMED_BY_USER),
                  AllOf(HasType(Step::ACTUATION_TURN_FAILED),
                        HasFailureReason(
                            ActuationTurnMetadata::
                                PERFORM_ACTIONS_RESULT_MISSING_TAB_OBSERVATION),
                        HasFailureCode("ACT_5"),
                        HasActionResultCode(mojom::ActionResultCode::kOk))));
}

// Stopping a task while ResumeTask is collecting observations returns
// TaskStopped instead of a ResumeTaskResponse.
TEST_F(ActorKeyedServiceAdapterFlowLoggingTest,
       ResumeTaskStoppedDuringObservationCollectionReturnsTaskStopped) {
  ScopedHeadlessActorSurface headless =
      actor_service_->CreateHeadlessActorSurface();
  ActorSurface* surface = headless.actor_surface_handle().Get();
  ASSERT_TRUE(surface);
  content::WebContents* wc = surface->GetWebContents();
  ASSERT_TRUE(wc);
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      wc, GURL("https://example.com/"));
  FakeResumeAIPageContentAgent page_content_agent(wc->GetPrimaryMainFrame());
  proto::StartTaskRequest start_request;
  proto::TargetSurface* target = start_request.add_target_surfaces();
  target->set_tab_id(headless.actor_surface_handle().raw_value());
  target->set_execution_mode(proto::TargetSurface::HEADLESS);
  base::test::TestFuture<TaskId, proto::StartTaskResponse> start_future;
  adapter_.StartTask(start_request, start_future.GetCallback());
  ASSERT_EQ(std::get<1>(start_future.Get()).status(),
            proto::StartTaskResponse::STATUS_OK);
  TaskId task_id = std::get<0>(start_future.Get());
  ASSERT_EQ(Pause(task_id, proto::PauseTaskRequest::USER_REQUESTED),
            proto::PauseTaskResponse::STATUS_OK);
  proto::ResumeTaskRequest resume_request;
  resume_request.mutable_observation_config()->set_level(
      proto::ObservationConfig::OBSERVATION_LEVEL_FULL);
  TaskStoppedFuture<proto::ResumeTaskResponse> resume_future;
  adapter_.ResumeTask(task_id, resume_request, resume_future.GetCallback());
  page_content_agent.WaitForRequest();

  // Stop the task while the first APC request is in flight, then reply so
  // observation collection continues.
  actor_service_->StopTask(task_id,
                           ActorTask::StoppedReason::kUserNavigatedAway);
  page_content_agent.RespondWithValidContent();

  // Screenshot capture is unavailable on TestWebContents, so
  // TabObservationController schedules one 5-second retry. When it fires,
  // GetActorTask() is null so observation collection finishes immediately and
  // OnObservationsCollectedForResume() runs.
  task_environment_.FastForwardBy(base::Seconds(5));

  ASSERT_FALSE(resume_future.Get().has_value());
  EXPECT_EQ(resume_future.Get().error().reason(),
            proto::TaskStopped::USER_NAVIGATED_AWAY);
}

TEST_F(ActorKeyedServiceAdapterFlowLoggingTest,
       ResumeTaskReturnsFailedWhenTaskStoppedAlreadyConsumedDuringObservation) {
  ScopedHeadlessActorSurface headless =
      actor_service_->CreateHeadlessActorSurface();
  ActorSurface* surface = headless.actor_surface_handle().Get();
  ASSERT_TRUE(surface);
  content::WebContents* wc = surface->GetWebContents();
  ASSERT_TRUE(wc);
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      wc, GURL("https://example.com/"));
  FakeResumeAIPageContentAgent page_content_agent(wc->GetPrimaryMainFrame());
  proto::StartTaskRequest start_request;
  proto::TargetSurface* target = start_request.add_target_surfaces();
  target->set_tab_id(headless.actor_surface_handle().raw_value());
  target->set_execution_mode(proto::TargetSurface::HEADLESS);
  base::test::TestFuture<TaskId, proto::StartTaskResponse> start_future;
  adapter_.StartTask(start_request, start_future.GetCallback());
  ASSERT_EQ(std::get<1>(start_future.Get()).status(),
            proto::StartTaskResponse::STATUS_OK);
  TaskId task_id = std::get<0>(start_future.Get());
  ASSERT_EQ(Pause(task_id, proto::PauseTaskRequest::USER_REQUESTED),
            proto::PauseTaskResponse::STATUS_OK);
  proto::ResumeTaskRequest resume_request;
  resume_request.mutable_observation_config()->set_level(
      proto::ObservationConfig::OBSERVATION_LEVEL_FULL);
  TaskStoppedFuture<proto::ResumeTaskResponse> resume_future;
  adapter_.ResumeTask(task_id, resume_request, resume_future.GetCallback());
  page_content_agent.WaitForRequest();

  actor_service_->StopTask(task_id,
                           ActorTask::StoppedReason::kUserNavigatedAway);
  TaskStoppedFuture<proto::PauseTaskResponse> pause_future;
  adapter_.PauseTask(task_id, proto::PauseTaskRequest(),
                     pause_future.GetCallback());
  ASSERT_FALSE(pause_future.Get().has_value());
  page_content_agent.RespondWithValidContent();
  task_environment_.FastForwardBy(base::Seconds(5));

  ASSERT_TRUE(resume_future.Get().has_value());
  EXPECT_EQ(resume_future.Get().value().status(),
            proto::ResumeTaskResponse::STATUS_FAILED);
}

TEST_F(ActorKeyedServiceAdapterFlowLoggingTest,
       ResumeWithFullObservationAndApcStagesNoFailureForMissingScreenshot) {
  ScopedHeadlessActorSurface headless =
      actor_service_->CreateHeadlessActorSurface();
  ActorSurface* surface = headless.actor_surface_handle().Get();
  ASSERT_TRUE(surface);
  content::WebContents* wc = surface->GetWebContents();
  ASSERT_TRUE(wc);
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      wc, GURL("https://example.com/"));
  FakeResumeAIPageContentAgent page_content_agent(wc->GetPrimaryMainFrame());

  proto::StartTaskRequest start_request;
  proto::TargetSurface* target = start_request.add_target_surfaces();
  target->set_tab_id(headless.actor_surface_handle().raw_value());
  target->set_execution_mode(proto::TargetSurface::HEADLESS);
  base::test::TestFuture<TaskId, proto::StartTaskResponse> start_future;
  adapter_.StartTask(start_request, start_future.GetCallback());
  ASSERT_EQ(std::get<1>(start_future.Get()).status(),
            proto::StartTaskResponse::STATUS_OK);
  TaskId task_id = std::get<0>(start_future.Get());

  ASSERT_EQ(Pause(task_id, proto::PauseTaskRequest::USER_REQUESTED),
            proto::PauseTaskResponse::STATUS_OK);

  proto::ResumeTaskRequest resume_request;
  resume_request.mutable_observation_config()->set_level(
      proto::ObservationConfig::OBSERVATION_LEVEL_FULL);
  ResponseFuture<proto::ResumeTaskResponse> resume_future;
  adapter_.ResumeTask(task_id, resume_request, resume_future.GetCallback());

  page_content_agent.WaitForRequest();
  task_environment_.AdvanceClock(base::Milliseconds(25));
  page_content_agent.RespondWithValidContent();

  // Screenshot capture is unavailable on TestWebContents, so
  // TabObservationController schedules one retry after 5 seconds before
  // reporting TAB_OBSERVATION_FETCH_ERROR.
  task_environment_.FastForwardBy(base::Seconds(5));
  page_content_agent.WaitForRequest();
  task_environment_.AdvanceClock(base::Milliseconds(25));
  page_content_agent.RespondWithValidContent();

  ASSERT_EQ(resume_future.Get().status(), proto::ResumeTaskResponse::STATUS_OK);
  ASSERT_EQ(resume_future.Get().observations_size(), 1);

  // Under full observation, the screenshot is optional when APC is present,
  // so the response is usable and no failure is staged.
  ActorTask* task = actor_service_->GetTask(task_id);
  ASSERT_TRUE(task);
  ASSERT_TRUE(task->flow_logger());
  EXPECT_FALSE(task->flow_logger()->pending_failure().has_value());

  actor_service_->StopTask(task_id, ActorTask::StoppedReason::kChromeFailure);
  ASSERT_EQ(flow_recorder_.batches().size(), 2u);
  EXPECT_THAT(
      flow_recorder_.flow(1).steps(),
      ElementsAre(
          HasType(Step::ACTUATION_TURN_FLOW_START),
          HasType(Step::ACTUATION_TURN_TASK_RESUMED_BY_USER),
          AllOf(HasType(Step::ACTUATION_TURN_APC_CAPTURE_START),
                HasTabIds(
                    ElementsAre(headless.actor_surface_handle().raw_value()))),
          AllOf(HasType(Step::ACTUATION_TURN_APC_CAPTURE_END),
                HasTabIds(
                    ElementsAre(headless.actor_surface_handle().raw_value()))),
          HasType(Step::ACTUATION_TURN_APC_SCREENSHOT_UPLOAD_START),
          HasType(Step::ACTUATION_TURN_APC_SCREENSHOT_UPLOAD_END),
          AllOf(HasType(Step::ACTUATION_TURN_FAILED),
                HasFailureReason(ActuationTurnMetadata::UNKNOWN_FAILURE_REASON),
                HasNoActionResultCode())));
}

TEST_F(ActorKeyedServiceAdapterFlowLoggingTest,
       FailingActStagesPendingFailureForChromeFailureStop) {
  TaskId task_id = StartTask();

  // An invalid action argument fails Act() without producing tab observations,
  // staging `PERFORM_ACTIONS_FAILED` along with the action result code.
  proto::PerformActionsRequest request;
  request.add_actions()->mutable_click()->set_tab_id(99999);
  ResponseFuture<proto::PerformActionsResponse> act_future;
  adapter_.Act(task_id, request, act_future.GetCallback());
  ASSERT_EQ(act_future.Get().status(),
            proto::PerformActionsResponse::STATUS_ACTION_FAILED);
  ASSERT_EQ(act_future.Get().action_status_code(),
            static_cast<int32_t>(mojom::ActionResultCode::kClickMissingTarget));

  actor_service_->StopTask(task_id, ActorTask::StoppedReason::kChromeFailure);
  ASSERT_EQ(flow_recorder_.batches().size(), 1u);
  EXPECT_THAT(
      flow_recorder_.flow(0).steps().Get(flow_recorder_.flow(0).steps_size() -
                                         1),
      AllOf(HasType(Step::ACTUATION_TURN_FAILED),
            HasFailureReason(ActuationTurnMetadata::PERFORM_ACTIONS_FAILED),
            HasFailureCode("ACT_18"),
            HasActionResultCode(mojom::ActionResultCode::kClickMissingTarget)));
}

TEST_F(ActorKeyedServiceAdapterFlowLoggingTest,
       PolicyAbortInterruptingActiveActDoesNotStagePendingFailure) {
  TaskId task_id = StartTask();
  proto::PerformActionsRequest request;
  request.add_actions()->mutable_wait()->set_wait_time_ms(5000);
  request.mutable_observation_config()->set_level(
      proto::ObservationConfig::OBSERVATION_LEVEL_NONE);
  ResponseFuture<proto::PerformActionsResponse> act_future;
  adapter_.Act(task_id, request, act_future.GetCallback());

  EXPECT_TRUE(Stop(task_id, proto::StopTaskRequest::POLICY_ABORT));
  ASSERT_TRUE(act_future.Wait());
  EXPECT_EQ(act_future.Get().action_status_code(),
            static_cast<int32_t>(mojom::ActionResultCode::kTaskWentAway));

  ASSERT_EQ(flow_recorder_.batches().size(), 1u);
  EXPECT_THAT(
      flow_recorder_.flow(0).steps(),
      ElementsAre(
          AllOf(HasType(Step::ACTUATION_TURN_FLOW_START), HasTaskStepIndex(1)),
          AllOf(HasType(Step::ACTUATION_TURN_FLOW_START), HasTaskStepIndex(1),
                HasActionCount(1)),
          AllOf(HasType(Step::ACTUATION_TURN_FAILED),
                HasFailureReason(ActuationTurnMetadata::UNKNOWN_FAILURE_REASON),
                HasFailureCode("UNKNOWN"), HasNoActionResultCode())));
}

TEST_F(ActorKeyedServiceAdapterFlowLoggingTest,
       PauseInterruptingActiveActDoesNotStagePendingFailure) {
  TaskId task_id = StartTask();
  proto::PerformActionsRequest request;
  request.add_actions()->mutable_wait()->set_wait_time_ms(5000);
  request.mutable_observation_config()->set_level(
      proto::ObservationConfig::OBSERVATION_LEVEL_NONE);
  ResponseFuture<proto::PerformActionsResponse> act_future;
  adapter_.Act(task_id, request, act_future.GetCallback());

  ASSERT_EQ(Pause(task_id, proto::PauseTaskRequest::USER_REQUESTED),
            proto::PauseTaskResponse::STATUS_OK);
  ASSERT_TRUE(act_future.Wait());
  EXPECT_EQ(act_future.Get().action_status_code(),
            static_cast<int32_t>(mojom::ActionResultCode::kTaskPaused));

  ActorTask* task = actor_service_->GetTask(task_id);
  ASSERT_TRUE(task);
  ASSERT_TRUE(task->flow_logger());
  EXPECT_FALSE(task->flow_logger()->pending_failure().has_value());

  ASSERT_EQ(flow_recorder_.batches().size(), 1u);
  EXPECT_THAT(StepTypes(flow_recorder_.flow(0)),
              ElementsAre(Step::ACTUATION_TURN_FLOW_START,
                          Step::ACTUATION_TURN_FLOW_START,
                          Step::ACTUATION_TURN_TASK_PAUSED_BY_USER));

  actor_service_->StopTask(task_id, ActorTask::StoppedReason::kChromeFailure);
  ASSERT_EQ(flow_recorder_.batches().size(), 2u);
  EXPECT_THAT(
      flow_recorder_.flow(1).steps(),
      ElementsAre(
          AllOf(HasType(Step::ACTUATION_TURN_FAILED),
                HasFailureReason(ActuationTurnMetadata::UNKNOWN_FAILURE_REASON),
                HasFailureCode("UNKNOWN"), HasNoActionResultCode())));
}

TEST_F(ActorKeyedServiceAdapterFlowLoggingTest,
       ActRejectedWhileWaitingOnUserSkipsUploadAndPendingFailure) {
  TaskId task_id = StartTask();
  ActorTask* task = actor_service_->GetTask(task_id);
  ASSERT_TRUE(task);
  task->Interrupt();
  ASSERT_EQ(task->GetState(), ActorTask::State::kWaitingOnUser);

  EXPECT_NE(ActWithWaits(task_id, {0}),
            proto::PerformActionsResponse::STATUS_OK);
  ASSERT_TRUE(task->flow_logger());
  EXPECT_FALSE(task->flow_logger()->pending_failure().has_value());

  EXPECT_TRUE(Stop(task_id, proto::StopTaskRequest::TASK_COMPLETED));
  ASSERT_EQ(flow_recorder_.batches().size(), 1u);
  EXPECT_THAT(
      StepTypes(flow_recorder_.flow(0)),
      ElementsAre(Step::ACTUATION_TURN_FLOW_START,
                  Step::ACTUATION_TURN_TASK_COMPLETED_RESPONSE_RECEIVED));
}

// Disables flow logging in the fixture constructor, so that the feature state
// is set before `BrowserTaskEnvironment` starts worker threads.
class ActorKeyedServiceAdapterFlowLoggingDisabledTest
    : public ActorKeyedServiceAdapterTest {
 public:
  ActorKeyedServiceAdapterFlowLoggingDisabledTest()
      : ActorKeyedServiceAdapterTest(
            base::test::TaskEnvironment::TimeSource::DEFAULT,
            MakeDisabledFeatureList()) {}

 private:
  static base::test::ScopedFeatureList MakeDisabledFeatureList() {
    base::test::ScopedFeatureList features;
    features.InitAndDisableFeature(
        browser_actuator::kBrowserActuatorFlowLogging);
    return features;
  }
};

TEST_F(ActorKeyedServiceAdapterFlowLoggingDisabledTest,
       EmitsNoFlowsWhenFlowLoggingDisabled) {
  base::test::TestFuture<TaskId, proto::StartTaskResponse> start_future;
  adapter_.StartTask(proto::StartTaskRequest(), start_future.GetCallback());
  TaskId task_id = std::get<0>(start_future.Get());
  ASSERT_TRUE(task_id);

  base::test::TestFuture<bool> stop_future;
  adapter_.StopTask(task_id, proto::StopTaskRequest(),
                    stop_future.GetCallback());
  EXPECT_TRUE(stop_future.Get());
  EXPECT_TRUE(flow_recorder_.batches().empty());
}

TEST_F(ActorKeyedServiceAdapterTest,
       CanObserveActorSurfaceRequiresTaskOwnership) {
  std::unique_ptr<tabs::MockTabInterface> owned_tab =
      CreateMockTab(/*contents=*/nullptr);
  std::unique_ptr<tabs::MockTabInterface> other_tab =
      CreateMockTab(/*contents=*/nullptr);
  const ActorSurfaceHandle owned_surface =
      ActorSurfaceHandle::From(owned_tab->GetHandle());
  const ActorSurfaceHandle other_surface =
      ActorSurfaceHandle::From(other_tab->GetHandle());

  proto::StartTaskRequest request;
  proto::TargetSurface* target = request.add_target_surfaces();
  target->set_tab_id(owned_surface.raw_value());
  target->set_execution_mode(proto::TargetSurface::HEADED);

  base::test::TestFuture<TaskId, proto::StartTaskResponse> future;
  adapter_.StartTask(request, future.GetCallback());
  const auto& [task_id, response] = future.Get();
  ASSERT_EQ(response.status(), proto::StartTaskResponse::STATUS_OK);

  base::WeakPtr<ActorTaskDelegate> delegate = GetTaskDelegate(adapter_);
  ASSERT_TRUE(delegate);
  EXPECT_TRUE(delegate->CanObserveActorSurface(task_id, owned_surface));
  EXPECT_FALSE(delegate->CanObserveActorSurface(task_id, other_surface));
  EXPECT_FALSE(delegate->CanObserveActorSurface(TaskId(99999), owned_surface));
}

base::test::ScopedFeatureList MakeYieldScreenshotFeatureList() {
  base::test::ScopedFeatureList features;
  features.InitWithFeatures(
      /*enabled_features=*/{kActorYieldScreenshotUpload, kActorTabContextUpload,
                            syncer::kSyncEncryptedTabContext},
      /*disabled_features=*/{});
  return features;
}

page_content_annotations::FetchPageContextResultCallbackArg
MakeScreenshotFetchResult(std::vector<uint8_t> bytes,
                          std::string mime_type = "image/webp",
                          gfx::Size dimensions = gfx::Size(1280, 720)) {
  auto result =
      std::make_unique<page_content_annotations::FetchPageContextResult>();
  page_content_annotations::ScreenshotResult screenshot(dimensions);
  screenshot.screenshot_data = std::move(bytes);
  screenshot.mime_type = std::move(mime_type);
  result->screenshot_result = std::move(screenshot);
  return base::ok(std::move(result));
}

class ActorKeyedServiceAdapterYieldScreenshotTest
    : public ActorKeyedServiceAdapterTest {
 public:
  ActorKeyedServiceAdapterYieldScreenshotTest()
      : ActorKeyedServiceAdapterTest(
            base::test::TaskEnvironment::TimeSource::MOCK_TIME,
            MakeYieldScreenshotFeatureList()) {
    ON_CALL(tab_context_service_, GetTrackedGaiaId).WillByDefault([this]() {
      return tracked_gaia_id_;
    });
    ON_CALL(tab_context_service_, CreateContainerPossiblyUnencryptedEphemeral)
        .WillByDefault(testing::Return(container_id_));
    ON_CALL(tab_context_service_, UploadPageContext)
        .WillByDefault(
            [this](const sync_tab_context::ContainerId& container_id,
                   const std::string& entry_id, std::string payload,
                   base::OnceCallback<void(sync_tab_context::UploadOutcome)>
                       callback) {
              upload_callback_ = std::move(callback);
              uploaded_container_id_ = container_id;
              uploaded_entry_id_ = entry_id;
            });
    yield_adapter_ = CreateAdapterForYieldScreenshot(
        std::make_unique<TabContextItemUploader>(&tab_context_service_),
        base::BindLambdaForTesting(
            [this](content::WebContents&,
                   const page_content_annotations::FetchPageContextOptions&,
                   page_content_annotations::FetchPageContextResultCallback
                       callback) {
              pending_fetch_callback_ = std::move(callback);
            }));
  }

  TaskId StartTaskWithHeadlessSurface(
      bool capture_yield_screenshots = true,
      ActorKeyedServiceAdapter* adapter = nullptr) {
    if (!adapter) {
      adapter = yield_adapter_.get();
    }
    proto::StartTaskRequest request;
    request.set_capture_yield_screenshots(capture_yield_screenshots);
    proto::TargetSurface* target = request.add_target_surfaces();
    target->set_execution_mode(proto::TargetSurface::HEADLESS);
    base::test::TestFuture<TaskId, proto::StartTaskResponse> start_future;
    adapter->StartTask(request, start_future.GetCallback());
    return std::get<0>(start_future.Get());
  }

 protected:
  base::AutoReset<std::optional<bool>> allow_headless_{
      SetSupportsHeadlessSurfaceCreationForTesting(true)};
  GaiaId tracked_gaia_id_{"test-gaia-id"};
  testing::NiceMock<sync_tab_context::MockTabContextSyncService>
      tab_context_service_;
  const sync_tab_context::ContainerId container_id_{
      base::Uuid::GenerateRandomV4()};
  page_content_annotations::FetchPageContextResultCallback
      pending_fetch_callback_;
  std::optional<sync_tab_context::ContainerId> uploaded_container_id_;
  std::string uploaded_entry_id_;
  base::OnceCallback<void(sync_tab_context::UploadOutcome)> upload_callback_;
  std::unique_ptr<ActorKeyedServiceAdapter> yield_adapter_;
};

TEST_F(ActorKeyedServiceAdapterYieldScreenshotTest,
       PauseTaskCapturesAndUploadsYieldScreenshotAfterAck) {
  TaskId task_id = StartTaskWithHeadlessSurface();
  content::WebContents* surface_contents = nullptr;
  bool captured_during_pause = false;
  base::CallbackListSubscription sub =
      actor_service_->AddTaskStateChangedCallback(
          base::BindLambdaForTesting([&](ActorTask& task) {
            if (task.id() == task_id &&
                task.GetState() == ActorTask::State::kPausedByActor) {
              const ActorSurface* surface =
                  actor_service_->GetSurfaceRegistry().Get(
                      task.GetLastActuatedActorSurface());
              ASSERT_TRUE(surface && surface->GetWebContents());
              surface_contents = surface->GetWebContents();
              captured_during_pause = surface_contents->IsBeingCaptured();
            }
          }));

  proto::PauseTaskRequest request;
  request.set_reason(proto::PauseTaskRequest::YIELD_TO_USER);
  ResponseFuture<proto::PauseTaskResponse> future;
  yield_adapter_->PauseTask(task_id, request, future.GetCallback());

  // The task is paused before waiting on screenshot capture or upload, while
  // holding the pre-pause capturer lock so backgrounded surfaces stay copyable.
  EXPECT_EQ(actor_service_->GetTask(task_id)->GetState(),
            ActorTask::State::kPausedByActor);
  EXPECT_TRUE(captured_during_pause);
  ASSERT_TRUE(surface_contents);
  EXPECT_TRUE(surface_contents->IsBeingCaptured());
  ASSERT_TRUE(pending_fetch_callback_);
  std::move(pending_fetch_callback_)
      .Run(MakeScreenshotFetchResult({'R', 'I', 'F', 'F', 'w', 'e', 'b', 'p'},
                                     "image/webp", gfx::Size(1280, 720)));
  EXPECT_FALSE(surface_contents->IsBeingCaptured());
  ASSERT_TRUE(upload_callback_);
  EXPECT_FALSE(future.IsReady());
  std::move(upload_callback_).Run(sync_tab_context::UploadOutcome::kSucceeded);

  const proto::PauseTaskResponse& response = future.Get();
  EXPECT_EQ(response.status(), proto::PauseTaskResponse::STATUS_OK);
  ASSERT_TRUE(response.has_yield_screenshot());
  const proto::YieldScreenshot& screenshot = response.yield_screenshot();
  EXPECT_EQ(screenshot.status(), proto::YieldScreenshot::STATUS_OK);
  EXPECT_EQ(screenshot.format(), proto::YieldScreenshot::IMAGE_FORMAT_WEBP);
  EXPECT_EQ(screenshot.width_px(), 1280);
  EXPECT_EQ(screenshot.height_px(), 720);
  EXPECT_EQ(screenshot.tab_context_item().container_id(),
            container_id_.value().AsLowercaseString());
  EXPECT_EQ(screenshot.tab_context_item().item_id(), uploaded_entry_id_);
  EXPECT_EQ(screenshot.tab_context_item().obfuscated_gaia_id(),
            tracked_gaia_id_.ToString());
  EXPECT_FALSE(surface_contents->IsBeingCaptured());
}

TEST_F(ActorKeyedServiceAdapterYieldScreenshotTest,
       PauseTaskSkipsNonOptedInAndUserRequestedAndCapturesConfirmation) {
  // Non-opted-in task skips capture completely.
  {
    TaskId task_id =
        StartTaskWithHeadlessSurface(/*capture_yield_screenshots=*/false);
    EXPECT_FALSE(HasYieldScreenshotOptIn(*yield_adapter_, task_id));
    proto::PauseTaskRequest request;
    request.set_reason(proto::PauseTaskRequest::YIELD_TO_USER);
    ResponseFuture<proto::PauseTaskResponse> future;
    yield_adapter_->PauseTask(task_id, request, future.GetCallback());
    EXPECT_EQ(future.Get().status(), proto::PauseTaskResponse::STATUS_OK);
    EXPECT_FALSE(future.Get().has_yield_screenshot());
    EXPECT_FALSE(pending_fetch_callback_);
  }

  // `USER_REQUESTED` pause skips capture even when opted in.
  {
    TaskId task_id = StartTaskWithHeadlessSurface();
    proto::PauseTaskRequest request;
    request.set_reason(proto::PauseTaskRequest::USER_REQUESTED);
    ResponseFuture<proto::PauseTaskResponse> future;
    yield_adapter_->PauseTask(task_id, request, future.GetCallback());
    EXPECT_EQ(future.Get().status(), proto::PauseTaskResponse::STATUS_OK);
    EXPECT_FALSE(future.Get().has_yield_screenshot());
    EXPECT_FALSE(pending_fetch_callback_);
  }

  // `AWAITING_USER_CONFIRMATION` captures a yield screenshot.
  {
    TaskId task_id = StartTaskWithHeadlessSurface();
    proto::PauseTaskRequest request;
    request.set_reason(proto::PauseTaskRequest::AWAITING_USER_CONFIRMATION);
    ResponseFuture<proto::PauseTaskResponse> future;
    yield_adapter_->PauseTask(task_id, request, future.GetCallback());
    ASSERT_TRUE(pending_fetch_callback_);
    std::move(pending_fetch_callback_).Run(MakeScreenshotFetchResult({'a'}));
    ASSERT_TRUE(upload_callback_);
    std::move(upload_callback_)
        .Run(sync_tab_context::UploadOutcome::kSucceeded);
    EXPECT_EQ(future.Get().yield_screenshot().status(),
              proto::YieldScreenshot::STATUS_OK);
  }
}

TEST_F(ActorKeyedServiceAdapterYieldScreenshotTest,
       PauseTaskReportsDisabledWhenUploaderNotInjectedOrCannotUpload) {
  // Missing uploader reports `STATUS_DISABLED` without acquiring a capturer
  // count lock during `Pause()`.
  {
    TaskId task_id = StartTaskWithHeadlessSurface(
        /*capture_yield_screenshots=*/true, &adapter_);
    bool captured_during_pause = false;
    base::CallbackListSubscription sub =
        actor_service_->AddTaskStateChangedCallback(
            base::BindLambdaForTesting([&](ActorTask& task) {
              if (task.id() == task_id &&
                  task.GetState() == ActorTask::State::kPausedByActor) {
                const ActorSurface* surface =
                    actor_service_->GetSurfaceRegistry().Get(
                        task.GetLastActuatedActorSurface());
                ASSERT_TRUE(surface && surface->GetWebContents());
                captured_during_pause =
                    surface->GetWebContents()->IsBeingCaptured();
              }
            }));
    proto::PauseTaskRequest request;
    request.set_reason(proto::PauseTaskRequest::YIELD_TO_USER);
    ResponseFuture<proto::PauseTaskResponse> future;
    adapter_.PauseTask(task_id, request, future.GetCallback());
    EXPECT_FALSE(captured_during_pause);
    EXPECT_EQ(future.Get().status(), proto::PauseTaskResponse::STATUS_OK);
    ASSERT_TRUE(future.Get().has_yield_screenshot());
    EXPECT_EQ(future.Get().yield_screenshot().status(),
              proto::YieldScreenshot::STATUS_DISABLED);
  }

  // Signed-out / untracked Sync account also reports `STATUS_DISABLED` without
  // acquiring a capturer count lock.
  {
    tracked_gaia_id_ = GaiaId();
    TaskId task_id = StartTaskWithHeadlessSurface();
    bool captured_during_pause = false;
    base::CallbackListSubscription sub =
        actor_service_->AddTaskStateChangedCallback(
            base::BindLambdaForTesting([&](ActorTask& task) {
              if (task.id() == task_id &&
                  task.GetState() == ActorTask::State::kPausedByActor) {
                const ActorSurface* surface =
                    actor_service_->GetSurfaceRegistry().Get(
                        task.GetLastActuatedActorSurface());
                ASSERT_TRUE(surface && surface->GetWebContents());
                captured_during_pause =
                    surface->GetWebContents()->IsBeingCaptured();
              }
            }));
    proto::PauseTaskRequest request;
    request.set_reason(proto::PauseTaskRequest::YIELD_TO_USER);
    ResponseFuture<proto::PauseTaskResponse> future;
    yield_adapter_->PauseTask(task_id, request, future.GetCallback());
    EXPECT_FALSE(captured_during_pause);
    EXPECT_EQ(future.Get().status(), proto::PauseTaskResponse::STATUS_OK);
    ASSERT_TRUE(future.Get().has_yield_screenshot());
    EXPECT_EQ(future.Get().yield_screenshot().status(),
              proto::YieldScreenshot::STATUS_DISABLED);
    EXPECT_FALSE(pending_fetch_callback_);
  }
}

TEST_F(ActorKeyedServiceAdapterYieldScreenshotTest,
       PauseTaskReportsNotEligibleWithoutSurface) {
  proto::StartTaskRequest start_request;
  start_request.set_capture_yield_screenshots(true);
  base::test::TestFuture<TaskId, proto::StartTaskResponse> start_future;
  yield_adapter_->StartTask(start_request, start_future.GetCallback());
  TaskId task_id = std::get<0>(start_future.Get());

  proto::PauseTaskRequest request;
  request.set_reason(proto::PauseTaskRequest::YIELD_TO_USER);
  ResponseFuture<proto::PauseTaskResponse> future;
  yield_adapter_->PauseTask(task_id, request, future.GetCallback());

  EXPECT_EQ(future.Get().status(), proto::PauseTaskResponse::STATUS_OK);
  ASSERT_TRUE(future.Get().has_yield_screenshot());
  EXPECT_EQ(future.Get().yield_screenshot().status(),
            proto::YieldScreenshot::STATUS_NOT_ELIGIBLE);
  EXPECT_FALSE(pending_fetch_callback_);
}

TEST_F(ActorKeyedServiceAdapterYieldScreenshotTest,
       ClearsOptInWhenTaskStopsExternally) {
  TaskId task_id = StartTaskWithHeadlessSurface();
  ASSERT_TRUE(HasYieldScreenshotOptIn(*yield_adapter_, task_id));

  actor_service_->StopTask(task_id, ActorTask::StoppedReason::kTabDetached);
  EXPECT_FALSE(HasYieldScreenshotOptIn(*yield_adapter_, task_id));
}

TEST_F(ActorKeyedServiceAdapterYieldScreenshotTest,
       ReturnsTaskStoppedWhenTaskCompletesDuringPendingCapture) {
  TaskId task_id = StartTaskWithHeadlessSurface();
  proto::PauseTaskRequest request;
  request.set_reason(proto::PauseTaskRequest::YIELD_TO_USER);
  TaskStoppedFuture<proto::PauseTaskResponse> future;
  yield_adapter_->PauseTask(task_id, request, future.GetCallback());
  ASSERT_TRUE(pending_fetch_callback_);

  EXPECT_CALL(tab_context_service_, CreateContainerPossiblyUnencryptedEphemeral)
      .Times(0);
  EXPECT_CALL(tab_context_service_, UploadPageContext).Times(0);
  actor_service_->StopTask(task_id, ActorTask::StoppedReason::kTabDetached);

  ASSERT_FALSE(future.Get().has_value());
  EXPECT_EQ(future.Get().error().reason(), proto::TaskStopped::TAB_DETACHED);

  // Late fetch completion after task completion is ignored.
  std::move(pending_fetch_callback_).Run(MakeScreenshotFetchResult({'a'}));
}

TEST_F(ActorKeyedServiceAdapterYieldScreenshotTest,
       FinishesPendingCaptureAsNotEligibleWhenStoppedByServer) {
  TaskId task_id = StartTaskWithHeadlessSurface();
  proto::PauseTaskRequest request;
  request.set_reason(proto::PauseTaskRequest::YIELD_TO_USER);
  ResponseFuture<proto::PauseTaskResponse> future;
  yield_adapter_->PauseTask(task_id, request, future.GetCallback());
  ASSERT_TRUE(pending_fetch_callback_);

  base::test::TestFuture<bool> stop_future;
  yield_adapter_->StopTask(task_id, proto::StopTaskRequest(),
                           stop_future.GetCallback());
  ASSERT_TRUE(stop_future.Get());
  std::move(pending_fetch_callback_).Run(MakeScreenshotFetchResult({'a'}));

  EXPECT_FALSE(upload_callback_);
  EXPECT_EQ(future.Get().yield_screenshot().status(),
            proto::YieldScreenshot::STATUS_NOT_ELIGIBLE);
}

TEST_F(ActorKeyedServiceAdapterYieldScreenshotTest,
       FinishesPendingCaptureAsNotEligibleWhenTaskResumesInFlight) {
  TaskId task_id = StartTaskWithHeadlessSurface();
  proto::PauseTaskRequest pause_request;
  pause_request.set_reason(proto::PauseTaskRequest::YIELD_TO_USER);
  ResponseFuture<proto::PauseTaskResponse> pause_future;
  yield_adapter_->PauseTask(task_id, pause_request, pause_future.GetCallback());
  ASSERT_TRUE(pending_fetch_callback_);

  EXPECT_CALL(tab_context_service_, CreateContainerPossiblyUnencryptedEphemeral)
      .Times(0);
  EXPECT_CALL(tab_context_service_, UploadPageContext).Times(0);
  proto::ResumeTaskRequest resume_request;
  resume_request.mutable_observation_config()->set_level(
      proto::ObservationConfig::OBSERVATION_LEVEL_STATUS_ONLY);
  ResponseFuture<proto::ResumeTaskResponse> resume_future;
  yield_adapter_->ResumeTask(task_id, resume_request,
                             resume_future.GetCallback());
  EXPECT_EQ(resume_future.Get().status(), proto::ResumeTaskResponse::STATUS_OK);

  EXPECT_EQ(pause_future.Get().status(), proto::PauseTaskResponse::STATUS_OK);
  EXPECT_EQ(pause_future.Get().yield_screenshot().status(),
            proto::YieldScreenshot::STATUS_NOT_ELIGIBLE);
  EXPECT_FALSE(pause_future.Get().yield_screenshot().has_tab_context_item());
  EXPECT_TRUE(HasYieldScreenshotOptIn(*yield_adapter_, task_id));

  // Late fetch completion after resuming the task is ignored.
  std::move(pending_fetch_callback_).Run(MakeScreenshotFetchResult({'a'}));
}

TEST_F(ActorKeyedServiceAdapterYieldScreenshotTest,
       DoesNotRunCallbackAfterAdapterDestruction) {
  TaskId task_id = StartTaskWithHeadlessSurface();
  bool called = false;
  proto::PauseTaskRequest request;
  request.set_reason(proto::PauseTaskRequest::YIELD_TO_USER);
  yield_adapter_->PauseTask(
      task_id, request,
      base::BindLambdaForTesting(
          [&](base::expected<proto::PauseTaskResponse, proto::TaskStopped>) {
            called = true;
          }));

  yield_adapter_.reset();
  std::move(pending_fetch_callback_).Run(MakeScreenshotFetchResult({'a'}));
  task_environment_.FastForwardBy(kYieldScreenshotTimeout.Get());
  EXPECT_FALSE(called);
}

TEST_F(ActorKeyedServiceAdapterYieldScreenshotTest,
       OnTaskStateChangedCancellationDestroyingAdapterIsSafe) {
  TaskId task_id = StartTaskWithHeadlessSurface();
  proto::PauseTaskRequest request;
  request.set_reason(proto::PauseTaskRequest::YIELD_TO_USER);
  std::optional<proto::TaskStopped::Reason> observed_reason;
  yield_adapter_->PauseTask(
      task_id, request,
      base::BindLambdaForTesting(
          [&](base::expected<proto::PauseTaskResponse, proto::TaskStopped>
                  response) {
            if (!response.has_value()) {
              observed_reason = response.error().reason();
            }
            yield_adapter_.reset();
          }));
  ASSERT_TRUE(pending_fetch_callback_);

  actor_service_->StopTask(task_id, ActorTask::StoppedReason::kTabDetached);
  EXPECT_EQ(observed_reason, proto::TaskStopped::TAB_DETACHED);
  EXPECT_EQ(yield_adapter_, nullptr);
}

TEST_F(ActorKeyedServiceAdapterYieldScreenshotTest,
       PauseTaskSupersedesInFlightConfirmationCapture) {
  TaskId task_id = StartTaskWithHeadlessSurface();

  proto::PauseTaskRequest confirmation_request;
  confirmation_request.set_reason(
      proto::PauseTaskRequest::AWAITING_USER_CONFIRMATION);
  ResponseFuture<proto::PauseTaskResponse> first_future;
  yield_adapter_->PauseTask(task_id, confirmation_request,
                            first_future.GetCallback());
  ASSERT_TRUE(pending_fetch_callback_);
  auto first_fetch_callback = std::move(pending_fetch_callback_);

  // A subsequent `YIELD_TO_USER` pause cancels the in-flight confirmation
  // capture as `STATUS_NOT_ELIGIBLE` and starts a fresh capture.
  EXPECT_CALL(tab_context_service_, UploadPageContext).Times(1);
  proto::PauseTaskRequest yield_request;
  yield_request.set_reason(proto::PauseTaskRequest::YIELD_TO_USER);
  ResponseFuture<proto::PauseTaskResponse> second_future;
  yield_adapter_->PauseTask(task_id, yield_request,
                            second_future.GetCallback());

  ASSERT_TRUE(first_future.IsReady());
  EXPECT_EQ(first_future.Get().status(), proto::PauseTaskResponse::STATUS_OK);
  EXPECT_EQ(first_future.Get().yield_screenshot().status(),
            proto::YieldScreenshot::STATUS_NOT_ELIGIBLE);
  EXPECT_FALSE(first_future.Get().yield_screenshot().has_tab_context_item());

  // Late completion of the superseded capture is ignored.
  std::move(first_fetch_callback).Run(MakeScreenshotFetchResult({'a'}));
  EXPECT_FALSE(upload_callback_);

  ASSERT_TRUE(pending_fetch_callback_);
  std::move(pending_fetch_callback_).Run(MakeScreenshotFetchResult({'b'}));
  ASSERT_TRUE(upload_callback_);
  std::move(upload_callback_).Run(sync_tab_context::UploadOutcome::kSucceeded);

  EXPECT_EQ(second_future.Get().status(), proto::PauseTaskResponse::STATUS_OK);
  EXPECT_EQ(second_future.Get().yield_screenshot().status(),
            proto::YieldScreenshot::STATUS_OK);
  EXPECT_TRUE(second_future.Get().yield_screenshot().has_tab_context_item());
}

TEST_F(ActorKeyedServiceAdapterYieldScreenshotTest,
       PauseTaskCancelsConfirmationCaptureOnUserTakeoverAndUnspecifiedPause) {
  // Direct user takeover (`kPausedByUser` without going through `PauseTask`)
  // cancels an in-flight confirmation capture via `OnTaskStateChanged` rather
  // than screenshotting user control.
  {
    TaskId task_id = StartTaskWithHeadlessSurface();
    proto::PauseTaskRequest confirmation_request;
    confirmation_request.set_reason(
        proto::PauseTaskRequest::AWAITING_USER_CONFIRMATION);
    ResponseFuture<proto::PauseTaskResponse> first_future;
    yield_adapter_->PauseTask(task_id, confirmation_request,
                              first_future.GetCallback());
    ASSERT_TRUE(pending_fetch_callback_);
    EXPECT_FALSE(first_future.IsReady());

    ActorTask* task = actor_service_->GetTask(task_id);
    ASSERT_TRUE(task);
    task->Pause(/*from_actor=*/false);

    ASSERT_TRUE(first_future.IsReady());
    EXPECT_EQ(first_future.Get().yield_screenshot().status(),
              proto::YieldScreenshot::STATUS_NOT_ELIGIBLE);
    pending_fetch_callback_.Reset();
  }

  // `USER_REQUESTED` pause transitions to `kPausedByUser`, cancelling an
  // in-flight confirmation capture rather than screenshotting user control.
  {
    TaskId task_id = StartTaskWithHeadlessSurface();
    proto::PauseTaskRequest confirmation_request;
    confirmation_request.set_reason(
        proto::PauseTaskRequest::AWAITING_USER_CONFIRMATION);
    ResponseFuture<proto::PauseTaskResponse> first_future;
    yield_adapter_->PauseTask(task_id, confirmation_request,
                              first_future.GetCallback());
    ASSERT_TRUE(pending_fetch_callback_);
    EXPECT_FALSE(first_future.IsReady());

    proto::PauseTaskRequest user_pause_request;
    user_pause_request.set_reason(proto::PauseTaskRequest::USER_REQUESTED);
    ResponseFuture<proto::PauseTaskResponse> second_future;
    yield_adapter_->PauseTask(task_id, user_pause_request,
                              second_future.GetCallback());

    ASSERT_TRUE(first_future.IsReady());
    EXPECT_EQ(first_future.Get().yield_screenshot().status(),
              proto::YieldScreenshot::STATUS_NOT_ELIGIBLE);
    EXPECT_EQ(second_future.Get().status(),
              proto::PauseTaskResponse::STATUS_OK);
    EXPECT_FALSE(second_future.Get().has_yield_screenshot());
    pending_fetch_callback_.Reset();
  }

  // `REASON_UNSPECIFIED` pause supersedes an in-flight confirmation capture
  // even though it transitions into `kPausedByActor`.
  {
    TaskId task_id = StartTaskWithHeadlessSurface();
    proto::PauseTaskRequest confirmation_request;
    confirmation_request.set_reason(
        proto::PauseTaskRequest::AWAITING_USER_CONFIRMATION);
    ResponseFuture<proto::PauseTaskResponse> first_future;
    yield_adapter_->PauseTask(task_id, confirmation_request,
                              first_future.GetCallback());
    ASSERT_TRUE(pending_fetch_callback_);
    EXPECT_FALSE(first_future.IsReady());

    proto::PauseTaskRequest unspecified_request;
    ResponseFuture<proto::PauseTaskResponse> second_future;
    yield_adapter_->PauseTask(task_id, unspecified_request,
                              second_future.GetCallback());

    ASSERT_TRUE(first_future.IsReady());
    EXPECT_EQ(first_future.Get().yield_screenshot().status(),
              proto::YieldScreenshot::STATUS_NOT_ELIGIBLE);
    EXPECT_EQ(second_future.Get().status(),
              proto::PauseTaskResponse::STATUS_OK);
    EXPECT_FALSE(second_future.Get().has_yield_screenshot());
    pending_fetch_callback_.Reset();
  }
}

TEST_F(ActorKeyedServiceAdapterYieldScreenshotTest,
       PauseTaskReportsNotEligibleWhenSurfaceWasRemovedFromTask) {
  ScopedHeadlessActorSurface headless =
      actor_service_->CreateHeadlessActorSurface();
  const ActorSurfaceHandle surface_handle = headless.actor_surface_handle();
  proto::StartTaskRequest start_request;
  start_request.set_capture_yield_screenshots(true);
  proto::TargetSurface* target = start_request.add_target_surfaces();
  target->set_tab_id(surface_handle.raw_value());
  target->set_execution_mode(proto::TargetSurface::HEADLESS);
  base::test::TestFuture<TaskId, proto::StartTaskResponse> start_future;
  yield_adapter_->StartTask(start_request, start_future.GetCallback());
  const TaskId task_id = std::get<0>(start_future.Get());
  ASSERT_TRUE(task_id);

  ActorTask* task = actor_service_->GetTask(task_id);
  ASSERT_TRUE(task);
  ASSERT_TRUE(task->HasActorSurface(surface_handle));
  task->RemoveActorSurface(surface_handle);
  ASSERT_FALSE(task->HasActorSurface(surface_handle));
  // Ensure the surface itself is still live in the registry so this test
  // exercises the `HasActorSurface()` ownership gate rather than a null
  // registry lookup.
  const ActorSurface* surface =
      actor_service_->GetSurfaceRegistry().Get(surface_handle);
  ASSERT_TRUE(surface);
  ASSERT_TRUE(surface->GetWebContents());

  proto::PauseTaskRequest request;
  request.set_reason(proto::PauseTaskRequest::YIELD_TO_USER);
  ResponseFuture<proto::PauseTaskResponse> future;
  yield_adapter_->PauseTask(task_id, request, future.GetCallback());

  EXPECT_EQ(future.Get().status(), proto::PauseTaskResponse::STATUS_OK);
  EXPECT_EQ(future.Get().yield_screenshot().status(),
            proto::YieldScreenshot::STATUS_NOT_ELIGIBLE);
  EXPECT_FALSE(pending_fetch_callback_);
}

TEST_F(ActorKeyedServiceAdapterYieldScreenshotTest,
       ResumeTaskCancellingCaptureDestroyingAdapterIsSafe) {
  TaskId task_id = StartTaskWithHeadlessSurface();
  proto::PauseTaskRequest pause_request;
  pause_request.set_reason(proto::PauseTaskRequest::YIELD_TO_USER);
  proto::YieldScreenshot::Status observed_status =
      proto::YieldScreenshot::STATUS_UNSPECIFIED;
  yield_adapter_->PauseTask(
      task_id, pause_request,
      base::BindLambdaForTesting(
          [&](base::expected<proto::PauseTaskResponse, proto::TaskStopped>
                  response) {
            observed_status = response.value().yield_screenshot().status();
            yield_adapter_.reset();
          }));
  ASSERT_TRUE(pending_fetch_callback_);

  bool resume_called = false;
  proto::ResumeTaskRequest resume_request;
  resume_request.mutable_observation_config()->set_level(
      proto::ObservationConfig::OBSERVATION_LEVEL_STATUS_ONLY);
  yield_adapter_->ResumeTask(
      task_id, resume_request,
      base::BindLambdaForTesting(
          [&](base::expected<proto::ResumeTaskResponse, proto::TaskStopped>) {
            resume_called = true;
          }));
  task_environment_.FastForwardBy(base::TimeDelta());

  EXPECT_EQ(observed_status, proto::YieldScreenshot::STATUS_NOT_ELIGIBLE);
  EXPECT_EQ(yield_adapter_, nullptr);
  EXPECT_FALSE(resume_called);
}

TEST_F(ActorKeyedServiceAdapterYieldScreenshotTest,
       PauseTaskReturnsTaskStoppedOnObserverStopAndNotEligibleOnResume) {
  // Stopping the task synchronously during `Pause()` destroys the headless
  // surface `WebContents`; capture must not start or dereference it.
  {
    TaskId task_id = StartTaskWithHeadlessSurface();
    base::CallbackListSubscription sub =
        actor_service_->AddTaskStateChangedCallback(
            base::BindLambdaForTesting([this, task_id](ActorTask& task) {
              if (task.id() == task_id &&
                  task.GetState() == ActorTask::State::kPausedByActor) {
                actor_service_->StopTask(
                    task_id, ActorTask::StoppedReason::kTabDetached);
              }
            }));

    proto::PauseTaskRequest request;
    request.set_reason(proto::PauseTaskRequest::YIELD_TO_USER);
    TaskStoppedFuture<proto::PauseTaskResponse> future;
    yield_adapter_->PauseTask(task_id, request, future.GetCallback());
    ASSERT_FALSE(future.Get().has_value());
    EXPECT_EQ(future.Get().error().reason(), proto::TaskStopped::TAB_DETACHED);
    EXPECT_FALSE(pending_fetch_callback_);
  }

  // Resuming the task synchronously during `Pause()` must not leave an
  // untracked capture running after `OnTaskStateChanged()` has already fired.
  {
    TaskId task_id = StartTaskWithHeadlessSurface();
    bool resumed = false;
    base::CallbackListSubscription sub =
        actor_service_->AddTaskStateChangedCallback(
            base::BindLambdaForTesting([task_id, &resumed](ActorTask& task) {
              if (!resumed && task.id() == task_id &&
                  task.GetState() == ActorTask::State::kPausedByActor) {
                resumed = true;
                task.Resume();
              }
            }));

    proto::PauseTaskRequest request;
    request.set_reason(proto::PauseTaskRequest::YIELD_TO_USER);
    ResponseFuture<proto::PauseTaskResponse> future;
    yield_adapter_->PauseTask(task_id, request, future.GetCallback());
    EXPECT_TRUE(resumed);
    EXPECT_EQ(future.Get().status(), proto::PauseTaskResponse::STATUS_OK);
    EXPECT_EQ(future.Get().yield_screenshot().status(),
              proto::YieldScreenshot::STATUS_NOT_ELIGIBLE);
    EXPECT_FALSE(pending_fetch_callback_);
  }
}

TEST_F(ActorKeyedServiceAdapterYieldScreenshotTest,
       PauseTaskObserverStopDoesNotRecordYieldScreenshotStatus) {
  base::HistogramTester histogram_tester;
  TaskId task_id = StartTaskWithHeadlessSurface();
  base::CallbackListSubscription sub =
      actor_service_->AddTaskStateChangedCallback(
          base::BindLambdaForTesting([this, task_id](ActorTask& task) {
            if (task.id() == task_id &&
                task.GetState() == ActorTask::State::kPausedByActor) {
              actor_service_->StopTask(task_id,
                                       ActorTask::StoppedReason::kTabDetached);
            }
          }));

  proto::PauseTaskRequest request;
  request.set_reason(proto::PauseTaskRequest::YIELD_TO_USER);
  TaskStoppedFuture<proto::PauseTaskResponse> future;
  yield_adapter_->PauseTask(task_id, request, future.GetCallback());
  ASSERT_FALSE(future.Get().has_value());

  histogram_tester.ExpectTotalCount("Actor.YieldScreenshot.Status", 0);
}

class ActorKeyedServiceAdapterUserConfirmationTest
    : public ActorKeyedServiceAdapterTest {
 public:
  explicit ActorKeyedServiceAdapterUserConfirmationTest(
      base::test::ScopedFeatureList feature_list = MakeEnabledFeatures())
      : ActorKeyedServiceAdapterTest(
            base::test::TaskEnvironment::TimeSource::MOCK_TIME,
            std::move(feature_list),
            kFlowSessionId) {}

 protected:
  using Step = browser_actuator::BrowserActuatorFlow::Step;

  static constexpr char kFlowSessionId[] = "user-confirm-flow-session";

  static base::test::ScopedFeatureList MakeEnabledFeatures() {
    base::test::ScopedFeatureList features;
    features.InitWithFeatures({kActorTransportUserConfirmationYield,
                               browser_actuator::kBrowserActuatorFlowLogging},
                              {});
    return features;
  }

  std::string StartLongWaitActAndBeginUserConfirmationYield(
      TaskId task_id,
      ActorTaskDelegate::UserConfirmationDialogCallback dialog_callback,
      ResponseFuture<proto::PerformActionsResponse>& act_future,
      const url::Origin& origin =
          url::Origin::Create(GURL("https://bank.example.com")),
      int wait_time_ms = 5000) {
    proto::PerformActionsRequest request;
    request.add_actions()->mutable_wait()->set_wait_time_ms(wait_time_ms);
    request.mutable_observation_config()->set_level(
        proto::ObservationConfig::OBSERVATION_LEVEL_NONE);
    adapter_.Act(task_id, request, act_future.GetCallback());
    task_environment_.FastForwardBy(base::Milliseconds(10));

    GetTaskDelegate(adapter_)->RequestToShowUserConfirmationDialog(
        task_id, origin, /*for_blocklisted_origin=*/true,
        std::move(dialog_callback));
    EXPECT_TRUE(act_future.Wait());
    EXPECT_EQ(act_future.Get().status(),
              proto::PerformActionsResponse::STATUS_YIELDED_TO_USER);
    return act_future.Get().user_yield().yield_id();
  }

  proto::PauseTaskResponse::Status Pause(
      TaskId task_id,
      proto::PauseTaskRequest::Reason reason) {
    proto::PauseTaskRequest request;
    request.set_reason(reason);
    ResponseFuture<proto::PauseTaskResponse> future;
    adapter_.PauseTask(task_id, request, future.GetCallback());
    return future.Get().status();
  }

  proto::ResumeTaskResponse::Status ResumeWithoutObservations(TaskId task_id) {
    proto::ResumeTaskRequest request;
    request.mutable_observation_config()->set_level(
        proto::ObservationConfig::OBSERVATION_LEVEL_NONE);
    ResponseFuture<proto::ResumeTaskResponse> future;
    adapter_.ResumeTask(task_id, request, future.GetCallback());
    return future.Get().status();
  }

  bool Stop(TaskId task_id, proto::StopTaskRequest::Reason reason) {
    proto::StopTaskRequest request;
    request.set_reason(reason);
    base::test::TestFuture<bool> future;
    adapter_.StopTask(task_id, request, future.GetCallback());
    return future.Get();
  }
};

// Verifies that `ResumeTask` is rejected while waiting on a user confirmation
// yield without clearing the yield or `kWaitingUserNavigationConfirmation`,
// and that resolving the yield afterward completes the resumed 5s wait action.
TEST_F(ActorKeyedServiceAdapterUserConfirmationTest,
       ResumeTaskFailsAndPreservesPendingYield) {
  TaskId task_id = StartTask();
  ResponseFuture<proto::PerformActionsResponse> act_future;
  base::test::TestFuture<webui::mojom::UserConfirmationDialogResponsePtr>
      dialog_future;
  const std::string yield_id = StartLongWaitActAndBeginUserConfirmationYield(
      task_id, dialog_future.GetCallback(), act_future);
  ASSERT_FALSE(yield_id.empty());

  // Calling `ResumeTask` mid-yield must fail and leave the yield intact.
  EXPECT_EQ(ResumeWithoutObservations(task_id),
            proto::ResumeTaskResponse::STATUS_FAILED);

  ActorTask* task = actor_service_->GetTask(task_id);
  ASSERT_TRUE(task);
  EXPECT_EQ(task->GetState(), ActorTask::State::kWaitingOnUser);
  EXPECT_EQ(task->GetInterruptReason(),
            ActorTask::InterruptReason::kWaitingUserNavigationConfirmation);
  EXPECT_FALSE(dialog_future.IsReady());

  // Resolving the pending yield delivers `permission_granted = true` and lets
  // the 5s wait action finish once mock time advances.
  proto::ResolveYieldRequest resolve_request;
  resolve_request.set_yield_id(yield_id);
  resolve_request.mutable_observation_config()->set_level(
      proto::ObservationConfig::OBSERVATION_LEVEL_NONE);
  resolve_request.mutable_user_confirmation()->set_permission_granted(true);
  ResponseFuture<proto::ResolveYieldResponse> resolve_future;
  adapter_.ResolveYield(task_id, resolve_request, resolve_future.GetCallback());

  ASSERT_TRUE(dialog_future.IsReady());
  EXPECT_TRUE(dialog_future.Get()->result->get_permission_granted());
  task_environment_.FastForwardBy(base::Seconds(5));
  ASSERT_TRUE(resolve_future.Wait());
  EXPECT_EQ(resolve_future.Get().status(),
            proto::ResolveYieldResponse::STATUS_OK);
  EXPECT_EQ(resolve_future.Get().perform_actions().status(),
            proto::PerformActionsResponse::STATUS_OK);
}

class ActorKeyedServiceAdapterUserConfirmationPauseStopTest
    : public ActorKeyedServiceAdapterUserConfirmationTest,
      public testing::WithParamInterface<bool> {
 public:
  ActorKeyedServiceAdapterUserConfirmationPauseStopTest()
      : ActorKeyedServiceAdapterUserConfirmationTest(
            MakeParameterizedFeatures(GetParam())) {}

 private:
  static base::test::ScopedFeatureList MakeParameterizedFeatures(
      bool returns_before_state_change) {
    base::test::ScopedFeatureList features;
    if (returns_before_state_change) {
      features.InitWithFeatures({kActorTransportUserConfirmationYield,
                                 browser_actuator::kBrowserActuatorFlowLogging,
                                 kGlicPerformActionsReturnsBeforeStateChange},
                                {});
    } else {
      features.InitWithFeatures({kActorTransportUserConfirmationYield,
                                 browser_actuator::kBrowserActuatorFlowLogging},
                                {kGlicPerformActionsReturnsBeforeStateChange});
    }
    return features;
  }
};

// Verifies that `PauseTask(AWAITING_USER_CONFIRMATION)` fails while a yield is
// pending, whereas `PauseTask(USER_REQUESTED)` transitions to `kPausedByUser`
// and cancels the pending yield without invoking the dialog callback or
// spuriously transitioning through `kActing`.
TEST_P(ActorKeyedServiceAdapterUserConfirmationPauseStopTest,
       PauseTaskAwaitingConfirmationFailsWhileUserRequestedCancelsYield) {
  TaskId task_id = StartTask();
  ResponseFuture<proto::PerformActionsResponse> act_future;
  bool dialog_invoked = false;
  const std::string yield_id = StartLongWaitActAndBeginUserConfirmationYield(
      task_id,
      base::BindLambdaForTesting(
          [&](webui::mojom::UserConfirmationDialogResponsePtr) {
            dialog_invoked = true;
          }),
      act_future);
  ASSERT_FALSE(yield_id.empty());

  // `AWAITING_USER_CONFIRMATION` must fail while already waiting on a yield.
  EXPECT_EQ(Pause(task_id, proto::PauseTaskRequest::AWAITING_USER_CONFIRMATION),
            proto::PauseTaskResponse::STATUS_FAILED);
  ActorTask* task = actor_service_->GetTask(task_id);
  ASSERT_TRUE(task);
  EXPECT_EQ(task->GetState(), ActorTask::State::kWaitingOnUser);
  EXPECT_EQ(task->GetInterruptReason(),
            ActorTask::InterruptReason::kWaitingUserNavigationConfirmation);
  EXPECT_FALSE(dialog_invoked);

  std::vector<ActorTask::State> observed_states;
  base::CallbackListSubscription state_sub =
      actor_service_->AddTaskStateChangedCallback(
          base::BindLambdaForTesting([&](ActorTask& changed_task) {
            if (changed_task.id() == task_id) {
              observed_states.push_back(changed_task.GetState());
            }
          }));

  // `USER_REQUESTED` pauses to `kPausedByUser` and invalidates the yield.
  EXPECT_EQ(Pause(task_id, proto::PauseTaskRequest::USER_REQUESTED),
            proto::PauseTaskResponse::STATUS_OK);
  EXPECT_EQ(task->GetState(), ActorTask::State::kPausedByUser);
  EXPECT_FALSE(dialog_invoked);
  EXPECT_THAT(observed_states, ElementsAre(ActorTask::State::kPausedByUser));

  // Subsequent `ResolveYield` with the invalidated `yield_id` must reject.
  proto::ResolveYieldRequest stale_resolve;
  stale_resolve.set_yield_id(yield_id);
  stale_resolve.mutable_user_confirmation()->set_permission_granted(true);
  ResponseFuture<proto::ResolveYieldResponse> resolve_future;
  adapter_.ResolveYield(task_id, stale_resolve, resolve_future.GetCallback());
  ASSERT_TRUE(resolve_future.IsReady());
  EXPECT_EQ(resolve_future.Get().status(),
            proto::ResolveYieldResponse::STATUS_YIELD_NOT_FOUND_OR_EXPIRED);
}

// Verifies that `StopTask()` and destroying `ActorKeyedServiceAdapter`
// mid-yield unwind cleanly without invoking the dropped dialog callback or
// spuriously transitioning through `kActing`.
TEST_P(ActorKeyedServiceAdapterUserConfirmationPauseStopTest,
       StopTaskAndAdapterDestructionMidYieldUnwindWithoutInvokingCallback) {
  // 1. StopTask mid-yield.
  {
    TaskId task_id = StartTask();
    ResponseFuture<proto::PerformActionsResponse> act_future;
    bool dialog_invoked = false;
    const std::string yield_id = StartLongWaitActAndBeginUserConfirmationYield(
        task_id,
        base::BindLambdaForTesting(
            [&](webui::mojom::UserConfirmationDialogResponsePtr) {
              dialog_invoked = true;
            }),
        act_future);
    ASSERT_FALSE(yield_id.empty());

    std::vector<ActorTask::State> observed_states;
    base::CallbackListSubscription state_sub =
        actor_service_->AddTaskStateChangedCallback(
            base::BindLambdaForTesting([&](ActorTask& changed_task) {
              if (changed_task.id() == task_id) {
                observed_states.push_back(changed_task.GetState());
              }
            }));

    EXPECT_TRUE(Stop(task_id, proto::StopTaskRequest::USER_CANCELLED));
    EXPECT_FALSE(dialog_invoked);
    EXPECT_EQ(actor_service_->GetTask(task_id), nullptr);
    EXPECT_THAT(observed_states, ElementsAre(ActorTask::State::kCancelled));

    proto::ResolveYieldRequest stale_resolve;
    stale_resolve.set_yield_id(yield_id);
    stale_resolve.mutable_user_confirmation()->set_permission_granted(true);
    ResponseFuture<proto::ResolveYieldResponse> resolve_future;
    adapter_.ResolveYield(task_id, stale_resolve, resolve_future.GetCallback());
    ASSERT_TRUE(resolve_future.IsReady());
    EXPECT_EQ(resolve_future.Get().status(),
              proto::ResolveYieldResponse::STATUS_YIELD_NOT_FOUND_OR_EXPIRED);
  }

  // 2. Adapter destruction mid-yield drops the callback and uninterrupts
  //    without firing a delayed 24h expiry timer.
  {
    auto ephemeral_adapter = std::make_unique<ActorKeyedServiceAdapter>(
        actor_service_, &enterprise_policy_checker_, kTransportSessionId,
        flow_recorder_.GetSink());
    base::test::TestFuture<TaskId, proto::StartTaskResponse> start_future;
    ephemeral_adapter->StartTask(proto::StartTaskRequest(),
                                 start_future.GetCallback());
    TaskId task_id = std::get<0>(start_future.Get());
    ASSERT_TRUE(task_id);

    proto::PerformActionsRequest request;
    request.add_actions()->mutable_wait()->set_wait_time_ms(5000);
    request.mutable_observation_config()->set_level(
        proto::ObservationConfig::OBSERVATION_LEVEL_NONE);
    ResponseFuture<proto::PerformActionsResponse> act_future;
    ephemeral_adapter->Act(task_id, request, act_future.GetCallback());
    task_environment_.FastForwardBy(base::Milliseconds(10));

    bool dialog_invoked = false;
    GetTaskDelegate(*ephemeral_adapter)
        ->RequestToShowUserConfirmationDialog(
            task_id, url::Origin::Create(GURL("https://bank.example.com")),
            /*for_blocklisted_origin=*/true,
            base::BindLambdaForTesting(
                [&](webui::mojom::UserConfirmationDialogResponsePtr) {
                  dialog_invoked = true;
                }));
    ASSERT_TRUE(act_future.Wait());
    EXPECT_EQ(act_future.Get().status(),
              proto::PerformActionsResponse::STATUS_YIELDED_TO_USER);

    ActorTask* task = actor_service_->GetTask(task_id);
    ASSERT_TRUE(task);
    ASSERT_EQ(task->GetState(), ActorTask::State::kWaitingOnUser);

    // Tear down the adapter and advance past the 24h TTL to ensure no timer
    // outlives teardown.
    ephemeral_adapter.reset();
    task_environment_.FastForwardBy(base::Hours(25));

    EXPECT_FALSE(dialog_invoked);
    EXPECT_EQ(task->GetState(), ActorTask::State::kReflecting);
    EXPECT_FALSE(task->GetInterruptReason().has_value());
    actor_service_->StopTask(task_id, ActorTask::StoppedReason::kTaskComplete);
  }
}

INSTANTIATE_TEST_SUITE_P(All,
                         ActorKeyedServiceAdapterUserConfirmationPauseStopTest,
                         testing::Bool(),
                         [](const testing::TestParamInfo<bool>& info) {
                           return info.param ? "ReturnsBeforeStateChange"
                                             : "ReturnsAfterStateChange";
                         });

TEST_F(ActorKeyedServiceAdapterUserConfirmationTest,
       FlowLoggerLogsConfirmationOnceOnStartResponseOnResolveAndCancels) {
  // 1. Yield start logs LogUserConfirmationRequired() once (not doubled by
  //    ActorTask::Interrupt), and ResolveYield logs LogUserProvidedResponse().
  {
    TaskId task_id = StartTask();
    ResponseFuture<proto::PerformActionsResponse> act_future;
    base::test::TestFuture<webui::mojom::UserConfirmationDialogResponsePtr>
        dialog_future;
    const std::string yield_id = StartLongWaitActAndBeginUserConfirmationYield(
        task_id, dialog_future.GetCallback(), act_future);
    ASSERT_FALSE(yield_id.empty());

    ActorTask* task = actor_service_->GetTask(task_id);
    ASSERT_TRUE(task);
    ASSERT_TRUE(task->flow_logger());
    EXPECT_TRUE(task->flow_logger()->is_awaiting_user_confirmation());
    ASSERT_EQ(flow_recorder_.batches().size(), 1u);
    EXPECT_THAT(
        StepTypes(flow_recorder_.flow(0)),
        ElementsAre(Step::ACTUATION_TURN_FLOW_START,
                    Step::ACTUATION_TURN_FLOW_START,
                    Step::ACTUATION_TURN_USER_CONFIRMATION_RESPONSE_RECEIVED));

    proto::ResolveYieldRequest resolve_request;
    resolve_request.set_yield_id(yield_id);
    resolve_request.mutable_observation_config()->set_level(
        proto::ObservationConfig::OBSERVATION_LEVEL_NONE);
    resolve_request.mutable_user_confirmation()->set_permission_granted(true);
    ResponseFuture<proto::ResolveYieldResponse> resolve_future;
    adapter_.ResolveYield(task_id, resolve_request,
                          resolve_future.GetCallback());
    EXPECT_FALSE(task->flow_logger()->is_awaiting_user_confirmation());

    task_environment_.FastForwardBy(base::Seconds(5));
    ASSERT_TRUE(resolve_future.Wait());
    EXPECT_TRUE(Stop(task_id, proto::StopTaskRequest::TASK_COMPLETED));

    ASSERT_EQ(flow_recorder_.batches().size(), 2u);
    EXPECT_THAT(
        StepTypes(flow_recorder_.flow(1)),
        ElementsAre(Step::ACTUATION_TURN_FLOW_START,
                    Step::ACTUATION_TURN_USER_PROVIDED_RESPONSE,
                    Step::ACTUATION_TURN_ACTION_EXECUTION_START,
                    Step::ACTUATION_TURN_ACTION_EXECUTION_END,
                    Step::ACTUATION_TURN_TASK_COMPLETED_RESPONSE_RECEIVED));
  }

  // 2. Expiry calls CancelUserConfirmation() and omits USER_PROVIDED_RESPONSE.
  {
    const size_t base_batches = flow_recorder_.batches().size();
    TaskId task_id = StartTask();
    ResponseFuture<proto::PerformActionsResponse> act_future;
    base::test::TestFuture<webui::mojom::UserConfirmationDialogResponsePtr>
        dialog_future;
    ASSERT_FALSE(StartLongWaitActAndBeginUserConfirmationYield(
                     task_id, dialog_future.GetCallback(), act_future)
                     .empty());

    ActorTask* task = actor_service_->GetTask(task_id);
    ASSERT_TRUE(task);
    ASSERT_TRUE(task->flow_logger());
    ASSERT_TRUE(task->flow_logger()->is_awaiting_user_confirmation());
    ASSERT_EQ(flow_recorder_.batches().size(), base_batches + 1);

    task_environment_.FastForwardBy(base::Hours(24));
    ASSERT_TRUE(dialog_future.IsReady());
    EXPECT_FALSE(dialog_future.Get()->result->get_permission_granted());
    EXPECT_FALSE(task->flow_logger()->is_awaiting_user_confirmation());

    EXPECT_TRUE(Stop(task_id, proto::StopTaskRequest::TASK_COMPLETED));
    ASSERT_EQ(flow_recorder_.batches().size(), base_batches + 2);
    EXPECT_THAT(
        StepTypes(flow_recorder_.flow(base_batches + 1)),
        ElementsAre(Step::ACTUATION_TURN_FLOW_START,
                    Step::ACTUATION_TURN_TASK_COMPLETED_RESPONSE_RECEIVED));
  }

  // 3. User-requested pause calls CancelUserConfirmation() and omits
  //    USER_PROVIDED_RESPONSE on resume.
  {
    const size_t base_batches = flow_recorder_.batches().size();
    TaskId task_id = StartTask();
    ResponseFuture<proto::PerformActionsResponse> act_future;
    bool dialog_invoked = false;
    ASSERT_FALSE(StartLongWaitActAndBeginUserConfirmationYield(
                     task_id,
                     base::BindLambdaForTesting(
                         [&](webui::mojom::UserConfirmationDialogResponsePtr) {
                           dialog_invoked = true;
                         }),
                     act_future)
                     .empty());

    ActorTask* task = actor_service_->GetTask(task_id);
    ASSERT_TRUE(task);
    ASSERT_TRUE(task->flow_logger());
    ASSERT_TRUE(task->flow_logger()->is_awaiting_user_confirmation());

    EXPECT_EQ(Pause(task_id, proto::PauseTaskRequest::USER_REQUESTED),
              proto::PauseTaskResponse::STATUS_OK);
    EXPECT_FALSE(dialog_invoked);
    EXPECT_FALSE(task->flow_logger()->is_awaiting_user_confirmation());

    EXPECT_EQ(ResumeWithoutObservations(task_id),
              proto::ResumeTaskResponse::STATUS_OK);
    EXPECT_TRUE(Stop(task_id, proto::StopTaskRequest::TASK_COMPLETED));
    ASSERT_EQ(flow_recorder_.batches().size(), base_batches + 3);
    EXPECT_THAT(
        StepTypes(flow_recorder_.flow(base_batches + 2)),
        ElementsAre(Step::ACTUATION_TURN_FLOW_START,
                    Step::ACTUATION_TURN_TASK_RESUMED_BY_USER,
                    Step::ACTUATION_TURN_TASK_COMPLETED_RESPONSE_RECEIVED));
  }
}

}  // namespace
}  // namespace actor
