// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/ttc/app/ttc_mes_client.h"

#include <stdint.h>

#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include "base/containers/span.h"
#include "base/json/json_reader.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/raw_ref.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/time/time.h"
#include "base/values.h"
#include "components/actor/core/tool_declaration.h"
#include "components/optimization_guide/core/model_execution/remote_model_executor.h"
#include "components/optimization_guide/core/model_execution/test/mock_remote_model_executor.h"
#include "components/optimization_guide/proto/features/streaming/ttc.pb.h"
#include "components/optimization_guide/proto/features/wire/tool_declaration.pb.h"
#include "components/ttc/app/public/debug_sink.h"
#include "components/ttc/app/public/error_codes.h"
#include "components/ttc/app/public/page_context_types.h"
#include "components/ttc/app/public/tool_types.h"
#include "components/ttc/app/ttc_backend.h"
#include "components/ttc/features.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/abseil-cpp/absl/functional/overload.h"

namespace ttc {

namespace {

class FakeObserver : public TtcBackend::Observer {
 public:
  void OnBackendInitialized() override {}
  void OnBackendClosed() override { ++closed_count_; }
  void OnBackendError(ErrorCode error) override { last_error_ = error; }
  void OnTranscriptions(const std::string& input_transcription,
                        const std::string& output_transcription) override {}
  void OnAudioOutput(base::span<const int16_t> audio_data,
                     int64_t sequence_number) override {
    ++audio_output_count_;
    last_samples_.assign(audio_data.begin(), audio_data.end());
    last_sequence_number_ = sequence_number;
  }
  void OnGenerationStateChanged(bool started,
                                bool completed,
                                bool interrupted) override {}
  void OnModelTurnStateUpdate(ModelTurnStateUpdate update,
                              int64_t generation_id) override {
    model_turn_state_updates_.emplace_back(update, generation_id);
  }
  void OnUserTurnStateUpdate(UserTurnStateUpdate update) override {
    user_turn_state_updates_.push_back(update);
  }
  void OnToolCallBatch(std::vector<PendingToolCall> tool_calls) override {
    std::vector<std::string>& batch = tool_call_batches_.emplace_back();
    for (PendingToolCall& tool_call : tool_calls) {
      batch.push_back(tool_call.request.call_id);
      tool_response_callbacks_.push_back(std::move(tool_call.callback));
    }
  }
  void OnJournalEvent(const ServerJournalEvent& journal_event) override {}

  int audio_output_count() const { return audio_output_count_; }
  const std::vector<int16_t>& last_samples() const { return last_samples_; }
  int64_t last_sequence_number() const { return last_sequence_number_; }
  int closed_count() const { return closed_count_; }
  std::optional<ErrorCode> last_error() const { return last_error_; }
  // The call IDs of each batch passed to `OnToolCallBatch()`.
  const std::vector<std::vector<std::string>>& tool_call_batches() const {
    return tool_call_batches_;
  }
  // Returns the callback of the most recent call passed to
  // `OnToolCallBatch()`.
  ToolResponseCallback TakeToolResponseCallback() {
    return std::move(tool_response_callbacks_.back());
  }
  // Returns the callback of the `index`th call passed to `OnToolCallBatch()`,
  // counting across batches.
  ToolResponseCallback TakeToolResponseCallback(size_t index) {
    return std::move(tool_response_callbacks_.at(index));
  }
  const std::vector<std::pair<ModelTurnStateUpdate, int64_t>>&
  model_turn_state_updates() const {
    return model_turn_state_updates_;
  }
  const std::vector<UserTurnStateUpdate>& user_turn_state_updates() const {
    return user_turn_state_updates_;
  }

 private:
  std::vector<std::vector<std::string>> tool_call_batches_;
  std::vector<ToolResponseCallback> tool_response_callbacks_;
  int audio_output_count_ = 0;
  int closed_count_ = 0;
  std::vector<int16_t> last_samples_;
  int64_t last_sequence_number_ = -1;
  std::optional<ErrorCode> last_error_;
  std::vector<std::pair<ModelTurnStateUpdate, int64_t>>
      model_turn_state_updates_;
  std::vector<UserTurnStateUpdate> user_turn_state_updates_;
};

// Stands in for a live MES session so that Connect() succeeds without any
// network access. Each frame sent is parsed into `last_sent_frame`, which the
// caller owns and which must outlive the session.
class FakeRemoteModelExecutionSession
    : public optimization_guide::RemoteModelExecutionSession {
 public:
  explicit FakeRemoteModelExecutionSession(
      std::optional<optimization_guide::proto::TtcClientFrame>& last_sent_frame)
      : last_sent_frame_(last_sent_frame) {}

  void Send(const google::protobuf::MessageLite& message) override {
    optimization_guide::proto::TtcClientFrame frame;
    if (frame.ParseFromString(message.SerializeAsString())) {
      *last_sent_frame_ = std::move(frame);
    }
  }
  void AddObserver(Observer* observer) override { observer_ = observer; }
  void RemoveObserver(Observer* observer) override { observer_ = nullptr; }

 private:
  const raw_ref<std::optional<optimization_guide::proto::TtcClientFrame>>
      last_sent_frame_;
  raw_ptr<Observer> observer_ = nullptr;
};

// Records everything reported to the debug tools.
class FakeDebugSink : public DebugSink {
 public:
  void OnClientFrame(const ClientFrame& frame) override {
    std::visit(
        absl::Overload{
            [&](const SetupRequest&) {
              client_frames.push_back("setup_request");
            },
            [&](const AudioInput& audio) {
              client_frames.push_back("audio_input");
              sent.push_back(audio.pcm);
            },
            [&](const TextInput& text) {
              client_frames.push_back(base::StrCat({"text_input:", text.text}));
            },
            [&](const ContextUpdate& context) {
              client_frames.push_back(
                  base::StrCat({"context_update:", context.url, "|",
                                base::NumberToString(context.content_bytes)}));
            },
            [&](const ToolsetUpdate& update) {
              client_frames.push_back(
                  base::StrCat({"toolset_update:",
                                base::JoinString(update.tool_names, ",")}));
            },
            [&](const ToolCallResponse& response) {
              client_frames.push_back("tool_response");
              tool_events.push_back(
                  base::StrCat({"response:", response.call_id}));
              last_response_json = response.response_json;
              last_response_image_mime_type = response.image_mime_type;
              last_response_image_bytes = response.image_bytes;
            },
            [&](const PlaybackStatus& status) {
              client_frames.push_back(
                  base::StrCat({"playback_status:",
                                base::NumberToString(
                                    status.playback_progress.InMilliseconds()),
                                "|", status.playback_complete ? "1" : "0", "|",
                                base::NumberToString(status.generation_id)}));
            },
            [&](const CloseRequest& close) {
              client_frames.push_back(
                  base::StrCat({"close_request:", close.reason}));
            },
            [&](const AudioStreamEnd&) {
              client_frames.push_back("audio_stream_end");
            },
        },
        frame);
  }
  void OnFrameDropped() override { ++dropped; }
  void OnTransportStateChanged(bool connected) override {
    transport_states.push_back(connected);
  }
  void OnServerFrame(const ServerFrame& frame) override {
    std::visit(
        absl::Overload{
            [&](const SessionStatus& status) {
              frames.push_back("session_status");
              session_id = status.server_session_id;
              status_diagnostic =
                  base::StrCat({status.state, "|", status.diagnostic});
            },
            [&](const AudioOutput& audio) {
              frames.push_back("audio_output");
              received.push_back(audio.pcm);
              last_sequence = audio.sequence_number;
            },
            [&](const Transcript& transcript) {
              frames.push_back("transcript");
              transcripts.push_back(base::StrCat(
                  {transcript.is_input ? "in:" : "out:", transcript.text}));
            },
            [&](const TurnComplete&) { frames.push_back("turn_complete"); },
            [&](const Interrupted&) { frames.push_back("interrupted"); },
            [&](const ToolCall& tool_call) {
              frames.push_back("tool_call");
              tool_events.push_back(base::StrCat(
                  {"received:", tool_call.call_id, ":", tool_call.name, ":",
                   tool_call.arguments_json}));
            },
            [&](const ServerError& error) {
              frames.push_back("server_error");
              server_errors.push_back(
                  base::StrCat({error.code, "|", error.message}));
            },
            [&](const GoAway& go_away) {
              frames.push_back("go_away");
              go_away_ms = go_away.time_left_ms;
            },
            [&](const ServerJournalEvent& event) {
              frames.push_back("journal");
              journal = event.name;
              for (const ServerJournalEvent::Details& detail : event.details) {
                base::StrAppend(&journal, {"|", detail.key, "=", detail.value});
              }
            },
            [&](const ModelTurnState&) {
              frames.push_back("model_turn_state");
            },
            [&](const UserTurnState&) { frames.push_back("user_turn_state"); },
            [&](const UnknownFrame&) { frames.push_back("unknown"); },
        },
        frame);
  }

