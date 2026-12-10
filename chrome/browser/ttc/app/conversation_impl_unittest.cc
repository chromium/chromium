// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ttc/app/conversation_impl.h"

#include <algorithm>
#include <memory>
#include <optional>
#include <vector>

#include "base/compiler_specific.h"
#include "base/containers/span.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/notreached.h"
#include "base/run_loop.h"
#include "base/task/sequenced_task_runner.h"
#include "base/test/bind.h"
#include "base/test/run_until.h"
#include "base/values.h"
#include "build/build_config.h"
#include "chrome/browser/ttc/app/audio_controller_impl.h"
#include "chrome/browser/ttc/core/session_controller.h"
#include "chrome/browser/ttc/core/states.h"
#include "chrome/test/base/testing_profile.h"
#include "components/actor/core/tool_declaration.h"
#include "components/ttc/app/public/error_codes.h"
#include "components/ttc/app/public/page_context_types.h"
#include "components/ttc/app/public/session_journal.h"
#include "components/ttc/app/public/test_utils.h"
#include "components/ttc/app/public/tool_types.h"
#include "components/ttc/app/test_utils.h"
#include "components/ttc/app/ttc_backend.h"
#include "content/public/test/browser_task_environment.h"
#include "media/audio/audio_system_impl.h"
#include "media/audio/mock_audio_manager.h"
#include "media/audio/test_audio_thread.h"
#include "media/base/audio_bus.h"
#include "media/base/audio_capturer_source.h"
#include "media/base/audio_parameters.h"
#include "media/base/audio_sample_types.h"
#include "media/base/channel_layout.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace ttc {

namespace {

class FakeSessionJournal : public SessionJournal {
 public:
  void Log(std::string_view event_name,
           std::vector<actor::mojom::JournalDetailsPtr> details,
           Track track) override {}
  void HandleServerJournalEvent(const ServerJournalEvent& event) override {}
  void LogAudio(std::string_view mime_type,
                base::span<const uint8_t> data) override {}
  std::unique_ptr<PendingAsyncEvent> BeginAsyncEvent(
      std::string_view event_name,
      std::vector<actor::mojom::JournalDetailsPtr> details) override {
    NOTREACHED();
  }
};

class FakeSessionController : public SessionController {
 public:
  explicit FakeSessionController(Profile* profile) : profile_(profile) {}
  ~FakeSessionController() override = default;

  // SessionController overrides:
  Profile* GetProfile() override { return profile_; }
  SessionJournal& GetJournal() override { return session_journal_; }
  DebugSink* GetDebugSink() override { return debug_sink_; }
  SessionLifecycle GetSessionLifecycle() const override {
    return session_lifecycle_;
  }
  void SetSessionLifecycle(SessionLifecycle lifecycle) override {
    session_lifecycle_ = lifecycle;
    if (on_lifecycle_set_) {
      on_lifecycle_set_.Run(lifecycle);
    }
  }
  void SetSessionId(const std::string& session_id) override {
    session_id_ = session_id;
  }
  void ProcessToolCallBatch(std::vector<PendingToolCall> tool_calls) override {
    for (PendingToolCall& tool_call : tool_calls) {
      last_request_ = tool_call.request.Clone();
      std::move(tool_call.callback).Run(ToolResponse::Success());
    }
  }
  std::vector<ToolDefinition> GetToolDefinitions() override {
    std::vector<ToolDefinition> tools;
    for (const ToolDefinition& tool : tools_) {
      tools.push_back(tool.Clone());
    }
    return tools;
  }
  void UserAudioLevelUpdate(float audio_level) override {
    last_audio_level_ = audio_level;
  }
  void OnMicCaptureChanged(bool capturing) override {
    mic_capturing_ = capturing;
  }
  void OnSystemMicMuteChanged(bool muted, bool at_stream_start) override {
    system_mic_mute_ = SystemMicMute{muted, at_stream_start};
  }
  void AddObserver(Observer* observer) override {}
  void RemoveObserver(Observer* observer) override {}
  void SendTextInput(const std::string& text) override {}
  void OnModelTurnStarted() override { ++turn_started_count_; }
  void OnModelTurnComplete() override { ++turn_complete_count_; }
  void OnModelInterrupted() override { ++interrupted_count_; }
  void OnInputTranscription(const std::string& text) override {
    last_input_transcription_ = text;
  }
  void OnOutputTranscription(const std::string& text) override {
    last_output_transcription_ = text;
  }
  void OnModelAudioEnvelopeReady(const AudioEnvelope& envelope) override {}
  void OnSpeakerChanged(Speaker speaker) override {}
  void OnError(ErrorCode error) override {
    last_error_ = error;
    ++error_count_;
    if (IsFatal(error)) {
      SetSessionLifecycle(SessionLifecycle::kFinished);
    }
  }
  void EndSessionAsync() override {
    ++end_session_count_;
    SetSessionLifecycle(SessionLifecycle::kFinished);
  }

  struct SystemMicMute {
    bool muted;
    bool at_stream_start;
  };

  const ToolRequest& last_request() const { return last_request_; }
  std::optional<bool> mic_capturing() const { return mic_capturing_; }
  std::optional<SystemMicMute> system_mic_mute() const {
    return system_mic_mute_;
  }
  std::optional<float> last_audio_level() const { return last_audio_level_; }
  std::optional<ErrorCode> last_error() const { return last_error_; }
  int error_count() const { return error_count_; }
  int end_session_count() const { return end_session_count_; }
  int turn_started_count() const { return turn_started_count_; }
  int turn_complete_count() const { return turn_complete_count_; }
  int interrupted_count() const { return interrupted_count_; }
  const std::string& last_input_transcription() const {
    return last_input_transcription_;
  }
  const std::string& last_output_transcription() const {
    return last_output_transcription_;
  }
  const std::optional<std::string>& session_id() const { return session_id_; }

  // Called whenever the lifecycle is set, once it's set.
  void set_on_lifecycle_set(
      base::RepeatingCallback<void(SessionLifecycle)> callback) {
    on_lifecycle_set_ = std::move(callback);
  }

