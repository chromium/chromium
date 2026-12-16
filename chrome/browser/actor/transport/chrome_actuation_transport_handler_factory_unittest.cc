// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/actor/transport/chrome_actuation_transport_handler_factory.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/callback_list.h"
#include "base/functional/bind.h"
#include "base/memory/raw_ptr.h"
#include "base/test/bind.h"
#include "base/test/scoped_feature_list.h"
#include "chrome/browser/actor/actor_keyed_service.h"
#include "chrome/browser/actor/actor_task.h"
#include "chrome/browser/actor/actuation_flow_logger.h"
#include "chrome/browser/actor/actuation_flow_test_util.h"
#include "chrome/browser/actor/enterprise_policy_checker.h"
#include "chrome/browser/actor/transport/yield_screenshot_capturer.h"
#include "chrome/browser/browser_actuator/browser_actuator_log_service_factory.h"
#include "chrome/browser/stream_transport/transport_service_factory.h"
#include "chrome/browser/sync/tab_context_sync_service_factory.h"
#include "chrome/test/base/testing_browser_process.h"
#include "chrome/test/base/testing_profile.h"
#include "chrome/test/base/testing_profile_manager.h"
#include "components/actor/core/actor_features.h"
#include "components/actor/core/task_id.h"
#include "components/actor/core/task_source_info.h"
#include "components/actor/transport/proto/actuation_transport.pb.h"
#include "components/browser_actuator/public/browser_actuator_log_service.h"
#include "components/browser_actuator/public/features.h"
#include "components/browser_actuator/public/proto/browser_actuator_flow.pb.h"
#include "components/browser_actuator/public/proto/logging_service.pb.h"
#include "components/keyed_service/core/keyed_service.h"
#include "components/stream_transport/public/buildflags.h"
#include "components/stream_transport/public/common.h"
#include "components/stream_transport/public/transport_channel.h"
#include "components/stream_transport/public/transport_handler.h"
#include "components/stream_transport/public/transport_handler_factory_registry.h"
#include "components/stream_transport/public/transport_service.h"
#include "components/stream_transport/public/transport_session.h"
#include "components/sync/base/features.h"
#include "components/sync_tab_context/fake_tab_context_sync_service.h"
#include "content/public/browser/browser_context.h"
#include "content/public/test/browser_task_environment.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

#if BUILDFLAG(ENABLE_STREAM_TRANSPORT_PAYLOAD_DECODING)
#include "base/strings/strcat.h"
#include "base/values.h"
#include "components/optimization_guide/proto/features/actions_data.pb.h"
#endif  // BUILDFLAG(ENABLE_STREAM_TRANSPORT_PAYLOAD_DECODING)

namespace actor {
namespace {

class FakeTransportSession : public stream_transport::TransportSession {
 public:
  explicit FakeTransportSession(std::string_view session_id)
      : session_id_(session_id) {}
  ~FakeTransportSession() override = default;

  std::string_view GetSessionId() const override { return session_id_; }

  base::expected<void, stream_transport::SendUpstreamMessageError>
  SendUpstreamMessage(stream_transport::PayloadType payload_type,
                      const google::protobuf::MessageLite& message) override {
    sent_payload_types_.push_back(payload_type);
    proto::BrowserToServerPayload upstream;
    EXPECT_TRUE(upstream.ParseFromString(message.SerializeAsString()));
    sent_messages_.push_back(std::move(upstream));
    return {};
  }

  void OnWakeMessage(stream_transport::PayloadType payload_type,
                     std::string_view serialized_payload) override {}

  void Close() override {}

  const std::vector<stream_transport::PayloadType>& sent_payload_types() const {
    return sent_payload_types_;
  }

  const std::vector<proto::BrowserToServerPayload>& sent_messages() const {
    return sent_messages_;
  }

