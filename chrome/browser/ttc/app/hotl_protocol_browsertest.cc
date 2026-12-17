// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <stdint.h>

#include <string>
#include <vector>

#include "base/check.h"
#include "base/functional/callback_helpers.h"
#include "base/run_loop.h"
#include "base/task/sequenced_task_runner.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "base/time/time.h"
#include "chrome/browser/optimization_guide/mock_remote_model_executor.h"
#include "chrome/browser/ttc/app/app_browser_test_base.h"
#include "chrome/browser/ttc/app/audio_controller_impl.h"
#include "chrome/browser/ttc/app/conversation_impl.h"
#include "chrome/browser/ttc/app/public/audio_controller.h"
#include "chrome/browser/ttc/core/features.h"
#include "chrome/browser/ttc/core/session_controller_impl.h"
#include "chrome/browser/ttc/core/states.h"
#include "components/optimization_guide/proto/features/streaming/ttc.pb.h"
#include "components/ttc/app/public/conversation.h"
#include "content/public/test/browser_test.h"
#include "media/base/audio_bus.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/protobuf/src/google/protobuf/message_lite.h"

namespace ttc {

namespace {

namespace proto = optimization_guide::proto;

class TtcHotlProtocolBrowserTest : public AppBrowserTestBase {
 public:
  TtcHotlProtocolBrowserTest() = default;
  ~TtcHotlProtocolBrowserTest() override = default;

  void StartSession() {
    ON_CALL(*model_execution_session(), Send)
        .WillByDefault(
            [playback_callback = playback_statuses_.GetRepeatingCallback(),
             tool_callback = tool_responses_.GetRepeatingCallback()](
                const google::protobuf::MessageLite& message) {
              proto::TtcClientFrame frame;
              CHECK(frame.ParseFromString(message.SerializeAsString()));
              if (frame.has_playback_status()) {
                playback_callback.Run(frame.playback_status());
              }
              if (frame.has_tool_response()) {
                tool_callback.Run(frame.tool_response());
              }
            });

    StartSessionAndConnectBackend();
    RespondSessionStatus(proto::SessionStatusResponse::STATE_CONNECTED,
                         "session_1");
    ASSERT_EQ(session_controller()->GetSessionLifecycle(),
              SessionLifecycle::kLive);
  }

  void RespondModelTurnState(proto::ModelTurnStateUpdate::State state,
                             int64_t generation_id) {
    proto::TtcServerFrame frame;
    proto::ModelTurnStateUpdate* update =
        frame.mutable_model_turn_state_update();
    update->set_state(state);
    update->set_generation_id(generation_id);
    SimulateResponse(frame);
  }

  proto::PlaybackStatus TakeNextPlaybackStatus() {
    return playback_statuses_.Take();
  }

  proto::ToolResponse TakeNextToolResponse() { return tool_responses_.Take(); }

  bool HasPlaybackStatuses() const { return playback_statuses_.IsReady(); }

  void RenderFrames(int frame_count) {
    auto* controller =
        static_cast<AudioControllerImpl*>(conversation()->audio_controller());
    auto bus = media::AudioBus::Create(1, frame_count);
    controller->Render(base::TimeDelta(), base::TimeTicks::Now(), {},
                       bus.get());
    base::RunLoop run_loop;
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, run_loop.QuitClosure());
    run_loop.Run();
  }

 protected:
  const std::vector<int16_t> samples_{std::vector<int16_t>(480, 1000)};
  base::test::TestFuture<proto::PlaybackStatus> playback_statuses_{
      base::test::TestFutureMode::kQueue};
  base::test::TestFuture<proto::ToolResponse> tool_responses_{
      base::test::TestFutureMode::kQueue};
};

class TtcHotlProtocolShortDrainBrowserTest : public TtcHotlProtocolBrowserTest {
 public:
  TtcHotlProtocolShortDrainBrowserTest() {
    drain_feature_list_.InitAndEnableFeatureWithParameters(
        kTtcHotlClickConfirmation, {{"playback_drain_timeout", "50ms"}});
  }

