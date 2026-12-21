// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/stream_transport/internal/transport_service_impl.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/memory/raw_ptr.h"
#include "base/memory/scoped_refptr.h"
#include "base/numerics/safe_conversions.h"
#include "base/scoped_observation.h"
#include "base/strings/string_number_conversions.h"
#include "base/test/bind.h"
#include "base/test/gtest_util.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "base/time/time.h"
#include "base/types/expected.h"
#include "build/build_config.h"
#include "components/sharing_message/proto/actuator_downstream_message.pb.h"
#include "components/signin/public/base/consent_level.h"
#include "components/signin/public/identity_manager/identity_test_environment.h"
#include "components/stream_transport/internal/client_session_start_recorder.h"
#include "components/stream_transport/internal/client_session_starter.h"
#include "components/stream_transport/internal/features.h"
#include "components/stream_transport/internal/metrics_utils.h"
#include "components/stream_transport/internal/proto/transport_messages.pb.h"
#include "components/stream_transport/internal/session_id_util.h"
#include "components/stream_transport/internal/session_stream_recorder.h"
#include "components/stream_transport/internal/transport_channel_impl.h"
#include "components/stream_transport/internal/transport_message_observer.h"
#include "components/stream_transport/internal/transport_session_impl.h"
#include "components/stream_transport/internal/transport_session_registry_impl.h"
#include "components/stream_transport/internal/upstream_message_client/upstream_message_client.h"
#include "components/stream_transport/public/common.h"
#include "components/stream_transport/public/payload_type_mapping.h"
#include "components/stream_transport/public/transport_channel.h"
#include "components/stream_transport/public/transport_handler.h"
#include "components/stream_transport/public/transport_handler_factory.h"
#include "components/stream_transport/public/transport_handler_factory_registry.h"
#include "components/stream_transport/public/transport_service_factory_helper.h"
#include "components/stream_transport/public/transport_session.h"
#include "components/stream_transport/public/transport_session_registry.h"
#include "google_apis/gaia/google_service_auth_error.h"
#include "net/base/net_errors.h"
#include "net/http/http_status_code.h"
#include "net/traffic_annotation/network_traffic_annotation_test_helper.h"
#include "services/network/public/cpp/resource_request.h"
#include "services/network/public/cpp/url_loader_completion_status.h"
#include "services/network/public/cpp/weak_wrapper_shared_url_loader_factory.h"
#include "services/network/test/test_url_loader_factory.h"
#include "services/network/test/test_utils.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

namespace stream_transport {
namespace {

class TransportServiceImplTest : public testing::Test {
 protected:
  explicit TransportServiceImplTest(
      base::test::TaskEnvironment::TimeSource time_source =
          base::test::TaskEnvironment::TimeSource::SYSTEM_TIME)
      : task_environment_(time_source),
        identity_test_env_(&test_url_loader_factory_) {
    test_shared_url_loader_factory_ =
        base::MakeRefCounted<network::WeakWrapperSharedURLLoaderFactory>(
            &test_url_loader_factory_);
    identity_test_env_.MakePrimaryAccountAvailable(
        "test@gmail.com", signin::ConsentLevel::kSignin);
    identity_test_env_.SetAutomaticIssueOfAccessTokens(true);
  }
  ~TransportServiceImplTest() override = default;

  std::unique_ptr<TransportServiceImpl> CreateService(bool record_sessions) {
    TransportServiceConfig config;
    config.watch_sessions_endpoint =
        GURL("https://transport.test/v1:watchSessions");
    config.send_session_message_endpoint =
        GURL("https://transport.test/v1:sendSessionMessage");
    config.record_sessions = record_sessions;
    return std::make_unique<TransportServiceImpl>(
        test_shared_url_loader_factory_, identity_test_env_.identity_manager(),
        config);
  }

  base::test::TaskEnvironment task_environment_;
  network::TestURLLoaderFactory test_url_loader_factory_;
  signin::IdentityTestEnvironment identity_test_env_;
  scoped_refptr<network::SharedURLLoaderFactory>
      test_shared_url_loader_factory_;
};

TEST_F(TransportServiceImplTest, GetChannelReturnsValidChannel) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(kBrowserActuatorChannelEnabled);
  std::unique_ptr<TransportServiceImpl> service =
      CreateService(/*record_sessions=*/false);
  EXPECT_NE(service->GetChannel(), nullptr);
}

TEST_F(TransportServiceImplTest,
       CreateTransportServicePublicFactoryCreatesWorkingService) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(kBrowserActuatorChannelEnabled);
  TransportServiceConfig config;
  config.watch_sessions_endpoint =
      GURL("https://transport.test/v1:watchSessions");
  config.send_session_message_endpoint =
      GURL("https://transport.test/v1:sendSessionMessage");
  config.record_sessions = true;
  std::unique_ptr<TransportService> service = CreateTransportService(
      test_shared_url_loader_factory_, identity_test_env_.identity_manager(),
      std::move(config));
  ASSERT_NE(service, nullptr);
  EXPECT_NE(service->GetChannel(), nullptr);
  EXPECT_NE(service->GetStreamRecorderFactory(), nullptr);
  EXPECT_NE(service->GetClientSessionStartRecorder(), nullptr);
}

TEST_F(TransportServiceImplTest, GetChannelReturnsNullIfChannelDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(kBrowserActuatorChannelEnabled);
  std::unique_ptr<TransportServiceImpl> service =
      CreateService(/*record_sessions=*/false);
  EXPECT_EQ(service->GetChannel(), nullptr);
}

TEST_F(TransportServiceImplTest, RecorderStartsRecordingWhenSessionIsCreated) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(kBrowserActuatorChannelEnabled);

  std::unique_ptr<TransportServiceImpl> service =
      CreateService(/*record_sessions=*/true);

  SessionStreamRecorderFactory* recorder_factory =
      service->GetStreamRecorderFactory();
  ASSERT_NE(recorder_factory, nullptr);
  ASSERT_NE(service->GetChannel(), nullptr);
  EXPECT_EQ(recorder_factory->GetActiveRecordersCountForTesting(), 0u);

  // Creating the session is enough; no payload has been dispatched yet.
  ASSERT_NE(service->CreateSession("s1", InitIngressSource::kUnspecified),
            nullptr);
  EXPECT_EQ(recorder_factory->GetActiveRecordersCountForTesting(), 1u);

  // The recorder is not a handler factory, so it does not take part in
  // payload routing.
  EXPECT_THAT(service->GetChannel()->GetHandlerFactoryRegistry()->GetFactories(
                  PayloadType::kActuation),
              testing::IsEmpty());

  // Removing the session retires its recorder.
  service->GetChannel()->GetSessionRegistry()->DestroySession("s1");
  EXPECT_EQ(recorder_factory->GetActiveRecordersCountForTesting(), 0u);
  std::vector<SessionSnapshot> sessions =
      recorder_factory->GetAllSessions(/*max_events=*/10,
                                       /*max_message_bytes=*/1024);
  ASSERT_EQ(sessions.size(), 1u);
  EXPECT_TRUE(sessions[0].end_wall_time.has_value());
}

TEST_F(TransportServiceImplTest,
       GetStreamRecorderFactoryReturnsNullWhenNotRecordingSessions) {
  std::unique_ptr<TransportServiceImpl> service =
      CreateService(/*record_sessions=*/false);

  EXPECT_EQ(service->GetStreamRecorderFactory(), nullptr);
  EXPECT_EQ(service->GetClientSessionStartRecorder(), nullptr);
}

TEST_F(TransportServiceImplTest,
       GetStreamRecorderFactoryWorksWhenChannelDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(kBrowserActuatorChannelEnabled);

  std::unique_ptr<TransportServiceImpl> service =
      CreateService(/*record_sessions=*/true);

  EXPECT_EQ(service->GetChannel(), nullptr);
  EXPECT_NE(service->GetStreamRecorderFactory(), nullptr);
  EXPECT_NE(service->GetClientSessionStartRecorder(), nullptr);
}

TEST_F(
    TransportServiceImplTest,
    SessionStreamRecorderFactoryObservesUpstreamMessagesWhenRecordingSessions) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(kBrowserActuatorChannelEnabled);

  std::unique_ptr<TransportServiceImpl> service =
      CreateService(/*record_sessions=*/true);

  ASSERT_NE(service->GetChannel(), nullptr);
  SessionStreamRecorderFactory* recorder_factory =
      service->GetStreamRecorderFactory();
  ASSERT_NE(recorder_factory, nullptr);

  ASSERT_NE(service->CreateSession("s1", InitIngressSource::kUnspecified),
            nullptr);
  EXPECT_EQ(recorder_factory->GetActiveRecordersCountForTesting(), 1u);

  browser_actuator::ControlCommand command;
  command.mutable_close_channel();
  service->GetChannel()->SendUpstreamMessage("s1", PayloadType::kControl,
                                             command, 1);

  base::DictValue dump = recorder_factory->ExportAllSessionsAsValue();
  const base::ListValue* sessions = dump.FindList("sessions");
  ASSERT_NE(sessions, nullptr);
  ASSERT_EQ(sessions->size(), 1u);
  const base::DictValue* s1_dict = (*sessions)[0].GetIfDict();
  ASSERT_NE(s1_dict, nullptr);
  EXPECT_EQ(s1_dict->FindInt("total_upstream_messages"), 1);
}

#if !BUILDFLAG(IS_CHROMEOS)
TEST_F(TransportServiceImplTest,
       ClearsSessionsAndRecordedHistoryOnPrimaryAccountCleared) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(kBrowserActuatorChannelEnabled);

  std::unique_ptr<TransportServiceImpl> service =
      CreateService(/*record_sessions=*/true);

  TransportSession* session = service->CreateSession(
      "session-before-signout", InitIngressSource::kUnspecified);
  ASSERT_NE(session, nullptr);
  SessionStreamRecorderFactory* recorder_factory =
      service->GetStreamRecorderFactory();
  ASSERT_NE(recorder_factory, nullptr);

  browser_actuator::ControlCommand command;
  command.mutable_close_channel();
  service->GetChannel()->SendUpstreamMessage("session-before-signout",
                                             PayloadType::kControl, command, 1);
  ASSERT_EQ(recorder_factory->GetActiveRecordersCountForTesting(), 1u);

  // Signing out must destroy active sessions and wipe recorded session history
  // while keeping the channel available if the user signs back in.
  identity_test_env_.ClearPrimaryAccount();

  EXPECT_EQ(service->GetSession("session-before-signout"), nullptr);
  EXPECT_NE(service->GetChannel(), nullptr);
  EXPECT_EQ(recorder_factory->GetActiveRecordersCountForTesting(), 0u);
  base::DictValue dump = recorder_factory->ExportAllSessionsAsValue();
  const base::ListValue* sessions = dump.FindList("sessions");
  ASSERT_NE(sessions, nullptr);
  EXPECT_TRUE(sessions->empty());
}
#endif  // !BUILDFLAG(IS_CHROMEOS)

