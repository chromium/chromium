// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/browser_actuator/internals/browser_actuator_internals_ui_mojo_impl.h"

#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/json/json_reader.h"
#include "base/location.h"
#include "base/memory/raw_ptr.h"
#include "base/run_loop.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/task/sequenced_task_runner.h"
#include "base/test/bind.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "base/types/expected.h"
#include "base/values.h"
#include "chrome/browser/browser_actuator/internals/browser_actuator_internals.mojom.h"
#include "chrome/browser/browser_actuator/internals/browser_actuator_internals_ui.h"
#include "chrome/browser/browser_actuator/internals/task_ingress_internals_controller.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/stream_transport/transport_service_factory.h"
#include "chrome/test/base/testing_profile.h"
#include "components/browser_actuator/public/browser_actuator_task_client.h"
#include "components/browser_actuator/public/features.h"
#include "components/browser_actuator/public/proto/auto_password_change.pb.h"
#include "components/browser_actuator/test_support/fake_browser_actuator_task_client.h"
#include "components/stream_transport/internal/client_session_start_recorder.h"
#include "components/stream_transport/internal/proto/transport_messages.pb.h"
#include "components/stream_transport/internal/session_stream_recorder.h"
#include "components/stream_transport/internal/transport_message_observer.h"
#include "components/stream_transport/public/common.h"
#include "components/stream_transport/public/transport_service.h"
#include "components/stream_transport/public/transport_session.h"
#include "content/public/test/browser_task_environment.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "services/network/public/cpp/weak_wrapper_shared_url_loader_factory.h"
#include "services/network/test/test_url_loader_factory.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

namespace browser_actuator {
namespace {

using browser_actuator_internals::mojom::AutoPasswordChangeParams;
using browser_actuator_internals::mojom::StartTaskIngressRequest;
using browser_actuator_internals::mojom::StartTaskIngressRequestPtr;
using browser_actuator_internals::mojom::TaskIngressExecutionMode;
using browser_actuator_internals::mojom::TaskIngressParams;
using browser_actuator_internals::mojom::TaskIngressStatusSnapshotPtr;

class MockBrowserActuatorInternalsPage
    : public browser_actuator_internals::mojom::BrowserActuatorInternalsPage {
 public:
  MockBrowserActuatorInternalsPage() = default;
  ~MockBrowserActuatorInternalsPage() override = default;

  mojo::PendingRemote<
      browser_actuator_internals::mojom::BrowserActuatorInternalsPage>
  BindAndPassRemote() {
    return receiver_.BindNewPipeAndPassRemote();
  }

  // browser_actuator_internals::mojom::BrowserActuatorInternalsPage:
  void OnTaskIngressStatusChanged(
      TaskIngressStatusSnapshotPtr status) override {
    status_updates_.push_back(std::move(status));
    if (quit_closure_ && status_updates_.size() >= target_count_) {
      std::move(quit_closure_).Run();
    }
  }

  [[nodiscard]] bool WaitForStatusUpdateCount(size_t count) {
    if (status_updates_.size() >= count) {
      return true;
    }
    target_count_ = count;
    base::RunLoop run_loop;
    quit_closure_ = run_loop.QuitClosure();
    run_loop.Run();
    return status_updates_.size() >= count;
  }

  void Flush() { receiver_.FlushForTesting(); }

  const std::vector<TaskIngressStatusSnapshotPtr>& status_updates() const {
    return status_updates_;
  }

 private:
  mojo::Receiver<
      browser_actuator_internals::mojom::BrowserActuatorInternalsPage>
      receiver_{this};
  std::vector<TaskIngressStatusSnapshotPtr> status_updates_;
  size_t target_count_ = 0;
  base::OnceClosure quit_closure_;
};

StartTaskIngressRequestPtr MakeValidStartRequest(
    TaskIngressExecutionMode mode = TaskIngressExecutionMode::kUnspecified) {
  auto apc = AutoPasswordChangeParams::New();
  apc->change_password_url = GURL("https://example.com/change-password");
  apc->domain = "example.com";

  auto request = StartTaskIngressRequest::New();
  request->params = TaskIngressParams::NewAutoPasswordChange(std::move(apc));
  request->execution_mode = mode;
  return request;
}

// Wraps `FakeBrowserActuatorTaskClient` to notify tests upon destruction.
class TrackedFakeTaskClient : public FakeBrowserActuatorTaskClient {
 public:
  TrackedFakeTaskClient(bool* destroyed_flag,
                        FakeBrowserActuatorTaskClient** active_out)
      : destroyed_flag_(destroyed_flag), active_out_(active_out) {
    if (active_out_) {
      *active_out_ = this;
    }
  }
  ~TrackedFakeTaskClient() override {
    if (destroyed_flag_) {
      *destroyed_flag_ = true;
    }
    if (active_out_ && *active_out_ == this) {
      *active_out_ = nullptr;
    }
  }

 private:
  raw_ptr<bool> destroyed_flag_;
  raw_ptr<FakeBrowserActuatorTaskClient*> active_out_;
};

}  // namespace

class BrowserActuatorInternalsUIMojoImplTest : public testing::Test {
 public:
  BrowserActuatorInternalsUIMojoImplTest() {
    feature_list_.InitWithFeatures(
        /*enabled_features=*/{kBrowserActuator, kBrowserActuatorInternals},
        /*disabled_features=*/{});
    TestingProfile::Builder builder;
    builder.SetSharedURLLoaderFactory(
        test_url_loader_factory_.GetSafeWeakWrapper());
    profile_ = builder.Build();
    mojo_impl_ = std::make_unique<BrowserActuatorInternalsUIMojoImpl>(
        ui_remote_.BindNewPipeAndPassReceiver(), page_mock_.BindAndPassRemote(),
        profile_.get(), /*web_contents=*/nullptr);
  }
  ~BrowserActuatorInternalsUIMojoImplTest() override = default;

  void TearDown() override {
    mojo_impl_.reset();
    profile_.reset();
  }

  void RecordStartSessionCommand(std::string_view session_id) {
    stream_transport::TransportService* transport_service =
        stream_transport::TransportServiceFactory::GetForProfile(
            profile_.get());
    ASSERT_NE(transport_service, nullptr);

    stream_transport::TransportSession* session =
        transport_service->CreateSession(
            session_id, stream_transport::InitIngressSource::kUnspecified);
    ASSERT_NE(session, nullptr);

    ControlCommand command;
    command.mutable_start_session();
    session->OnWakeMessage(stream_transport::PayloadType::kControl,
                           command.SerializeAsString());
  }