 private:
  base::test::ScopedFeatureList drain_feature_list_;
};

IN_PROC_BROWSER_TEST_F(
    TtcHotlProtocolBrowserTest,
    GenerationEndedBeforeConfirmationDrainsAudioAndCompletesPlayback) {
  StartSession();
  ASSERT_NE(conversation(), nullptr);
  ASSERT_NE(conversation()->audio_controller(), nullptr);

  constexpr int64_t kGenerationId = 101;
  RespondModelTurnState(proto::ModelTurnStateUpdate::TURN_STARTED,
                        kGenerationId);

  SendServerAudio(samples_, /*sequence_number=*/1);
  EXPECT_TRUE(conversation()->audio_controller()->is_playing());

  RespondModelTurnState(proto::ModelTurnStateUpdate::GENERATION_COMPLETED,
                        kGenerationId);
  EXPECT_TRUE(conversation()->audio_controller()->is_playing());

  // Trigger HOTL confirmation after generation ended while audio is still
  // queued for playback: queued audio continues draining rather than cutting
  // off mid-utterance.
  conversation()->SetHotlAudioSink(base::DoNothing());
  EXPECT_TRUE(conversation()->audio_controller()->is_playing());
  EXPECT_FALSE(HasPlaybackStatuses());

  // Rendering the queued chunk completes playback and activates the HOTL sink.
  RenderFrames(samples_.size());
  EXPECT_FALSE(conversation()->audio_controller()->is_playing());
  proto::PlaybackStatus status = TakeNextPlaybackStatus();
  EXPECT_TRUE(status.playback_complete());
  EXPECT_EQ(status.generation_id(), kGenerationId);

  RespondModelTurnState(proto::ModelTurnStateUpdate::TURN_COMPLETED,
                        kGenerationId);
  EXPECT_FALSE(HasPlaybackStatuses());
}

IN_PROC_BROWSER_TEST_F(TtcHotlProtocolShortDrainBrowserTest,
                       GenerationAfterConfirmationDefersPlaybackCompletion) {
  StartSession();
  ASSERT_NE(conversation(), nullptr);
  ASSERT_NE(conversation()->audio_controller(), nullptr);

  constexpr int64_t kGenerationId = 102;
  RespondModelTurnState(proto::ModelTurnStateUpdate::TURN_STARTED,
                        kGenerationId);

  SendServerAudio(samples_, /*sequence_number=*/1);
  EXPECT_TRUE(conversation()->audio_controller()->is_playing());

  // Trigger HOTL confirmation while model generation is still actively running.
  conversation()->SetHotlAudioSink(base::DoNothing());
  EXPECT_TRUE(conversation()->audio_controller()->is_playing());

  // Subsequent audio frames arriving during the drain window are dropped.
  SendServerAudio(samples_, /*sequence_number=*/2);
  SendServerAudio(samples_, /*sequence_number=*/3);

  // When the bounded drain timeout expires, remaining queued audio is flushed
  // without sending `playback_complete` before `GENERATION_COMPLETED`.
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return !conversation()->audio_controller()->is_playing(); }));
  EXPECT_FALSE(HasPlaybackStatuses());

  // Audio arriving after the drain timeout while HOTL is active is dropped.
  SendServerAudio(samples_, /*sequence_number=*/4);
  EXPECT_FALSE(conversation()->audio_controller()->is_playing());
  EXPECT_FALSE(HasPlaybackStatuses());

  // Once generation completes, playback completion is reported to the backend.
  RespondModelTurnState(proto::ModelTurnStateUpdate::GENERATION_COMPLETED,
                        kGenerationId);
  proto::PlaybackStatus status = TakeNextPlaybackStatus();
  EXPECT_TRUE(status.playback_complete());
  EXPECT_EQ(status.generation_id(), kGenerationId);

  RespondModelTurnState(proto::ModelTurnStateUpdate::TURN_COMPLETED,
                        kGenerationId);
  EXPECT_FALSE(HasPlaybackStatuses());
}