TEST_F(TransportServiceImplTest, ShutdownTearsDownChannelBeforeDestruction) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(kBrowserActuatorChannelEnabled);

  std::unique_ptr<TransportServiceImpl> service =
      CreateService(/*record_sessions=*/true);
  ASSERT_NE(service->GetChannel(), nullptr);
  SessionStreamRecorderFactory* recorder_factory =
      service->GetStreamRecorderFactory();
  ASSERT_NE(recorder_factory, nullptr);

  ASSERT_NE(
      service->CreateSession("session-closed", InitIngressSource::kUnspecified),
      nullptr);
  service->GetChannel()->GetSessionRegistry()->DestroySession("session-closed");
  ASSERT_NE(
      service->CreateSession("session-active", InitIngressSource::kUnspecified),
      nullptr);
  ASSERT_EQ(recorder_factory->GetActiveRecordersCountForTesting(), 1u);

  service->Shutdown();

  EXPECT_EQ(service->GetChannel(), nullptr);
  EXPECT_EQ(service->GetSession("session-active"), nullptr);
  EXPECT_EQ(recorder_factory->GetActiveRecordersCountForTesting(), 0u);
  base::DictValue dump = recorder_factory->ExportAllSessionsAsValue();
  const base::ListValue* sessions = dump.FindList("sessions");
  ASSERT_NE(sessions, nullptr);
  EXPECT_TRUE(sessions->empty());
}

TEST_F(TransportServiceImplTest, StartClientSessionSuccessPath) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(kBrowserActuatorChannelEnabled);

  std::unique_ptr<TransportServiceImpl> service =
      CreateService(/*record_sessions=*/false);
  test_url_loader_factory_.AddResponse(
      "https://transport.test/v1:sendSessionMessage", "OK", net::HTTP_OK);

  browser_actuator::ControlCommand command;
  command.mutable_close_channel();

  base::test::TestFuture<
      base::expected<TransportSession*, StartClientSessionError>>
      future;
  TransportSession* pending_session = service->StartClientSession(
      "session_cs", PayloadType::kControl, command, future.GetCallback());
  ASSERT_NE(pending_session, nullptr);
  EXPECT_EQ(pending_session->GetSessionId(), "session_cs");

  base::expected<TransportSession*, StartClientSessionError> result =
      future.Take();
  ASSERT_TRUE(result.has_value());
  TransportSession* session = result.value();
  ASSERT_NE(session, nullptr);
  EXPECT_EQ(session->GetSessionId(), "session_cs");
  EXPECT_EQ(service->GetSession("session_cs"), session);
}

TEST_F(TransportServiceImplTest, StartClientSessionFailsWhenChannelDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(kBrowserActuatorChannelEnabled);

  std::unique_ptr<TransportServiceImpl> service =
      CreateService(/*record_sessions=*/false);

  browser_actuator::ControlCommand command;
  command.mutable_close_channel();

  base::test::TestFuture<
      base::expected<TransportSession*, StartClientSessionError>>
      future;
  TransportSession* pending_session = service->StartClientSession(
      "session_cs", PayloadType::kControl, command, future.GetCallback());
  EXPECT_EQ(pending_session, nullptr);

  base::expected<TransportSession*, StartClientSessionError> result =
      future.Take();
  ASSERT_FALSE(result.has_value());
  EXPECT_EQ(result.error(), StartClientSessionError::kChannelUnavailable);
}

TEST_F(TransportServiceImplTest, StartClientSessionFailsOnSessionLimit) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeaturesAndParameters(
      {{kBrowserActuatorChannelEnabled, {}},
       {kBrowserActuatorProtoStreamTransport,
        {{kMaxTransportSessions.name, "1"}}}},
      {});

  std::unique_ptr<TransportServiceImpl> service =
      CreateService(/*record_sessions=*/false);

  // Fill the concurrent session limit with an active session.
  TransportSession* existing = service->CreateSession(
      "session_existing", InitIngressSource::kUnspecified);
  ASSERT_NE(existing, nullptr);

  browser_actuator::ControlCommand command;
  command.mutable_close_channel();

  base::test::TestFuture<
      base::expected<TransportSession*, StartClientSessionError>>
      future;
  TransportSession* pending_session = service->StartClientSession(
      "session_new", PayloadType::kControl, command, future.GetCallback());
  EXPECT_EQ(pending_session, nullptr);

  base::expected<TransportSession*, StartClientSessionError> result =
      future.Take();
  ASSERT_FALSE(result.has_value());
  EXPECT_EQ(result.error(), StartClientSessionError::kSessionLimitReached);
}

TEST_F(TransportServiceImplTest, StartClientSessionFailsOnHttpStatusError) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(kBrowserActuatorChannelEnabled);

  std::unique_ptr<TransportServiceImpl> service =
      CreateService(/*record_sessions=*/false);
  test_url_loader_factory_.AddResponse(
      "https://transport.test/v1:sendSessionMessage", "Conflict",
      net::HTTP_CONFLICT);

  browser_actuator::ControlCommand command;
  command.mutable_close_channel();

  base::test::TestFuture<
      base::expected<TransportSession*, StartClientSessionError>>
      future;
  TransportSession* pending_session = service->StartClientSession(
      "session_conflict", PayloadType::kControl, command, future.GetCallback());
  ASSERT_NE(pending_session, nullptr);

  base::expected<TransportSession*, StartClientSessionError> result =
      future.Take();
  ASSERT_FALSE(result.has_value());
  EXPECT_EQ(result.error(), StartClientSessionError::kSessionIdConflict);
  EXPECT_EQ(service->GetSession("session_conflict"), nullptr);
}

TEST_F(TransportServiceImplTest, StartClientSessionCancelledBeforeResponse) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(kBrowserActuatorChannelEnabled);

  std::vector<browser_actuator::SendSessionMessageRequest> sent_requests;
  test_url_loader_factory_.SetInterceptor(base::BindLambdaForTesting(
      [&sent_requests](const network::ResourceRequest& request) {
        browser_actuator::SendSessionMessageRequest req;
        if (req.ParseFromString(network::GetUploadData(request))) {
          sent_requests.push_back(std::move(req));
        }
      }));

  std::unique_ptr<TransportServiceImpl> service =
      CreateService(/*record_sessions=*/false);

  browser_actuator::ControlCommand command;
  command.mutable_close_channel();

  bool callback_run = false;
  TransportSession* pending_session = service->StartClientSession(
      "session_cancel", PayloadType::kControl, command,
      base::BindLambdaForTesting(
          [&callback_run](
              base::expected<TransportSession*, StartClientSessionError>) {
            callback_run = true;
          }));
  ASSERT_NE(pending_session, nullptr);

  // Calling `Close()` on the pending session cancels the pending start.
  pending_session->Close();

  test_url_loader_factory_.AddResponse(
      "https://transport.test/v1:sendSessionMessage", "OK", net::HTTP_OK);
  task_environment_.RunUntilIdle();

  EXPECT_FALSE(callback_run);
  EXPECT_EQ(service->GetSession("session_cancel"), nullptr);
  ASSERT_EQ(sent_requests.size(), 2u);
  EXPECT_EQ(
      sent_requests[0].actuator_upstream_message().client_sequence_number(), 1);
  EXPECT_EQ(
      sent_requests[1].actuator_upstream_message().client_sequence_number(), 2);
  browser_actuator::ControlCommand close_cmd;
  ASSERT_TRUE(close_cmd.ParseFromString(sent_requests[1]
                                            .actuator_upstream_message()
                                            .typed_payloads(0)
                                            .proto_payload()
                                            .value()));
  EXPECT_TRUE(close_cmd.has_close_session());
}

TEST_F(TransportServiceImplTest, StartClientSessionFailsOnNetworkError) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(kBrowserActuatorChannelEnabled);

  std::unique_ptr<TransportServiceImpl> service =
      CreateService(/*record_sessions=*/false);
  test_url_loader_factory_.AddResponse(
      GURL("https://transport.test/v1:sendSessionMessage"),
      network::mojom::URLResponseHead::New(), "",
      network::URLLoaderCompletionStatus(net::ERR_CONNECTION_RESET));

  browser_actuator::ControlCommand command;
  command.mutable_close_channel();

  base::test::TestFuture<
      base::expected<TransportSession*, StartClientSessionError>>
      future;
  TransportSession* pending_session = service->StartClientSession(
      "session_neterr", PayloadType::kControl, command, future.GetCallback());
  ASSERT_NE(pending_session, nullptr);

  base::expected<TransportSession*, StartClientSessionError> result =
      future.Take();
  ASSERT_FALSE(result.has_value());
  EXPECT_EQ(result.error(), StartClientSessionError::kTransientError);
  EXPECT_EQ(service->GetSession("session_neterr"), nullptr);
}

#if !BUILDFLAG(IS_CHROMEOS)
TEST_F(TransportServiceImplTest, StartClientSessionAccountSignOutFailsPending) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(kBrowserActuatorChannelEnabled);

  std::unique_ptr<TransportServiceImpl> service =
      CreateService(/*record_sessions=*/false);

  browser_actuator::ControlCommand command;
  command.mutable_close_channel();

  base::test::TestFuture<
      base::expected<TransportSession*, StartClientSessionError>>
      future;
  TransportSession* pending_session = service->StartClientSession(
      "session_signout", PayloadType::kControl, command, future.GetCallback());
  ASSERT_NE(pending_session, nullptr);

  identity_test_env_.ClearPrimaryAccount();

  base::expected<TransportSession*, StartClientSessionError> result =
      future.Take();
  ASSERT_FALSE(result.has_value());
  EXPECT_EQ(result.error(), StartClientSessionError::kChannelUnavailable);
}
#endif  // !BUILDFLAG(IS_CHROMEOS)