 private:
  std::string session_id_;
  std::vector<stream_transport::PayloadType> sent_payload_types_;
  std::vector<proto::BrowserToServerPayload> sent_messages_;
};

// Records every batch that `ChromeActuationTransportHandlerFactory` sends to
// the profile's `BrowserActuatorLogService`.
class FakeBrowserActuatorLogService
    : public browser_actuator::BrowserActuatorLogService {
 public:
  FakeBrowserActuatorLogService() = default;
  ~FakeBrowserActuatorLogService() override = default;

  // browser_actuator::BrowserActuatorLogService:
  void RecordFlows(
      std::string_view session_id,
      std::optional<int32_t> task_id,
      browser_actuator::BrowserActuatorClient client,
      std::vector<browser_actuator::BrowserActuatorFlow> flows) override {
    recorder_sink_.Run(session_id, task_id, client, std::move(flows));
  }

  const FlowRecorder& recorder() const { return recorder_; }

 private:
  FlowRecorder recorder_;
  ActuationFlowLogger::FlowSink recorder_sink_ = recorder_.GetSink();
};

std::unique_ptr<KeyedService> BuildFakeLogService(
    content::BrowserContext* context) {
  return std::make_unique<FakeBrowserActuatorLogService>();
}

std::unique_ptr<KeyedService> BuildNullLogService(
    content::BrowserContext* context) {
  return nullptr;
}

class ChromeActuationTransportHandlerFactoryTest : public testing::Test {
 public:
  ChromeActuationTransportHandlerFactoryTest()
      : ChromeActuationTransportHandlerFactoryTest(MakeDefaultFeatures()) {}
  explicit ChromeActuationTransportHandlerFactoryTest(
      base::test::ScopedFeatureList feature_list)
      : feature_list_(std::move(feature_list)),
        testing_profile_manager_(TestingBrowserProcess::GetGlobal()) {}
  ~ChromeActuationTransportHandlerFactoryTest() override = default;

  void SetUp() override {
    ASSERT_TRUE(testing_profile_manager_.SetUp());
    // Install the fake log service before the profile creates
    // ActorKeyedService, so no factory keeps a pointer to a replaced service.
    profile_ = testing_profile_manager_.CreateTestingProfile(
        "profile",
        {TestingProfile::TestingFactory{
            browser_actuator::BrowserActuatorLogServiceFactory::GetInstance(),
            base::BindRepeating(&BuildFakeLogService)}});
    log_service_ = static_cast<FakeBrowserActuatorLogService*>(
        browser_actuator::BrowserActuatorLogServiceFactory::GetForProfile(
            profile_));
    ASSERT_TRUE(log_service_);
    actor_keyed_service_ = ActorKeyedService::Get(profile_);
    ASSERT_TRUE(actor_keyed_service_);
    factory_ = std::make_unique<ChromeActuationTransportHandlerFactory>(
        actor_keyed_service_);
  }

  void TearDown() override {
    actor_keyed_service_->Shutdown();
    factory_.reset();
    actor_keyed_service_ = nullptr;
    log_service_ = nullptr;
    profile_ = nullptr;
  }

 protected:
  static base::test::ScopedFeatureList MakeDefaultFeatures() {
    base::test::ScopedFeatureList features;
    features.InitWithFeatures({browser_actuator::kBrowserActuator,
                               browser_actuator::kBrowserActuatorFlowLogging},
                              {});
    return features;
  }