  void AddToolDefinition(const std::string& name) {
    tools_.emplace_back(
        actor::ToolDeclaration(name, /*description=*/"", base::DictValue(), {}),
        ToolDefinition::Behavior::kBlocking,
        ToolDefinition::Verbalization::kSilentAction);
  }

 private:
  raw_ptr<Profile> profile_;
  ToolRequest last_request_;
  std::optional<float> last_audio_level_;
  std::optional<bool> mic_capturing_;
  std::optional<SystemMicMute> system_mic_mute_;
  std::optional<ErrorCode> last_error_;
  int error_count_ = 0;
  int end_session_count_ = 0;
  int turn_started_count_ = 0;
  int turn_complete_count_ = 0;
  int interrupted_count_ = 0;
  std::string last_input_transcription_;
  std::string last_output_transcription_;
  std::optional<std::string> session_id_;
  std::vector<ToolDefinition> tools_;
  SessionLifecycle session_lifecycle_ = SessionLifecycle::kInitializing;
  base::RepeatingCallback<void(SessionLifecycle)> on_lifecycle_set_;
  FakeSessionJournal session_journal_;
  // Null, as in production while the debug tools are off.
  raw_ptr<DebugSink> debug_sink_ = nullptr;
};

}  // namespace

class ConversationImplTest : public testing::Test {
 public:
  ConversationImplTest() {
    audio_manager_.SetHasInputDevices(true);
    audio_manager_.SetInputStreamParameters(
        media::AudioParameters(media::AudioParameters::AUDIO_PCM_LOW_LATENCY,
                               media::ChannelLayoutConfig::Mono(),
                               /*sample_rate=*/48000,
                               /*frames_per_buffer=*/480));
  }

  ~ConversationImplTest() override { audio_manager_.Shutdown(); }

  void TearDown() override {
    // The AudioController must be destroyed before `audio_manager_` is shut
    // down in the destructor.
    conversation_.reset();
  }

 protected:
  // Creates the ConversationImpl under test, wired to a MockTtcBackend and an
  // AudioController backed by `audio_manager_`. Both are reachable via
  // backend() and audio_controller().
  ConversationImpl& CreateConversation() {
    auto backend = std::make_unique<MockTtcBackend>();
    ON_CALL(*backend, GetSessionId()).WillByDefault([]() {
      return std::optional<std::string>("test-session-id");
    });
    conversation_ = std::make_unique<ConversationImpl>(
        std::move(backend),
        std::make_unique<AudioControllerImpl>(GetAudioStreamFactoryBinder(),
                                              GetAudioSystemFactory()),
        session_controller_);
    return *conversation_;
  }

  MockTtcBackend& backend() {
    return static_cast<MockTtcBackend&>(*conversation_->backend());
  }

  AudioControllerImpl& audio_controller() {
    return static_cast<AudioControllerImpl&>(
        *conversation_->audio_controller());
  }

  // Returns a binder dropping the audio stream factory receiver, so that no
  // real audio service is reached.
  AudioControllerImpl::AudioStreamFactoryBinder GetAudioStreamFactoryBinder() {
    return base::BindLambdaForTesting(
        [](mojo::PendingReceiver<media::mojom::AudioStreamFactory>) {});
  }

  // Returns a factory handing out AudioSystems backed by `audio_manager_`.
  AudioControllerImpl::AudioSystemFactory GetAudioSystemFactory() {
    return base::BindLambdaForTesting(
        [this]() -> std::unique_ptr<media::AudioSystem> {
          return std::make_unique<media::AudioSystemImpl>(&audio_manager_);
        });
  }

  content::BrowserTaskEnvironment task_environment_;
  TestingProfile profile_;
  FakeSessionController session_controller_{&profile_};
  media::MockAudioManager audio_manager_{
      std::make_unique<media::TestAudioThread>()};
  std::unique_ptr<ConversationImpl> conversation_;
  const media::AudioParameters params_{
      media::AudioParameters::AUDIO_PCM_LOW_LATENCY,
      media::ChannelLayoutConfig::Mono(), /*sample_rate=*/16000,
      /*frames_per_buffer=*/1600};
  const std::vector<int16_t> samples_ = std::vector<int16_t>(1600, 8192);
};

TEST_F(ConversationImplTest, ConstructorInitializesComponents) {
  ConversationImpl& conversation = CreateConversation();
  EXPECT_NE(conversation.audio_controller(), nullptr);
  ASSERT_NE(conversation.backend(), nullptr);
  EXPECT_FALSE(conversation.backend()->is_transport_connected());
}

TEST_F(ConversationImplTest, AudioOutputPlaysToAudioController) {
  ConversationImpl& conversation = CreateConversation();

  std::vector<int16_t> audio_data(1600, 0x1515);
  EXPECT_FALSE(audio_controller().is_playing());

  conversation.OnAudioOutput(audio_data, /*sequence_number=*/1);
  EXPECT_TRUE(audio_controller().is_playing());

  auto bus = media::AudioBus::Create(1, 1600);
  int frames = audio_controller().Render(base::TimeDelta(),
                                         base::TimeTicks::Now(), {}, bus.get());
  EXPECT_EQ(frames, 1600);
}

TEST_F(ConversationImplTest, InterruptionClearsAudioQueue) {
  ConversationImpl& conversation = CreateConversation();

  std::vector<int16_t> audio_data(1600, 0x2525);
  conversation.OnAudioOutput(audio_data, /*sequence_number=*/2);
  EXPECT_TRUE(audio_controller().is_playing());

  // Interruption triggers queue flush
  conversation.OnGenerationStateChanged(/*started=*/false, /*completed=*/false,
                                        /*interrupted=*/true);
  EXPECT_FALSE(audio_controller().is_playing());
}

TEST_F(ConversationImplTest, BackendErrorIsReportedToSessionController) {
  ConversationImpl& conversation = CreateConversation();

  EXPECT_EQ(session_controller_.last_error(), std::nullopt);

  conversation.OnBackendError(ErrorCode::kRateLimited);
  EXPECT_EQ(session_controller_.last_error(), ErrorCode::kRateLimited);
}