TEST_F(TransportServiceImplTest,
       StartClientSessionMiraclePtrSafeOnGraduationAndClose) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(kBrowserActuatorChannelEnabled);

  std::unique_ptr<TransportServiceImpl> service =
      CreateService(/*record_sessions=*/false);
  test_url_loader_factory_.AddResponse(
      "https://transport.test/v1:sendSessionMessage", "OK", net::HTTP_OK);

  browser_actuator::ControlCommand command;
  command.mutable_close_channel();

  raw_ptr<TransportSession> session_holder = nullptr;
  session_holder = service->StartClientSession(
      "session_mptr", PayloadType::kControl, command,
      base::BindLambdaForTesting(
          [&session_holder](
              base::expected<TransportSession*, StartClientSessionError> res) {
            ASSERT_TRUE(res.has_value());
            session_holder = res.value();
          }));
  ASSERT_NE(session_holder, nullptr);
  EXPECT_EQ(session_holder->GetSessionId(), "session_mptr");

  task_environment_.RunUntilIdle();

  ASSERT_NE(session_holder, nullptr);
  EXPECT_EQ(session_holder->GetSessionId(), "session_mptr");
  EXPECT_EQ(service->GetSession("session_mptr"), session_holder);

  session_holder.ExtractAsDangling()->Close();
  EXPECT_EQ(service->GetSession("session_mptr"), nullptr);
}

TEST_F(TransportServiceImplTest,
       ClientSessionStarterStopsAfterChannelDestroyed) {
  auto channel = std::make_unique<TransportChannelImpl>(
      std::make_unique<UpstreamMessageClient>(
          test_shared_url_loader_factory_,
          identity_test_env_.identity_manager(),
          GURL("https://transport.test/v1:sendSessionMessage"),
          TRAFFIC_ANNOTATION_FOR_TESTS));
  ClientSessionStarter starter(channel.get(),
                               identity_test_env_.identity_manager());

  channel.reset();

  browser_actuator::ControlCommand command;
  command.mutable_close_channel();

  base::test::TestFuture<
      base::expected<TransportSession*, StartClientSessionError>>
      future;
  TransportSession* pending_session = starter.StartClientSession(
      "session_destroyed_channel", PayloadType::kControl, command,
      future.GetCallback());
  EXPECT_EQ(pending_session, nullptr);

  base::expected<TransportSession*, StartClientSessionError> result =
      future.Take();
  ASSERT_FALSE(result.has_value());
  EXPECT_EQ(result.error(), StartClientSessionError::kChannelUnavailable);
}

TEST_F(TransportServiceImplTest,
       StartClientSessionFailsOnDuplicatePendingSessionId) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(kBrowserActuatorChannelEnabled);

  std::unique_ptr<TransportServiceImpl> service =
      CreateService(/*record_sessions=*/false);

  browser_actuator::ControlCommand command;
  command.mutable_close_channel();

  base::test::TestFuture<
      base::expected<TransportSession*, StartClientSessionError>>
      first_future;
  TransportSession* first_pending =
      service->StartClientSession("session_dup_pending", PayloadType::kControl,
                                  command, first_future.GetCallback());
  ASSERT_NE(first_pending, nullptr);
  EXPECT_EQ(service->GetSession("session_dup_pending"), nullptr);

  base::test::TestFuture<
      base::expected<TransportSession*, StartClientSessionError>>
      second_future;
  TransportSession* second_pending =
      service->StartClientSession("session_dup_pending", PayloadType::kControl,
                                  command, second_future.GetCallback());
  EXPECT_EQ(second_pending, nullptr);

  base::expected<TransportSession*, StartClientSessionError> second_result =
      second_future.Take();
  ASSERT_FALSE(second_result.has_value());
  EXPECT_EQ(second_result.error(), StartClientSessionError::kSessionIdConflict);

  test_url_loader_factory_.AddResponse(
      "https://transport.test/v1:sendSessionMessage", "OK", net::HTTP_OK);
  base::expected<TransportSession*, StartClientSessionError> first_result =
      first_future.Take();
  ASSERT_TRUE(first_result.has_value());
  EXPECT_EQ(first_result.value()->GetSessionId(), "session_dup_pending");
}

TEST_F(TransportServiceImplTest,
       StartClientSessionFailsOnCombinedActiveAndPendingLimit) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeaturesAndParameters(
      {{kBrowserActuatorChannelEnabled, {}},
       {kBrowserActuatorProtoStreamTransport,
        {{kMaxTransportSessions.name, "2"}}}},
      {});

  base::test::TestFuture<
      base::expected<TransportSession*, StartClientSessionError>>
      pending_future;
  std::unique_ptr<TransportServiceImpl> service =
      CreateService(/*record_sessions=*/false);
  ASSERT_NE(service->CreateSession("active_1", InitIngressSource::kUnspecified),
            nullptr);

  browser_actuator::ControlCommand command;
  command.mutable_close_channel();

  TransportSession* pending_session =
      service->StartClientSession("pending_1", PayloadType::kControl, command,
                                  pending_future.GetCallback());
  ASSERT_NE(pending_session, nullptr);

  base::test::TestFuture<
      base::expected<TransportSession*, StartClientSessionError>>
      overflow_future;
  TransportSession* overflow_session =
      service->StartClientSession("pending_2", PayloadType::kControl, command,
                                  overflow_future.GetCallback());
  EXPECT_EQ(overflow_session, nullptr);

  base::expected<TransportSession*, StartClientSessionError> overflow_result =
      overflow_future.Take();
  ASSERT_FALSE(overflow_result.has_value());
  EXPECT_EQ(overflow_result.error(),
            StartClientSessionError::kSessionLimitReached);

  pending_session->Close();
}

TEST_F(TransportServiceImplTest,
       StartClientSessionChannelTeardownFailsPendingWithChannelUnavailable) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(kBrowserActuatorChannelEnabled);

  base::test::TestFuture<
      base::expected<TransportSession*, StartClientSessionError>>
      future;
  std::unique_ptr<TransportServiceImpl> service =
      CreateService(/*record_sessions=*/false);

  browser_actuator::ControlCommand command;
  command.mutable_close_channel();

  TransportSession* pending_session = service->StartClientSession(
      "session_teardown", PayloadType::kControl, command, future.GetCallback());
  ASSERT_NE(pending_session, nullptr);

  service->Shutdown();

  base::expected<TransportSession*, StartClientSessionError> result =
      future.Take();
  ASSERT_FALSE(result.has_value());
  EXPECT_EQ(result.error(), StartClientSessionError::kChannelUnavailable);
}

TEST_F(TransportServiceImplTest,
       StartClientSessionFailsWithTransientErrorOnTransientOAuthFailure) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(kBrowserActuatorChannelEnabled);
  identity_test_env_.SetAutomaticIssueOfAccessTokens(false);

  std::unique_ptr<TransportServiceImpl> service =
      CreateService(/*record_sessions=*/false);

  browser_actuator::ControlCommand command;
  command.mutable_close_channel();

  base::test::TestFuture<
      base::expected<TransportSession*, StartClientSessionError>>
      future;
  TransportSession* pending_session = service->StartClientSession(
      "session_transient_oauth", PayloadType::kControl, command,
      future.GetCallback());
  ASSERT_NE(pending_session, nullptr);

  identity_test_env_.WaitForAccessTokenRequestIfNecessaryAndRespondWithError(
      GoogleServiceAuthError::FromConnectionError(net::ERR_TIMED_OUT));

  base::expected<TransportSession*, StartClientSessionError> result =
      future.Take();
  ASSERT_FALSE(result.has_value());
  EXPECT_EQ(result.error(), StartClientSessionError::kTransientError);
  EXPECT_EQ(service->GetSession("session_transient_oauth"), nullptr);
}

TEST_F(TransportServiceImplTest,
       StartClientSessionFailsOnActiveSessionIdConflict) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(kBrowserActuatorChannelEnabled);

  std::unique_ptr<TransportServiceImpl> service =
      CreateService(/*record_sessions=*/false);
  ASSERT_NE(
      service->CreateSession("session_active", InitIngressSource::kUnspecified),
      nullptr);

  browser_actuator::ControlCommand command;
  command.mutable_close_channel();

  base::test::TestFuture<
      base::expected<TransportSession*, StartClientSessionError>>
      future;
  TransportSession* pending = service->StartClientSession(
      "session_active", PayloadType::kControl, command, future.GetCallback());
  EXPECT_EQ(pending, nullptr);

  base::expected<TransportSession*, StartClientSessionError> result =
      future.Take();
  ASSERT_FALSE(result.has_value());
  EXPECT_EQ(result.error(), StartClientSessionError::kSessionIdConflict);
}

class RecordingUpstreamObserver : public TransportMessageObserver {
 public:
  void OnDownstreamMessage(
      std::string_view session_id,
      const browser_actuator::ActuatorDownstreamMessage& message,
      DownstreamDeliveryStatus status) override {}

  void OnUpstreamMessage(
      std::string_view session_id,
      const browser_actuator::ActuatorUpstreamMessage& message,
      int http_response_code) override {
    if (http_response_code == 0) {
      messages_.push_back(message);
    }
  }

  const std::vector<browser_actuator::ActuatorUpstreamMessage>& messages()
      const {
    return messages_;
  }

 private:
  std::vector<browser_actuator::ActuatorUpstreamMessage> messages_;
};

#if !BUILDFLAG(IS_CHROMEOS)
class ResetOnSessionRegisteredObserver
    : public TransportSessionRegistry::Observer {
 public:
  ResetOnSessionRegisteredObserver(signin::IdentityTestEnvironment* env,
                                   std::string_view target_session_id)
      : env_(env), target_session_id_(target_session_id) {}

  void OnSessionRegistered(TransportSession* session) override {
    if (session->GetSessionId() == target_session_id_) {
      env_->ClearPrimaryAccount();
    }
  }

  void OnSessionRemoved(std::string_view session_id) override {}

 private:
  raw_ptr<signin::IdentityTestEnvironment> env_;
  std::string target_session_id_;
};
#endif  // !BUILDFLAG(IS_CHROMEOS)