 protected:
  content::BrowserTaskEnvironment task_environment_;
  base::test::ScopedFeatureList feature_list_;
  network::TestURLLoaderFactory test_url_loader_factory_;
  std::unique_ptr<TestingProfile> profile_;
  MockBrowserActuatorInternalsPage page_mock_;
  mojo::Remote<browser_actuator_internals::mojom::BrowserActuatorInternalsUI>
      ui_remote_;
  std::unique_ptr<BrowserActuatorInternalsUIMojoImpl> mojo_impl_;
};

TEST_F(BrowserActuatorInternalsUIMojoImplTest, BindsMojoEndpoints) {
  EXPECT_TRUE(ui_remote_.is_bound());
  ui_remote_.FlushForTesting();
  EXPECT_TRUE(ui_remote_.is_connected());
}

TEST_F(BrowserActuatorInternalsUIMojoImplTest,
       ActorTaskUiCallsWithoutWebContentsDoNothing) {
  ui_remote_->ShowActorTaskUi();
  ui_remote_->HideActorTaskUi();
  ui_remote_.FlushForTesting();
  EXPECT_TRUE(ui_remote_.is_connected());
}

TEST_F(BrowserActuatorInternalsUIMojoImplTest,
       GetSessionHistoryReturnsEmptyWithNoSessions) {
  base::test::TestFuture<std::vector<stream_transport::SessionSnapshot>> future;
  ui_remote_->GetSessionHistory(
      future.GetCallback<
          const std::vector<stream_transport::SessionSnapshot>&>());
  EXPECT_TRUE(future.Get().empty());
}

TEST_F(BrowserActuatorInternalsUIMojoImplTest,
       GetSessionHistoryReturnsEmptyWhenInternalsDisabled) {
  base::test::ScopedFeatureList disabled_internals;
  disabled_internals.InitWithFeatures(
      /*enabled_features=*/{kBrowserActuator},
      /*disabled_features=*/{kBrowserActuatorInternals});
  std::unique_ptr<TestingProfile> profile = TestingProfile::Builder().Build();

  mojo::Remote<browser_actuator_internals::mojom::BrowserActuatorInternalsUI>
      remote;
  MockBrowserActuatorInternalsPage page;
  auto impl = std::make_unique<BrowserActuatorInternalsUIMojoImpl>(
      remote.BindNewPipeAndPassReceiver(), page.BindAndPassRemote(),
      profile.get(), /*web_contents=*/nullptr);

  base::test::TestFuture<std::vector<stream_transport::SessionSnapshot>> future;
  remote->GetSessionHistory(
      future.GetCallback<
          const std::vector<stream_transport::SessionSnapshot>&>());
  EXPECT_TRUE(future.Get().empty());
}

TEST_F(BrowserActuatorInternalsUIMojoImplTest,
       GetSessionHistoryReturnsRecordedSession) {
  RecordStartSessionCommand("test_session_1");

  base::test::TestFuture<std::vector<stream_transport::SessionSnapshot>> future;
  ui_remote_->GetSessionHistory(
      future.GetCallback<
          const std::vector<stream_transport::SessionSnapshot>&>());
  const std::vector<stream_transport::SessionSnapshot>& sessions = future.Get();

  ASSERT_EQ(sessions.size(), 1u);
  EXPECT_EQ(sessions[0].session_id, "test_session_1");
  EXPECT_FALSE(sessions[0].start_wall_time.is_null());
  EXPECT_FALSE(sessions[0].end_wall_time.has_value());
  EXPECT_EQ(sessions[0].total_downstream_messages, 1u);
  EXPECT_EQ(sessions[0].total_upstream_messages, 1u);
  EXPECT_EQ(sessions[0].total_events, 2u);
  ASSERT_EQ(sessions[0].events.size(), 2u);
  // The downstream `StartSession` is recorded before the `StartSessionAck` that
  // `ControlTransportHandler` sends synchronously while handling it.
  EXPECT_FALSE(sessions[0].events[0].timestamp.is_null());
  EXPECT_TRUE(sessions[0].events[0].is_downstream);
  ASSERT_EQ(sessions[0].events[0].payload_types.size(), 1u);
  EXPECT_EQ(sessions[0].events[0].payload_types[0], "Control");
  EXPECT_FALSE(sessions[0].events[0].message_truncated);
  EXPECT_FALSE(sessions[0].events[0].message.empty());
  EXPECT_EQ(sessions[0].events[0].http_response_code, 0);
  EXPECT_EQ(sessions[0].events[0].downstream_status,
            stream_transport::DownstreamDeliveryStatus::kSuccess);

  EXPECT_FALSE(sessions[0].events[1].timestamp.is_null());
  EXPECT_FALSE(sessions[0].events[1].is_downstream);
  ASSERT_EQ(sessions[0].events[1].payload_types.size(), 1u);
  EXPECT_EQ(sessions[0].events[1].payload_types[0], "Control");
  EXPECT_FALSE(sessions[0].events[1].message_truncated);
  EXPECT_FALSE(sessions[0].events[1].message.empty());
  // TestingProfile has no primary account, so UpstreamMessageClient fails
  // synchronously on OAuth token retrieval with http_response_code = -1.
  EXPECT_EQ(sessions[0].events[1].http_response_code, -1);
  EXPECT_EQ(sessions[0].events[1].downstream_status,
            stream_transport::DownstreamDeliveryStatus::kUnknown);
}

TEST_F(BrowserActuatorInternalsUIMojoImplTest,
       GetClientSessionStartsReturnsEmptyWithNoStarts) {
  base::test::TestFuture<
      std::vector<stream_transport::ClientSessionStartSnapshot>>
      future;
  ui_remote_->GetClientSessionStarts(
      future.GetCallback<
          const std::vector<stream_transport::ClientSessionStartSnapshot>&>());
  EXPECT_TRUE(future.Get().empty());
}

TEST_F(BrowserActuatorInternalsUIMojoImplTest,
       GetClientSessionStartsReturnsEmptyWhenProfileIsNull) {
  mojo::Remote<browser_actuator_internals::mojom::BrowserActuatorInternalsUI>
      remote;
  MockBrowserActuatorInternalsPage page;
  auto impl = std::make_unique<BrowserActuatorInternalsUIMojoImpl>(
      remote.BindNewPipeAndPassReceiver(), page.BindAndPassRemote(),
      /*profile=*/nullptr, /*web_contents=*/nullptr);

  base::test::TestFuture<
      std::vector<stream_transport::ClientSessionStartSnapshot>>
      future;
  remote->GetClientSessionStarts(
      future.GetCallback<
          const std::vector<stream_transport::ClientSessionStartSnapshot>&>());
  EXPECT_TRUE(future.Get().empty());
}

TEST_F(BrowserActuatorInternalsUIMojoImplTest,
       GetClientSessionStartsReturnsEmptyWhenInternalsDisabled) {
  base::test::ScopedFeatureList disabled_internals;
  disabled_internals.InitWithFeatures(
      /*enabled_features=*/{kBrowserActuator},
      /*disabled_features=*/{kBrowserActuatorInternals});
  std::unique_ptr<TestingProfile> profile = TestingProfile::Builder().Build();

  mojo::Remote<browser_actuator_internals::mojom::BrowserActuatorInternalsUI>
      remote;
  MockBrowserActuatorInternalsPage page;
  auto impl = std::make_unique<BrowserActuatorInternalsUIMojoImpl>(
      remote.BindNewPipeAndPassReceiver(), page.BindAndPassRemote(),
      profile.get(), /*web_contents=*/nullptr);

  base::test::TestFuture<
      std::vector<stream_transport::ClientSessionStartSnapshot>>
      future;
  remote->GetClientSessionStarts(
      future.GetCallback<
          const std::vector<stream_transport::ClientSessionStartSnapshot>&>());
  EXPECT_TRUE(future.Get().empty());
}

TEST_F(BrowserActuatorInternalsUIMojoImplTest,
       GetClientSessionStartsReturnsRecordedStartsAndTruncatesMessages) {
  stream_transport::TransportService* transport_service =
      stream_transport::TransportServiceFactory::GetForProfile(profile_.get());
  ASSERT_NE(transport_service, nullptr);
  stream_transport::ClientSessionStartRecorder* recorder =
      transport_service->GetClientSessionStartRecorder();
  ASSERT_NE(recorder, nullptr);

  auto make_upstream = [](std::string_view session_id, int64_t seq,
                          std::string_view payload) {
    ActuatorUpstreamMessage msg;
    msg.set_session_id(std::string(session_id));
    msg.set_client_sequence_number(seq);
    if (!payload.empty()) {
      auto* tp = msg.add_typed_payloads();
      tp->set_payload_type(ACTUATOR_UPSTREAM_PAYLOAD_TYPE_ACTUATION);
      tp->mutable_proto_payload()->set_value(std::string(payload));
    }
    return msg;
  };

  // 1. Graduated start (oldest).
  ActuatorUpstreamMessage grad_msg = make_upstream("grad_s1", 1, "small");
  recorder->OnUpstreamMessage("grad_s1", grad_msg, /*http_response_code=*/0);
  recorder->OnUpstreamMessage("grad_s1", grad_msg, /*http_response_code=*/200);
  recorder->OnClientSessionStartGraduated("grad_s1");

  // 2. Aborted start with oversized payload (should truncate at 8 KB).
  ActuatorUpstreamMessage abort_msg =
      make_upstream("abort_s2", 1, std::string(10 * 1024, 'a'));
  recorder->OnUpstreamMessage("abort_s2", abort_msg, /*http_response_code=*/0);
  recorder->OnUpstreamMessage("abort_s2", abort_msg,
                              /*http_response_code=*/503);
  recorder->OnClientSessionStartAborted("abort_s2");

  // 3. Pending start (newest).
  ActuatorUpstreamMessage pend_msg = make_upstream("pend_s3", 1, "inflight");
  recorder->OnUpstreamMessage("pend_s3", pend_msg, /*http_response_code=*/0);

  base::test::TestFuture<
      std::vector<stream_transport::ClientSessionStartSnapshot>>
      future;
  ui_remote_->GetClientSessionStarts(
      future.GetCallback<
          const std::vector<stream_transport::ClientSessionStartSnapshot>&>());
  const std::vector<stream_transport::ClientSessionStartSnapshot>& starts =
      future.Get();

  ASSERT_EQ(starts.size(), 3u);
  EXPECT_EQ(starts[0].session_id, "pend_s3");
  EXPECT_EQ(starts[0].status,
            stream_transport::ClientSessionStartStatus::kPending);
  EXPECT_EQ(starts[0].http_response_code, 0);
  EXPECT_FALSE(starts[0].completed_wall_time.has_value());

  EXPECT_EQ(starts[1].session_id, "abort_s2");
  EXPECT_EQ(starts[1].status,
            stream_transport::ClientSessionStartStatus::kAborted);
  EXPECT_EQ(starts[1].http_response_code, 503);
  EXPECT_TRUE(starts[1].completed_wall_time.has_value());
  ASSERT_EQ(starts[1].events.size(), 1u);
  EXPECT_TRUE(starts[1].events[0].message_truncated);
  EXPECT_LE(starts[1].events[0].message.size(), 8u * 1024u);

  EXPECT_EQ(starts[2].session_id, "grad_s1");
  EXPECT_EQ(starts[2].status,
            stream_transport::ClientSessionStartStatus::kGraduated);
  EXPECT_EQ(starts[2].http_response_code, 200);
  EXPECT_TRUE(starts[2].completed_wall_time.has_value());
}

TEST_F(BrowserActuatorInternalsUIMojoImplTest,
       GetSessionHistoryReturnsEmptyWhenProfileIsNull) {
  mojo::Remote<browser_actuator_internals::mojom::BrowserActuatorInternalsUI>
      remote;
  MockBrowserActuatorInternalsPage page;
  auto impl = std::make_unique<BrowserActuatorInternalsUIMojoImpl>(
      remote.BindNewPipeAndPassReceiver(), page.BindAndPassRemote(),
      /*profile=*/nullptr, /*web_contents=*/nullptr);

  base::test::TestFuture<std::vector<stream_transport::SessionSnapshot>> future;
  remote->GetSessionHistory(
      future.GetCallback<
          const std::vector<stream_transport::SessionSnapshot>&>());
  EXPECT_TRUE(future.Get().empty());
}

TEST_F(BrowserActuatorInternalsUIMojoImplTest,
       ExportSessionHistoryReturnsRecordedSessionsJson) {
  RecordStartSessionCommand("test_session_1");
  RecordStartSessionCommand("test_session_2");

  base::test::TestFuture<std::string> future;
  ui_remote_->ExportSessionHistory({"test_session_1"},
                                   future.GetCallback<const std::string&>());
  const std::string& json = future.Get();
  EXPECT_FALSE(json.empty());

  std::optional<base::DictValue> parsed =
      base::JSONReader::ReadDict(json, base::JSON_PARSE_RFC);
  ASSERT_TRUE(parsed.has_value());
  const base::ListValue* sessions = parsed->FindList("sessions");
  ASSERT_NE(sessions, nullptr);
  ASSERT_EQ(sessions->size(), 1u);
  const base::DictValue* session_dict = (*sessions)[0].GetIfDict();
  ASSERT_NE(session_dict, nullptr);
  const std::string* session_id = session_dict->FindString("session_id");
  ASSERT_NE(session_id, nullptr);
  EXPECT_EQ(*session_id, "test_session_1");
  const base::ListValue* events = session_dict->FindList("events");
  ASSERT_NE(events, nullptr);
  EXPECT_EQ(events->size(), 2u);
}

TEST_F(BrowserActuatorInternalsUIMojoImplTest,
       ExportSessionHistoryReturnsEmptyWhenInternalsDisabled) {
  base::test::ScopedFeatureList disabled_internals;
  disabled_internals.InitWithFeatures(
      /*enabled_features=*/{kBrowserActuator},
      /*disabled_features=*/{kBrowserActuatorInternals});
  std::unique_ptr<TestingProfile> profile = TestingProfile::Builder().Build();

  mojo::Remote<browser_actuator_internals::mojom::BrowserActuatorInternalsUI>
      remote;
  MockBrowserActuatorInternalsPage page;
  auto impl = std::make_unique<BrowserActuatorInternalsUIMojoImpl>(
      remote.BindNewPipeAndPassReceiver(), page.BindAndPassRemote(),
      profile.get(), /*web_contents=*/nullptr);

  base::test::TestFuture<std::string> future;
  remote->ExportSessionHistory({"test_session_1"},
                               future.GetCallback<const std::string&>());
  EXPECT_TRUE(future.Get().empty());
}

TEST_F(BrowserActuatorInternalsUIMojoImplTest,
       ExportSessionHistoryReturnsEmptyWhenProfileIsNull) {
  mojo::Remote<browser_actuator_internals::mojom::BrowserActuatorInternalsUI>
      remote;
  MockBrowserActuatorInternalsPage page;
  auto impl = std::make_unique<BrowserActuatorInternalsUIMojoImpl>(
      remote.BindNewPipeAndPassReceiver(), page.BindAndPassRemote(),
      /*profile=*/nullptr, /*web_contents=*/nullptr);

  base::test::TestFuture<std::string> future;
  remote->ExportSessionHistory({"test_session_1"},
                               future.GetCallback<const std::string&>());
  EXPECT_TRUE(future.Get().empty());
}

TEST(BrowserActuatorInternalsUIConfigTest, IsWebUIEnabled) {
  base::test::ScopedFeatureList feature_list;
  content::BrowserTaskEnvironment task_environment;
  std::unique_ptr<TestingProfile> profile = TestingProfile::Builder().Build();
  Profile* otr_profile =
      profile->GetPrimaryOTRProfile(/*create_if_needed=*/true);
  BrowserActuatorInternalsUIConfig config;

  // Both features enabled -> WebUI is enabled for a regular profile, but
  // disabled when `browser_context` is null or off-the-record.
  feature_list.InitWithFeatures(
      /*enabled_features=*/{kBrowserActuator, kBrowserActuatorInternals},
      /*disabled_features=*/{});
  EXPECT_TRUE(config.IsWebUIEnabled(profile.get()));
  EXPECT_FALSE(config.IsWebUIEnabled(/*browser_context=*/nullptr));
  EXPECT_FALSE(config.IsWebUIEnabled(otr_profile));

  // Only `kBrowserActuator` enabled -> WebUI is disabled.
  feature_list.Reset();
  feature_list.InitWithFeatures(
      /*enabled_features=*/{kBrowserActuator},
      /*disabled_features=*/{kBrowserActuatorInternals});
  EXPECT_FALSE(config.IsWebUIEnabled(profile.get()));

  // Only `kBrowserActuatorInternals` enabled -> WebUI is disabled.
  feature_list.Reset();
  feature_list.InitWithFeatures(
      /*enabled_features=*/{kBrowserActuatorInternals},
      /*disabled_features=*/{kBrowserActuator});
  EXPECT_FALSE(config.IsWebUIEnabled(profile.get()));

  // Both disabled -> WebUI is disabled.
  feature_list.Reset();
  feature_list.InitWithFeatures(
      /*enabled_features=*/{},
      /*disabled_features=*/{kBrowserActuator, kBrowserActuatorInternals});
  EXPECT_FALSE(config.IsWebUIEnabled(profile.get()));
}

TEST(BrowserActuatorInternalsTaskIngressFeatureTest,
     GetTaskIngressStateUnavailableWhenTaskIngressDisabled) {
  base::test::ScopedFeatureList disabled_ingress;
  disabled_ingress.InitWithFeatures(
      /*enabled_features=*/{kBrowserActuator, kBrowserActuatorInternals},
      /*disabled_features=*/{kBrowserActuatorTaskIngress});
  content::BrowserTaskEnvironment task_environment;
  std::unique_ptr<TestingProfile> profile = TestingProfile::Builder().Build();

  mojo::Remote<browser_actuator_internals::mojom::BrowserActuatorInternalsUI>
      remote;
  MockBrowserActuatorInternalsPage page;
  auto impl = std::make_unique<BrowserActuatorInternalsUIMojoImpl>(
      remote.BindNewPipeAndPassReceiver(), page.BindAndPassRemote(),
      profile.get(), /*web_contents=*/nullptr);

  base::test::TestFuture<TaskIngressStatusSnapshotPtr> future;
  remote->GetTaskIngressState(future.GetCallback());
  EXPECT_FALSE(future.Get());
}

TEST_F(BrowserActuatorInternalsUIMojoImplTest,
       GetTaskIngressStateUnavailableWhenProfileIsNull) {
  mojo::Remote<browser_actuator_internals::mojom::BrowserActuatorInternalsUI>
      remote;
  MockBrowserActuatorInternalsPage page;
  auto impl = std::make_unique<BrowserActuatorInternalsUIMojoImpl>(
      remote.BindNewPipeAndPassReceiver(), page.BindAndPassRemote(),
      /*profile=*/nullptr, /*web_contents=*/nullptr);

  base::test::TestFuture<TaskIngressStatusSnapshotPtr> future;
  remote->GetTaskIngressState(future.GetCallback());
  EXPECT_FALSE(future.Get());
}

TEST(BrowserActuatorInternalsTaskIngressFeatureTest,
     GetTaskIngressStateAvailableWhenTaskIngressEnabled) {
  base::test::ScopedFeatureList enabled_ingress;
  enabled_ingress.InitWithFeatures(
      /*enabled_features=*/{kBrowserActuator, kBrowserActuatorInternals,
                            kBrowserActuatorTaskIngress},
      /*disabled_features=*/{});
  content::BrowserTaskEnvironment task_environment;
  std::unique_ptr<TestingProfile> profile = TestingProfile::Builder().Build();

  mojo::Remote<browser_actuator_internals::mojom::BrowserActuatorInternalsUI>
      remote;
  MockBrowserActuatorInternalsPage page;
  auto impl = std::make_unique<BrowserActuatorInternalsUIMojoImpl>(
      remote.BindNewPipeAndPassReceiver(), page.BindAndPassRemote(),
      profile.get(), /*web_contents=*/nullptr);

  base::test::TestFuture<TaskIngressStatusSnapshotPtr> future;
  remote->GetTaskIngressState(future.GetCallback());
  const TaskIngressStatusSnapshotPtr& snapshot = future.Get();
  ASSERT_TRUE(snapshot);
  ASSERT_TRUE(snapshot->state);
  EXPECT_TRUE(snapshot->state->is_idle());
  EXPECT_TRUE(snapshot->worklog_steps.empty());
}

TEST_F(BrowserActuatorInternalsUIMojoImplTest,
       StartTaskIngressRejectsNonHttpsUrls) {
  FakeBrowserActuatorTaskClient* active_client = nullptr;
  mojo::Remote<browser_actuator_internals::mojom::BrowserActuatorInternalsUI>
      remote;
  MockBrowserActuatorInternalsPage page;
  auto impl = std::make_unique<BrowserActuatorInternalsUIMojoImpl>(
      remote.BindNewPipeAndPassReceiver(), page.BindAndPassRemote(),
      profile_.get(), /*web_contents=*/nullptr,
      base::BindLambdaForTesting(
          [&]() -> std::unique_ptr<BrowserActuatorTaskClient> {
            return std::make_unique<TrackedFakeTaskClient>(nullptr,
                                                           &active_client);
          }));

  for (const GURL& bad_url :
       {GURL(), GURL("http://example.com/change"), GURL("chrome://settings"),
        GURL("javascript:alert(1)"), GURL("data:text/html,hi")}) {
    auto request = MakeValidStartRequest();
    request->params->get_auto_password_change()->change_password_url = bad_url;
    base::test::TestFuture<base::expected<std::monostate, std::string>> future;
    remote->StartTaskIngress(std::move(request), future.GetCallback());
    ASSERT_FALSE(future.Get().has_value()) << bad_url;
    EXPECT_THAT(future.Get().error(), testing::HasSubstr("valid HTTPS URL"))
        << bad_url;
  }

  EXPECT_EQ(active_client, nullptr);
  page.Flush();
  EXPECT_TRUE(page.status_updates().empty());
}

TEST_F(BrowserActuatorInternalsUIMojoImplTest,
       StartTaskIngressRejectsUrlsWithEmbeddedCredentials) {
  FakeBrowserActuatorTaskClient* active_client = nullptr;
  mojo::Remote<browser_actuator_internals::mojom::BrowserActuatorInternalsUI>
      remote;
  MockBrowserActuatorInternalsPage page;
  auto impl = std::make_unique<BrowserActuatorInternalsUIMojoImpl>(
      remote.BindNewPipeAndPassReceiver(), page.BindAndPassRemote(),
      profile_.get(), /*web_contents=*/nullptr,
      base::BindLambdaForTesting(
          [&]() -> std::unique_ptr<BrowserActuatorTaskClient> {
            return std::make_unique<TrackedFakeTaskClient>(nullptr,
                                                           &active_client);
          }));

  for (const GURL& cred_url : {GURL("https://user:pass@example.com/change"),
                               GURL("https://user@example.com/change"),
                               GURL("https://:pass@example.com/change")}) {
    auto request = MakeValidStartRequest();
    request->params->get_auto_password_change()->change_password_url = cred_url;
    base::test::TestFuture<base::expected<std::monostate, std::string>> future;
    remote->StartTaskIngress(std::move(request), future.GetCallback());
    ASSERT_FALSE(future.Get().has_value()) << cred_url;
    EXPECT_THAT(future.Get().error(),
                testing::HasSubstr("embedded credentials"))
        << cred_url;
  }

  auto port_request = MakeValidStartRequest();
  port_request->params->get_auto_password_change()->change_password_url =
      GURL("https://example.com:8443/change");
  base::test::TestFuture<base::expected<std::monostate, std::string>>
      port_future;
  remote->StartTaskIngress(std::move(port_request), port_future.GetCallback());
  ASSERT_FALSE(port_future.Get().has_value());
  EXPECT_THAT(port_future.Get().error(), testing::HasSubstr("port"));

  EXPECT_EQ(active_client, nullptr);
  page.Flush();
  EXPECT_TRUE(page.status_updates().empty());
}

TEST_F(BrowserActuatorInternalsUIMojoImplTest,
       StartTaskIngressRejectsEmptyAndInvalidDomain) {
  FakeBrowserActuatorTaskClient* active_client = nullptr;
  mojo::Remote<browser_actuator_internals::mojom::BrowserActuatorInternalsUI>
      remote;
  MockBrowserActuatorInternalsPage page;
  auto impl = std::make_unique<BrowserActuatorInternalsUIMojoImpl>(
      remote.BindNewPipeAndPassReceiver(), page.BindAndPassRemote(),
      profile_.get(), /*web_contents=*/nullptr,
      base::BindLambdaForTesting(
          [&]() -> std::unique_ptr<BrowserActuatorTaskClient> {
            return std::make_unique<TrackedFakeTaskClient>(nullptr,
                                                           &active_client);
          }));

  for (const std::string& bad_domain : {"", "   ", "\t\n"}) {
    auto request = MakeValidStartRequest();
    request->params->get_auto_password_change()->domain = bad_domain;
    base::test::TestFuture<base::expected<std::monostate, std::string>> future;
    remote->StartTaskIngress(std::move(request), future.GetCallback());
    ASSERT_FALSE(future.Get().has_value());
    EXPECT_THAT(future.Get().error(), testing::HasSubstr("must not be empty"));
  }

  for (const std::string& invalid_domain :
       {std::string(254, 'a'), std::string("bad\ndomain.com"),
        std::string("bad\0domain.com", 14)}) {
    auto request = MakeValidStartRequest();
    request->params->get_auto_password_change()->domain = invalid_domain;
    base::test::TestFuture<base::expected<std::monostate, std::string>> future;
    remote->StartTaskIngress(std::move(request), future.GetCallback());
    ASSERT_FALSE(future.Get().has_value());
    EXPECT_THAT(future.Get().error(), testing::HasSubstr("valid UTF-8"));
  }

  EXPECT_EQ(active_client, nullptr);
  page.Flush();
  EXPECT_TRUE(page.status_updates().empty());
}

TEST_F(BrowserActuatorInternalsUIMojoImplTest,
       StartTaskIngressFailsWhenClientFactoryReturnsNull) {
  mojo::Remote<browser_actuator_internals::mojom::BrowserActuatorInternalsUI>
      remote;
  MockBrowserActuatorInternalsPage page;
  auto impl = std::make_unique<BrowserActuatorInternalsUIMojoImpl>(
      remote.BindNewPipeAndPassReceiver(), page.BindAndPassRemote(),
      profile_.get(), /*web_contents=*/nullptr,
      base::BindLambdaForTesting(
          []() -> std::unique_ptr<BrowserActuatorTaskClient> {
            return nullptr;
          }));

  base::test::TestFuture<TaskIngressStatusSnapshotPtr> state_future;
  remote->GetTaskIngressState(state_future.GetCallback());
  EXPECT_FALSE(state_future.Get());

  base::test::TestFuture<base::expected<std::monostate, std::string>>
      start_future;
  remote->StartTaskIngress(MakeValidStartRequest(), start_future.GetCallback());
  ASSERT_FALSE(start_future.Get().has_value());
  EXPECT_THAT(start_future.Get().error(), testing::HasSubstr("not available"));
}

TEST_F(BrowserActuatorInternalsUIMojoImplTest,
       StartTaskIngressForwardsPayloadAndExecutionModes) {
  FakeBrowserActuatorTaskClient* active_client = nullptr;
  mojo::Remote<browser_actuator_internals::mojom::BrowserActuatorInternalsUI>
      remote;
  MockBrowserActuatorInternalsPage page;
  auto impl = std::make_unique<BrowserActuatorInternalsUIMojoImpl>(
      remote.BindNewPipeAndPassReceiver(), page.BindAndPassRemote(),
      profile_.get(), /*web_contents=*/nullptr,
      base::BindLambdaForTesting(
          [&]() -> std::unique_ptr<BrowserActuatorTaskClient> {
            return std::make_unique<TrackedFakeTaskClient>(nullptr,
                                                           &active_client);
          }));

  struct ModeMapping {
    TaskIngressExecutionMode mojom_mode;
    BrowserActuatorTaskClient::ExecutionMode client_mode;
  };
  const ModeMapping kCases[] = {
      {TaskIngressExecutionMode::kUnspecified,
       BrowserActuatorTaskClient::ExecutionMode::kUnspecified},
      {TaskIngressExecutionMode::kHeaded,
       BrowserActuatorTaskClient::ExecutionMode::kHeaded},
      {TaskIngressExecutionMode::kHeadless,
       BrowserActuatorTaskClient::ExecutionMode::kHeadless},
  };

  size_t expected_updates = 0;
  for (const auto& test_case : kCases) {
    auto request = MakeValidStartRequest(test_case.mojom_mode);
    request->params->get_auto_password_change()->domain = "  example.com  ";

    base::test::TestFuture<base::expected<std::monostate, std::string>>
        start_future;
    remote->StartTaskIngress(std::move(request), start_future.GetCallback());
    EXPECT_TRUE(start_future.Get().has_value());

    ASSERT_NE(active_client, nullptr);
    EXPECT_TRUE(active_client->start_task_called());
    EXPECT_EQ(active_client->use_case(),
              BrowserActuatorTaskClient::UseCase::kAutoPasswordChange);
    ASSERT_TRUE(active_client->start_options().has_value());
    EXPECT_EQ(active_client->start_options()->execution_mode,
              test_case.client_mode);

    AutoPasswordChangeTaskPayload payload;
    ASSERT_TRUE(
        payload.ParseFromString(active_client->serialized_feature_payload()));
    EXPECT_EQ(payload.change_password_url(),
              "https://example.com/change-password");
    EXPECT_EQ(payload.domain(), "example.com");

    active_client->SimulateTaskCompleted(
        {BrowserActuatorTaskClient::CompletionStatus::kSucceeded, ""});
    EXPECT_EQ(active_client, nullptr);
    expected_updates += 2;  // kStarting + kSucceeded.
    ASSERT_TRUE(page.WaitForStatusUpdateCount(expected_updates));
    ASSERT_TRUE(page.status_updates().back()->state);
    EXPECT_TRUE(page.status_updates().back()->state->is_succeeded());
  }
}

TEST_F(BrowserActuatorInternalsUIMojoImplTest,
       StartTaskIngressRejectsConcurrentActiveTask) {
  FakeBrowserActuatorTaskClient* active_client = nullptr;
  int create_count = 0;
  mojo::Remote<browser_actuator_internals::mojom::BrowserActuatorInternalsUI>
      remote;
  MockBrowserActuatorInternalsPage page;
  auto impl = std::make_unique<BrowserActuatorInternalsUIMojoImpl>(
      remote.BindNewPipeAndPassReceiver(), page.BindAndPassRemote(),
      profile_.get(), /*web_contents=*/nullptr,
      base::BindLambdaForTesting(
          [&]() -> std::unique_ptr<BrowserActuatorTaskClient> {
            ++create_count;
            return std::make_unique<TrackedFakeTaskClient>(nullptr,
                                                           &active_client);
          }));

  // First task starts -> state kStarting.
  base::test::TestFuture<base::expected<std::monostate, std::string>> start1;
  remote->StartTaskIngress(MakeValidStartRequest(), start1.GetCallback());
  EXPECT_TRUE(start1.Get().has_value());
  EXPECT_EQ(create_count, 1);
  ASSERT_NE(active_client, nullptr);

  // Starting while kStarting is rejected without creating a second client.
  base::test::TestFuture<base::expected<std::monostate, std::string>>
      conflict_starting;
  remote->StartTaskIngress(MakeValidStartRequest(),
                           conflict_starting.GetCallback());
  ASSERT_FALSE(conflict_starting.Get().has_value());
  EXPECT_THAT(conflict_starting.Get().error(),
              testing::HasSubstr("already in progress"));
  EXPECT_EQ(create_count, 1);

  // Transition to kRunning; still rejected.
  active_client->SimulateTaskStarted();
  active_client->SimulateWorklogUpdate("Step A");
  base::test::TestFuture<base::expected<std::monostate, std::string>>
      conflict_running;
  remote->StartTaskIngress(MakeValidStartRequest(),
                           conflict_running.GetCallback());
  ASSERT_FALSE(conflict_running.Get().has_value());
  EXPECT_THAT(conflict_running.Get().error(),
              testing::HasSubstr("already in progress"));
  EXPECT_EQ(create_count, 1);

  // Complete first task with failure, then verify a second task can start and
  // clears previous worklog/error.
  active_client->SimulateTaskCompleted(
      {BrowserActuatorTaskClient::CompletionStatus::kFailed, "boom"});
  EXPECT_EQ(active_client, nullptr);
  base::test::TestFuture<base::expected<std::monostate, std::string>> start2;
  remote->StartTaskIngress(MakeValidStartRequest(), start2.GetCallback());
  EXPECT_TRUE(start2.Get().has_value());
  EXPECT_EQ(create_count, 2);

  base::test::TestFuture<TaskIngressStatusSnapshotPtr> state_future;
  remote->GetTaskIngressState(state_future.GetCallback());
  const TaskIngressStatusSnapshotPtr& snapshot = state_future.Get();
  ASSERT_TRUE(snapshot);
  ASSERT_TRUE(snapshot->state);
  EXPECT_TRUE(snapshot->state->is_starting());
  EXPECT_TRUE(snapshot->worklog_steps.empty());
}

TEST_F(BrowserActuatorInternalsUIMojoImplTest,
       TaskLifecycleWorklogCapAndObserverNotifications) {
  FakeBrowserActuatorTaskClient* active_client = nullptr;
  mojo::Remote<browser_actuator_internals::mojom::BrowserActuatorInternalsUI>
      remote;
  MockBrowserActuatorInternalsPage page;
  auto impl = std::make_unique<BrowserActuatorInternalsUIMojoImpl>(
      remote.BindNewPipeAndPassReceiver(), page.BindAndPassRemote(),
      profile_.get(), /*web_contents=*/nullptr,
      base::BindLambdaForTesting(
          [&]() -> std::unique_ptr<BrowserActuatorTaskClient> {
            return std::make_unique<TrackedFakeTaskClient>(nullptr,
                                                           &active_client);
          }));

  base::test::TestFuture<base::expected<std::monostate, std::string>>
      start_future;
  remote->StartTaskIngress(MakeValidStartRequest(), start_future.GetCallback());
  ASSERT_TRUE(start_future.Get().has_value());
  ASSERT_NE(active_client, nullptr);

  active_client->SimulateTaskStarted();
  constexpr size_t kTotalUpdates =
      TaskIngressInternalsController::kMaxWorklogSteps + 5;
  for (size_t i = 1; i <= kTotalUpdates; ++i) {
    active_client->SimulateWorklogUpdate(
        base::StrCat({"Step ", base::NumberToString(i)}));
  }
  active_client->SimulateTaskCompleted(
      {BrowserActuatorTaskClient::CompletionStatus::kFailed,
       "Something went wrong"});
  EXPECT_EQ(active_client, nullptr);

  // kStarting (1) + kRunning (1) + kTotalUpdates + kFailed (1).
  ASSERT_TRUE(page.WaitForStatusUpdateCount(kTotalUpdates + 3));
  const auto& updates = page.status_updates();
  ASSERT_TRUE(updates[0]->state);
  EXPECT_TRUE(updates[0]->state->is_starting());
  ASSERT_TRUE(updates[1]->state);
  EXPECT_TRUE(updates[1]->state->is_running());

  const TaskIngressStatusSnapshotPtr& final_snapshot = updates.back();
  ASSERT_TRUE(final_snapshot->state);
  ASSERT_TRUE(final_snapshot->state->is_failed());
  EXPECT_EQ(final_snapshot->state->get_failed(), "Something went wrong");
  ASSERT_EQ(final_snapshot->worklog_steps.size(),
            TaskIngressInternalsController::kMaxWorklogSteps);
  EXPECT_EQ(final_snapshot->worklog_steps.front(), "Step 6");
  EXPECT_EQ(final_snapshot->worklog_steps.back(),
            base::StrCat({"Step ", base::NumberToString(kTotalUpdates)}));

  base::test::TestFuture<TaskIngressStatusSnapshotPtr> state_future;
  remote->GetTaskIngressState(state_future.GetCallback());
  const TaskIngressStatusSnapshotPtr& state_snapshot = state_future.Get();
  ASSERT_TRUE(state_snapshot);
  ASSERT_TRUE(state_snapshot->state);
  ASSERT_TRUE(state_snapshot->state->is_failed());
  EXPECT_EQ(state_snapshot->state->get_failed(), "Something went wrong");
  EXPECT_EQ(state_snapshot->worklog_steps.size(),
            TaskIngressInternalsController::kMaxWorklogSteps);
}

TEST_F(BrowserActuatorInternalsUIMojoImplTest,
       CancelTaskIngressCancelsActiveTaskAndIsNoOpWhenIdle) {
  FakeBrowserActuatorTaskClient* active_client = nullptr;
  mojo::Remote<browser_actuator_internals::mojom::BrowserActuatorInternalsUI>
      remote;
  MockBrowserActuatorInternalsPage page;
  auto impl = std::make_unique<BrowserActuatorInternalsUIMojoImpl>(
      remote.BindNewPipeAndPassReceiver(), page.BindAndPassRemote(),
      profile_.get(), /*web_contents=*/nullptr,
      base::BindLambdaForTesting(
          [&]() -> std::unique_ptr<BrowserActuatorTaskClient> {
            return std::make_unique<TrackedFakeTaskClient>(nullptr,
                                                           &active_client);
          }));

  // Cancel while idle is a no-op.
  base::test::TestFuture<void> idle_cancel;
  remote->CancelTaskIngress(idle_cancel.GetCallback());
  EXPECT_TRUE(idle_cancel.Wait());
  page.Flush();
  EXPECT_TRUE(page.status_updates().empty());

  // Start task and cancel while still kStarting.
  base::test::TestFuture<base::expected<std::monostate, std::string>>
      starting_future;
  remote->StartTaskIngress(MakeValidStartRequest(),
                           starting_future.GetCallback());
  ASSERT_TRUE(starting_future.Get().has_value());
  ASSERT_NE(active_client, nullptr);
  base::test::TestFuture<void> starting_cancel;
  remote->CancelTaskIngress(starting_cancel.GetCallback());
  EXPECT_TRUE(starting_cancel.Wait());
  ASSERT_TRUE(page.WaitForStatusUpdateCount(2));  // kStarting, kCancelled.
  ASSERT_TRUE(page.status_updates().back()->state);
  EXPECT_TRUE(page.status_updates().back()->state->is_cancelled());
  EXPECT_EQ(active_client, nullptr);

  // Start task and transition to kRunning, then cancel.
  base::test::TestFuture<base::expected<std::monostate, std::string>>
      start_future;
  remote->StartTaskIngress(MakeValidStartRequest(), start_future.GetCallback());
  ASSERT_TRUE(start_future.Get().has_value());
  ASSERT_NE(active_client, nullptr);
  active_client->SimulateTaskStarted();

  base::test::TestFuture<void> active_cancel;
  remote->CancelTaskIngress(active_cancel.GetCallback());
  EXPECT_TRUE(active_cancel.Wait());

  // `FakeBrowserActuatorTaskClient::Cancel()` posts `OnTaskCompleted`
  // asynchronously; wait for the `kCancelled` notification.
  ASSERT_TRUE(page.WaitForStatusUpdateCount(5));
  ASSERT_TRUE(page.status_updates().back()->state);
  EXPECT_TRUE(page.status_updates().back()->state->is_cancelled());
  EXPECT_EQ(active_client, nullptr);

  // Cancel after completion is a no-op.
  base::test::TestFuture<void> post_cancel;
  remote->CancelTaskIngress(post_cancel.GetCallback());
  EXPECT_TRUE(post_cancel.Wait());
  page.Flush();
  EXPECT_EQ(page.status_updates().size(), 5u);
}

TEST_F(BrowserActuatorInternalsUIMojoImplTest,
       SafeTeardownDuringActiveTaskAndPendingCancel) {
  bool client_destroyed = false;
  FakeBrowserActuatorTaskClient* active_client = nullptr;
  mojo::Remote<browser_actuator_internals::mojom::BrowserActuatorInternalsUI>
      remote;
  MockBrowserActuatorInternalsPage page;
  auto impl = std::make_unique<BrowserActuatorInternalsUIMojoImpl>(
      remote.BindNewPipeAndPassReceiver(), page.BindAndPassRemote(),
      profile_.get(), /*web_contents=*/nullptr,
      base::BindLambdaForTesting(
          [&]() -> std::unique_ptr<BrowserActuatorTaskClient> {
            return std::make_unique<TrackedFakeTaskClient>(&client_destroyed,
                                                           &active_client);
          }));

  base::test::TestFuture<base::expected<std::monostate, std::string>>
      start_future;
  remote->StartTaskIngress(MakeValidStartRequest(), start_future.GetCallback());
  ASSERT_TRUE(start_future.Get().has_value());
  ASSERT_NE(active_client, nullptr);
  active_client->SimulateTaskStarted();
  ASSERT_TRUE(page.WaitForStatusUpdateCount(2));

  // Trigger async Cancel() directly on `impl` so the posted completion task has
  // not yet run when `impl` is destroyed.
  impl->CancelTaskIngress(base::DoNothing());

  impl.reset();
  EXPECT_TRUE(client_destroyed);
  EXPECT_EQ(active_client, nullptr);

  // Drain any pending tasks on the sequence; must not crash or deliver
  // callbacks to destroyed observer.
  base::RunLoop drain_loop;
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, drain_loop.QuitClosure());
  drain_loop.Run();
  page.Flush();
  EXPECT_EQ(page.status_updates().size(), 2u);  // kStarting, kRunning only.
}