TEST_F(ConversationImplTest, BackendClosedEndsSession) {
  ConversationImpl& conversation = CreateConversation();

  conversation.OnBackendInitialized();
  EXPECT_EQ(session_controller_.GetSessionLifecycle(), SessionLifecycle::kLive);

  conversation.OnBackendClosed();
  EXPECT_EQ(session_controller_.end_session_count(), 1);
  EXPECT_EQ(session_controller_.error_count(), 0);
}

TEST_F(ConversationImplTest,
       BackendClosedDuringInitializingReportsInternalBackendError) {
  ConversationImpl& conversation = CreateConversation();
  EXPECT_EQ(session_controller_.GetSessionLifecycle(),
            SessionLifecycle::kInitializing);

  conversation.OnBackendClosed();
  EXPECT_EQ(session_controller_.error_count(), 1);
  EXPECT_EQ(session_controller_.last_error(), ErrorCode::kInternalBackendError);
  EXPECT_EQ(session_controller_.end_session_count(), 0);
}

TEST_F(ConversationImplTest,
       BackendClosedAfterPermissionDeniedDoesNotOverwriteError) {
  ConversationImpl& conversation = CreateConversation();

  conversation.OnBackendError(ErrorCode::kPermissionDenied);
  conversation.OnBackendClosed();
  EXPECT_EQ(session_controller_.error_count(), 1);
  EXPECT_EQ(session_controller_.last_error(), ErrorCode::kPermissionDenied);
  EXPECT_EQ(session_controller_.end_session_count(), 0);
}

TEST_F(ConversationImplTest, ToolCallForwardedToSessionController) {
  ConversationImpl& conversation = CreateConversation();

  ToolRequest tool_request;
  tool_request.name = "navigate";
  tool_request.arguments.Set("url", "abc");

  std::optional<ToolResponse> response;
  std::vector<PendingToolCall> batch;
  batch.emplace_back(std::move(tool_request),
                     base::BindLambdaForTesting([&](ToolResponse result) {
                       response = std::move(result);
                     }));
  conversation.OnToolCallBatch(std::move(batch));

  // The request should have reached the SessionController (unchanged).
  EXPECT_EQ(session_controller_.last_request().name, "navigate");
  const std::string* url =
      session_controller_.last_request().arguments.FindString("url");
  ASSERT_TRUE(url);
  EXPECT_EQ(*url, "abc");

  // The response should be routed back from the SessionController.
  ASSERT_TRUE(response.has_value());
  EXPECT_TRUE(response->Ok());
}

TEST_F(ConversationImplTest, StartAndStopWiring) {
  ConversationImpl& conversation = CreateConversation();

  EXPECT_CALL(backend(), Connect(&conversation)).Times(1);
  conversation.Start();
  EXPECT_FALSE(audio_controller().is_capturing());

  conversation.OnBackendInitialized();
  EXPECT_TRUE(audio_controller().is_capturing());

  EXPECT_CALL(backend(), Close()).Times(1);
  conversation.Stop();
  EXPECT_FALSE(audio_controller().is_capturing());
}

TEST_F(ConversationImplTest, CaptureStartAndStopReportedToSession) {
  ConversationImpl& conversation = CreateConversation();
  conversation.Start();
  conversation.OnBackendInitialized();

  // Capture is requested once the device parameters arrive.
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return session_controller_.mic_capturing().value_or(false); }));

  audio_controller().StopCapture();
  EXPECT_EQ(session_controller_.mic_capturing(), false);
}

TEST_F(ConversationImplTest, SystemMicMuteReportedToSession) {
  ConversationImpl& conversation = CreateConversation();
  conversation.Start();

  // A stream that opens muted reports it before any audio is captured.
  audio_controller().OnCaptureMuted(true);
  ASSERT_TRUE(session_controller_.system_mic_mute().has_value());
  EXPECT_TRUE(session_controller_.system_mic_mute()->muted);
  EXPECT_TRUE(session_controller_.system_mic_mute()->at_stream_start);

  base::RunLoop run_loop;
  EXPECT_CALL(backend(), SendAudioChunk(testing::_)).WillOnce([&run_loop] {
    run_loop.Quit();
  });
  auto bus = media::AudioBus::Create(1, 1600);
  bus->Zero();
  audio_controller().Capture(bus.get(), base::TimeTicks::Now(), {}, 1.0);
  run_loop.Run();

  // Once audio has flowed, a change comes from the system while capturing.
  audio_controller().OnCaptureMuted(false);
  EXPECT_FALSE(session_controller_.system_mic_mute()->muted);
  EXPECT_FALSE(session_controller_.system_mic_mute()->at_stream_start);
}

TEST_F(ConversationImplTest, CapturedAudioRoutedToBackend) {
  ConversationImpl& conversation = CreateConversation();
  conversation.Start();

  // Use values that have exact representations in float:
  // e.g. 4096 = 4096/32768 = 0.125f, 8192 = 0.25f, 16384 = 0.5f.
  // The FIFO expects a full 100ms chunk (1600 frames at 16kHz) to emit.
  const size_t kNumFrames = 1600;
  std::vector<int16_t> samples(kNumFrames);
  for (size_t i = 0; i < kNumFrames; ++i) {
    samples[i] = (i % 2 == 0) ? 4096 : 8192;
  }

  base::RunLoop run_loop;
  EXPECT_CALL(backend(), SendAudioChunk(testing::ElementsAreArray(samples)))
      .WillOnce([&run_loop] { run_loop.Quit(); });

  auto bus = media::AudioBus::Create(1, samples.size());
  for (size_t i = 0; i < samples.size(); ++i) {
    bus->channel(0)[i] =
        media::SignedInt16SampleTypeTraits::ToFloat(samples[i]);
  }
  audio_controller().Capture(bus.get(), base::TimeTicks::Now(), {}, 1.0);
  run_loop.Run();
}

TEST_F(ConversationImplTest, CapturedAudioLevelReportedToSession) {
  ConversationImpl& conversation = CreateConversation();
  conversation.Start();

  base::RunLoop run_loop;
  EXPECT_CALL(backend(), SendAudioChunk(testing::_)).WillOnce([&run_loop] {
    run_loop.Quit();
  });

  auto bus = media::AudioBus::Create(1, 1600);
  constexpr float kAmplitude = 0.25f;
  std::ranges::fill(bus->channel(0), kAmplitude);
  audio_controller().Capture(bus.get(), base::TimeTicks::Now(), {}, 1.0);
  run_loop.Run();

  ASSERT_TRUE(session_controller_.last_audio_level().has_value());
  EXPECT_FLOAT_EQ(*session_controller_.last_audio_level(), kAmplitude);
}