TEST_F(TransportServiceImplTest,
       StartClientSessionBuffersOutboundMessagesAndFlushesInOrder) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(kBrowserActuatorChannelEnabled);

  std::unique_ptr<TransportServiceImpl> service =
      CreateService(/*record_sessions=*/false);
  auto* channel = static_cast<TransportChannelImpl*>(service->GetChannel());
  ASSERT_NE(channel, nullptr);
  RecordingUpstreamObserver observer;
  base::ScopedObservation<TransportChannelImpl, TransportMessageObserver>
      observation(&observer);
  observation.Observe(channel);

  browser_actuator::ControlCommand init_cmd;
  init_cmd.mutable_start_session_ack();

  base::test::TestFuture<
      base::expected<TransportSession*, StartClientSessionError>>
      future;
  raw_ptr<TransportSession> pending_session = nullptr;
  std::optional<SendUpstreamMessageError> retired_send_error;
  pending_session = service->StartClientSession(
      "session_buf", PayloadType::kControl, init_cmd,
      base::BindLambdaForTesting(
          [&](base::expected<TransportSession*, StartClientSessionError>
                  result) {
            browser_actuator::ControlCommand stale_cmd;
            stale_cmd.mutable_close_channel();
            base::expected<void, SendUpstreamMessageError> stale_send =
                pending_session->SendUpstreamMessage(PayloadType::kControl,
                                                     stale_cmd);
            if (!stale_send.has_value()) {
              retired_send_error = stale_send.error();
            }
            pending_session = nullptr;
            future.SetValue(std::move(result));
          }));
  ASSERT_NE(pending_session, nullptr);

  // Buffer two outbound messages while sequence 1 is still in flight.
  browser_actuator::ControlCommand msg2;
  msg2.mutable_close_channel();
  browser_actuator::ControlCommand msg3;
  msg3.mutable_close_session();
  EXPECT_TRUE(pending_session->SendUpstreamMessage(PayloadType::kControl, msg2)
                  .has_value());
  EXPECT_TRUE(pending_session->SendUpstreamMessage(PayloadType::kControl, msg3)
                  .has_value());

  // Neither buffered message should be dispatched before sequence 1 succeeds.
  task_environment_.RunUntilIdle();
  ASSERT_EQ(observer.messages().size(), 1u);
  EXPECT_EQ(observer.messages()[0].client_sequence_number(), 1);

  // Completing sequence 1 graduates the session and flushes buffered messages
  // in FIFO order as sequence 2 and sequence 3.
  test_url_loader_factory_.AddResponse(
      "https://transport.test/v1:sendSessionMessage", "OK", net::HTTP_OK);
  base::expected<TransportSession*, StartClientSessionError> result =
      future.Take();
  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(retired_send_error, SendUpstreamMessageError::kChannelDisconnected);
  ASSERT_EQ(observer.messages().size(), 3u);
  EXPECT_EQ(observer.messages()[1].client_sequence_number(), 2);
  EXPECT_EQ(observer.messages()[2].client_sequence_number(), 3);

  browser_actuator::ControlCommand parsed2;
  ASSERT_TRUE(parsed2.ParseFromString(
      observer.messages()[1].typed_payloads(0).proto_payload().value()));
  EXPECT_TRUE(parsed2.has_close_channel());

  browser_actuator::ControlCommand parsed3;
  ASSERT_TRUE(parsed3.ParseFromString(
      observer.messages()[2].typed_payloads(0).proto_payload().value()));
  EXPECT_TRUE(parsed3.has_close_session());

  // Subsequent sends on the graduated session continue at sequence 4.
  browser_actuator::ControlCommand msg4;
  msg4.mutable_start_session_ack();
  EXPECT_TRUE(result.value()
                  ->SendUpstreamMessage(PayloadType::kControl, msg4)
                  .has_value());
  ASSERT_EQ(observer.messages().size(), 4u);
  EXPECT_EQ(observer.messages()[3].client_sequence_number(), 4);
}

TEST_F(TransportServiceImplTest,
       StartClientSessionDropsBufferedMessagesOnFailure) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(kBrowserActuatorChannelEnabled);

  std::unique_ptr<TransportServiceImpl> service =
      CreateService(/*record_sessions=*/false);
  auto* channel = static_cast<TransportChannelImpl*>(service->GetChannel());
  ASSERT_NE(channel, nullptr);
  RecordingUpstreamObserver observer;
  base::ScopedObservation<TransportChannelImpl, TransportMessageObserver>
      observation(&observer);
  observation.Observe(channel);

  browser_actuator::ControlCommand command;
  command.mutable_close_channel();

  base::test::TestFuture<
      base::expected<TransportSession*, StartClientSessionError>>
      future;
  raw_ptr<TransportSession> pending_session = nullptr;
  std::optional<SendUpstreamMessageError> retired_send_error;
  pending_session = service->StartClientSession(
      "session_fail_buf", PayloadType::kControl, command,
      base::BindLambdaForTesting(
          [&](base::expected<TransportSession*, StartClientSessionError>
                  result) {
            base::expected<void, SendUpstreamMessageError> stale_send =
                pending_session->SendUpstreamMessage(PayloadType::kControl,
                                                     command);
            if (!stale_send.has_value()) {
              retired_send_error = stale_send.error();
            }
            pending_session = nullptr;
            future.SetValue(std::move(result));
          }));
  ASSERT_NE(pending_session, nullptr);
  EXPECT_TRUE(
      pending_session->SendUpstreamMessage(PayloadType::kControl, command)
          .has_value());

  test_url_loader_factory_.AddResponse(
      "https://transport.test/v1:sendSessionMessage", "Error",
      net::HTTP_INTERNAL_SERVER_ERROR);
  base::expected<TransportSession*, StartClientSessionError> result =
      future.Take();
  ASSERT_FALSE(result.has_value());
  EXPECT_EQ(retired_send_error, SendUpstreamMessageError::kChannelDisconnected);
  EXPECT_EQ(result.error(), StartClientSessionError::kTransientError);

  // Only sequence 1 was sent; the buffered message was dropped on failure.
  EXPECT_EQ(observer.messages().size(), 1u);
}

TEST_F(TransportServiceImplTest,
       StartClientSessionDropsBufferedMessagesOnClose) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(kBrowserActuatorChannelEnabled);

  std::unique_ptr<TransportServiceImpl> service =
      CreateService(/*record_sessions=*/false);
  auto* channel = static_cast<TransportChannelImpl*>(service->GetChannel());
  ASSERT_NE(channel, nullptr);
  RecordingUpstreamObserver observer;
  base::ScopedObservation<TransportChannelImpl, TransportMessageObserver>
      observation(&observer);
  observation.Observe(channel);

  browser_actuator::ControlCommand init_cmd;
  init_cmd.mutable_start_session_ack();

  bool callback_run = false;
  TransportSession* pending_session = service->StartClientSession(
      "session_close_buf", PayloadType::kControl, init_cmd,
      base::BindLambdaForTesting(
          [&callback_run](
              base::expected<TransportSession*, StartClientSessionError>) {
            callback_run = true;
          }));
  ASSERT_NE(pending_session, nullptr);

  browser_actuator::ControlCommand buffered_cmd;
  buffered_cmd.mutable_close_channel();
  EXPECT_TRUE(
      pending_session->SendUpstreamMessage(PayloadType::kControl, buffered_cmd)
          .has_value());

  pending_session->Close();
  EXPECT_EQ(
      pending_session->SendUpstreamMessage(PayloadType::kControl, buffered_cmd)
          .error(),
      SendUpstreamMessageError::kChannelDisconnected);
  EXPECT_EQ(service->GetSession("session_close_buf"), nullptr);

  test_url_loader_factory_.AddResponse(
      "https://transport.test/v1:sendSessionMessage", "OK", net::HTTP_OK);
  task_environment_.RunUntilIdle();

  EXPECT_FALSE(callback_run);
  // Sequence 1 succeeded after `Close()`, so only the teardown `CloseSession`
  // message (sequence 2) is sent; the buffered `close_channel` was dropped.
  ASSERT_EQ(observer.messages().size(), 2u);
  EXPECT_EQ(observer.messages()[0].client_sequence_number(), 1);
  EXPECT_EQ(observer.messages()[1].client_sequence_number(), 2);
  browser_actuator::ControlCommand teardown_cmd;
  ASSERT_TRUE(teardown_cmd.ParseFromString(
      observer.messages()[1].typed_payloads(0).proto_payload().value()));
  EXPECT_TRUE(teardown_cmd.has_close_session());
  EXPECT_FALSE(teardown_cmd.has_close_channel());
  EXPECT_EQ(service->GetSession("session_close_buf"), nullptr);
}

TEST_F(TransportServiceImplTest,
       StartClientSessionRejectsOutboundMessagesWhenBufferFull) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(kBrowserActuatorChannelEnabled);

  base::test::TestFuture<
      base::expected<TransportSession*, StartClientSessionError>>
      future;
  std::unique_ptr<TransportServiceImpl> service =
      CreateService(/*record_sessions=*/false);

  browser_actuator::ControlCommand command;
  command.mutable_close_channel();

  TransportSession* pending_session = service->StartClientSession(
      "session_full", PayloadType::kControl, command, future.GetCallback());
  ASSERT_NE(pending_session, nullptr);

  for (size_t i = 0;
       i < PendingTransportSessionImpl::kMaxBufferedOutboundMessages; ++i) {
    EXPECT_TRUE(
        pending_session->SendUpstreamMessage(PayloadType::kControl, command)
            .has_value());
  }
  EXPECT_EQ(pending_session->SendUpstreamMessage(PayloadType::kControl, command)
                .error(),
            SendUpstreamMessageError::kBufferFull);
}

#if !BUILDFLAG(IS_CHROMEOS)
TEST_F(TransportServiceImplTest,
       StartClientSessionHandlesSessionResetDuringGraduationFlush) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(kBrowserActuatorChannelEnabled);

  std::unique_ptr<TransportServiceImpl> service =
      CreateService(/*record_sessions=*/false);
  TransportSessionRegistry* registry =
      service->GetChannel()->GetSessionRegistry();
  ASSERT_NE(registry, nullptr);

  ResetOnSessionRegisteredObserver observer(&identity_test_env_,
                                            "session_reset_flush");
  base::ScopedObservation<TransportSessionRegistry,
                          TransportSessionRegistry::Observer>
      observation(&observer);
  observation.Observe(registry);

  browser_actuator::ControlCommand command;
  command.mutable_close_channel();

  base::test::TestFuture<
      base::expected<TransportSession*, StartClientSessionError>>
      future;
  TransportSession* pending_session =
      service->StartClientSession("session_reset_flush", PayloadType::kControl,
                                  command, future.GetCallback());
  ASSERT_NE(pending_session, nullptr);
  EXPECT_TRUE(
      pending_session->SendUpstreamMessage(PayloadType::kControl, command)
          .has_value());

  test_url_loader_factory_.AddResponse(
      "https://transport.test/v1:sendSessionMessage", "OK", net::HTTP_OK);
  base::expected<TransportSession*, StartClientSessionError> result =
      future.Take();
  ASSERT_FALSE(result.has_value());
  EXPECT_EQ(result.error(), StartClientSessionError::kChannelUnavailable);
  EXPECT_EQ(service->GetSession("session_reset_flush"), nullptr);
}
#endif  // !BUILDFLAG(IS_CHROMEOS)