TEST(BrowserActuatorInternalsTaskIngressFeatureTest,
     ControllerDetachesBeforeProfileTeardown) {
  base::test::ScopedFeatureList enabled_ingress;
  enabled_ingress.InitWithFeatures(
      /*enabled_features=*/{kBrowserActuator, kBrowserActuatorInternals,
                            kBrowserActuatorTaskIngress},
      /*disabled_features=*/{});
  content::BrowserTaskEnvironment task_environment;
  std::unique_ptr<TestingProfile> profile = TestingProfile::Builder().Build();

  int updates = 0;
  auto controller = std::make_unique<TaskIngressInternalsController>(
      profile.get(), base::BindLambdaForTesting(
                         [&](TaskIngressStatusSnapshotPtr) { ++updates; }));

  ASSERT_TRUE(controller->IsAvailable());
  base::expected<void, std::string> started =
      controller->StartTask(MakeValidStartRequest());
  EXPECT_TRUE(started.has_value());
  EXPECT_EQ(updates, 1);

  // Destroying the profile before `controller` must cleanly detach via
  // `ProfileObserver::OnProfileWillBeDestroyed()` and reset active state.
  profile.reset();
  task_environment.RunUntilIdle();
  EXPECT_FALSE(controller->IsAvailable());
  TaskIngressStatusSnapshotPtr post_snapshot = controller->GetSnapshot();
  ASSERT_TRUE(post_snapshot);
  ASSERT_TRUE(post_snapshot->state);
  EXPECT_TRUE(post_snapshot->state->is_cancelled());
  base::expected<void, std::string> after_teardown =
      controller->StartTask(MakeValidStartRequest());
  ASSERT_FALSE(after_teardown.has_value());
  EXPECT_THAT(after_teardown.error(), testing::HasSubstr("not available"));
  controller.reset();
}

}  // namespace browser_actuator