IN_PROC_BROWSER_TEST_F(TtcHotlProtocolBrowserTest,
                       ConfirmationBeforeTurnStartsDefersPlaybackCompletion) {
  StartSession();
  ASSERT_NE(conversation(), nullptr);
  ASSERT_NE(conversation()->audio_controller(), nullptr);

  // Activate HOTL confirmation before the model turn begins.
  conversation()->SetHotlAudioSink(base::DoNothing());

  constexpr int64_t kGenerationId = 103;
  RespondModelTurnState(proto::ModelTurnStateUpdate::TURN_STARTED,
                        kGenerationId);
  EXPECT_FALSE(HasPlaybackStatuses());

  // Incoming audio for this turn is dropped without completing playback early.
  SendServerAudio(samples_, /*sequence_number=*/1);
  EXPECT_FALSE(conversation()->audio_controller()->is_playing());
  EXPECT_FALSE(HasPlaybackStatuses());

  // Playback completion is reported once generation finishes.
  RespondModelTurnState(proto::ModelTurnStateUpdate::GENERATION_COMPLETED,
                        kGenerationId);
  proto::PlaybackStatus status = TakeNextPlaybackStatus();
  EXPECT_TRUE(status.playback_complete());
  EXPECT_EQ(status.generation_id(), kGenerationId);

  RespondModelTurnState(proto::ModelTurnStateUpdate::TURN_COMPLETED,
                        kGenerationId);
  EXPECT_FALSE(HasPlaybackStatuses());

  // Subsequent turns play normally once the sink is cleared.
  conversation()->SetHotlAudioSink(base::NullCallback());

  constexpr int64_t kNextGenerationId = 104;
  RespondModelTurnState(proto::ModelTurnStateUpdate::TURN_STARTED,
                        kNextGenerationId);
  SendServerAudio(samples_, /*sequence_number=*/1);
  EXPECT_TRUE(conversation()->audio_controller()->is_playing());
}

IN_PROC_BROWSER_TEST_F(
    TtcHotlProtocolBrowserTest,
    BlockingToolTurnDoesNotCompletePlaybackEarlyAndPlaysFollowUpAudio) {
  StartSession();
  ASSERT_NE(conversation(), nullptr);
  ASSERT_NE(conversation()->audio_controller(), nullptr);

  constexpr int64_t kGenerationId = 105;
  RespondModelTurnState(proto::ModelTurnStateUpdate::TURN_STARTED,
                        kGenerationId);

  // Simulate a blocking tool call opening HOTL confirmation before
  // `GENERATION_COMPLETED` arrives: Chrome must not send `playback_complete`
  // early, which would interrupt the backend turn before the tool response
  // arrives.
  conversation()->SetHotlAudioSink(base::DoNothing());
  SendServerAudio(samples_, /*sequence_number=*/1);
  EXPECT_FALSE(conversation()->audio_controller()->is_playing());
  EXPECT_FALSE(HasPlaybackStatuses());

  // Clearing the sink before the tool response is sent (for example, on a
  // speech error) keeps suppressing audio for the active turn.
  conversation()->SetHotlAudioSink(base::NullCallback());
  SendServerAudio(samples_, /*sequence_number=*/2);
  EXPECT_FALSE(conversation()->audio_controller()->is_playing());

  // Sending a tool response clears suppression so follow-up audio under the
  // same generation ID plays normally.
  proto::TtcServerFrame tool_frame;
  proto::ToolCall* tool_call =
      tool_frame.mutable_tool_call_batch()->add_tool_calls();
  tool_call->set_call_id("call_1");
  tool_call->set_name("unknown_tool");
  tool_call->set_arguments_json("{}");
  SimulateResponse(tool_frame);
  EXPECT_EQ(TakeNextToolResponse().call_id(), "call_1");

  SendServerAudio(samples_, /*sequence_number=*/3);
  EXPECT_TRUE(conversation()->audio_controller()->is_playing());

  RespondModelTurnState(proto::ModelTurnStateUpdate::GENERATION_COMPLETED,
                        kGenerationId);
  EXPECT_FALSE(HasPlaybackStatuses());

  RenderFrames(samples_.size());
  EXPECT_FALSE(conversation()->audio_controller()->is_playing());
  proto::PlaybackStatus status = TakeNextPlaybackStatus();
  EXPECT_TRUE(status.playback_complete());
  EXPECT_EQ(status.generation_id(), kGenerationId);

  RespondModelTurnState(proto::ModelTurnStateUpdate::TURN_COMPLETED,
                        kGenerationId);
  EXPECT_FALSE(HasPlaybackStatuses());
}

}  // namespace

}  // namespace ttc