TEST_F(TransportServiceImplTest,
       WakeSessionCreatesSessionAndSendsStartSessionAck) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(kBrowserActuatorChannelEnabled);

  std::unique_ptr<TransportServiceImpl> service =
      CreateService(/*record_sessions=*/false);
  auto* channel = static_cast<TransportChannelImpl*>(service->GetChannel());
  ASSERT_NE(channel, nullptr);
  RecordingUpstreamObserver observer;
  base::ScopedObservation<TransportChannelImpl, TransportMessageObserver>
      observation(&observer);
  observation.Observe(channel);
  base::HistogramTester histogram_tester;

  TransportSession* session =
      service->WakeSession("wake_session_1", InitIngressSource::kFcmPush);
  ASSERT_NE(session, nullptr);
  EXPECT_EQ(session->GetSessionId(), "wake_session_1");
  EXPECT_EQ(service->GetSession("wake_session_1"), session);

  histogram_tester.ExpectUniqueSample("StreamTransport.InitIngressSource",
                                      InitIngressSource::kFcmPush, 1);
  histogram_tester.ExpectUniqueSample(
      "StreamTransport.Downstream.ControlCommand",
      DownstreamControlCommand::kStartSession, 1);

  ASSERT_EQ(observer.messages().size(), 1u);
  EXPECT_EQ(observer.messages()[0].session_id(), "wake_session_1");
  EXPECT_EQ(observer.messages()[0].client_sequence_number(), 1);
  browser_actuator::ControlCommand parsed_ack;
  ASSERT_TRUE(parsed_ack.ParseFromString(
      observer.messages()[0].typed_payloads(0).proto_payload().value()));
  EXPECT_TRUE(parsed_ack.has_start_session_ack());
}

class TransportServiceImplMockTimeTest : public TransportServiceImplTest {
 protected:
  TransportServiceImplMockTimeTest()
      : TransportServiceImplTest(
            base::test::TaskEnvironment::TimeSource::MOCK_TIME) {}
};

TEST_F(TransportServiceImplMockTimeTest,
       WakeSessionReturnsExistingSessionWithoutAckOrRefreshWhenActive) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(kBrowserActuatorChannelEnabled);

  std::unique_ptr<TransportServiceImpl> service =
      CreateService(/*record_sessions=*/false);
  auto* channel = static_cast<TransportChannelImpl*>(service->GetChannel());
  ASSERT_NE(channel, nullptr);
  RecordingUpstreamObserver observer;
  base::ScopedObservation<TransportChannelImpl, TransportMessageObserver>
      observation(&observer);
  observation.Observe(channel);
  base::HistogramTester histogram_tester;

  TransportSession* first =
      service->WakeSession("wake_dup", InitIngressSource::kUnspecified);
  ASSERT_NE(first, nullptr);
  ASSERT_EQ(observer.messages().size(), 1u);
  EXPECT_EQ(observer.messages()[0].client_sequence_number(), 1);

  // Advance below the idle TTL; waking again returns the existing session
  // without emitting another `StartSessionAck` or refreshing activity.
  const base::TimeDelta step = kTransportSessionIdleTimeout.Get() * 2 / 3;
  task_environment_.FastForwardBy(step);
  EXPECT_EQ(service->WakeSession("wake_dup", InitIngressSource::kUnspecified),
            first);
  ASSERT_EQ(observer.messages().size(), 1u);
  histogram_tester.ExpectTotalCount("StreamTransport.InitIngressSource", 1);

  // Advance another step so total elapsed time exceeds the idle TTL. Because
  // the repeat wake did not refresh activity, the session is evicted and
  // recreated as a fresh session.
  task_environment_.FastForwardBy(step);
  TransportSession* recreated =
      service->WakeSession("wake_dup", InitIngressSource::kUnspecified);
  ASSERT_NE(recreated, nullptr);
  EXPECT_EQ(service->GetSession("wake_dup"), recreated);
  ASSERT_EQ(observer.messages().size(), 2u);
  EXPECT_EQ(observer.messages()[1].client_sequence_number(), 1);
  browser_actuator::ControlCommand parsed_ack;
  ASSERT_TRUE(parsed_ack.ParseFromString(
      observer.messages()[1].typed_payloads(0).proto_payload().value()));
  EXPECT_TRUE(parsed_ack.has_start_session_ack());
  histogram_tester.ExpectTotalCount("StreamTransport.InitIngressSource", 2);
}

TEST_F(TransportServiceImplMockTimeTest,
       WakeSessionEvictsExpiredIdleSessionAndRecreatesIt) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(kBrowserActuatorChannelEnabled);

  std::unique_ptr<TransportServiceImpl> service =
      CreateService(/*record_sessions=*/false);
  auto* channel = static_cast<TransportChannelImpl*>(service->GetChannel());
  ASSERT_NE(channel, nullptr);
  RecordingUpstreamObserver observer;
  base::ScopedObservation<TransportChannelImpl, TransportMessageObserver>
      observation(&observer);
  observation.Observe(channel);
  base::HistogramTester histogram_tester;

  ASSERT_NE(service->WakeSession("wake_idle", InitIngressSource::kFcmPush),
            nullptr);
  ASSERT_EQ(observer.messages().size(), 1u);
  EXPECT_EQ(observer.messages()[0].client_sequence_number(), 1);

  // Advance past the default 30-minute idle timeout so the session expires.
  task_environment_.FastForwardBy(kTransportSessionIdleTimeout.Get());

  TransportSession* second =
      service->WakeSession("wake_idle", InitIngressSource::kFcmPush);
  ASSERT_NE(second, nullptr);
  EXPECT_EQ(service->GetSession("wake_idle"), second);
  histogram_tester.ExpectUniqueSample("StreamTransport.InitIngressSource",
                                      InitIngressSource::kFcmPush, 2);

  // The recreated session starts with a fresh client sequence number of 1.
  ASSERT_EQ(observer.messages().size(), 2u);
  EXPECT_EQ(observer.messages()[1].client_sequence_number(), 1);
  browser_actuator::ControlCommand parsed_ack;
  ASSERT_TRUE(parsed_ack.ParseFromString(
      observer.messages()[1].typed_payloads(0).proto_payload().value()));
  EXPECT_TRUE(parsed_ack.has_start_session_ack());
}

TEST_F(TransportServiceImplMockTimeTest,
       WakeSessionWithAliasedSessionIdSafeAcrossIdleEviction) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(kBrowserActuatorChannelEnabled);

  std::unique_ptr<TransportServiceImpl> service =
      CreateService(/*record_sessions=*/false);
  TransportSession* existing =
      service->CreateSession("wake_aliased_idle", InitIngressSource::kGlic);
  ASSERT_NE(existing, nullptr);
  const std::string_view aliased_id = existing->GetSessionId();

  // Expire `existing`, then pass its own `GetSessionId()` `std::string_view`
  // into `WakeSession()`. `EvictIdleSessions()` destroys `existing`, so
  // `WakeSession()` must have copied the ID beforehand.
  task_environment_.FastForwardBy(kTransportSessionIdleTimeout.Get());
  TransportSession* session =
      service->WakeSession(aliased_id, InitIngressSource::kGlic);
  ASSERT_NE(session, nullptr);
  EXPECT_EQ(session->GetSessionId(), "wake_aliased_idle");
  EXPECT_EQ(service->GetSession("wake_aliased_idle"), session);
}

TEST_F(TransportServiceImplTest, WakeSessionAcceptsMaxLengthAndOpaqueUtf8) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(kBrowserActuatorChannelEnabled);

  std::unique_ptr<TransportServiceImpl> service =
      CreateService(/*record_sessions=*/false);

  const std::string max_id(kMaxSessionIdLength, 'a');
  for (std::string_view opaque_id :
       {std::string_view(max_id), std::string_view("has space"),
        std::string_view("has\ttab"), std::string_view("has\nnewline"),
        std::string_view("has\x7f"
                         "del"),
        std::string_view("has_utf8_\xc3\xa9"), std::string_view("!~")}) {
    SCOPED_TRACE(opaque_id);
    TransportSession* session =
        service->WakeSession(opaque_id, InitIngressSource::kUnspecified);
    ASSERT_NE(session, nullptr);
    EXPECT_EQ(service->GetSession(opaque_id), session);
  }
}

TEST_F(TransportServiceImplTest, WakeSessionRejectsInvalidSessionId) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(kBrowserActuatorChannelEnabled);

  std::unique_ptr<TransportServiceImpl> service =
      CreateService(/*record_sessions=*/false);

  const std::string too_long_id(kMaxSessionIdLength + 1, 'a');
  for (std::string_view bad_id :
       {std::string_view(""), std::string_view(too_long_id),
        std::string_view("has\x80utf8"), std::string_view("\xff")}) {
    SCOPED_TRACE(bad_id);
    EXPECT_EQ(service->WakeSession(bad_id, InitIngressSource::kUnspecified),
              nullptr);
  }
}

TEST_F(TransportServiceImplTest, WakeSessionFailsWhenChannelDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(kBrowserActuatorChannelEnabled);
  std::unique_ptr<TransportServiceImpl> disabled_service =
      CreateService(/*record_sessions=*/false);
  EXPECT_EQ(disabled_service->WakeSession("wake_disabled",
                                          InitIngressSource::kUnspecified),
            nullptr);
}

TEST_F(TransportServiceImplTest, WakeSessionFailsAfterShutdown) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(kBrowserActuatorChannelEnabled);
  std::unique_ptr<TransportServiceImpl> service =
      CreateService(/*record_sessions=*/false);
  service->Shutdown();
  EXPECT_EQ(
      service->WakeSession("wake_shutdown", InitIngressSource::kUnspecified),
      nullptr);
}

TEST_F(TransportServiceImplTest, WakeSessionFailsWhenNotSignedIn) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(kBrowserActuatorChannelEnabled);

  signin::IdentityTestEnvironment signed_out_identity_env(
      &test_url_loader_factory_);
  TransportServiceConfig config;
  config.watch_sessions_endpoint =
      GURL("https://transport.test/v1:watchSessions");
  config.send_session_message_endpoint =
      GURL("https://transport.test/v1:sendSessionMessage");
  TransportServiceImpl signed_out_service(
      test_shared_url_loader_factory_,
      signed_out_identity_env.identity_manager(), config);

  EXPECT_EQ(signed_out_service.WakeSession("wake_signed_out",
                                           InitIngressSource::kUnspecified),
            nullptr);
  EXPECT_EQ(signed_out_service.GetSession("wake_signed_out"), nullptr);