TEST_F(ConversationImplTest, OnPlaybackCompletedReportsStatus) {
  ConversationImpl& conversation = CreateConversation();
  conversation.Start();
  conversation.OnModelTurnStateUpdate(ModelTurnStateUpdate::kTurnStarted,
                                      /*generation_id=*/42);

  base::RunLoop run_loop;
  EXPECT_CALL(backend(), ReportPlaybackStatus(testing::_,
                                              /*playback_complete=*/false,
                                              /*generation_id=*/42))
      .Times(testing::AnyNumber());
  // 100 frames at 24kHz is 4166.67 us, rounded up via ceil(100e6 / 24000) to
  // 4167 us.
  EXPECT_CALL(backend(), ReportPlaybackStatus(base::Microseconds(4167),
                                              /*playback_complete=*/true,
                                              /*generation_id=*/42))
      .WillOnce([&run_loop] { run_loop.Quit(); });

  std::vector<int16_t> samples(100, 1000);
  audio_controller().PlayAudio(samples);
  conversation.OnModelTurnStateUpdate(
      ModelTurnStateUpdate::kGenerationCompleted, /*generation_id=*/42);

  auto bus = media::AudioBus::Create(1, 100);
  audio_controller().Render(base::TimeDelta(), base::TimeTicks::Now(), {},
                            bus.get());
  run_loop.Run();
}

TEST_F(ConversationImplTest,
       OnModelTurnStateUpdateForwardsOnlyTurnStartedToSessionController) {
  ConversationImpl& conversation = CreateConversation();
  conversation.Start();
  EXPECT_EQ(session_controller_.turn_started_count(), 0);

  conversation.OnModelTurnStateUpdate(ModelTurnStateUpdate::kTurnStarted,
                                      /*generation_id=*/1);
  EXPECT_EQ(session_controller_.turn_started_count(), 1);

  conversation.OnModelTurnStateUpdate(
      ModelTurnStateUpdate::kGenerationCompleted, /*generation_id=*/1);
  conversation.OnModelTurnStateUpdate(ModelTurnStateUpdate::kInterrupted,
                                      /*generation_id=*/1);
  conversation.OnModelTurnStateUpdate(ModelTurnStateUpdate::kTurnCompleted,
                                      /*generation_id=*/1);
  EXPECT_EQ(session_controller_.turn_started_count(), 1);

  conversation.OnModelTurnStateUpdate(ModelTurnStateUpdate::kTurnStarted,
                                      /*generation_id=*/2);
  EXPECT_EQ(session_controller_.turn_started_count(), 2);
}

TEST_F(ConversationImplTest, SendTextInputForwardsToBackend) {
  ConversationImpl& conversation = CreateConversation();

  EXPECT_CALL(backend(), SendTextInput("hello world")).Times(1);
  conversation.SendTextInput("hello world");
}

TEST_F(ConversationImplTest, SendContextUpdateForwardsToBackend) {
  ConversationImpl& conversation = CreateConversation();

  EXPECT_CALL(backend(), SendContextUpdate(RestrictedContextIs(
                             PageRestrictionReason::kEnterprisePolicy)))
      .Times(1);
  conversation.SendContextUpdate(
      RestrictedPageContext{PageRestrictionReason::kEnterprisePolicy});
}

TEST_F(ConversationImplTest,
       OnPageContextInvalidatedSendsClearedContextToBackend) {
  ConversationImpl& conversation = CreateConversation();

  EXPECT_CALL(backend(), SendContextUpdate(ClearedContextIs())).Times(1);
  conversation.OnPageContextInvalidated();
}

TEST_F(ConversationImplTest, ContextUpdatesIgnoredAfterSessionFinished) {
  ConversationImpl& conversation = CreateConversation();
  conversation.Start();
  conversation.OnBackendInitialized();
  conversation.OnBackendClosed();
  ASSERT_EQ(session_controller_.GetSessionLifecycle(),
            SessionLifecycle::kFinished);

  EXPECT_CALL(backend(), SendContextUpdate(testing::_)).Times(0);
  conversation.OnPageContextInvalidated();
  conversation.SendContextUpdate(SharedPageContext{});
}

TEST_F(ConversationImplTest, BackendInitializedSendsToolSetUpdate) {
  session_controller_.AddToolDefinition("navigate");

  ConversationImpl& conversation = CreateConversation();

  std::vector<std::string> sent_tool_names;
  EXPECT_CALL(backend(), SendToolSetUpdate(testing::_))
      .WillOnce([&sent_tool_names](const std::vector<ToolDefinition>& tools) {
        for (const ToolDefinition& tool : tools) {
          sent_tool_names.push_back(tool.declaration.name);
        }
      });
  conversation.OnBackendInitialized();
  EXPECT_THAT(sent_tool_names, testing::ElementsAre("navigate"));
}

TEST_F(ConversationImplTest, BackendShutdownDoesNotSendToolSetUpdate) {
  session_controller_.AddToolDefinition("navigate");

  ConversationImpl& conversation = CreateConversation();

  EXPECT_CALL(backend(), SendToolSetUpdate(testing::_)).Times(0);
  conversation.OnBackendClosed();
}

TEST_F(ConversationImplTest, BackendErrorDoesNotSendToolSetUpdate) {
  session_controller_.AddToolDefinition("navigate");

  ConversationImpl& conversation = CreateConversation();

  // The tool set is only sent once the backend is initialized; a session
  // that closes or fails has nothing to send it for.
  EXPECT_CALL(backend(), SendToolSetUpdate(testing::_)).Times(0);
  conversation.OnBackendError(ErrorCode::kUnknown);
}

TEST_F(ConversationImplTest, AudioCaptureErrorIsReported) {
  audio_manager_.SetHasInputDevices(false);
  ConversationImpl& conversation = CreateConversation();

  conversation.Start();
  conversation.OnBackendInitialized();
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return session_controller_.error_count() > 0; }));

  EXPECT_EQ(session_controller_.error_count(), 1);
  EXPECT_EQ(session_controller_.last_error(),
            ErrorCode::kAudioNoMicrophoneDetected);
  EXPECT_FALSE(audio_controller().is_capturing());
}