  // The kind of each client frame, with its content for the small ones.
  std::vector<std::string> client_frames;
  std::vector<std::vector<int16_t>> sent;
  int dropped = 0;
  std::vector<bool> transport_states;
  std::string session_id;
  // The kind of each server frame.
  std::vector<std::string> frames;
  std::vector<std::string> transcripts;
  std::vector<std::vector<int16_t>> received;
  int64_t last_sequence = -1;
  std::string status_diagnostic;
  // "code|message" for each ServerError.
  std::vector<std::string> server_errors;
  std::optional<int64_t> go_away_ms;
  std::string journal;
  std::vector<std::string> tool_events;
  std::string last_response_json;
  std::string last_response_image_mime_type;
  size_t last_response_image_bytes = 0;
};

// Re-exposes the frame handler so tests can deliver server frames as if they
// had arrived over the session.
class TestTtcMesClient : public TtcMesClient {
 public:
  explicit TestTtcMesClient(
      optimization_guide::RemoteModelExecutor* model_executor,
      DebugSink* debug_sink = nullptr)
      : TtcMesClient(model_executor, debug_sink) {}

  using TtcMesClient::HandleServerFrame;
};

optimization_guide::proto::TtcServerFrame MakeAudioFrame(
    const std::string& audio_bytes,
    int64_t seq) {
  optimization_guide::proto::TtcServerFrame frame;
  auto* audio_output = frame.mutable_server_content()->mutable_audio_output();
  audio_output->set_audio_data(audio_bytes);
  audio_output->set_sequence_number(seq);
  return frame;
}

optimization_guide::proto::TtcServerFrame MakeServerErrorFrame(
    optimization_guide::proto::ServerErrorNotification::ErrorCode code) {
  optimization_guide::proto::TtcServerFrame frame;
  frame.mutable_server_error()->set_error_code(code);
  return frame;
}

optimization_guide::proto::TtcServerFrame MakeModelTurnStateFrame(
    optimization_guide::proto::ModelTurnStateUpdate::State state,
    int64_t generation_id) {
  optimization_guide::proto::TtcServerFrame frame;
  auto* update = frame.mutable_model_turn_state_update();
  update->set_state(state);
  update->set_generation_id(generation_id);
  return frame;
}

optimization_guide::proto::TtcServerFrame MakeUserTurnStateFrame(
    optimization_guide::proto::UserTurnStateUpdate::State state) {
  optimization_guide::proto::TtcServerFrame frame;
  frame.mutable_user_turn_state_update()->set_state(state);
  return frame;
}

}  // namespace

class TtcMesClientTest : public testing::Test {
 public:
  TtcMesClientTest() {
    ON_CALL(model_executor_, StartStreamingSession)
        .WillByDefault([this](auto, const auto&, auto callback) {
          streaming_callback_ = std::move(callback);
          return std::make_unique<FakeRemoteModelExecutionSession>(
              last_sent_frame_);
        });

    client_ =
        std::make_unique<TestTtcMesClient>(&model_executor_, &debug_sink_);
    client_->Connect(&observer_, {});
  }

 protected:
  TestTtcMesClient& client() { return *client_; }

  // The last frame `client_` sent to the server.
  const optimization_guide::proto::TtcClientFrame& last_sent_frame() {
    CHECK(last_sent_frame_);
    return *last_sent_frame_;
  }