#if !BUILDFLAG(IS_CHROMEOS)
  std::unique_ptr<TransportServiceImpl> cleared_service =
      CreateService(/*record_sessions=*/false);
  identity_test_env_.ClearPrimaryAccount();
  EXPECT_EQ(cleared_service->WakeSession("wake_after_signout",
                                         InitIngressSource::kUnspecified),
            nullptr);
#endif  // !BUILDFLAG(IS_CHROMEOS)
}

TEST_F(TransportServiceImplTest, WakeSessionFailsWhenSessionLimitReached) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeaturesAndParameters(
      {{kBrowserActuatorChannelEnabled, {}},
       {kBrowserActuatorProtoStreamTransport,
        {{kMaxTransportSessions.name, "1"}}}},
      {});

  std::unique_ptr<TransportServiceImpl> service =
      CreateService(/*record_sessions=*/false);
  TransportSession* existing =
      service->CreateSession("active_1", InitIngressSource::kUnspecified);
  ASSERT_NE(existing, nullptr);

  EXPECT_EQ(
      service->WakeSession("wake_overflow", InitIngressSource::kUnspecified),
      nullptr);
  EXPECT_EQ(service->GetSession("wake_overflow"), nullptr);

  // Waking the already-active session remains idempotent at capacity.
  EXPECT_EQ(service->WakeSession("active_1", InitIngressSource::kUnspecified),
            existing);
}

#if !BUILDFLAG(IS_CHROMEOS)
TEST_F(TransportServiceImplTest,
       WakeSessionHandlesSessionResetDuringRegistration) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(kBrowserActuatorChannelEnabled);

  std::unique_ptr<TransportServiceImpl> service =
      CreateService(/*record_sessions=*/false);
  TransportSessionRegistry* registry =
      service->GetChannel()->GetSessionRegistry();
  ASSERT_NE(registry, nullptr);

  ResetOnSessionRegisteredObserver observer(&identity_test_env_,
                                            "wake_reset_on_register");
  base::ScopedObservation<TransportSessionRegistry,
                          TransportSessionRegistry::Observer>
      observation(&observer);
  observation.Observe(registry);

  EXPECT_EQ(service->WakeSession("wake_reset_on_register",
                                 InitIngressSource::kUnspecified),
            nullptr);
  EXPECT_EQ(service->GetSession("wake_reset_on_register"), nullptr);
}
#endif  // !BUILDFLAG(IS_CHROMEOS)

TEST_F(TransportServiceImplMockTimeTest,
       WakeSessionReturnsExistingSessionAfterDownstreamStreamMessage) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(kBrowserActuatorChannelEnabled);

  std::unique_ptr<TransportServiceImpl> service =
      CreateService(/*record_sessions=*/false);
  auto* channel = static_cast<TransportChannelImpl*>(service->GetChannel());
  ASSERT_NE(channel, nullptr);
  RecordingUpstreamObserver observer;
  base::ScopedObservation<TransportChannelImpl, TransportMessageObserver>
      observation(&observer);
  observation.Observe(channel);

  TransportSession* first =
      service->WakeSession("wake_stream", InitIngressSource::kGlic);
  ASSERT_NE(first, nullptr);
  ASSERT_EQ(observer.messages().size(), 1u);

  // Deliver a downstream stream message (`sequence_number = 1`), setting
  // `stream_message_seen_ = true` and advancing the sequencer past 0.
  TransportSessionImpl* session_impl =
      channel->session_registry()->GetSessionImpl("wake_stream");
  ASSERT_NE(session_impl, nullptr);
  browser_actuator::ActuatorDownstreamMessage downstream_msg;
  downstream_msg.set_session_id("wake_stream");
  downstream_msg.set_sequence_number(1);
  ASSERT_TRUE(session_impl->ProcessDownstreamMessage(std::move(downstream_msg))
                  .has_value());

  // Advance below idle TTL and wake again: must return the existing session
  // directly without invoking `OnWakeMessage()`, emitting another
  // `StartSessionAck`, or refreshing `last_activity_time_`.
  const base::TimeDelta step = kTransportSessionIdleTimeout.Get() * 2 / 3;
  task_environment_.FastForwardBy(step);
  EXPECT_EQ(service->WakeSession("wake_stream", InitIngressSource::kGlic),
            first);
  ASSERT_EQ(observer.messages().size(), 1u);

  task_environment_.FastForwardBy(step);
  channel->session_registry()->EvictIdleSessions();
  EXPECT_EQ(service->GetSession("wake_stream"), nullptr);
}

using TransportServiceImplDeathTest = TransportServiceImplTest;

TEST_F(TransportServiceImplDeathTest,
       WakeSessionChecksAgainstLocalChromeIngest) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(kBrowserActuatorChannelEnabled);

  std::unique_ptr<TransportServiceImpl> service =
      CreateService(/*record_sessions=*/false);
  EXPECT_CHECK_DEATH(service->WakeSession(
      "wake_client_ingress", InitIngressSource::kLocalChromeIngest));
}

class UpstreamResponseWaiter : public TransportMessageObserver {
 public:
  UpstreamResponseWaiter(std::string target_session_id, int64_t target_seq)
      : target_session_id_(std::move(target_session_id)),
        target_seq_(target_seq) {}

  void OnDownstreamMessage(
      std::string_view session_id,
      const browser_actuator::ActuatorDownstreamMessage& message,
      DownstreamDeliveryStatus status) override {}

  void OnUpstreamMessage(
      std::string_view session_id,
      const browser_actuator::ActuatorUpstreamMessage& message,
      int http_response_code) override {
    if (http_response_code != 0 && session_id == target_session_id_ &&
        message.client_sequence_number() == target_seq_ && !future_.IsReady()) {
      future_.SetValue(http_response_code);
    }
  }

  int Wait() { return future_.Take(); }

 private:
  std::string target_session_id_;
  int64_t target_seq_;
  base::test::TestFuture<int> future_;
};

class FakeActuationDecodingFactory : public TransportHandlerFactory {
 public:
  FactoryId GetFactoryId() const override { return FactoryId::kActuation; }
  std::vector<PayloadType> GetSupportedPayloadTypes() const override {
    return {PayloadType::kActuation};
  }
  std::unique_ptr<TransportHandler> OnNewSession(
      TransportSession* session) override {
    return nullptr;
  }
  std::optional<base::DictValue> DecodePayloadForDiagnostics(
      PayloadType payload_type, MessageDirection direction,
      std::string_view type_url,
      std::string_view serialized_payload) const override {
    ++decode_calls_;
    base::DictValue dict;
    dict.Set("decoded_len", static_cast<int>(serialized_payload.size()));
    return dict;
  }

  int decode_calls() const { return decode_calls_; }

 private:
  mutable int decode_calls_ = 0;
};

TEST_F(TransportServiceImplTest,
       StartClientSessionRecordsGraduatedStartIndependentlyFromStreamRecorder) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(kBrowserActuatorChannelEnabled);

  std::unique_ptr<TransportServiceImpl> service =
      CreateService(/*record_sessions=*/true);
  auto* channel = static_cast<TransportChannelImpl*>(service->GetChannel());
  ASSERT_NE(channel, nullptr);
  FakeActuationDecodingFactory decoding_factory;
  channel->GetHandlerFactoryRegistry()->RegisterFactory(&decoding_factory);
  SessionStreamRecorderFactory* stream_factory =
      service->GetStreamRecorderFactory();
  ClientSessionStartRecorder* start_recorder =
      service->GetClientSessionStartRecorder();
  ASSERT_NE(stream_factory, nullptr);
  ASSERT_NE(start_recorder, nullptr);

  browser_actuator::ControlCommand init_cmd;
  init_cmd.mutable_start_session_ack();

  base::test::TestFuture<
      base::expected<TransportSession*, StartClientSessionError>>
      future;
  TransportSession* pending = service->StartClientSession(
      "session_grad", PayloadType::kActuation, init_cmd, future.GetCallback());
  ASSERT_NE(pending, nullptr);

  // Buffer an outbound message on the pending handle while seq=1 is in flight;
  // it flushes as seq=2 once the session graduates.
  browser_actuator::ControlCommand buffered_cmd;
  buffered_cmd.mutable_close_channel();
  ASSERT_TRUE(pending->SendUpstreamMessage(PayloadType::kControl, buffered_cmd)
                  .has_value());

  // While seq=1 is in flight, ClientSessionStartRecorder records it as Pending
  // while SessionStreamRecorderFactory has no sessions yet.
  std::vector<ClientSessionStartSnapshot> pending_starts =
      start_recorder->GetAllStarts(/*max_message_bytes=*/4096);
  ASSERT_EQ(pending_starts.size(), 1u);
  EXPECT_EQ(pending_starts[0].session_id, "session_grad");
  EXPECT_EQ(pending_starts[0].status, ClientSessionStartStatus::kPending);
  EXPECT_EQ(pending_starts[0].http_response_code, 0);
  EXPECT_GE(decoding_factory.decode_calls(), 1);
  EXPECT_THAT(pending_starts[0].events[0].message,
              testing::HasSubstr("decoded_len"));
  EXPECT_TRUE(
      stream_factory
          ->GetAllSessions(/*max_events=*/10, /*max_message_bytes=*/4096)
          .empty());

  UpstreamResponseWaiter seq2_waiter("session_grad", /*target_seq=*/2);
  base::ScopedObservation<TransportChannelImpl, TransportMessageObserver>
      observation(&seq2_waiter);
  observation.Observe(channel);

  test_url_loader_factory_.AddResponse(
      "https://transport.test/v1:sendSessionMessage", "OK", net::HTTP_OK);
  base::expected<TransportSession*, StartClientSessionError> result =
      future.Take();
  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(seq2_waiter.Wait(), net::HTTP_OK);
  observation.Reset();

  std::vector<ClientSessionStartSnapshot> graduated_starts =
      start_recorder->GetAllStarts(/*max_message_bytes=*/4096);
  ASSERT_EQ(graduated_starts.size(), 1u);
  EXPECT_EQ(graduated_starts[0].session_id, "session_grad");
  EXPECT_EQ(graduated_starts[0].status, ClientSessionStartStatus::kGraduated);
  EXPECT_EQ(graduated_starts[0].http_response_code, net::HTTP_OK);
  EXPECT_TRUE(graduated_starts[0].completed_wall_time.has_value());
  ASSERT_EQ(graduated_starts[0].events.size(), 1u);
  EXPECT_EQ(graduated_starts[0].events[0].http_response_code, net::HTTP_OK);

  std::vector<SessionSnapshot> stream_sessions = stream_factory->GetAllSessions(
      /*max_events=*/10, /*max_message_bytes=*/4096);
  ASSERT_EQ(stream_sessions.size(), 1u);
  EXPECT_EQ(stream_sessions[0].session_id, "session_grad");
  ASSERT_EQ(stream_sessions[0].events.size(), 1u);
  EXPECT_THAT(stream_sessions[0].events[0].message,
              testing::HasSubstr("close_channel"));

  // Shutdown clears both recorders.
  service->Shutdown();
  EXPECT_TRUE(start_recorder->GetAllStarts(/*max_message_bytes=*/4096).empty());
}