TEST_F(ConversationImplTest, AudioCaptureErrorAfterStopIsIgnored) {
  ConversationImpl& conversation = CreateConversation();
  conversation.Start();
  conversation.Stop();

  audio_controller().OnCaptureError(
      media::AudioCapturerSource::ErrorCode::kDeviceRemoved, "error");

  base::RunLoop run_loop;
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, run_loop.QuitClosure());
  run_loop.Run();

  EXPECT_EQ(session_controller_.error_count(), 0);
}

TEST_F(ConversationImplTest,
       SessionControllerNotifiedOfTurnAndTranscriptionEvents) {
  ConversationImpl& conversation = CreateConversation();

  conversation.OnTranscriptions("user said hello", "agent said hi");
  EXPECT_EQ(session_controller_.last_input_transcription(), "user said hello");
  EXPECT_EQ(session_controller_.last_output_transcription(), "agent said hi");

  conversation.OnGenerationStateChanged(/*started=*/true, /*completed=*/false,
                                        /*interrupted=*/false);
  EXPECT_EQ(session_controller_.turn_started_count(), 1);

  conversation.OnGenerationStateChanged(/*started=*/false, /*completed=*/false,
                                        /*interrupted=*/true);
  EXPECT_EQ(session_controller_.interrupted_count(), 1);

  conversation.OnGenerationStateChanged(/*started=*/false, /*completed=*/true,
                                        /*interrupted=*/false);
  EXPECT_EQ(session_controller_.turn_complete_count(), 1);
}

TEST_F(ConversationImplTest, SessionGoesLiveOnlyOnceBackendInitialized) {
  ConversationImpl& conversation = CreateConversation();

  EXPECT_CALL(backend(), Connect(&conversation)).WillOnce([&] {
    EXPECT_EQ(session_controller_.GetSessionLifecycle(),
              SessionLifecycle::kInitializing);
  });
  conversation.Start();
  EXPECT_EQ(session_controller_.GetSessionLifecycle(),
            SessionLifecycle::kInitializing);

  conversation.OnBackendInitialized();
  EXPECT_EQ(session_controller_.GetSessionLifecycle(), SessionLifecycle::kLive);
}

TEST_F(ConversationImplTest, CaptureStartsBeforeSessionGoesLive) {
  ConversationImpl& conversation = CreateConversation();
  std::optional<bool> capturing_when_live;
  session_controller_.set_on_lifecycle_set(
      base::BindLambdaForTesting([&](SessionLifecycle lifecycle) {
        if (lifecycle == SessionLifecycle::kLive) {
          capturing_when_live = audio_controller().is_capturing();
        }
      }));

  conversation.OnBackendInitialized();
  // So the session isn't seen as muted when it goes live.
  EXPECT_EQ(capturing_when_live, true);

  // The callback refers to locals of this test.
  session_controller_.set_on_lifecycle_set({});
}

TEST_F(ConversationImplTest, MuteStopsAndResumesCapture) {
  ConversationImpl& conversation = CreateConversation();
  conversation.Start();
  conversation.OnBackendInitialized();
  EXPECT_TRUE(audio_controller().is_capturing());

  conversation.SetMicMuted(true);
  EXPECT_FALSE(audio_controller().is_capturing());

  conversation.SetMicMuted(false);
  EXPECT_TRUE(audio_controller().is_capturing());
}

TEST_F(ConversationImplTest, AudioCapturedBeforeMuteIsNotSent) {
  ConversationImpl& conversation = CreateConversation();
  conversation.Start();
  conversation.OnBackendInitialized();

  // A full chunk is captured and posted to the main thread...
  auto bus = media::AudioBus::Create(1, 1600);
  std::ranges::fill(bus->channel(0), 0.25f);
  audio_controller().Capture(bus.get(), base::TimeTicks::Now(), {}, 1.0);

  // ...but the user mutes before it arrives.
  EXPECT_CALL(backend(), SendAudioChunk(testing::_)).Times(0);
  conversation.SetMicMuted(true);
  // Runs the tasks posted so far, including the one delivering the chunk.
  base::RunLoop run_loop;
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, run_loop.QuitClosure());
  run_loop.Run();

  ASSERT_TRUE(session_controller_.last_audio_level().has_value());
  EXPECT_FLOAT_EQ(*session_controller_.last_audio_level(), 0.0f);
}

TEST_F(ConversationImplTest,
       BackendInitializedForwardsSessionIdToSessionController) {
  ConversationImpl& conversation = CreateConversation();

  EXPECT_CALL(backend(), GetSessionId())
      .WillOnce(testing::Return(std::string("server-session-789")));
  conversation.OnBackendInitialized();

  EXPECT_EQ(session_controller_.session_id(), "server-session-789");
}

TEST_F(ConversationImplTest,
       BackendInitializedWithoutSessionIdReportsErrorAndCloses) {
  ConversationImpl& conversation = CreateConversation();

  EXPECT_CALL(backend(), GetSessionId())
      .WillOnce(testing::Return(std::nullopt));
  EXPECT_CALL(backend(), Close()).Times(1);

  conversation.OnBackendInitialized();
  EXPECT_EQ(session_controller_.session_id(), std::nullopt);
  EXPECT_EQ(session_controller_.last_error(), ErrorCode::kInternalBackendError);
  EXPECT_NE(session_controller_.GetSessionLifecycle(), SessionLifecycle::kLive);
}

TEST_F(ConversationImplTest, BackendInitializedIgnoredWhenSessionFinished) {
  ConversationImpl& conversation = CreateConversation();

  session_controller_.SetSessionLifecycle(SessionLifecycle::kFinished);
  EXPECT_CALL(backend(), GetSessionId()).Times(0);
  conversation.OnBackendInitialized();
  EXPECT_EQ(session_controller_.session_id(), std::nullopt);
}

class ConversationImplHotlTest : public ConversationImplTest {};