  base::test::TaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  FakeDebugSink debug_sink_;
  FakeObserver observer_;
  testing::NiceMock<optimization_guide::MockRemoteModelExecutor>
      model_executor_;
  optimization_guide::OptimizationGuideModelExecutionStreamingCallback
      streaming_callback_;
  // Written by the sessions `client_` creates; declared before `client_` so
  // that it outlives them.
  std::optional<optimization_guide::proto::TtcClientFrame> last_sent_frame_;
  std::unique_ptr<TestTtcMesClient> client_;
};

TEST_F(TtcMesClientTest, ForwardsWellFormedAudioChunkAsSamples) {
  // 3 samples of PCM16, little-endian on the wire: 300, -300, 4096.
  const std::string audio_bytes("\x2c\x01\xd4\xfe\x00\x10", 6);

  client().HandleServerFrame(MakeAudioFrame(audio_bytes, /*seq=*/7));

  EXPECT_EQ(observer_.audio_output_count(), 1);
  EXPECT_THAT(observer_.last_samples(), testing::ElementsAre(300, -300, 4096));
  EXPECT_EQ(observer_.last_sequence_number(), 7);
}

TEST_F(TtcMesClientTest, DiscardsAudioChunkWithPartialTrailingSample) {
  // A truncated or malicious frame whose length is not a whole number of
  // PCM16 samples must be dropped rather than reinterpreted.
  const std::string audio_bytes("\x2c\x01\xd4\xfe\x00", 5);

  client().HandleServerFrame(MakeAudioFrame(audio_bytes, /*seq=*/7));

  EXPECT_EQ(observer_.audio_output_count(), 0);
}

TEST_F(TtcMesClientTest, ForwardsEmptyAudioChunk) {
  client().HandleServerFrame(MakeAudioFrame(std::string(), /*seq=*/7));

  EXPECT_EQ(observer_.audio_output_count(), 1);
  EXPECT_TRUE(observer_.last_samples().empty());
}

TEST_F(TtcMesClientTest, ForwardsServerError) {
  client().HandleServerFrame(
      MakeServerErrorFrame(optimization_guide::proto::ServerErrorNotification::
                               ERROR_CODE_RATE_LIMITED));

  EXPECT_EQ(observer_.last_error(), ErrorCode::kRateLimited);
}

TEST_F(TtcMesClientTest, ForwardsModelTurnStateUpdates) {
  using Proto = optimization_guide::proto::ModelTurnStateUpdate;
  client().HandleServerFrame(MakeModelTurnStateFrame(Proto::TURN_STARTED, 1));
  client().HandleServerFrame(
      MakeModelTurnStateFrame(Proto::GENERATION_COMPLETED, 1));
  client().HandleServerFrame(MakeModelTurnStateFrame(Proto::TURN_COMPLETED, 1));
  client().HandleServerFrame(MakeModelTurnStateFrame(Proto::TURN_STARTED, 2));
  client().HandleServerFrame(MakeModelTurnStateFrame(Proto::INTERRUPTED, 2));
  client().HandleServerFrame(MakeModelTurnStateFrame(Proto::TURN_COMPLETED, 2));

  EXPECT_THAT(observer_.model_turn_state_updates(),
              testing::ElementsAre(
                  testing::Pair(ModelTurnStateUpdate::kTurnStarted, 1),
                  testing::Pair(ModelTurnStateUpdate::kGenerationCompleted, 1),
                  testing::Pair(ModelTurnStateUpdate::kTurnCompleted, 1),
                  testing::Pair(ModelTurnStateUpdate::kTurnStarted, 2),
                  testing::Pair(ModelTurnStateUpdate::kInterrupted, 2),
                  testing::Pair(ModelTurnStateUpdate::kTurnCompleted, 2)));
  EXPECT_TRUE(observer_.user_turn_state_updates().empty());
}

TEST_F(TtcMesClientTest, ForwardsUserTurnStateUpdates) {
  using Proto = optimization_guide::proto::UserTurnStateUpdate;
  client().HandleServerFrame(MakeUserTurnStateFrame(Proto::TURN_STARTED));
  client().HandleServerFrame(MakeUserTurnStateFrame(Proto::TURN_COMPLETED));

  EXPECT_THAT(observer_.user_turn_state_updates(),
              testing::ElementsAre(UserTurnStateUpdate::kTurnStarted,
                                   UserTurnStateUpdate::kTurnCompleted));
  EXPECT_TRUE(observer_.model_turn_state_updates().empty());
}

TEST_F(TtcMesClientTest, IgnoresUnspecifiedTurnStateUpdates) {
  client().HandleServerFrame(MakeModelTurnStateFrame(
      optimization_guide::proto::ModelTurnStateUpdate::STATE_UNSPECIFIED, 1));
  client().HandleServerFrame(MakeUserTurnStateFrame(
      optimization_guide::proto::UserTurnStateUpdate::STATE_UNSPECIFIED));

  EXPECT_TRUE(observer_.model_turn_state_updates().empty());
  EXPECT_TRUE(observer_.user_turn_state_updates().empty());
}

// Server error codes are open enum values, so they may be outside of the range
// of known codes and must then be reported as unknown.
TEST_F(TtcMesClientTest, ReportsOutOfRangeServerErrorAsUnknown) {
  for (int code :
       {-1, static_cast<int>(ErrorCode::kMaxServerErrorCode) + 1,
        static_cast<int>(ErrorCode::kOptimizationGuideUnavailable)}) {
    SCOPED_TRACE(code);
    client().HandleServerFrame(MakeServerErrorFrame(
        static_cast<
            optimization_guide::proto::ServerErrorNotification::ErrorCode>(
            code)));

    EXPECT_EQ(observer_.last_error(), ErrorCode::kUnknown);
  }
}

TEST_F(TtcMesClientTest, ReportsErrorWhenModelExecutorIsNull) {
  FakeObserver observer;
  TestTtcMesClient client(/*model_executor=*/nullptr);
  client.Connect(&observer, {});

  EXPECT_EQ(observer.last_error(), ErrorCode::kOptimizationGuideUnavailable);
}

TEST_F(TtcMesClientTest, ReportsSetupTimeoutAsError) {
  task_environment_.FastForwardBy(kTtcSetupTimeout.Get() - base::Seconds(1));
  EXPECT_EQ(observer_.last_error(), std::nullopt);

  task_environment_.FastForwardBy(base::Seconds(1));
  EXPECT_EQ(observer_.last_error(), ErrorCode::kSetupTimeout);
  EXPECT_EQ(client().GetExecutionSessionForTesting(), nullptr);
}

TEST_F(TtcMesClientTest, SessionConnectedStatusStopsSetupTimeout) {
  optimization_guide::proto::TtcServerFrame frame;
  frame.mutable_session_status()->set_state(
      optimization_guide::proto::SessionStatusResponse::STATE_CONNECTED);
  client().HandleServerFrame(frame);

  task_environment_.FastForwardBy(kTtcSetupTimeout.Get());

  EXPECT_EQ(observer_.last_error(), std::nullopt);
  EXPECT_NE(client().GetExecutionSessionForTesting(), nullptr);
}

TEST_F(TtcMesClientTest, CloseStopsSetupTimeout) {
  client().Close();

  task_environment_.FastForwardBy(kTtcSetupTimeout.Get());

  EXPECT_EQ(observer_.last_error(), std::nullopt);
}

TEST_F(TtcMesClientTest, CloseSendsCloseSessionRequestWhenConnected) {
  client().OnConnectionStateChanged(
      optimization_guide::RemoteModelExecutionSession::ConnectionState::
          kConnected,
      /*disconnect_reason=*/std::nullopt);

  client().Close();

  EXPECT_TRUE(last_sent_frame().has_close_request());
  EXPECT_THAT(debug_sink_.client_frames,
              testing::ElementsAre("setup_request", "close_request:"));
}

TEST_F(TtcMesClientTest, CloseBeforeConnectedSendsNoCloseSessionRequest) {
  client().Close();

  EXPECT_THAT(debug_sink_.client_frames, testing::ElementsAre("setup_request"));
}

TEST_F(TtcMesClientTest, CloseAfterDisconnectSendsNoCloseSessionRequest) {
  using Session = optimization_guide::RemoteModelExecutionSession;
  client().OnConnectionStateChanged(Session::ConnectionState::kConnected,
                                    /*disconnect_reason=*/std::nullopt);
  client().OnConnectionStateChanged(Session::ConnectionState::kDisconnected,
                                    Session::DisconnectReason::kServerClosed);

  client().Close();

  EXPECT_THAT(debug_sink_.client_frames, testing::ElementsAre("setup_request"));
}

TEST_F(TtcMesClientTest, MapsStreamingErrorsAndStopsSetupTimer) {
  using Error = optimization_guide::OptimizationGuideModelExecutionError;
  ASSERT_TRUE(streaming_callback_);
  auto send_error = [&](Error::ModelExecutionError code) {
    streaming_callback_.Run(
        optimization_guide::OptimizationGuideModelStreamingResult(
            base::unexpected(Error::FromModelExecutionError(code)),
            /*execution_info=*/nullptr));
  };

  send_error(Error::ModelExecutionError::kPermissionDenied);
  EXPECT_EQ(observer_.last_error(), ErrorCode::kPermissionDenied);
  task_environment_.FastForwardBy(kTtcSetupTimeout.Get());
  EXPECT_EQ(observer_.last_error(), ErrorCode::kPermissionDenied);

  send_error(Error::ModelExecutionError::kGenericFailure);
  EXPECT_EQ(observer_.last_error(), ErrorCode::kInternalBackendError);
}

TEST_F(TtcMesClientTest, DisconnectStopsSetupTimeoutAndSkipsClosedOnError) {
  using Session = optimization_guide::RemoteModelExecutionSession;
  client().OnConnectionStateChanged(Session::ConnectionState::kDisconnected,
                                    Session::DisconnectReason::kError);
  EXPECT_EQ(observer_.closed_count(), 0);
  task_environment_.FastForwardBy(kTtcSetupTimeout.Get());
  EXPECT_EQ(observer_.last_error(), std::nullopt);

  client().OnConnectionStateChanged(Session::ConnectionState::kDisconnected,
                                    Session::DisconnectReason::kServerClosed);
  EXPECT_EQ(observer_.closed_count(), 1);
}

TEST_F(TtcMesClientTest, DebugSinkGetsExactSentAudio) {
  const std::vector<int16_t> pcm = {1, -1, 32767, -32768};
  client().SendAudioChunk(pcm);
  ASSERT_EQ(debug_sink_.sent.size(), 1u);
  EXPECT_EQ(debug_sink_.sent[0], pcm);
}

TEST_F(TtcMesClientTest, DebugSinkReportsDroppedFramesWithoutSession) {
  client().Close();
  const std::vector<int16_t> pcm = {1, 2};
  client().SendAudioChunk(pcm);
  EXPECT_TRUE(debug_sink_.sent.empty());
  EXPECT_EQ(debug_sink_.dropped, 1);
}

TEST_F(TtcMesClientTest, DebugSinkGetsClientFrames) {
  // Connect() sent the setup request.
  EXPECT_THAT(debug_sink_.client_frames, testing::ElementsAre("setup_request"));
  debug_sink_.client_frames.clear();

  client().SendTextInput("hi");
  optimization_guide::proto::AnnotatedPageContent apc;
  apc.mutable_main_frame_data()->set_title("page");
  client().SendContextUpdate(SharedPageContext(
      TabContextInfo(GURL("https://a.test/"), "title", "text/html"), apc));
  std::vector<ToolDefinition> tools;
  tools.emplace_back(
      actor::ToolDeclaration("open_tab", "", base::DictValue(), {}),
      ToolDefinition::Behavior::kBlocking,
      ToolDefinition::Verbalization::kSilentAction);
  tools.emplace_back(
      actor::ToolDeclaration("scroll", "", base::DictValue(), {}),
      ToolDefinition::Behavior::kBlocking,
      ToolDefinition::Verbalization::kSilentAction);
  client().SendToolSetUpdate(tools);
  client().ReportPlaybackStatus(base::Milliseconds(1250),
                                /*playback_complete=*/true,
                                /*generation_id=*/12);
  client().SendAudioStreamEnd();

  EXPECT_THAT(debug_sink_.client_frames,
              testing::ElementsAre(
                  "text_input:hi",
                  base::StrCat({"context_update:https://a.test/|",
                                base::NumberToString(apc.ByteSizeLong())}),
                  "toolset_update:open_tab,scroll", "playback_status:1250|1|12",
                  "audio_stream_end"));
  EXPECT_EQ(debug_sink_.dropped, 0);
}

TEST_F(TtcMesClientTest, DebugSinkGetsTransportState) {
  client().OnConnectionStateChanged(
      optimization_guide::RemoteModelExecutionSession::ConnectionState::
          kConnecting,
      /*disconnect_reason=*/std::nullopt);
  client().OnConnectionStateChanged(
      optimization_guide::RemoteModelExecutionSession::ConnectionState::
          kConnected,
      /*disconnect_reason=*/std::nullopt);
  client().OnConnectionStateChanged(
      optimization_guide::RemoteModelExecutionSession::ConnectionState::
          kDisconnected,
      optimization_guide::RemoteModelExecutionSession::DisconnectReason::
          kServerClosed);
  // Connecting isn't a change of state, so it's not reported.
  EXPECT_THAT(debug_sink_.transport_states, testing::ElementsAre(true, false));
}

TEST_F(TtcMesClientTest, DebugSinkGetsExactReceivedAudio) {
  const std::string audio_bytes("\x2c\x01\xd4\xfe", 4);
  client().HandleServerFrame(MakeAudioFrame(audio_bytes, 7));
  ASSERT_EQ(debug_sink_.received.size(), 1u);
  EXPECT_EQ(debug_sink_.received[0], (std::vector<int16_t>{300, -300}));
  EXPECT_EQ(debug_sink_.last_sequence, 7);
  EXPECT_THAT(debug_sink_.frames, testing::ElementsAre("audio_output"));
}

TEST_F(TtcMesClientTest, DebugSinkReportsMalformedAudio) {
  client().HandleServerFrame(MakeAudioFrame(std::string("\x01", 1), 1));
  EXPECT_TRUE(debug_sink_.received.empty());
  ASSERT_EQ(debug_sink_.server_errors.size(), 1u);
  EXPECT_THAT(debug_sink_.server_errors[0],
              testing::StartsWith("MalformedAudioChunk|malformed audio chunk"));
}

TEST_F(TtcMesClientTest, DebugSinkReportsFrameKinds) {
  optimization_guide::proto::TtcServerFrame status;
  status.mutable_session_status()->set_server_session_id("srv-42");
  client().HandleServerFrame(status);
  EXPECT_EQ(debug_sink_.session_id, "srv-42");

  optimization_guide::proto::TtcServerFrame transcript;
  transcript.mutable_server_content()->set_input_transcription("hello");
  client().HandleServerFrame(transcript);

  optimization_guide::proto::TtcServerFrame tool;
  tool.mutable_tool_call_batch()->add_tool_calls()->set_name("open_tab");
  client().HandleServerFrame(tool);

  optimization_guide::proto::TtcServerFrame done;
  done.mutable_turn_complete();
  client().HandleServerFrame(done);

  client().HandleServerFrame(MakeServerErrorFrame(
      optimization_guide::proto::ServerErrorNotification::ErrorCode(3)));

  EXPECT_THAT(debug_sink_.frames,
              testing::ElementsAre("session_status", "transcript", "tool_call",
                                   "turn_complete", "server_error"));
  EXPECT_THAT(debug_sink_.transcripts, testing::ElementsAre("in:hello"));
}

TEST_F(TtcMesClientTest, DebugSinkReportsFrameWithoutContentAsUnknown) {
  client().HandleServerFrame(optimization_guide::proto::TtcServerFrame());
  EXPECT_THAT(debug_sink_.frames, testing::ElementsAre("unknown"));
}

optimization_guide::proto::TtcServerFrame MakeToolCallBatchFrame(
    const std::vector<std::pair<std::string, std::string>>&
        call_ids_and_arguments) {
  optimization_guide::proto::TtcServerFrame frame;
  auto* batch = frame.mutable_tool_call_batch();
  for (const auto& [call_id, arguments_json] : call_ids_and_arguments) {
    auto* tool_call = batch->add_tool_calls();
    tool_call->set_name("navigate");
    tool_call->set_call_id(call_id);
    tool_call->set_arguments_json(arguments_json);
  }
  return frame;
}

TEST_F(TtcMesClientTest, ToolCallIdIsPropagatedAndReported) {
  client().HandleServerFrame(
      MakeToolCallBatchFrame({{"call-1", R"({"url":"https://a.test"})"}}));
  EXPECT_THAT(observer_.tool_call_batches(),
              testing::ElementsAre(testing::ElementsAre("call-1")));
  ASSERT_EQ(debug_sink_.tool_events.size(), 1u);
  EXPECT_EQ(debug_sink_.tool_events[0],
            R"(received:call-1:navigate:{"url":"https://a.test"})");

  observer_.TakeToolResponseCallback().Run(ToolResponse::Success());
  ASSERT_EQ(debug_sink_.tool_events.size(), 2u);
  EXPECT_EQ(debug_sink_.tool_events[1], "response:call-1");
  EXPECT_FALSE(debug_sink_.last_response_json.empty());
}

// An image from the tool is sent alongside the JSON result.
TEST_F(TtcMesClientTest, ToolResponseImageIsSent) {
  client().HandleServerFrame(MakeToolCallBatchFrame({{"call-1", "{}"}}));
  base::DictValue result;
  result.Set("width", 2);
  observer_.TakeToolResponseCallback().Run(ToolResponse::Success(
      std::move(result), VisualContent{.image_data = {0xff, 0xd8, 0xff},
                                       .mime_type = "image/jpeg"}));

  const auto& sent = last_sent_frame().tool_response();
  ASSERT_TRUE(sent.has_visual_content());
  EXPECT_EQ(sent.visual_content().image_data(), "\xff\xd8\xff");
  EXPECT_EQ(sent.visual_content().mime_type(), "image/jpeg");
  EXPECT_EQ(debug_sink_.last_response_image_mime_type, "image/jpeg");
  EXPECT_EQ(debug_sink_.last_response_image_bytes, 3u);
  EXPECT_THAT(debug_sink_.last_response_json, testing::HasSubstr("\"width\""));
  EXPECT_THAT(debug_sink_.last_response_json, testing::HasSubstr("\"ok\""));
}

TEST_F(TtcMesClientTest, ToolResponseWithoutImageSendsNoImage) {
  client().HandleServerFrame(MakeToolCallBatchFrame({{"call-1", "{}"}}));
  observer_.TakeToolResponseCallback().Run(ToolResponse::Success());
  EXPECT_FALSE(last_sent_frame().tool_response().has_visual_content());
  EXPECT_FALSE(debug_sink_.last_response_json.empty());
  EXPECT_TRUE(debug_sink_.last_response_image_mime_type.empty());
  EXPECT_EQ(debug_sink_.last_response_image_bytes, 0u);
}

TEST_F(TtcMesClientTest, ToolResponseWithoutStatusIsSentAsOk) {
  client().HandleServerFrame(MakeToolCallBatchFrame({{"call-1", "{}"}}));
  observer_.TakeToolResponseCallback().Run(
      ToolResponse::Success(base::DictValue().Set("width", 2)));

  EXPECT_EQ(base::JSONReader::ReadDict(
                last_sent_frame().tool_response().response_json(),
                base::JSON_PARSE_RFC),
            base::DictValue().Set("width", 2).Set("status", "ok"));
}

// A tool's own status, such as get_pointer's "no_active_pointer", reaches the
// server.
TEST_F(TtcMesClientTest, ToolResponseKeepsStatusOfTool) {
  client().HandleServerFrame(MakeToolCallBatchFrame({{"call-1", "{}"}}));
  observer_.TakeToolResponseCallback().Run(ToolResponse::Success(
      base::DictValue().Set("status", "no_active_pointer")));

  EXPECT_EQ(base::JSONReader::ReadDict(
                last_sent_frame().tool_response().response_json(),
                base::JSON_PARSE_RFC),
            base::DictValue().Set("status", "no_active_pointer"));
}

// The error response is the only report of the rejection.
TEST_F(TtcMesClientTest, ToolCallWithInvalidJsonIsAnsweredWithError) {
  client().HandleServerFrame(MakeToolCallBatchFrame({{"call-2", "{not json"}}));
  EXPECT_THAT(debug_sink_.tool_events,
              testing::ElementsAre("received:call-2:navigate:{not json",
                                   "response:call-2"));
  EXPECT_THAT(debug_sink_.last_response_json,
              testing::HasSubstr("Invalid JSON"));
}

TEST_F(TtcMesClientTest, ToolResponseAfterCloseIsOnlyReportedAsDropped) {
  client().HandleServerFrame(MakeToolCallBatchFrame({{"call-3", "{}"}}));
  ToolResponseCallback callback = observer_.TakeToolResponseCallback();
  client().Close();
  std::move(callback).Run(ToolResponse::Success());
  EXPECT_THAT(debug_sink_.tool_events,
              testing::ElementsAre("received:call-3:navigate:{}"));
  EXPECT_EQ(debug_sink_.dropped, 1);
}

// The calls in a batch are passed on together; running them is up to the
// observer.
TEST_F(TtcMesClientTest, ToolCallBatchIsPassedOnTogether) {
  client().HandleServerFrame(
      MakeToolCallBatchFrame({{"call-a", "{}"}, {"call-b", "{}"}}));
  client().HandleServerFrame(MakeToolCallBatchFrame({{"call-c", "{}"}}));

  EXPECT_THAT(observer_.tool_call_batches(),
              testing::ElementsAre(testing::ElementsAre("call-a", "call-b"),
                                   testing::ElementsAre("call-c")));
  EXPECT_THAT(debug_sink_.tool_events,
              testing::ElementsAre("received:call-a:navigate:{}",
                                   "received:call-b:navigate:{}",
                                   "received:call-c:navigate:{}"));

  // Each call in a batch is answered with its own call ID.
  observer_.TakeToolResponseCallback(1).Run(ToolResponse::Success());
  EXPECT_EQ(debug_sink_.tool_events.back(), "response:call-b");
  observer_.TakeToolResponseCallback(0).Run(ToolResponse::Success());
  EXPECT_EQ(debug_sink_.tool_events.back(), "response:call-a");
}

// A call in a batch with unparsable arguments fails the batch: it and the
// calls after it are answered with errors without being passed on.
TEST_F(TtcMesClientTest, ToolCallBatchInvalidJsonAbortsLaterCalls) {
  client().HandleServerFrame(MakeToolCallBatchFrame(
      {{"call-a", "{}"}, {"call-b", "{not json"}, {"call-c", "{}"}}));

  EXPECT_THAT(observer_.tool_call_batches(),
              testing::ElementsAre(testing::ElementsAre("call-a")));
  EXPECT_THAT(debug_sink_.tool_events,
              testing::ElementsAre("received:call-a:navigate:{}",
                                   "received:call-b:navigate:{not json",
                                   "received:call-c:navigate:{}",
                                   "response:call-b", "response:call-c"));
  std::optional<base::DictValue> last_response = base::JSONReader::ReadDict(
      debug_sink_.last_response_json, base::JSON_PARSE_RFC);
  ASSERT_TRUE(last_response);
  EXPECT_EQ(
      last_response->FindIntByDottedPath("error.code"),
      static_cast<int>(actor::mojom::ActionResultCode::kActionsCancelled));
}

TEST_F(TtcMesClientTest,
       ToolCallBatchInvalidJsonCancelsSubsequentBatchUntilNewTurn) {
  using Proto = optimization_guide::proto::ModelTurnStateUpdate;
  client().HandleServerFrame(MakeModelTurnStateFrame(Proto::TURN_STARTED, 1));
  client().HandleServerFrame(MakeToolCallBatchFrame({{"call-1", "{not json"}}));
  client().HandleServerFrame(
      MakeToolCallBatchFrame({{"call-2", R"({"url":"https://a.test"})"}}));

  EXPECT_TRUE(observer_.tool_call_batches().empty());
  ASSERT_TRUE(last_sent_frame().has_tool_response());
  EXPECT_EQ(last_sent_frame().tool_response().call_id(), "call-2");
  std::optional<base::DictValue> cancelled_response =
      base::JSONReader::ReadDict(
          last_sent_frame().tool_response().response_json(),
          base::JSON_PARSE_RFC);
  ASSERT_TRUE(cancelled_response);
  EXPECT_EQ(
      cancelled_response->FindIntByDottedPath("error.code"),
      static_cast<int>(actor::mojom::ActionResultCode::kActionsCancelled));

  client().HandleServerFrame(MakeModelTurnStateFrame(Proto::TURN_STARTED, 2));
  client().HandleServerFrame(
      MakeToolCallBatchFrame({{"call-3", R"({"url":"https://b.test"})"}}));
  EXPECT_THAT(observer_.tool_call_batches(),
              testing::ElementsAre(testing::ElementsAre("call-3")));
}

TEST_F(TtcMesClientTest, DebugSinkGetsServerErrorDetails) {
  optimization_guide::proto::TtcServerFrame error =
      MakeServerErrorFrame(optimization_guide::proto::ServerErrorNotification::
                               ERROR_CODE_INTERNAL_BACKEND_ERROR);
  error.mutable_server_error()->set_error_message("backend exploded");
  client().HandleServerFrame(error);
  EXPECT_THAT(debug_sink_.server_errors,
              testing::ElementsAre(
                  "ERROR_CODE_INTERNAL_BACKEND_ERROR|backend exploded"));

  optimization_guide::proto::TtcServerFrame status;
  status.mutable_session_status()->set_state(
      optimization_guide::proto::SessionStatusResponse::
          STATE_REJECTED_QUOTA_EXCEEDED);
  status.mutable_session_status()->set_diagnostic_error_detail("over quota");
  client().HandleServerFrame(status);
  EXPECT_EQ(debug_sink_.status_diagnostic,
            "STATE_REJECTED_QUOTA_EXCEEDED|over quota");

  optimization_guide::proto::TtcServerFrame go_away;
  go_away.mutable_go_away()->set_time_left_ms(5000);
  client().HandleServerFrame(go_away);
  EXPECT_EQ(debug_sink_.go_away_ms, 5000);

  optimization_guide::proto::TtcServerFrame journal;
  journal.mutable_journal_event()->set_name("ModelCall");
  auto* detail = journal.mutable_journal_event()->add_details();
  detail->set_key("latency");
  detail->set_value("12ms");
  detail = journal.mutable_journal_event()->add_details();
  detail->set_key("model");
  detail->set_value("m1");
  client().HandleServerFrame(journal);
  EXPECT_EQ(debug_sink_.journal, "ModelCall|latency=12ms|model=m1");
}

// The debug tools are off by default, so the client gets no sink. Every
// instrumented path must then be a no-op.
TEST_F(TtcMesClientTest, NullDebugSinkIsSafe) {
  FakeObserver observer;
  TestTtcMesClient client(&model_executor_, /*debug_sink=*/nullptr);
  client.Connect(&observer, {});

  std::vector<optimization_guide::proto::TtcServerFrame> frames;
  frames.emplace_back();  // FRAME_NOT_SET.
  frames.emplace_back().mutable_session_status()->set_server_session_id("s");
  auto& content = *frames.emplace_back().mutable_server_content();
  content.set_input_transcription("in");
  content.set_output_transcription("out");
  frames.push_back(MakeAudioFrame(std::string("\x2c\x01", 2), /*seq=*/1));
  frames.push_back(MakeAudioFrame(std::string("\x01", 1), /*seq=*/2));
  frames.emplace_back().mutable_interrupted();
  frames.emplace_back().mutable_turn_complete();
  frames.push_back(MakeToolCallBatchFrame({{"call-1", "{}"}}));
  frames.push_back(MakeToolCallBatchFrame({{"call-2", "{not json"}}));
  frames.push_back(
      MakeServerErrorFrame(optimization_guide::proto::ServerErrorNotification::
                               ERROR_CODE_INTERNAL_BACKEND_ERROR));
  frames.emplace_back().mutable_go_away()->set_time_left_ms(1000);
  auto& journal = *frames.emplace_back().mutable_journal_event();
  journal.set_name("ModelCall");
  auto* detail = journal.add_details();
  detail->set_key("k");
  detail->set_value("v");

  for (const auto& frame : frames) {
    client.HandleServerFrame(frame);
  }
  EXPECT_EQ(observer.audio_output_count(), 1);

  const std::vector<int16_t> pcm = {1, 2};
  client.SendAudioChunk(pcm);
  client.SendTextInput("hi");
  client.SendContextUpdate(SharedPageContext(
      TabContextInfo(GURL("https://a.test"), "title", "text/html")));
  std::vector<ToolDefinition> tools;
  tools.emplace_back(
      actor::ToolDeclaration("tool", "desc", base::DictValue(), {}),
      ToolDefinition::Behavior::kBlocking,
      ToolDefinition::Verbalization::kSilentAction);
  client.SendToolSetUpdate(tools);
  client.ReportPlaybackStatus(base::Milliseconds(200),
                              /*playback_complete=*/false,
                              /*generation_id=*/1);
  ToolResponseCallback callback = observer.TakeToolResponseCallback();
  ASSERT_TRUE(callback);
  std::move(callback).Run(ToolResponse::Success());
  client.OnConnectionStateChanged(
      optimization_guide::RemoteModelExecutionSession::ConnectionState::
          kConnected,
      /*disconnect_reason=*/std::nullopt);

  client.Close();
  client.SendAudioChunk(pcm);
}

TEST_F(TtcMesClientTest, SendContextUpdateMapsRestrictionReasons) {
  using ProtoContext = optimization_guide::proto::ContextUpdate;
  const struct {
    PageRestrictionReason input;
    ProtoContext::PageRestrictionReason want;
    const char* want_name;
  } kCases[] = {
      {PageRestrictionReason::kOther,
       ProtoContext::PAGE_RESTRICTION_REASON_OTHER,
       "PAGE_RESTRICTION_REASON_OTHER"},
      {PageRestrictionReason::kUnsupportedScheme,
       ProtoContext::PAGE_RESTRICTION_REASON_UNSUPPORTED_SCHEME,
       "PAGE_RESTRICTION_REASON_UNSUPPORTED_SCHEME"},
      {PageRestrictionReason::kEnterprisePolicy,
       ProtoContext::PAGE_RESTRICTION_REASON_ENTERPRISE_POLICY,
       "PAGE_RESTRICTION_REASON_ENTERPRISE_POLICY"},
      {PageRestrictionReason::kSafetyPolicy,
       ProtoContext::PAGE_RESTRICTION_REASON_SAFETY_POLICY,
       "PAGE_RESTRICTION_REASON_SAFETY_POLICY"},
      {PageRestrictionReason::kRendererUnavailable,
       ProtoContext::PAGE_RESTRICTION_REASON_RENDERER_UNAVAILABLE,
       "PAGE_RESTRICTION_REASON_RENDERER_UNAVAILABLE"},
  };

  for (const auto& tc : kCases) {
    SCOPED_TRACE(tc.want_name);
    client().SendContextUpdate(RestrictedPageContext{tc.input});

    const auto& sent = last_sent_frame();
    ASSERT_TRUE(sent.has_context_update());
    const auto& ctx = sent.context_update();
    EXPECT_EQ(ctx.restriction_reason(), tc.want);
    EXPECT_FALSE(ctx.has_active_tab());
    EXPECT_FALSE(ctx.has_annotated_page_content());
  }
}

TEST_F(TtcMesClientTest,
       SetupRequestUsesUnspecifiedModelPreferenceWhenFeatureDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(kTtcLiveRecipe);

  std::optional<optimization_guide::proto::TtcClientFrame> sent;
  EXPECT_CALL(model_executor_, StartStreamingSession).WillOnce([&sent] {
    return std::make_unique<FakeRemoteModelExecutionSession>(sent);
  });

  TestTtcMesClient local_client(&model_executor_);
  local_client.Connect(&observer_, {});

  ASSERT_TRUE(sent.has_value());
  ASSERT_TRUE(sent->has_setup_request());
  EXPECT_EQ(sent->setup_request().model_preference(),
            optimization_guide::proto::MODEL_PREFERENCE_UNSPECIFIED);
}

TEST_F(TtcMesClientTest,
       SetupRequestUsesFallbackModelPreferenceWhenConfigured) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(kTtcLiveRecipe,
                                                  {{"LiveRecipe", "fallback"}});

  std::optional<optimization_guide::proto::TtcClientFrame> sent;
  EXPECT_CALL(model_executor_, StartStreamingSession).WillOnce([&sent] {
    return std::make_unique<FakeRemoteModelExecutionSession>(sent);
  });

  TestTtcMesClient local_client(&model_executor_);
  local_client.Connect(&observer_, {});

  ASSERT_TRUE(sent.has_value());
  ASSERT_TRUE(sent->has_setup_request());
  EXPECT_EQ(sent->setup_request().model_preference(),
            optimization_guide::proto::MODEL_PREFERENCE_FALLBACK);
}

TEST_F(TtcMesClientTest, SetupRequestUsesDefaultModelPreferenceWhenConfigured) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(kTtcLiveRecipe,
                                                  {{"LiveRecipe", "default"}});

  std::optional<optimization_guide::proto::TtcClientFrame> sent;
  EXPECT_CALL(model_executor_, StartStreamingSession).WillOnce([&sent] {
    return std::make_unique<FakeRemoteModelExecutionSession>(sent);
  });

  TestTtcMesClient local_client(&model_executor_);
  local_client.Connect(&observer_, {});

  ASSERT_TRUE(sent.has_value());
  ASSERT_TRUE(sent->has_setup_request());
  EXPECT_EQ(sent->setup_request().model_preference(),
            optimization_guide::proto::MODEL_PREFERENCE_DEFAULT);
}

TEST_F(TtcMesClientTest, GetSessionIdTracksSessionStatusAndClose) {
  EXPECT_EQ(client().GetSessionId(), std::nullopt);

  optimization_guide::proto::TtcServerFrame empty_status_frame;
  empty_status_frame.mutable_session_status();
  client().HandleServerFrame(empty_status_frame);
  EXPECT_EQ(client().GetSessionId(), std::nullopt);

  optimization_guide::proto::TtcServerFrame status_frame;
  status_frame.mutable_session_status()->set_server_session_id(
      "test-session-123");
  client().HandleServerFrame(status_frame);
  EXPECT_EQ(client().GetSessionId(), "test-session-123");

  client().Close();
  EXPECT_EQ(client().GetSessionId(), std::nullopt);
}

TEST_F(TtcMesClientTest, SendContextUpdatePopulatesActiveTab) {
  client().SendContextUpdate(SharedPageContext(TabContextInfo(
      GURL("https://a.test/doc.pdf"), "doc.pdf", "application/pdf")));

  const auto& update = last_sent_frame().context_update();
  EXPECT_EQ(update.active_tab().url(), "https://a.test/doc.pdf");
  EXPECT_EQ(update.active_tab().title(), "doc.pdf");
  EXPECT_EQ(update.active_tab().mime_type(), "application/pdf");
  // Empty page content isn't sent.
  EXPECT_FALSE(update.has_annotated_page_content());
}

TEST_F(TtcMesClientTest, SendContextUpdateClearsFieldsForClearedPageContext) {
  client().SendContextUpdate(ClearedPageContext{});

  const auto& sent = last_sent_frame();
  ASSERT_TRUE(sent.has_context_update());
  const auto& ctx = sent.context_update();
  EXPECT_FALSE(ctx.has_active_tab());
  EXPECT_FALSE(ctx.has_annotated_page_content());
  EXPECT_FALSE(ctx.has_restriction_reason());
  EXPECT_EQ(ctx.restriction_reason(), optimization_guide::proto::ContextUpdate::
                                          PAGE_RESTRICTION_REASON_UNSPECIFIED);
  EXPECT_EQ(ctx.ByteSizeLong(), 0u);
}

TEST_F(TtcMesClientTest, SendToolSetUpdatePopulatesToolDeclaration) {
  std::vector<ToolDefinition> tools;
  actor::ToolDeclaration open_url(
      "open_url", "Opens a URL.",
      base::DictValue()
          .Set("type", "object")
          .Set("properties",
               base::DictValue().Set("url",
                                     base::DictValue().Set("type", "string"))),
      {});
  tools.emplace_back(std::move(open_url), ToolDefinition::Behavior::kBlocking,
                     ToolDefinition::Verbalization::kSilentAction);

  actor::ToolDeclaration go_back("go_back", "Navigates back.",
                                 base::DictValue()
                                     .Set("type", "object")
                                     .Set("properties", base::DictValue()),
                                 {});
  tools.emplace_back(std::move(go_back), ToolDefinition::Behavior::kBlocking,
                     ToolDefinition::Verbalization::kSilentAction);

  actor::ToolDeclaration click(
      "click", "Clicks an element.",
      base::DictValue()
          .Set("type", "object")
          .Set("properties",
               base::DictValue().Set("dom_node_id",
                                     base::DictValue().Set("type", "integer"))),
      {{"dom_node_id", actor::ArgumentResolution::kDomNode}});
  tools.emplace_back(std::move(click), ToolDefinition::Behavior::kBlocking,
                     ToolDefinition::Verbalization::kSilentAction);

  client().SendToolSetUpdate(tools);

  const auto& active_tools = last_sent_frame().toolset_update().active_tools();
  ASSERT_EQ(active_tools.size(), 3);

  EXPECT_EQ(active_tools[0].tool_declaration().name(), "open_url");
  EXPECT_EQ(active_tools[0].tool_declaration().description(), "Opens a URL.");
  EXPECT_EQ(active_tools[0].tool_declaration().parameters_json_schema(),
            R"({"properties":{"url":{"type":"string"}},"type":"object"})");
  EXPECT_TRUE(active_tools[0].tool_declaration().resolved_arguments().empty());

  EXPECT_EQ(active_tools[1].tool_declaration().name(), "go_back");
  EXPECT_EQ(active_tools[1].tool_declaration().description(),
            "Navigates back.");
  EXPECT_FALSE(active_tools[1].tool_declaration().has_parameters_json_schema());
  EXPECT_TRUE(active_tools[1].tool_declaration().resolved_arguments().empty());

  EXPECT_EQ(active_tools[2].tool_declaration().name(), "click");
  EXPECT_EQ(active_tools[2].tool_declaration().description(),
            "Clicks an element.");
  EXPECT_EQ(
      active_tools[2].tool_declaration().parameters_json_schema(),
      R"({"properties":{"dom_node_id":{"type":"integer"}},"type":"object"})");
  EXPECT_THAT(active_tools[2].tool_declaration().resolved_arguments(),
              testing::UnorderedElementsAre(testing::Pair(
                  "dom_node_id", optimization_guide::proto::ToolDeclaration::
                                     ARGUMENT_RESOLUTION_DOM_NODE)));
}

TEST_F(TtcMesClientTest, SendAudioStreamEndSendsFrameWithTimestamp) {
  last_sent_frame_.reset();
  client().SendAudioStreamEnd();

  ASSERT_TRUE(last_sent_frame_.has_value());
  EXPECT_TRUE(last_sent_frame_->has_audio_stream_end());
  EXPECT_TRUE(last_sent_frame_->has_client_timestamp_ms());
  EXPECT_GT(last_sent_frame_->client_timestamp_ms(), 0);
  EXPECT_EQ(debug_sink_.dropped, 0);
}

TEST_F(TtcMesClientTest, SendAudioStreamEndDropsFrameWhenDisconnected) {
  client().Close();
  last_sent_frame_.reset();

  client().SendAudioStreamEnd();

  EXPECT_FALSE(last_sent_frame_.has_value());
  EXPECT_EQ(debug_sink_.dropped, 1);
}

TEST_F(TtcMesClientTest, ConnectPopulatesCompleteToolsetOnSetupRequest) {
  std::optional<optimization_guide::proto::TtcClientFrame> sent;
  EXPECT_CALL(model_executor_, StartStreamingSession).WillOnce([&sent] {
    return std::make_unique<FakeRemoteModelExecutionSession>(sent);
  });

  std::vector<ToolDefinition> tools;
  tools.emplace_back(
      actor::ToolDeclaration("open_url", "Opens a URL.",
                             base::DictValue().Set("type", "object"), {}),
      ToolDefinition::Behavior::kBlocking,
      ToolDefinition::Verbalization::kSilentAction);

  TestTtcMesClient local_client(&model_executor_);
  local_client.Connect(&observer_, base::span<const ToolDefinition>(tools));

  ASSERT_TRUE(sent.has_value());
  ASSERT_TRUE(sent->setup_request().has_complete_toolset());
  const auto& active_tools =
      sent->setup_request().complete_toolset().active_tools();
  ASSERT_EQ(active_tools.size(), 1);
  EXPECT_EQ(active_tools[0].tool_declaration().name(), "open_url");
}

TEST_F(TtcMesClientTest, ConnectWithEmptyToolsetStillSetsCompleteToolset) {
  std::optional<optimization_guide::proto::TtcClientFrame> sent;
  EXPECT_CALL(model_executor_, StartStreamingSession).WillOnce([&sent] {
    return std::make_unique<FakeRemoteModelExecutionSession>(sent);
  });

  TestTtcMesClient local_client(&model_executor_);
  local_client.Connect(&observer_, {});

  ASSERT_TRUE(sent.has_value());
  ASSERT_TRUE(sent->has_setup_request());
  EXPECT_TRUE(sent->setup_request().has_complete_toolset());
  EXPECT_TRUE(sent->setup_request().complete_toolset().active_tools().empty());
}

}  // namespace ttc