TEST_F(TransportServiceImplTest,
       StartClientSessionRecordsAbortedStartsOnHttpAndNetworkErrors) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(kBrowserActuatorChannelEnabled);

  std::unique_ptr<TransportServiceImpl> service =
      CreateService(/*record_sessions=*/true);
  SessionStreamRecorderFactory* stream_factory =
      service->GetStreamRecorderFactory();
  ClientSessionStartRecorder* start_recorder =
      service->GetClientSessionStartRecorder();
  ASSERT_NE(stream_factory, nullptr);
  ASSERT_NE(start_recorder, nullptr);

  browser_actuator::ControlCommand command;
  command.mutable_close_channel();

  // 1. HTTP 409 conflict.
  test_url_loader_factory_.AddResponse(
      "https://transport.test/v1:sendSessionMessage", "Conflict",
      net::HTTP_CONFLICT);
  base::test::TestFuture<
      base::expected<TransportSession*, StartClientSessionError>>
      conflict_future;
  ASSERT_NE(service->StartClientSession("session_409", PayloadType::kControl,
                                        command, conflict_future.GetCallback()),
            nullptr);
  base::expected<TransportSession*, StartClientSessionError> conflict_result =
      conflict_future.Take();
  ASSERT_FALSE(conflict_result.has_value());
  EXPECT_EQ(conflict_result.error(),
            StartClientSessionError::kSessionIdConflict);

  // 2. HTTP 503 service unavailable.
  test_url_loader_factory_.ClearResponses();
  test_url_loader_factory_.AddResponse(
      "https://transport.test/v1:sendSessionMessage", "Unavailable",
      net::HTTP_SERVICE_UNAVAILABLE);
  base::test::TestFuture<
      base::expected<TransportSession*, StartClientSessionError>>
      unavail_future;
  ASSERT_NE(service->StartClientSession("session_503", PayloadType::kControl,
                                        command, unavail_future.GetCallback()),
            nullptr);
  base::expected<TransportSession*, StartClientSessionError> unavail_result =
      unavail_future.Take();
  ASSERT_FALSE(unavail_result.has_value());
  EXPECT_EQ(unavail_result.error(), StartClientSessionError::kTransientError);

  // 3. Network error (-1).
  test_url_loader_factory_.ClearResponses();
  test_url_loader_factory_.AddResponse(
      GURL("https://transport.test/v1:sendSessionMessage"),
      network::mojom::URLResponseHead::New(), "",
      network::URLLoaderCompletionStatus(net::ERR_FAILED));
  base::test::TestFuture<
      base::expected<TransportSession*, StartClientSessionError>>
      net_err_future;
  ASSERT_NE(
      service->StartClientSession("session_net_err", PayloadType::kControl,
                                  command, net_err_future.GetCallback()),
      nullptr);
  base::expected<TransportSession*, StartClientSessionError> net_err_result =
      net_err_future.Take();
  ASSERT_FALSE(net_err_result.has_value());
  EXPECT_EQ(net_err_result.error(), StartClientSessionError::kTransientError);

  // Stream session recorder was untouched because no session registered.
  EXPECT_TRUE(
      stream_factory
          ->GetAllSessions(/*max_events=*/10, /*max_message_bytes=*/4096)
          .empty());

  std::vector<ClientSessionStartSnapshot> starts =
      start_recorder->GetAllStarts(/*max_message_bytes=*/4096);
  ASSERT_EQ(starts.size(), 3u);
  EXPECT_EQ(starts[0].session_id, "session_net_err");
  EXPECT_EQ(starts[0].status, ClientSessionStartStatus::kAborted);
  EXPECT_EQ(starts[0].http_response_code, -1);

  EXPECT_EQ(starts[1].session_id, "session_503");
  EXPECT_EQ(starts[1].status, ClientSessionStartStatus::kAborted);
  EXPECT_EQ(starts[1].http_response_code, net::HTTP_SERVICE_UNAVAILABLE);

  EXPECT_EQ(starts[2].session_id, "session_409");
  EXPECT_EQ(starts[2].status, ClientSessionStartStatus::kAborted);
  EXPECT_EQ(starts[2].http_response_code, net::HTTP_CONFLICT);

#if !BUILDFLAG(IS_CHROMEOS)
  // Clearing the primary account clears recorded client starts.
  identity_test_env_.ClearPrimaryAccount();
  EXPECT_TRUE(start_recorder->GetAllStarts(/*max_message_bytes=*/4096).empty());
#endif  // !BUILDFLAG(IS_CHROMEOS)
}

TEST_F(TransportServiceImplTest,
       StartClientSessionRecordsPost2xxCancelledAbortAndRetry) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(kBrowserActuatorChannelEnabled);

  std::unique_ptr<TransportServiceImpl> service =
      CreateService(/*record_sessions=*/true);
  ClientSessionStartRecorder* start_recorder =
      service->GetClientSessionStartRecorder();
  ASSERT_NE(start_recorder, nullptr);

  auto* channel = static_cast<TransportChannelImpl*>(service->GetChannel());
  ASSERT_NE(channel, nullptr);
  UpstreamResponseWaiter cleanup_waiter("session_cancel_retry",
                                        /*target_seq=*/2);
  base::ScopedObservation<TransportChannelImpl, TransportMessageObserver>
      observation(&cleanup_waiter);
  observation.Observe(channel);

  browser_actuator::ControlCommand command;
  command.mutable_close_channel();

  test_url_loader_factory_.AddResponse(
      "https://transport.test/v1:sendSessionMessage", "OK", net::HTTP_OK);
  base::test::TestFuture<
      base::expected<TransportSession*, StartClientSessionError>>
      cancelled_future;
  TransportSession* pending =
      service->StartClientSession("session_cancel_retry", PayloadType::kControl,
                                  command, cancelled_future.GetCallback());
  ASSERT_NE(pending, nullptr);
  pending->Close();
  EXPECT_EQ(cleanup_waiter.Wait(), net::HTTP_OK);

  base::test::TestFuture<
      base::expected<TransportSession*, StartClientSessionError>>
      retry_future;
  ASSERT_NE(
      service->StartClientSession("session_cancel_retry", PayloadType::kControl,
                                  command, retry_future.GetCallback()),
      nullptr);
  ASSERT_TRUE(retry_future.Take().has_value());

  std::vector<ClientSessionStartSnapshot> starts =
      start_recorder->GetAllStarts(/*max_message_bytes=*/4096);
  ASSERT_EQ(starts.size(), 2u);
  EXPECT_EQ(starts[0].session_id, "session_cancel_retry");
  EXPECT_EQ(starts[0].status, ClientSessionStartStatus::kGraduated);
  EXPECT_EQ(starts[0].http_response_code, net::HTTP_OK);
  ASSERT_EQ(starts[0].events.size(), 1u);

  EXPECT_EQ(starts[1].session_id, "session_cancel_retry");
  EXPECT_EQ(starts[1].status, ClientSessionStartStatus::kAborted);
  EXPECT_EQ(starts[1].http_response_code, net::HTTP_OK);
  ASSERT_EQ(starts[1].events.size(), 2u);
  EXPECT_EQ(starts[1].events[0].http_response_code, net::HTTP_OK);
  EXPECT_EQ(starts[1].events[1].http_response_code, net::HTTP_OK);
  EXPECT_THAT(starts[1].events[1].message, testing::HasSubstr("close_session"));
}

TEST_F(TransportServiceImplTest,
       StartClientSessionRecordsPost2xxSessionLimitReachedAbort) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(kBrowserActuatorChannelEnabled);

  std::unique_ptr<TransportServiceImpl> service =
      CreateService(/*record_sessions=*/true);
  ClientSessionStartRecorder* start_recorder =
      service->GetClientSessionStartRecorder();
  ASSERT_NE(start_recorder, nullptr);

  auto* channel = static_cast<TransportChannelImpl*>(service->GetChannel());
  ASSERT_NE(channel, nullptr);
  UpstreamResponseWaiter cleanup_waiter("session_limit_post2xx",
                                        /*target_seq=*/2);
  base::ScopedObservation<TransportChannelImpl, TransportMessageObserver>
      observation(&cleanup_waiter);
  observation.Observe(channel);

  browser_actuator::ControlCommand command;
  command.mutable_close_channel();

  base::test::TestFuture<
      base::expected<TransportSession*, StartClientSessionError>>
      limit_future;
  ASSERT_NE(service->StartClientSession("session_limit_post2xx",
                                        PayloadType::kControl, command,
                                        limit_future.GetCallback()),
            nullptr);

  // Fill remaining session capacity while seq=1 is in flight.
  const size_t max_sessions =
      base::checked_cast<size_t>(kMaxTransportSessions.Get());
  for (size_t i = 0; i < max_sessions; ++i) {
    ASSERT_NE(service->CreateSession("existing_" + base::NumberToString(i),
                                     InitIngressSource::kUnspecified),
              nullptr);
  }

  test_url_loader_factory_.AddResponse(
      "https://transport.test/v1:sendSessionMessage", "OK", net::HTTP_OK);
  base::expected<TransportSession*, StartClientSessionError> result =
      limit_future.Take();
  ASSERT_FALSE(result.has_value());
  EXPECT_EQ(result.error(), StartClientSessionError::kSessionLimitReached);
  EXPECT_EQ(cleanup_waiter.Wait(), net::HTTP_OK);

  std::vector<ClientSessionStartSnapshot> starts =
      start_recorder->GetAllStarts(/*max_message_bytes=*/4096);
  ASSERT_EQ(starts.size(), 1u);
  EXPECT_EQ(starts[0].session_id, "session_limit_post2xx");
  EXPECT_EQ(starts[0].status, ClientSessionStartStatus::kAborted);
  EXPECT_EQ(starts[0].http_response_code, net::HTTP_OK);
  ASSERT_EQ(starts[0].events.size(), 2u);
  EXPECT_EQ(starts[0].events[0].http_response_code, net::HTTP_OK);
  EXPECT_EQ(starts[0].events[1].http_response_code, net::HTTP_OK);
  EXPECT_THAT(starts[0].events[1].message, testing::HasSubstr("close_session"));
}