TEST_F(ConversationImplHotlTest, SinkReceivesCapturedAudioInsteadOfBackend) {
  ConversationImpl& conversation = CreateConversation();
  conversation.Start();

  std::vector<int16_t> sink_samples;
  std::optional<media::AudioParameters> sink_params;
  conversation.SetHotlAudioSink(
      base::BindLambdaForTesting([&](base::span<const int16_t> pcm_data,
                                     const media::AudioParameters& params) {
        sink_samples.assign(pcm_data.begin(), pcm_data.end());
        sink_params = params;
      }));
  EXPECT_CALL(backend(), SendAudioChunk(testing::_)).Times(0);

  constexpr float kAmplitude = 0.25f;
  conversation.OnCapturedAudio(samples_, params_, kAmplitude);

  EXPECT_EQ(sink_samples, samples_);
  ASSERT_TRUE(sink_params.has_value());
  EXPECT_EQ(sink_params->sample_rate(), 16000);
  // The voice plate keeps showing the user's audio level.
  ASSERT_TRUE(session_controller_.last_audio_level().has_value());
  EXPECT_FLOAT_EQ(*session_controller_.last_audio_level(), kAmplitude);
}

TEST_F(ConversationImplHotlTest, ClearingSinkRestoresBackend) {
  ConversationImpl& conversation = CreateConversation();
  conversation.Start();
  int sink_calls = 0;
  conversation.SetHotlAudioSink(base::BindLambdaForTesting(
      [&](base::span<const int16_t>, const media::AudioParameters&) {
        ++sink_calls;
      }));

  // Frame 1 routes to the sink, not the backend.
  EXPECT_CALL(backend(), SendAudioChunk(testing::_)).Times(0);
  conversation.OnCapturedAudio(samples_, params_, 0.1f);
  EXPECT_EQ(sink_calls, 1);

  // Clearing the sink restores routing to the backend for subsequent frames.
  conversation.SetHotlAudioSink(base::NullCallback());
  EXPECT_CALL(backend(), SendAudioChunk(testing::ElementsAreArray(samples_)))
      .Times(1);
  conversation.OnCapturedAudio(samples_, params_, 0.1f);
  EXPECT_EQ(sink_calls, 1);
}

TEST_F(ConversationImplHotlTest, SequentialSinksRouteAudioToCurrentSink) {
  ConversationImpl& conversation = CreateConversation();
  conversation.Start();

  int sink_a_calls = 0;
  conversation.SetHotlAudioSink(base::BindLambdaForTesting(
      [&](base::span<const int16_t>, const media::AudioParameters&) {
        ++sink_a_calls;
      }));
  EXPECT_CALL(backend(), SendAudioChunk(testing::_)).Times(0);
  conversation.OnCapturedAudio(samples_, params_, 0.1f);
  EXPECT_EQ(sink_a_calls, 1);

  int sink_b_calls = 0;
  conversation.SetHotlAudioSink(base::BindLambdaForTesting(
      [&](base::span<const int16_t>, const media::AudioParameters&) {
        ++sink_b_calls;
      }));
  conversation.OnCapturedAudio(samples_, params_, 0.1f);
  EXPECT_EQ(sink_a_calls, 1);
  EXPECT_EQ(sink_b_calls, 1);
}

TEST_F(ConversationImplHotlTest, StopClearsHotlAudioSink) {
  ConversationImpl& conversation = CreateConversation();
  conversation.Start();

  int sink_calls = 0;
  conversation.SetHotlAudioSink(base::BindLambdaForTesting(
      [&](base::span<const int16_t>, const media::AudioParameters&) {
        ++sink_calls;
      }));

  conversation.Stop();
  conversation.OnCapturedAudio(samples_, params_, 0.1f);
  EXPECT_EQ(sink_calls, 0);
}

TEST_F(ConversationImplHotlTest, ReentrantSinkClearingDoesNotCrash) {
  ConversationImpl& conversation = CreateConversation();
  conversation.Start();

  int sink_calls = 0;
  conversation.SetHotlAudioSink(base::BindLambdaForTesting(
      [&](base::span<const int16_t>, const media::AudioParameters&) {
        ++sink_calls;
        // Re-entrantly unregister the sink from within its own callback.
        conversation.SetHotlAudioSink(base::NullCallback());
      }));

  conversation.OnCapturedAudio(samples_, params_, 0.1f);
  EXPECT_EQ(sink_calls, 1);

  // Subsequent audio routes to backend after the re-entrant unregistration.
  EXPECT_CALL(backend(), SendAudioChunk(testing::ElementsAreArray(samples_)))
      .Times(1);
  conversation.OnCapturedAudio(samples_, params_, 0.1f);
}

// While a HOTL sink is active, incoming model audio is dropped so the sink
// only hears the user.
TEST_F(ConversationImplHotlTest, SinkSilencesModelAudio) {
  ConversationImpl& conversation = CreateConversation();
  conversation.Start();

  conversation.SetHotlAudioSink(base::BindRepeating(
      [](base::span<const int16_t>, const media::AudioParameters&) {}));

  // Incoming audio output while the sink is active is dropped and not played.
  conversation.OnAudioOutput(std::vector<int16_t>(100, 1000),
                             /*sequence_number=*/1);
  EXPECT_FALSE(audio_controller().is_playing());

  // Once the sink is cleared, audio output plays normally again.
  conversation.SetHotlAudioSink(base::NullCallback());
  conversation.OnAudioOutput(std::vector<int16_t>(100, 1000),
                             /*sequence_number=*/2);
  EXPECT_TRUE(audio_controller().is_playing());
}

TEST_F(ConversationImplHotlTest,
       DropsAudioAndCompletesPlaybackWhenHotlSinkActive) {
  ConversationImpl& conversation = CreateConversation();
  conversation.Start();

  // Activate the HOTL sink before the model turn begins so the active sink
  // completes playback reporting immediately upon turn start.
  conversation.SetHotlAudioSink(base::DoNothing());

  EXPECT_CALL(backend(), ReportPlaybackStatus(base::TimeDelta(),
                                              /*playback_complete=*/true,
                                              /*generation_id=*/101))
      .Times(1);

  conversation.OnModelTurnStateUpdate(ModelTurnStateUpdate::kTurnStarted,
                                      /*generation_id=*/101);

  conversation.OnAudioOutput(samples_, /*sequence_number=*/1);
  EXPECT_FALSE(audio_controller().is_playing());

  // Subsequent dropped chunks and turn-end transitions do not emit duplicate
  // completion reports.
  conversation.OnAudioOutput(samples_, /*sequence_number=*/2);
  conversation.OnModelTurnStateUpdate(
      ModelTurnStateUpdate::kGenerationCompleted, /*generation_id=*/101);
  conversation.OnModelTurnStateUpdate(ModelTurnStateUpdate::kTurnCompleted,
                                      /*generation_id=*/101);
}