  // Must be initialized before `task_environment_` starts thread-pool threads.
  base::test::ScopedFeatureList feature_list_;
  content::BrowserTaskEnvironment task_environment_;
  TestingProfileManager testing_profile_manager_;
  raw_ptr<TestingProfile> profile_ = nullptr;
  raw_ptr<FakeBrowserActuatorLogService> log_service_ = nullptr;
  raw_ptr<ActorKeyedService> actor_keyed_service_ = nullptr;
  std::unique_ptr<ChromeActuationTransportHandlerFactory> factory_;
};

TEST_F(ChromeActuationTransportHandlerFactoryTest,
       ReportsActuationFactoryIdAndSupportedPayloadTypes) {
  EXPECT_EQ(factory_->GetFactoryId(), stream_transport::FactoryId::kActuation);
  std::vector<stream_transport::PayloadType> expected_types = {
      stream_transport::PayloadType::kActuation};
  EXPECT_EQ(factory_->GetSupportedPayloadTypes(), expected_types);
}

TEST_F(ChromeActuationTransportHandlerFactoryTest,
       OnNewSessionCreatesHandlerThatRoutesStartTaskAndStopsOnDestruction) {
  FakeTransportSession session("session_factory_1");
  std::unique_ptr<stream_transport::TransportHandler> handler =
      factory_->OnNewSession(&session);
  ASSERT_TRUE(handler);

  proto::ServerToBrowserPayload downstream;
  downstream.set_task_id("server-task-1");
  downstream.set_request_id("req_factory_start");
  downstream.mutable_start_task();

  handler->OnMessage(stream_transport::PayloadType::kActuation,
                     downstream.SerializeAsString());

  ASSERT_EQ(session.sent_messages().size(), 1u);
  EXPECT_EQ(session.sent_payload_types()[0],
            stream_transport::PayloadType::kActuation);
  const auto& upstream = session.sent_messages()[0];
  EXPECT_EQ(upstream.task_id(), "server-task-1");
  EXPECT_EQ(upstream.request_id(), "req_factory_start");
  ASSERT_TRUE(upstream.has_start_task());
  EXPECT_EQ(upstream.start_task().status(),
            proto::StartTaskResponse::STATUS_OK);

  const auto active_tasks = actor_keyed_service_->GetActiveTasks();
  ASSERT_EQ(active_tasks.size(), 1u);
  TaskId task_id = active_tasks.begin()->first;
  ActorTask* task = actor_keyed_service_->GetTask(task_id);
  ASSERT_TRUE(task);
  EXPECT_EQ(task->source_info().type, TaskSourceInfo::Client::kBrowserActuator);
  EXPECT_EQ(task->transport_session_id(), "session_factory_1");
  EXPECT_NE(&task->policy_checker(), GetNullEnterprisePolicyChecker());

  handler.reset();
  EXPECT_FALSE(actor_keyed_service_->GetTask(task_id));
}

TEST_F(ChromeActuationTransportHandlerFactoryTest,
       SessionLifecycleEmitsFlowLogsWithSessionIdAndTeardownFlush) {
  using Step = browser_actuator::BrowserActuatorFlow::Step;

  const FlowRecorder& recorder = log_service_->recorder();
  FakeTransportSession session("session_flow_e2e");
  std::unique_ptr<stream_transport::TransportHandler> handler =
      factory_->OnNewSession(&session);
  ASSERT_TRUE(handler);

  proto::ServerToBrowserPayload downstream;
  downstream.set_task_id("server-task-flow");
  downstream.set_request_id("req_flow_start");
  downstream.mutable_start_task();
  handler->OnMessage(stream_transport::PayloadType::kActuation,
                     downstream.SerializeAsString());
  EXPECT_TRUE(recorder.batches().empty());

  // Destroying the handler cancels the active task and flushes its flow.
  handler.reset();
  ASSERT_EQ(recorder.batches().size(), 1u);
  EXPECT_EQ(recorder.batches()[0].session_id, "session_flow_e2e");
  EXPECT_TRUE(recorder.batches()[0].task_id.has_value());
  EXPECT_THAT(StepTypes(recorder.flow(0)),
              testing::ElementsAre(Step::ACTUATION_TURN_FLOW_START,
                                   Step::ACTUATION_TURN_TASK_STOPPED_BY_USER));
}

TEST_F(ChromeActuationTransportHandlerFactoryTest,
       SessionWithoutLogServiceHandlesTasksWithoutRecordingFlows) {
  TestingProfile* profile = testing_profile_manager_.CreateTestingProfile(
      "profile_without_log_service",
      {TestingProfile::TestingFactory{
          browser_actuator::BrowserActuatorLogServiceFactory::GetInstance(),
          base::BindRepeating(&BuildNullLogService)}});
  ASSERT_FALSE(
      browser_actuator::BrowserActuatorLogServiceFactory::GetForProfile(
          profile));
  ActorKeyedService* actor_keyed_service = ActorKeyedService::Get(profile);
  ASSERT_TRUE(actor_keyed_service);
  ChromeActuationTransportHandlerFactory factory(actor_keyed_service);

  FakeTransportSession session("session_without_log_service");
  std::unique_ptr<stream_transport::TransportHandler> handler =
      factory.OnNewSession(&session);
  ASSERT_TRUE(handler);

  proto::ServerToBrowserPayload downstream;
  downstream.set_task_id("server-task-no-log");
  downstream.set_request_id("req_no_log_start");
  downstream.mutable_start_task();
  handler->OnMessage(stream_transport::PayloadType::kActuation,
                     downstream.SerializeAsString());

  ASSERT_EQ(session.sent_messages().size(), 1u);
  ASSERT_TRUE(session.sent_messages()[0].has_start_task());
  EXPECT_EQ(session.sent_messages()[0].start_task().status(),
            proto::StartTaskResponse::STATUS_OK);
  EXPECT_EQ(actor_keyed_service->GetActiveTasks().size(), 1u);

  // Destroying the handler stops the task without a log service to flush to.
  handler.reset();
  EXPECT_TRUE(actor_keyed_service->GetActiveTasks().empty());
  actor_keyed_service->Shutdown();
}

TEST_F(ChromeActuationTransportHandlerFactoryTest,
       DefersLogServiceCreationUntilOnNewSession) {
  int create_count = 0;
  TestingProfile* profile = testing_profile_manager_.CreateTestingProfile(
      "profile_with_lazy_log_service",
      {TestingProfile::TestingFactory{
          browser_actuator::BrowserActuatorLogServiceFactory::GetInstance(),
          base::BindLambdaForTesting(
              [&create_count](content::BrowserContext* context)
                  -> std::unique_ptr<KeyedService> {
                ++create_count;
                return std::make_unique<FakeBrowserActuatorLogService>();
              })}});
  ActorKeyedService* actor_keyed_service = ActorKeyedService::Get(profile);
  ASSERT_TRUE(actor_keyed_service);
  ChromeActuationTransportHandlerFactory factory(actor_keyed_service);
  EXPECT_EQ(create_count, 0);

  FakeTransportSession session("session_with_lazy_log_service");
  std::unique_ptr<stream_transport::TransportHandler> handler =
      factory.OnNewSession(&session);
  ASSERT_TRUE(handler);
  EXPECT_EQ(create_count, 1);

  handler.reset();
  actor_keyed_service->Shutdown();
}

TEST_F(ChromeActuationTransportHandlerFactoryTest,
       RegisteredWithTransportServiceWhenEnabled) {
  stream_transport::TransportService* transport_service =
      stream_transport::TransportServiceFactory::GetForProfile(profile_);
  ASSERT_TRUE(transport_service);
  ASSERT_TRUE(transport_service->GetChannel());
  stream_transport::TransportHandlerFactoryRegistry* registry =
      transport_service->GetChannel()->GetHandlerFactoryRegistry();
  ASSERT_TRUE(registry);

  std::vector<stream_transport::TransportHandlerFactory*> factories =
      registry->GetFactories(stream_transport::PayloadType::kActuation);
  ASSERT_EQ(factories.size(), 1u);
  EXPECT_EQ(factories[0]->GetFactoryId(),
            stream_transport::FactoryId::kActuation);

  stream_transport::TransportSession* session =
      transport_service->CreateSession(
          "enabled_session_1",
          stream_transport::InitIngressSource::kUnspecified);
  ASSERT_TRUE(session);
  proto::ServerToBrowserPayload downstream;
  downstream.set_task_id("server-task-enabled");
  downstream.set_request_id("req_enabled_start");
  downstream.mutable_start_task();
  session->OnWakeMessage(stream_transport::PayloadType::kActuation,
                         downstream.SerializeAsString());
  EXPECT_EQ(actor_keyed_service_->GetActiveTasks().size(), 1u);

  actor_keyed_service_->Shutdown();
  EXPECT_TRUE(actor_keyed_service_->GetActiveTasks().empty());
  EXPECT_TRUE(registry->GetFactories(stream_transport::PayloadType::kActuation)
                  .empty());
}

TEST_F(ChromeActuationTransportHandlerFactoryTest,
       SessionCloseCancelsActiveActorTask) {
  stream_transport::TransportService* transport_service =
      stream_transport::TransportServiceFactory::GetForProfile(profile_);
  ASSERT_TRUE(transport_service);

  constexpr char kSessionId[] = "cancel_session_1";
  stream_transport::TransportSession* session =
      transport_service->CreateSession(
          kSessionId, stream_transport::InitIngressSource::kUnspecified);
  ASSERT_TRUE(session);

  proto::ServerToBrowserPayload downstream;
  downstream.set_task_id("server-task-cancel");
  downstream.set_request_id("req_cancel_start");
  downstream.mutable_start_task();
  session->OnWakeMessage(stream_transport::PayloadType::kActuation,
                         downstream.SerializeAsString());

  const auto active_tasks = actor_keyed_service_->GetActiveTasks();
  ASSERT_EQ(active_tasks.size(), 1u);
  const TaskId task_id = active_tasks.begin()->first;

  std::optional<ActorTask::StoppedReason> observed_stopped_reason;
  ActorTask::State observed_final_state = ActorTask::State::kCreated;
  base::CallbackListSubscription subscription =
      actor_keyed_service_->AddTaskStateChangedCallback(base::BindRepeating(
          [](TaskId expected_task_id,
             std::optional<ActorTask::StoppedReason>* out_reason,
             ActorTask::State* out_state, ActorTask& task) {
            if (task.id() != expected_task_id) {
              return;
            }
            *out_reason = task.stopped_reason();
            *out_state = task.GetState();
          },
          task_id, &observed_stopped_reason, &observed_final_state));

  session->Close();

  EXPECT_EQ(transport_service->GetSession(kSessionId), nullptr);
  EXPECT_EQ(actor_keyed_service_->GetTask(task_id), nullptr);
  EXPECT_EQ(observed_stopped_reason, ActorTask::StoppedReason::kStoppedByUser);
  EXPECT_EQ(observed_final_state, ActorTask::State::kCancelled);
}

#if BUILDFLAG(ENABLE_STREAM_TRANSPORT_PAYLOAD_DECODING)
TEST_F(ChromeActuationTransportHandlerFactoryTest,
       DecodesDownstreamPayloadForDiagnosticsWithOmittedTypeUrl) {
  proto::ServerToBrowserPayload downstream;
  downstream.set_request_id("req_1");
  downstream.mutable_start_task()->set_task_title("Checkout");

  std::optional<base::DictValue> decoded_down =
      factory_->DecodePayloadForDiagnostics(
          stream_transport::PayloadType::kActuation,
          stream_transport::MessageDirection::kDownstream,
          /*type_url=*/"", downstream.SerializeAsString());
  ASSERT_TRUE(decoded_down.has_value());
  EXPECT_EQ(decoded_down->FindStr("request_id"), "req_1");
  EXPECT_EQ(decoded_down->FindStrByDottedPath("start_task.task_title"),
            "Checkout");
}

TEST_F(ChromeActuationTransportHandlerFactoryTest,
       DecodesDownstreamPerformActionsForDiagnosticsAndRedactsCardToken) {
  proto::ServerToBrowserPayload perform_actions;
  perform_actions.set_request_id("req_2");
  optimization_guide::proto::Action* nav_action =
      perform_actions.mutable_perform_actions()->add_actions();
  nav_action->mutable_navigate()->set_url("https://example.com/");
  optimization_guide::proto::Action* fill_action =
      perform_actions.mutable_perform_actions()->add_actions();
  fill_action->mutable_attempt_form_filling()->set_credit_card_opaque_token(
      "secret_card_token");
  optimization_guide::proto::Action* address_fill_action =
      perform_actions.mutable_perform_actions()->add_actions();
  address_fill_action->mutable_attempt_form_filling()->set_tab_id(7);
  const std::string downstream_type_url = base::StrCat(
      {stream_transport::kTypeUrlPrefix, perform_actions.GetTypeName()});

  std::optional<base::DictValue> decoded_actions =
      factory_->DecodePayloadForDiagnostics(
          stream_transport::PayloadType::kActuation,
          stream_transport::MessageDirection::kDownstream, downstream_type_url,
          perform_actions.SerializeAsString());
  ASSERT_TRUE(decoded_actions.has_value());
  const base::ListValue* actions_list =
      decoded_actions->FindListByDottedPath("perform_actions.actions");
  ASSERT_NE(actions_list, nullptr);
  ASSERT_EQ(actions_list->size(), 3u);
  const base::DictValue* action0 = (*actions_list)[0].GetIfDict();
  ASSERT_NE(action0, nullptr);
  EXPECT_EQ(action0->FindStrByDottedPath("navigate.url"),
            "https://example.com/");
  const base::DictValue* action1 = (*actions_list)[1].GetIfDict();
  ASSERT_NE(action1, nullptr);
  EXPECT_EQ(action1->FindStrByDottedPath(
                "attempt_form_filling.credit_card_opaque_token"),
            "<redacted>");
  const base::DictValue* action2 = (*actions_list)[2].GetIfDict();
  ASSERT_NE(action2, nullptr);
  EXPECT_EQ(action2->FindIntByDottedPath("attempt_form_filling.tab_id"), 7);
  EXPECT_EQ(action2->FindStrByDottedPath(
                "attempt_form_filling.credit_card_opaque_token"),
            std::nullopt);
}

TEST_F(ChromeActuationTransportHandlerFactoryTest,
       DecodesUpstreamPayloadForDiagnosticsWithExplicitTypeUrl) {
  proto::BrowserToServerPayload upstream;
  upstream.set_task_id("42");
  upstream.set_request_id("req_1");
  upstream.mutable_start_task()->set_status(
      proto::StartTaskResponse::STATUS_OK);
  const std::string upstream_type_url =
      base::StrCat({stream_transport::kTypeUrlPrefix, upstream.GetTypeName()});

  std::optional<base::DictValue> decoded_up =
      factory_->DecodePayloadForDiagnostics(
          stream_transport::PayloadType::kActuation,
          stream_transport::MessageDirection::kUpstream, upstream_type_url,
          upstream.SerializeAsString());
  ASSERT_TRUE(decoded_up.has_value());
  EXPECT_EQ(decoded_up->FindStr("task_id"), "42");
  EXPECT_EQ(decoded_up->FindStrByDottedPath("start_task.status"), "STATUS_OK");
}

TEST_F(ChromeActuationTransportHandlerFactoryTest,
       DecodesEmptyPayloadForDiagnosticsToEmptyDict) {
  const std::string downstream_type_url =
      base::StrCat({stream_transport::kTypeUrlPrefix,
                    proto::ServerToBrowserPayload().GetTypeName()});

  std::optional<base::DictValue> decoded_empty =
      factory_->DecodePayloadForDiagnostics(
          stream_transport::PayloadType::kActuation,
          stream_transport::MessageDirection::kDownstream, downstream_type_url,
          /*serialized_payload=*/"");
  ASSERT_TRUE(decoded_empty.has_value());
  EXPECT_TRUE(decoded_empty->empty());
}

TEST_F(ChromeActuationTransportHandlerFactoryTest,
       DoesNotDecodeInvalidPayloadsForDiagnostics) {
  proto::ServerToBrowserPayload downstream;
  downstream.set_request_id("req_1");
  downstream.mutable_start_task()->set_task_title("Checkout");
  const std::string downstream_bytes = downstream.SerializeAsString();
  const std::string downstream_type_url = base::StrCat(
      {stream_transport::kTypeUrlPrefix, downstream.GetTypeName()});

  proto::BrowserToServerPayload upstream;
  upstream.set_task_id("42");
  upstream.set_request_id("req_1");
  upstream.mutable_start_task()->set_status(
      proto::StartTaskResponse::STATUS_OK);
  const std::string upstream_bytes = upstream.SerializeAsString();
  const std::string upstream_type_url =
      base::StrCat({stream_transport::kTypeUrlPrefix, upstream.GetTypeName()});

  // Wrong payload type.
  EXPECT_FALSE(factory_
                   ->DecodePayloadForDiagnostics(
                       stream_transport::PayloadType::kControl,
                       stream_transport::MessageDirection::kDownstream,
                       /*type_url=*/"", downstream_bytes)
                   .has_value());
  // Missing `type_url` prefix.
  EXPECT_FALSE(factory_
                   ->DecodePayloadForDiagnostics(
                       stream_transport::PayloadType::kActuation,
                       stream_transport::MessageDirection::kDownstream,
                       downstream.GetTypeName(), downstream_bytes)
                   .has_value());
  // Mismatched `type_url`.
  EXPECT_FALSE(factory_
                   ->DecodePayloadForDiagnostics(
                       stream_transport::PayloadType::kActuation,
                       stream_transport::MessageDirection::kDownstream,
                       "type.googleapis.com/other.Proto", downstream_bytes)
                   .has_value());
  // Swapped-direction `type_url`s.
  EXPECT_FALSE(factory_
                   ->DecodePayloadForDiagnostics(
                       stream_transport::PayloadType::kActuation,
                       stream_transport::MessageDirection::kDownstream,
                       upstream_type_url, downstream_bytes)
                   .has_value());
  EXPECT_FALSE(factory_
                   ->DecodePayloadForDiagnostics(
                       stream_transport::PayloadType::kActuation,
                       stream_transport::MessageDirection::kUpstream,
                       downstream_type_url, upstream_bytes)
                   .has_value());
  // Malformed wire bytes.
  EXPECT_FALSE(factory_
                   ->DecodePayloadForDiagnostics(
                       stream_transport::PayloadType::kActuation,
                       stream_transport::MessageDirection::kUpstream,
                       upstream_type_url, std::string(11, '\xff'))
                   .has_value());
}
#else
TEST_F(ChromeActuationTransportHandlerFactoryTest,
       DoesNotDecodePayloadForDiagnosticsWhenDisabled) {
  proto::ServerToBrowserPayload downstream;
  downstream.set_request_id("req_1");
  EXPECT_FALSE(factory_
                   ->DecodePayloadForDiagnostics(
                       stream_transport::PayloadType::kActuation,
                       stream_transport::MessageDirection::kDownstream,
                       /*type_url=*/"", downstream.SerializeAsString())
                   .has_value());
}
#endif  // BUILDFLAG(ENABLE_STREAM_TRANSPORT_PAYLOAD_DECODING)

TEST_F(ChromeActuationTransportHandlerFactoryTest,
       OnNewSessionSkipsTabContextLookupWhenEncryptedTabContextDisabled) {
  int factory_calls = 0;
  TabContextSyncServiceFactory::GetInstance()->SetTestingFactory(
      profile_,
      base::BindRepeating(
          [](int* calls,
             content::BrowserContext*) -> std::unique_ptr<KeyedService> {
            ++(*calls);
            return std::make_unique<
                sync_tab_context::FakeTabContextSyncService>();
          },
          &factory_calls));

  FakeTransportSession session("session_tab_context_disabled");
  std::unique_ptr<stream_transport::TransportHandler> handler =
      factory_->OnNewSession(&session);
  ASSERT_TRUE(handler);
  EXPECT_EQ(factory_calls, 0);
}

class ChromeActuationTransportHandlerFactoryKillswitchDisabledTest
    : public ChromeActuationTransportHandlerFactoryTest {
 public:
  ChromeActuationTransportHandlerFactoryKillswitchDisabledTest()
      : ChromeActuationTransportHandlerFactoryTest(MakeFeatures()) {}

 private:
  static base::test::ScopedFeatureList MakeFeatures() {
    base::test::ScopedFeatureList features;
    features.InitWithFeatures(
        /*enabled_features=*/{browser_actuator::kBrowserActuator,
                              syncer::kSyncEncryptedTabContext},
        /*disabled_features=*/{kActorTransportCredentialSelectionYield,
                               kActorYieldScreenshotUpload});
    return features;
  }
};

TEST_F(ChromeActuationTransportHandlerFactoryKillswitchDisabledTest,
       OnNewSessionSkipsTabContextLookupWhenKillswitchDisabled) {
  int factory_calls = 0;
  TabContextSyncServiceFactory::GetInstance()->SetTestingFactory(
      profile_,
      base::BindRepeating(
          [](int* calls,
             content::BrowserContext*) -> std::unique_ptr<KeyedService> {
            ++(*calls);
            return std::make_unique<
                sync_tab_context::FakeTabContextSyncService>();
          },
          &factory_calls));

  FakeTransportSession session("session_killswitch_off");
  std::unique_ptr<stream_transport::TransportHandler> handler =
      factory_->OnNewSession(&session);
  ASSERT_TRUE(handler);
  EXPECT_EQ(factory_calls, 0);
}

class ChromeActuationTransportHandlerFactoryTabContextEnabledTest
    : public ChromeActuationTransportHandlerFactoryTest {
 public:
  ChromeActuationTransportHandlerFactoryTabContextEnabledTest()
      : ChromeActuationTransportHandlerFactoryTest(MakeFeatures()) {}

 private:
  static base::test::ScopedFeatureList MakeFeatures() {
    base::test::ScopedFeatureList features;
    features.InitWithFeatures(
        /*enabled_features=*/{browser_actuator::kBrowserActuator,
                              syncer::kSyncEncryptedTabContext},
        /*disabled_features=*/{});
    return features;
  }
};

TEST_F(ChromeActuationTransportHandlerFactoryTabContextEnabledTest,
       OnNewSessionLooksUpTabContextServiceWhenEnabled) {
  int factory_calls = 0;
  TabContextSyncServiceFactory::GetInstance()->SetTestingFactory(
      profile_,
      base::BindRepeating(
          [](int* calls,
             content::BrowserContext*) -> std::unique_ptr<KeyedService> {
            ++(*calls);
            return std::make_unique<
                sync_tab_context::FakeTabContextSyncService>();
          },
          &factory_calls));

  FakeTransportSession session("session_tab_context_enabled");
  std::unique_ptr<stream_transport::TransportHandler> handler =
      factory_->OnNewSession(&session);
  ASSERT_TRUE(handler);
  EXPECT_EQ(factory_calls, 1);
}

class ChromeActuationTransportHandlerFactoryYieldScreenshotOnlyEnabledTest
    : public ChromeActuationTransportHandlerFactoryTest {
 public:
  ChromeActuationTransportHandlerFactoryYieldScreenshotOnlyEnabledTest()
      : ChromeActuationTransportHandlerFactoryTest(MakeFeatures()) {}

 private:
  static base::test::ScopedFeatureList MakeFeatures() {
    base::test::ScopedFeatureList features;
    features.InitWithFeatures(
        /*enabled_features=*/{browser_actuator::kBrowserActuator,
                              kActorYieldScreenshotUpload,
                              syncer::kSyncEncryptedTabContext},
        /*disabled_features=*/{kActorTransportCredentialSelectionYield});
    return features;
  }
};

TEST_F(ChromeActuationTransportHandlerFactoryYieldScreenshotOnlyEnabledTest,
       OnNewSessionLooksUpTabContextServiceWhenOnlyYieldScreenshotEnabled) {
  int factory_calls = 0;
  TabContextSyncServiceFactory::GetInstance()->SetTestingFactory(
      profile_,
      base::BindRepeating(
          [](int* calls,
             content::BrowserContext*) -> std::unique_ptr<KeyedService> {
            ++(*calls);
            return std::make_unique<
                sync_tab_context::FakeTabContextSyncService>();
          },
          &factory_calls));

  FakeTransportSession session("session_yield_screenshot_only_enabled");
  std::unique_ptr<stream_transport::TransportHandler> handler =
      factory_->OnNewSession(&session);
  ASSERT_TRUE(handler);
  EXPECT_EQ(factory_calls, 1);
}

class ChromeActuationTransportHandlerFactoryYieldScreenshotSyncDisabledTest
    : public ChromeActuationTransportHandlerFactoryTest {
 public:
  ChromeActuationTransportHandlerFactoryYieldScreenshotSyncDisabledTest()
      : ChromeActuationTransportHandlerFactoryTest(MakeFeatures()) {}

 private:
  static base::test::ScopedFeatureList MakeFeatures() {
    base::test::ScopedFeatureList features;
    features.InitWithFeatures(
        /*enabled_features=*/{browser_actuator::kBrowserActuator,
                              kActorYieldScreenshotUpload},
        /*disabled_features=*/{kActorTransportCredentialSelectionYield,
                               syncer::kSyncEncryptedTabContext});
    return features;
  }
};

TEST_F(ChromeActuationTransportHandlerFactoryYieldScreenshotSyncDisabledTest,
       OnNewSessionSkipsTabContextLookupWhenSyncDisabled) {
  int factory_calls = 0;
  TabContextSyncServiceFactory::GetInstance()->SetTestingFactory(
      profile_,
      base::BindRepeating(
          [](int* calls,
             content::BrowserContext*) -> std::unique_ptr<KeyedService> {
            ++(*calls);
            return std::make_unique<
                sync_tab_context::FakeTabContextSyncService>();
          },
          &factory_calls));

  FakeTransportSession session("session_yield_screenshot_sync_disabled");
  std::unique_ptr<stream_transport::TransportHandler> handler =
      factory_->OnNewSession(&session);
  ASSERT_TRUE(handler);
  EXPECT_EQ(factory_calls, 0);
}

}  // namespace
}  // namespace actor