#if !BUILDFLAG(IS_CHROMEOS)
TEST_F(TransportServiceImplTest,
       StartClientSessionAccountSwitchClearsInFlightStartAndAllowsReuse) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(kBrowserActuatorChannelEnabled);

  std::unique_ptr<TransportServiceImpl> service =
      CreateService(/*record_sessions=*/true);
  ClientSessionStartRecorder* start_recorder =
      service->GetClientSessionStartRecorder();
  ASSERT_NE(start_recorder, nullptr);

  browser_actuator::ControlCommand command;
  command.mutable_close_channel();

  base::test::TestFuture<
      base::expected<TransportSession*, StartClientSessionError>>
      first_future;
  ASSERT_NE(service->StartClientSession("reused_acct", PayloadType::kControl,
                                        command, first_future.GetCallback()),
            nullptr);
  ASSERT_EQ(start_recorder->GetAllStarts(/*max_message_bytes=*/4096).size(),
            1u);

  // Clear and switch primary account while seq=1 is in flight.
  identity_test_env_.ClearPrimaryAccount();
  EXPECT_TRUE(start_recorder->GetAllStarts(/*max_message_bytes=*/4096).empty());
  identity_test_env_.MakePrimaryAccountAvailable("second@example.com",
                                                 signin::ConsentLevel::kSignin);

  // Immediately reuse the same session_id on the new account before the posted
  // failure callback for the old account runs.
  base::test::TestFuture<
      base::expected<TransportSession*, StartClientSessionError>>
      second_future;
  ASSERT_NE(service->StartClientSession("reused_acct", PayloadType::kControl,
                                        command, second_future.GetCallback()),
            nullptr);

  // Old attempt resolves as unavailable without aborting the new attempt.
  base::expected<TransportSession*, StartClientSessionError> first_result =
      first_future.Take();
  ASSERT_FALSE(first_result.has_value());
  EXPECT_EQ(first_result.error(), StartClientSessionError::kChannelUnavailable);

  std::vector<ClientSessionStartSnapshot> pending_starts =
      start_recorder->GetAllStarts(/*max_message_bytes=*/4096);
  ASSERT_EQ(pending_starts.size(), 1u);
  EXPECT_EQ(pending_starts[0].session_id, "reused_acct");
  EXPECT_EQ(pending_starts[0].status, ClientSessionStartStatus::kPending);

  // New account's start graduates cleanly.
  test_url_loader_factory_.AddResponse(
      "https://transport.test/v1:sendSessionMessage", "OK", net::HTTP_OK);
  ASSERT_TRUE(second_future.Take().has_value());
  std::vector<ClientSessionStartSnapshot> final_starts =
      start_recorder->GetAllStarts(/*max_message_bytes=*/4096);
  ASSERT_EQ(final_starts.size(), 1u);
  EXPECT_EQ(final_starts[0].status, ClientSessionStartStatus::kGraduated);
}
#endif  // !BUILDFLAG(IS_CHROMEOS)

void ExpectUnregisteredClose(
    const browser_actuator::ActuatorUpstreamMessage& msg,
    std::string_view session_id) {
  EXPECT_EQ(msg.session_id(), session_id);
  EXPECT_EQ(msg.client_sequence_number(), 0);
  EXPECT_EQ(msg.resend_attempt(), 0);
  EXPECT_FALSE(msg.has_responding_to_sequence_number());
  ASSERT_EQ(msg.typed_payloads_size(), 1);
  const auto& payload = msg.typed_payloads(0);
  EXPECT_EQ(payload.payload_type(),
            browser_actuator::ACTUATOR_UPSTREAM_PAYLOAD_TYPE_CONTROL_COMMAND);
  EXPECT_EQ(payload.proto_payload().type_url(),
            ExpectedTypeUrl(PayloadType::kControl));
  browser_actuator::ControlCommand cmd;
  ASSERT_TRUE(cmd.ParseFromString(payload.proto_payload().value()));
  EXPECT_TRUE(cmd.has_close_session());
}

TEST_F(TransportServiceImplMockTimeTest,
       ReconnectSessionHandlesActiveUnknownAndExpiredIdleSessions) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(kBrowserActuatorChannelEnabled);
  std::unique_ptr<TransportServiceImpl> service = CreateService(false);
  RecordingUpstreamObserver observer;
  base::ScopedObservation<TransportChannelImpl, TransportMessageObserver> obs(
      &observer);
  obs.Observe(static_cast<TransportChannelImpl*>(service->GetChannel()));
  base::HistogramTester histograms;

  // Unknown session emits unregistered seq=0 CloseSession without registering.
  service->ReconnectSession("reconnect_unknown");
  EXPECT_EQ(service->GetSession("reconnect_unknown"), nullptr);
  ASSERT_EQ(observer.messages().size(), 1u);
  ExpectUnregisteredClose(observer.messages()[0], "reconnect_unknown");
  histograms.ExpectTotalCount("StreamTransport.InitIngressSource", 0);

  // Active session after seq=1 sends ReconnectSessionAck at seq=2 preserving
  // last_seen_sequence_number == 1.
  auto* active = static_cast<TransportSessionImpl*>(
      service->WakeSession("reconnect_active", InitIngressSource::kFcmPush));
  ASSERT_NE(active, nullptr);
  browser_actuator::ActuatorDownstreamMessage seq1_msg;
  seq1_msg.set_session_id("reconnect_active");
  seq1_msg.set_sequence_number(1);
  ASSERT_TRUE(
      active->ProcessDownstreamMessage(std::move(seq1_msg)).has_value());
  service->ReconnectSession("reconnect_active");
  EXPECT_EQ(active->last_seen_sequence_number(), 1);
  ASSERT_EQ(observer.messages().size(), 3u);
  const auto& ack = observer.messages()[2];
  EXPECT_EQ(ack.session_id(), "reconnect_active");
  EXPECT_EQ(ack.client_sequence_number(), 2);
  EXPECT_TRUE(ack.has_responding_to_sequence_number());
  EXPECT_EQ(ack.responding_to_sequence_number(), 0);
  ASSERT_EQ(ack.typed_payloads_size(), 1);
  browser_actuator::ControlCommand parsed_ack;
  ASSERT_TRUE(parsed_ack.ParseFromString(
      ack.typed_payloads(0).proto_payload().value()));
  EXPECT_TRUE(parsed_ack.has_reconnect_session_ack());
  histograms.ExpectBucketCount("StreamTransport.Downstream.ControlCommand",
                               DownstreamControlCommand::kReconnectSession, 1);
  histograms.ExpectTotalCount("StreamTransport.InitIngressSource", 1);

  // Expired idle session (aliased ID) is evicted and closed at seq=0.
  const std::string_view aliased_id = active->GetSessionId();
  task_environment_.FastForwardBy(kTransportSessionIdleTimeout.Get());
  service->ReconnectSession(aliased_id);
  EXPECT_EQ(service->GetSession("reconnect_active"), nullptr);
  ASSERT_EQ(observer.messages().size(), 4u);
  ExpectUnregisteredClose(observer.messages()[3], "reconnect_active");
}

TEST_F(TransportServiceImplTest, ReconnectSessionNoopsWhenChannelDisabled) {
  base::test::ScopedFeatureList disabled;
  disabled.InitAndDisableFeature(kBrowserActuatorChannelEnabled);
  std::unique_ptr<TransportServiceImpl> disabled_service =
      CreateService(/*record_sessions=*/false);

  disabled_service->ReconnectSession("reconnect_disabled");
  EXPECT_EQ(test_url_loader_factory_.total_requests(), 0u);
}

TEST_F(TransportServiceImplTest, ReconnectSessionNoopsWhenNotSignedIn) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(kBrowserActuatorChannelEnabled);
  signin::IdentityTestEnvironment signed_out_env(&test_url_loader_factory_);
  TransportServiceConfig cfg;
  cfg.watch_sessions_endpoint = GURL("https://transport.test/v1:watchSessions");
  cfg.send_session_message_endpoint =
      GURL("https://transport.test/v1:sendSessionMessage");
  TransportServiceImpl signed_out_service(
      test_shared_url_loader_factory_, signed_out_env.identity_manager(), cfg);
  ASSERT_NE(signed_out_service.GetChannel(), nullptr);
  RecordingUpstreamObserver observer;
  base::ScopedObservation<TransportChannelImpl, TransportMessageObserver> obs(
      &observer);
  obs.Observe(
      static_cast<TransportChannelImpl*>(signed_out_service.GetChannel()));

  signed_out_service.ReconnectSession("reconnect_signed_out");
  EXPECT_TRUE(observer.messages().empty());
  EXPECT_EQ(test_url_loader_factory_.total_requests(), 0u);
}

TEST_F(TransportServiceImplTest, ReconnectSessionNoopsForInvalidSessionId) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(kBrowserActuatorChannelEnabled);
  std::unique_ptr<TransportServiceImpl> service =
      CreateService(/*record_sessions=*/false);
  RecordingUpstreamObserver observer;
  base::ScopedObservation<TransportChannelImpl, TransportMessageObserver> obs(
      &observer);
  obs.Observe(static_cast<TransportChannelImpl*>(service->GetChannel()));

  const std::string too_long_id(kMaxSessionIdLength + 1, 'a');
  for (std::string_view bad_id :
       {std::string_view(""), std::string_view(too_long_id),
        std::string_view("has\x80utf8"), std::string_view("\xff")}) {
    SCOPED_TRACE(bad_id);
    service->ReconnectSession(bad_id);
  }
  EXPECT_TRUE(observer.messages().empty());
  EXPECT_EQ(test_url_loader_factory_.total_requests(), 0u);
}

TEST_F(TransportServiceImplTest, ReconnectSessionNoopsAfterShutdown) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(kBrowserActuatorChannelEnabled);
  std::unique_ptr<TransportServiceImpl> service =
      CreateService(/*record_sessions=*/false);

  service->Shutdown();
  service->ReconnectSession("reconnect_after_shutdown");
  EXPECT_EQ(test_url_loader_factory_.total_requests(), 0u);
  EXPECT_EQ(test_url_loader_factory_.NumPending(), 0);
}

}  // namespace
}  // namespace stream_transport