TEST_F(ConversationImplHotlTest,
       ActivatingSinkClearsQueueAndCompletesPlayback) {
  ConversationImpl& conversation = CreateConversation();
  conversation.Start();
  conversation.OnModelTurnStateUpdate(ModelTurnStateUpdate::kTurnStarted,
                                      /*generation_id=*/102);

  const std::vector<int16_t> chunk(100, 1000);
  conversation.OnAudioOutput(chunk, /*sequence_number=*/1);
  conversation.OnAudioOutput(chunk, /*sequence_number=*/2);
  EXPECT_TRUE(audio_controller().is_playing());

  // Clearing a null sink leaves active playback untouched.
  conversation.SetHotlAudioSink(base::NullCallback());
  EXPECT_TRUE(audio_controller().is_playing());

  // Render only the first 100-frame chunk at 24kHz (ceil(100e6 / 24000) = 4167
  // us) so the second chunk remains queued and unrendered when HOTL activates.
  auto bus = media::AudioBus::Create(1, 100);
  audio_controller().Render(base::TimeDelta(), base::TimeTicks::Now(), {},
                            bus.get());
  base::RunLoop run_loop;
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, run_loop.QuitClosure());
  run_loop.Run();

  EXPECT_CALL(backend(), ReportPlaybackStatus(base::Microseconds(4167),
                                              /*playback_complete=*/true,
                                              /*generation_id=*/102))
      .Times(1);

  conversation.SetHotlAudioSink(base::DoNothing());
  EXPECT_FALSE(audio_controller().is_playing());

  // Clearing the sink before the silenced turn ends still drops trailing
  // chunks from that generation so playback does not resume mid-sentence.
  conversation.SetHotlAudioSink(base::NullCallback());
  conversation.OnAudioOutput(chunk, /*sequence_number=*/3);
  EXPECT_FALSE(audio_controller().is_playing());

  conversation.OnModelTurnStateUpdate(
      ModelTurnStateUpdate::kGenerationCompleted, /*generation_id=*/102);
  conversation.OnModelTurnStateUpdate(ModelTurnStateUpdate::kTurnCompleted,
                                      /*generation_id=*/102);

  // Subsequent turns play normally again.
  conversation.OnModelTurnStateUpdate(ModelTurnStateUpdate::kTurnStarted,
                                      /*generation_id=*/103);
  conversation.OnAudioOutput(chunk, /*sequence_number=*/1);
  EXPECT_TRUE(audio_controller().is_playing());
}

TEST_F(ConversationImplHotlTest, AudioCaptureTapCopiesAudioAndYieldsToHotl) {
  ConversationImpl& conversation = CreateConversation();
  conversation.Start();

  int tap_calls = 0;
  std::vector<int16_t> tapped_samples;
  conversation.SetAudioCaptureTap(
      base::BindLambdaForTesting([&](base::span<const int16_t> pcm_data,
                                     const media::AudioParameters& params) {
        ++tap_calls;
        tapped_samples.assign(pcm_data.begin(), pcm_data.end());
        EXPECT_EQ(params.sample_rate(), params_.sample_rate());
      }));

  // Both the tap and the backend receive captured audio.
  EXPECT_CALL(backend(), SendAudioChunk(testing::ElementsAreArray(samples_)))
      .Times(1);
  conversation.OnCapturedAudio(samples_, params_, 0.2f);
  EXPECT_EQ(tap_calls, 1);
  EXPECT_EQ(tapped_samples, samples_);
  testing::Mock::VerifyAndClearExpectations(&backend());

  // While a HOTL sink is active, neither the tap nor the backend receives it.
  int hotl_calls = 0;
  conversation.SetHotlAudioSink(base::BindLambdaForTesting(
      [&](base::span<const int16_t>, const media::AudioParameters&) {
        ++hotl_calls;
      }));
  EXPECT_CALL(backend(), SendAudioChunk).Times(0);
  conversation.OnCapturedAudio(samples_, params_, 0.2f);
  EXPECT_EQ(hotl_calls, 1);
  EXPECT_EQ(tap_calls, 1);
  testing::Mock::VerifyAndClearExpectations(&backend());

  // Clearing the HOTL sink resumes delivery to both the tap and the backend.
  conversation.SetHotlAudioSink(base::NullCallback());
  EXPECT_CALL(backend(), SendAudioChunk(testing::ElementsAreArray(samples_)))
      .Times(1);
  conversation.OnCapturedAudio(samples_, params_, 0.2f);
  EXPECT_EQ(tap_calls, 2);
  testing::Mock::VerifyAndClearExpectations(&backend());

  // Clearing the tap stops tap delivery while keeping backend delivery.
  conversation.SetAudioCaptureTap(base::NullCallback());
  EXPECT_CALL(backend(), SendAudioChunk(testing::ElementsAreArray(samples_)))
      .Times(1);
  conversation.OnCapturedAudio(samples_, params_, 0.2f);
  EXPECT_EQ(tap_calls, 2);
}

TEST_F(ConversationImplTest, AudioCaptureTapReentrantUnregisterAndStop) {
  ConversationImpl& conversation = CreateConversation();
  conversation.Start();

  int tap_calls = 0;
  conversation.SetAudioCaptureTap(base::BindLambdaForTesting(
      [&](base::span<const int16_t>, const media::AudioParameters&) {
        ++tap_calls;
        conversation.SetAudioCaptureTap(base::NullCallback());
      }));
  EXPECT_CALL(backend(), SendAudioChunk(testing::ElementsAreArray(samples_)))
      .Times(2);
  conversation.OnCapturedAudio(samples_, params_, 0.2f);
  conversation.OnCapturedAudio(samples_, params_, 0.2f);
  EXPECT_EQ(tap_calls, 1);

  // Stop() destroys any active tap callback.
  bool tap_destroyed = false;
  conversation.SetAudioCaptureTap(base::BindRepeating(
      [](base::ScopedClosureRunner&, base::span<const int16_t>,
         const media::AudioParameters&) {},
      base::OwnedRef(base::ScopedClosureRunner(base::BindOnce(
          [](bool* destroyed) { *destroyed = true; }, &tap_destroyed)))));
  EXPECT_FALSE(tap_destroyed);
  conversation.Stop();
  EXPECT_TRUE(tap_destroyed);
}

TEST_F(ConversationImplTest,
       SetMicMutedAfterAudioSentSendsAudioStreamEndImmediately) {
  ConversationImpl& conversation = CreateConversation();
  conversation.Start();
  conversation.OnBackendInitialized();

  EXPECT_CALL(backend(), SendAudioChunk(testing::_)).Times(1);
  conversation.OnCapturedAudio(samples_, params_, 0.2f);

  EXPECT_CALL(backend(), SendAudioStreamEnd()).Times(1);
  conversation.SetMicMuted(true);
  testing::Mock::VerifyAndClearExpectations(&backend());

  // Duplicate mute without new audio does not double-send.
  EXPECT_CALL(backend(), SendAudioStreamEnd()).Times(0);
  conversation.SetMicMuted(true);
}

TEST_F(ConversationImplTest, MuteWithoutPriorAudioDoesNotSendAudioStreamEnd) {
  ConversationImpl& conversation = CreateConversation();
  conversation.Start();
  conversation.OnBackendInitialized();

  EXPECT_CALL(backend(), SendAudioStreamEnd()).Times(0);
  conversation.SetMicMuted(true);
}

TEST_F(ConversationImplTest,
       UnmuteAndRespeakSendsAudioStreamEndAgainOnNextMute) {
  ConversationImpl& conversation = CreateConversation();
  conversation.Start();
  conversation.OnBackendInitialized();

  EXPECT_CALL(backend(), SendAudioChunk(testing::_)).Times(1);
  conversation.OnCapturedAudio(samples_, params_, 0.2f);
  EXPECT_CALL(backend(), SendAudioStreamEnd()).Times(1);
  conversation.SetMicMuted(true);
  testing::Mock::VerifyAndClearExpectations(&backend());

  EXPECT_CALL(backend(), SendAudioStreamEnd()).Times(0);
  conversation.SetMicMuted(false);
  EXPECT_CALL(backend(), SendAudioChunk(testing::_)).Times(1);
  conversation.OnCapturedAudio(samples_, params_, 0.2f);
  testing::Mock::VerifyAndClearExpectations(&backend());

  EXPECT_CALL(backend(), SendAudioStreamEnd()).Times(1);
  conversation.SetMicMuted(true);
}

TEST_F(ConversationImplTest,
       SystemMicMuteSendsAudioStreamEndImmediatelyOnlyAfterStreamStart) {
  ConversationImpl& conversation = CreateConversation();
  conversation.Start();
  conversation.OnBackendInitialized();

  EXPECT_CALL(backend(), SendAudioChunk(testing::_)).Times(1);
  conversation.OnCapturedAudio(samples_, params_, 0.2f);

  // Muted at stream start must not send AudioStreamEnd.
  EXPECT_CALL(backend(), SendAudioStreamEnd()).Times(0);
  conversation.OnCaptureMuted(/*muted=*/true, /*at_stream_start=*/true);
  conversation.OnCaptureMuted(/*muted=*/false, /*at_stream_start=*/false);
  testing::Mock::VerifyAndClearExpectations(&backend());

  // Mid-stream hardware mute sends immediately.
  EXPECT_CALL(backend(), SendAudioStreamEnd()).Times(1);
  conversation.OnCaptureMuted(/*muted=*/true, /*at_stream_start=*/false);
  testing::Mock::VerifyAndClearExpectations(&backend());

  // Unmuting does not send, and muting again without new audio does not send.
  EXPECT_CALL(backend(), SendAudioStreamEnd()).Times(0);
  conversation.OnCaptureMuted(/*muted=*/false, /*at_stream_start=*/false);
  conversation.OnCaptureMuted(/*muted=*/true, /*at_stream_start=*/false);
}

TEST_F(ConversationImplTest,
       SetHotlAudioSinkInterruptsSignallerAndSuppressesMuteWhileActive) {
  ConversationImpl& conversation = CreateConversation();
  conversation.Start();
  conversation.OnBackendInitialized();

  EXPECT_CALL(backend(), SendAudioChunk(testing::_)).Times(1);
  conversation.OnCapturedAudio(samples_, params_, 0.2f);

  conversation.SetHotlAudioSink(base::DoNothing());
  conversation.OnCapturedAudio(samples_, params_, 0.2f);

  EXPECT_CALL(backend(), SendAudioStreamEnd()).Times(0);
  conversation.SetMicMuted(true);
  conversation.SetMicMuted(false);
  conversation.SetHotlAudioSink(base::NullCallback());

  // Pre-HOTL audio was cleared by OnAudioInterrupted(), so muting before any
  // new backend audio does not emit AudioStreamEnd.
  conversation.SetMicMuted(true);
}

TEST_F(ConversationImplTest,
       BackendClosedAndSessionFinishedDoNotSendAudioStreamEndOnMute) {
  ConversationImpl& conversation = CreateConversation();
  conversation.Start();
  conversation.OnBackendInitialized();

  EXPECT_CALL(backend(), SendAudioChunk(testing::_)).Times(1);
  conversation.OnCapturedAudio(samples_, params_, 0.2f);

  conversation.OnBackendClosed();
  EXPECT_EQ(session_controller_.GetSessionLifecycle(),
            SessionLifecycle::kFinished);

  EXPECT_CALL(backend(), SendAudioStreamEnd()).Times(0);
  conversation.SetMicMuted(true);
  conversation.OnCaptureMuted(/*muted=*/true, /*at_stream_start=*/false);
}

}  // namespace ttc
