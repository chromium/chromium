// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/services/speech/soda_speech_recognizer_impl.h"

#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/containers/flat_map.h"
#include "base/files/file_path.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/run_loop.h"
#include "base/strings/utf_string_conversions.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/time/time.h"
#include "chrome/services/speech/soda/mock_soda_client.h"
#include "chrome/services/speech/speech_recognition_recognizer_impl.h"
#include "media/base/media_switches.h"
#include "media/mojo/mojom/audio_data.mojom.h"
#include "media/mojo/mojom/speech_recognition.mojom.h"
#include "media/mojo/mojom/speech_recognition_error_code.mojom.h"
#include "media/mojo/mojom/speech_recognition_result.h"
#include "media/mojo/mojom/speech_recognition_result.mojom.h"
#include "media/mojo/mojom/speech_recognizer.mojom.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest-param-test.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace speech {

class SodaSpeechRecognizerImplTest
    : public media::mojom::SpeechRecognitionRecognizer,
      public media::mojom::SpeechRecognitionSessionClient,
      public testing::TestWithParam<bool> {
 public:
  SodaSpeechRecognizerImplTest() {
    recognizer_ = std::make_unique<SodaSpeechRecognizerImpl>(
        /*continuous=*/GetParam(), /*sample_rate=*/48000,
        speech_recognition_recognizer_.BindNewPipeAndPassRemote(),
        mojo::NullReceiver(), session_client_.BindNewPipeAndPassRemote(),
        mojo::NullReceiver());
  }

  ~SodaSpeechRecognizerImplTest() override = default;

  void CheckEventsConsistency() {
    // Note: "!x || y" == "x implies y".
    EXPECT_TRUE(!recognition_ended_ || recognition_started_);
    EXPECT_TRUE(!audio_ended_ || audio_started_);
    EXPECT_TRUE(!sound_ended_ || sound_started_);
    EXPECT_TRUE(!audio_started_ || recognition_started_);
    EXPECT_TRUE(!sound_started_ || audio_started_);
    EXPECT_TRUE(!audio_ended_ || (sound_ended_ || !sound_started_));
    EXPECT_TRUE(!recognition_ended_ || (audio_ended_ || !audio_started_));
    EXPECT_TRUE(!recognition_context_updated_ || recognition_started_);
    EXPECT_TRUE(!recognition_context_updated_ || recognition_started_);
  }

  void CheckFinalEventsConsistency() {
    // Note: "!(x ^ y)" == "(x && y) || (!x && !x)".
    EXPECT_FALSE(recognition_started_ ^ recognition_ended_);
    EXPECT_FALSE(audio_started_ ^ audio_ended_);
    EXPECT_FALSE(sound_started_ ^ sound_ended_);
    EXPECT_EQ(sound_started_count_, sound_ended_count_);
  }

  // media::mojom::SpeechRecognitionRecognizer implementation.
  void SendAudioToSpeechRecognitionService(
      media::mojom::AudioDataS16Ptr buffer,
      std::optional<base::TimeDelta>) override {}
  void OnLanguageChanged(const std::string& language) override {}
  void OnMaskOffensiveWordsChanged(bool mask_offensive_words) override {}
  void MarkDone() override {
    mark_done_called_ = true;
    MaybeQuit();
  }
  void UpdateRecognitionContext(
      const media::SpeechRecognitionRecognitionContext& recognition_context)
      override {
    recognition_context_updated_ = true;
    MaybeQuit();
  }

  // media::mojom::SpeechRecognitionSessionClient implementation.
  void ResultRetrieved(std::vector<media::mojom::WebSpeechRecognitionResultPtr>
                           results) override {
    EXPECT_FALSE(recognition_ended_);
    result_received_ = true;
    ++result_count_;
    last_results_ = std::move(results);
    MaybeQuit();
  }

  void ErrorOccurred(media::mojom::SpeechRecognitionErrorPtr error) override {
    EXPECT_TRUE(recognition_started_);
    EXPECT_FALSE(recognition_ended_);
    error_ = error->code;
    MaybeQuit();
  }

  void Started() override {
    recognition_started_ = true;
    CheckEventsConsistency();
    MaybeQuit();
  }

  void AudioStarted() override {
    audio_started_ = true;
    CheckEventsConsistency();
    MaybeQuit();
  }

  void SoundStarted() override {
    sound_started_ = true;
    ++sound_started_count_;
    CheckEventsConsistency();
    MaybeQuit();
  }

  void SoundEnded() override {
    sound_ended_ = true;
    ++sound_ended_count_;
    CheckEventsConsistency();
    MaybeQuit();
  }

  void AudioEnded() override {
    audio_ended_ = true;
    CheckEventsConsistency();
    MaybeQuit();
  }

  void Ended() override {
    recognition_ended_ = true;
    ++recognition_ended_count_;
    CheckEventsConsistency();
    MaybeQuit();
  }

  void OnSpeechRecognitionRecognitionEvent() {
    recognizer_->OnSpeechRecognitionRecognitionEvent(
        media::SpeechRecognitionResult(
            "Quokkas are known as the happiest animals in the world due to "
            "their seemingly constant smiles and friendly demeanor.",
            /*is_final=*/true),
        base::BindOnce([](bool continue_recognition) {}));
  }

  void OnSpeechRecognitionRecognitionEventPartial() {
    recognizer_->OnSpeechRecognitionRecognitionEvent(
        media::SpeechRecognitionResult("Quokkas", /*is_final=*/false),
        base::BindOnce([](bool) {}));
  }

  void OnSpeechRecognitionRecognitionEventWithTiming() {
    media::SpeechRecognitionResult speech_result(
        "Quokkas are known as the happiest animals in the world",
        /*is_final=*/true);
    speech_result.timing_information = media::TimingInformation();
    speech_result.timing_information->audio_start_time =
        base::Milliseconds(100);
    speech_result.timing_information->audio_end_time = base::Milliseconds(600);
    recognizer_->OnSpeechRecognitionRecognitionEvent(
        speech_result, base::BindOnce([](bool continue_recognition) {}));
  }

  void OnSpeechRecognitionError() { recognizer_->OnSpeechRecognitionError(); }

  void AddAudio(int frame_count = 4800, bool loud = false) {
    auto audio_data = media::mojom::AudioDataS16::New();
    audio_data->channel_count = 1;
    audio_data->sample_rate = 48000;
    audio_data->frame_count = frame_count;
    audio_data->data.resize(frame_count, 0);
    if (loud) {
      for (int i = 0; i < frame_count; ++i) {
        // High-amplitude alternating waveform to trigger the energy endpointer.
        audio_data->data[i] = (i % 2 == 0) ? 32767 : -32767;
      }
    }
    recognizer_->AddAudioFromRenderer(std::move(audio_data));
  }

  void Abort() { recognizer_->Abort(); }
  void StopCapture() { recognizer_->StopCapture(); }
  void RecognizerUpdateRecognitionContext(
      const media::SpeechRecognitionRecognitionContext& recognition_context) {
    recognizer_->UpdateRecognitionContext(recognition_context);
  }

  void WaitForCondition(base::FunctionRef<bool()> condition) {
    while (!condition()) {
      base::RunLoop run_loop;
      quit_closure_ = run_loop.QuitClosure();
      run_loop.Run();
    }
  }

  void MaybeQuit() {
    if (quit_closure_) {
      std::move(quit_closure_).Run();
    }
  }

 protected:
  base::test::TaskEnvironment environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  mojo::Receiver<media::mojom::SpeechRecognitionSessionClient> session_client_{
      this};
  mojo::Receiver<media::mojom::SpeechRecognitionRecognizer>
      speech_recognition_recognizer_{this};

  base::test::ScopedFeatureList feature_list_;
  std::unique_ptr<SodaSpeechRecognizerImpl> recognizer_;
  bool recognition_started_ = false;
  bool recognition_ended_ = false;
  int recognition_ended_count_ = 0;
  bool result_received_ = false;
  int result_count_ = 0;
  bool audio_started_ = false;
  bool audio_ended_ = false;
  bool sound_started_ = false;
  int sound_started_count_ = 0;
  bool sound_ended_ = false;
  int sound_ended_count_ = 0;
  bool recognition_context_updated_ = false;
  bool mark_done_called_ = false;
  std::vector<media::mojom::WebSpeechRecognitionResultPtr> last_results_;
  media::mojom::SpeechRecognitionErrorCode error_ =
      media::mojom::SpeechRecognitionErrorCode::kNone;
  base::OnceClosure quit_closure_;
};

TEST_P(SodaSpeechRecognizerImplTest, Start) {
  // Recognition is started automatically as soon as the recognizer is created.
  WaitForCondition([&]() { return recognition_started_; });
  EXPECT_FALSE(audio_started_);
  EXPECT_FALSE(result_received_);
  CheckEventsConsistency();
}

TEST_P(SodaSpeechRecognizerImplTest, RecognitionEvent) {
  WaitForCondition([&]() { return recognition_started_; });

  AddAudio();
  WaitForCondition([&]() { return audio_started_; });
  CheckEventsConsistency();

  OnSpeechRecognitionRecognitionEvent();
  WaitForCondition([&]() { return result_received_; });
  CheckEventsConsistency();

  StopCapture();
  WaitForCondition([&]() { return recognition_ended_; });
  CheckEventsConsistency();
  CheckFinalEventsConsistency();
}

TEST_P(SodaSpeechRecognizerImplTest, RecognitionEventWithTimingInformation) {
  WaitForCondition([&]() { return recognition_started_; });

  AddAudio();
  WaitForCondition([&]() { return audio_started_; });
  CheckEventsConsistency();

  OnSpeechRecognitionRecognitionEventWithTiming();
  WaitForCondition([&]() { return result_received_; });
  ASSERT_FALSE(last_results_.empty());
  EXPECT_EQ(last_results_[0]->audio_start_time, base::Milliseconds(100));
  EXPECT_EQ(last_results_[0]->audio_end_time, base::Milliseconds(600));

  StopCapture();
  WaitForCondition([&]() { return recognition_ended_; });
  CheckEventsConsistency();
  CheckFinalEventsConsistency();
}

TEST_P(SodaSpeechRecognizerImplTest, Abort) {
  WaitForCondition([&]() { return recognition_started_; });

  Abort();
  WaitForCondition([&]() { return recognition_ended_; });
  CheckEventsConsistency();
  CheckFinalEventsConsistency();
}

TEST_P(SodaSpeechRecognizerImplTest, EngineError) {
  WaitForCondition([&]() { return recognition_started_; });

  OnSpeechRecognitionError();
  WaitForCondition([&]() { return recognition_ended_; });
  CheckEventsConsistency();
  CheckFinalEventsConsistency();
}

TEST_P(SodaSpeechRecognizerImplTest, StopCaptureWithNoFinalResult) {
  WaitForCondition([&]() { return recognition_started_; });

  AddAudio();
  WaitForCondition([&]() { return audio_started_; });
  CheckEventsConsistency();

  OnSpeechRecognitionRecognitionEventPartial();
  WaitForCondition([&]() { return result_received_; });
  CheckEventsConsistency();

  StopCapture();
  WaitForCondition([&]() { return audio_ended_; });
  EXPECT_FALSE(recognition_ended_);
  environment_.FastForwardBy(base::Seconds(4));
  EXPECT_FALSE(recognition_ended_);
  environment_.FastForwardBy(base::Seconds(1));
  EXPECT_TRUE(recognition_ended_);
}

TEST_P(SodaSpeechRecognizerImplTest, UpdateRecognitionContext) {
  // EVENT_START processing.
  WaitForCondition([&]() { return recognition_started_; });

  // EVENT_UPDATE_RECOGNITION_CONTEXT processing.
  RecognizerUpdateRecognitionContext(
      media::SpeechRecognitionRecognitionContext());
  WaitForCondition([&]() { return recognition_context_updated_; });
  CheckEventsConsistency();
}

TEST_P(SodaSpeechRecognizerImplTest, NoSpeechTimeoutBehavior) {
  WaitForCondition([&]() { return recognition_started_; });

  AddAudio();
  WaitForCondition([&]() { return audio_started_; });

  // Pass environment estimation.
  for (int i = 0; i < 30; ++i) {
    environment_.FastForwardBy(base::Milliseconds(100));
    AddAudio(4800, /*loud=*/false);
  }

  // Send 10 seconds of silence to trigger no-speech timeout.
  for (int i = 0; i < 100; ++i) {
    environment_.FastForwardBy(base::Milliseconds(100));
    AddAudio(4800, /*loud=*/false);
  }

  if (GetParam()) {
    base::RunLoop().RunUntilIdle();
    EXPECT_FALSE(recognition_ended_);
    EXPECT_EQ(error_, media::mojom::SpeechRecognitionErrorCode::kNone);
  } else {
    WaitForCondition([&]() { return recognition_ended_; });
    EXPECT_TRUE(recognition_ended_);
    EXPECT_EQ(error_, media::mojom::SpeechRecognitionErrorCode::kNoSpeech);
  }
}

TEST_P(SodaSpeechRecognizerImplTest, FinalResultBehavior) {
  WaitForCondition([&]() { return recognition_started_; });

  AddAudio();
  WaitForCondition([&]() { return audio_started_; });

  // Go to recognizing
  OnSpeechRecognitionRecognitionEventPartial();
  WaitForCondition([&]() { return sound_started_; });

  EXPECT_FALSE(mark_done_called_);

  // Send final result
  OnSpeechRecognitionRecognitionEvent();

  if (GetParam()) {
    // continuous=true: should NOT stop capture automatically
    WaitForCondition([&]() { return result_received_; });
    EXPECT_FALSE(recognition_ended_);
    EXPECT_FALSE(mark_done_called_);
    // We need to stop it manually to end test clean
    StopCapture();
    WaitForCondition([&]() { return recognition_ended_; });
    EXPECT_TRUE(mark_done_called_);
  } else {
    // continuous=false: should stop capture automatically and end immediately
    WaitForCondition([&]() { return recognition_ended_; });
    EXPECT_TRUE(mark_done_called_);
  }
}

TEST_P(SodaSpeechRecognizerImplTest, StopCaptureThenReceiveFinalResult) {
  WaitForCondition([&]() { return recognition_started_; });

  AddAudio();
  WaitForCondition([&]() { return audio_started_; });

  // Go to recognizing
  OnSpeechRecognitionRecognitionEventPartial();
  WaitForCondition([&]() { return sound_started_; });

  StopCapture();
  WaitForCondition([&]() { return audio_ended_; });
  EXPECT_FALSE(recognition_ended_);  // waiting for final result
  EXPECT_TRUE(mark_done_called_);

  // Send final result
  OnSpeechRecognitionRecognitionEvent();
  WaitForCondition([&]() { return recognition_ended_; });
}

TEST_P(SodaSpeechRecognizerImplTest, StopCaptureThenPartialThenFinalResult) {
  WaitForCondition([&]() { return recognition_started_; });

  AddAudio();
  WaitForCondition([&]() { return audio_started_; });

  OnSpeechRecognitionRecognitionEventPartial();
  WaitForCondition([&]() { return sound_started_ && result_received_; });

  StopCapture();
  WaitForCondition([&]() { return audio_ended_; });
  session_client_.FlushForTesting();
  speech_recognition_recognizer_.FlushForTesting();
  EXPECT_FALSE(recognition_ended_);
  EXPECT_TRUE(mark_done_called_);

  // A partial result arriving after stop should be delivered and extend the
  // final result timeout without ending recognition.
  environment_.FastForwardBy(base::Seconds(3));
  result_received_ = false;
  last_results_.clear();
  OnSpeechRecognitionRecognitionEventPartial();
  WaitForCondition([&]() { return result_received_; });
  session_client_.FlushForTesting();
  ASSERT_EQ(last_results_.size(), 1u);
  EXPECT_TRUE(last_results_[0]->is_provisional);
  EXPECT_FALSE(recognition_ended_);
  EXPECT_EQ(recognition_ended_count_, 0);

  environment_.FastForwardBy(base::Seconds(4));
  session_client_.FlushForTesting();
  EXPECT_FALSE(recognition_ended_);

  // The subsequent final result should be delivered and end recognition once,
  // without the final result timeout firing (mock time must not advance).
  result_received_ = false;
  last_results_.clear();
  const base::TimeTicks before_final = environment_.NowTicks();
  OnSpeechRecognitionRecognitionEvent();
  WaitForCondition([&]() { return recognition_ended_; });
  session_client_.FlushForTesting();
  EXPECT_EQ(environment_.NowTicks(), before_final);
  EXPECT_TRUE(result_received_);
  ASSERT_EQ(last_results_.size(), 1u);
  EXPECT_FALSE(last_results_[0]->is_provisional);
  EXPECT_EQ(recognition_ended_count_, 1);
  CheckEventsConsistency();
  CheckFinalEventsConsistency();

  environment_.FastForwardBy(base::Seconds(6));
  session_client_.FlushForTesting();
  EXPECT_EQ(recognition_ended_count_, 1);
}

TEST_P(SodaSpeechRecognizerImplTest, StopCaptureWithQueuedFinalResult) {
  WaitForCondition([&]() { return recognition_started_; });

  AddAudio();
  WaitForCondition([&]() { return audio_started_; });

  // Queue a stop and two finals back-to-back: continuous sessions deliver both
  // before ending, while single-shot sessions end after the first.
  const base::TimeTicks before_stop = environment_.NowTicks();
  StopCapture();
  OnSpeechRecognitionRecognitionEvent();
  OnSpeechRecognitionRecognitionEvent();

  WaitForCondition([&]() { return recognition_ended_; });
  session_client_.FlushForTesting();
  EXPECT_EQ(environment_.NowTicks(), before_stop);
  EXPECT_TRUE(result_received_);
  EXPECT_EQ(result_count_, GetParam() ? 2 : 1);
  ASSERT_EQ(last_results_.size(), 1u);
  EXPECT_FALSE(last_results_[0]->is_provisional);
  EXPECT_EQ(recognition_ended_count_, 1);
  CheckEventsConsistency();
  CheckFinalEventsConsistency();

  environment_.FastForwardBy(base::Seconds(6));
  session_client_.FlushForTesting();
  EXPECT_EQ(recognition_ended_count_, 1);
}

TEST_P(SodaSpeechRecognizerImplTest, FinalResultThenQueuedPartialResult) {
  WaitForCondition([&]() { return recognition_started_; });

  AddAudio();
  WaitForCondition([&]() { return audio_started_; });

  // Queue a final result and a subsequent partial result back-to-back.
  const base::TimeTicks before_final = environment_.NowTicks();
  OnSpeechRecognitionRecognitionEvent();
  OnSpeechRecognitionRecognitionEventPartial();

  if (GetParam()) {
    WaitForCondition([&]() {
      return result_received_ && !last_results_.empty() &&
             last_results_[0]->is_provisional;
    });
    session_client_.FlushForTesting();
    EXPECT_FALSE(recognition_ended_);
    StopCapture();
    WaitForCondition([&]() { return audio_ended_; });
    session_client_.FlushForTesting();
    EXPECT_FALSE(recognition_ended_);
    result_received_ = false;
    last_results_.clear();
    const base::TimeTicks before_second_final = environment_.NowTicks();
    OnSpeechRecognitionRecognitionEvent();
    WaitForCondition([&]() { return recognition_ended_; });
    session_client_.FlushForTesting();
    EXPECT_EQ(environment_.NowTicks(), before_second_final);
    EXPECT_TRUE(result_received_);
    ASSERT_EQ(last_results_.size(), 1u);
    EXPECT_FALSE(last_results_[0]->is_provisional);
    EXPECT_EQ(recognition_ended_count_, 1);
  } else {
    WaitForCondition([&]() { return recognition_ended_; });
    session_client_.FlushForTesting();
    speech_recognition_recognizer_.FlushForTesting();
    EXPECT_EQ(environment_.NowTicks(), before_final);
    EXPECT_TRUE(mark_done_called_);
    ASSERT_EQ(last_results_.size(), 1u);
    EXPECT_FALSE(last_results_[0]->is_provisional);
    EXPECT_EQ(recognition_ended_count_, 1);
  }
  CheckEventsConsistency();
  CheckFinalEventsConsistency();
}

TEST_P(SodaSpeechRecognizerImplTest, SpeechDetectionEmitsSingleSoundStarted) {
  WaitForCondition([&]() { return recognition_started_; });

  AddAudio();
  WaitForCondition([&]() { return audio_started_; });

  // Finish the 3-second environment estimation phase.
  for (int i = 0; i < 30; ++i) {
    AddAudio(4800, /*loud=*/false);
  }

  // Trigger DetectUserSpeechOrTimeout() via loud audio so the FSM transitions
  // to STATE_RECOGNIZING before any engine result arrives.
  for (int i = 0; i < 10; ++i) {
    AddAudio(4800, /*loud=*/true);
  }
  WaitForCondition([&]() { return sound_started_; });
  EXPECT_EQ(sound_started_count_, 1);

  // Subsequent engine results must not emit a duplicate SoundStarted().
  OnSpeechRecognitionRecognitionEventPartial();
  WaitForCondition([&]() { return result_received_; });
  OnSpeechRecognitionRecognitionEvent();
  if (GetParam()) {
    StopCapture();
  }
  WaitForCondition([&]() { return recognition_ended_; });
  session_client_.FlushForTesting();

  EXPECT_EQ(sound_started_count_, 1);
  EXPECT_EQ(sound_ended_count_, 1);
  CheckEventsConsistency();
  CheckFinalEventsConsistency();
}

TEST_P(SodaSpeechRecognizerImplTest, MarkDoneCalledOnStop) {
  WaitForCondition([&]() { return recognition_started_; });

  AddAudio();
  WaitForCondition([&]() { return audio_started_; });

  EXPECT_FALSE(mark_done_called_);

  StopCapture();
  WaitForCondition([&]() { return audio_ended_; });

  EXPECT_TRUE(mark_done_called_);
}

INSTANTIATE_TEST_SUITE_P(All, SodaSpeechRecognizerImplTest, testing::Bool());

// Tests continuous SodaSpeechRecognizerImpl with a real
// SpeechRecognitionRecognizerImpl across silence releases.
class SodaSpeechRecognizerImplSilenceTest
    : public media::mojom::SpeechRecognitionSessionClient,
      public testing::Test {
 public:
  SodaSpeechRecognizerImplSilenceTest() {
    auto options = media::mojom::SpeechRecognitionOptions::New();
    options->recognition_mode = media::mojom::SpeechRecognitionMode::kCaption;
    options->recognizer_client_type =
        media::mojom::RecognizerClientType::kLiveCaption;
    options->skip_continuously_empty_audio = true;

    mojo::PendingRemote<media::mojom::SpeechRecognitionRecognizerClient>
        recognizer_client;
    auto recognizer_client_receiver =
        recognizer_client.InitWithNewPipeAndPassReceiver();
    soda_recognizer_ = std::make_unique<SpeechRecognitionRecognizerImpl>(
        std::move(recognizer_client), std::move(options), base::FilePath(),
        base::flat_map<std::string, base::FilePath>(), "en-US",
        /*mask_offensive_words=*/false);

    auto soda_client =
        std::make_unique<testing::NiceMock<::soda::MockSodaClient>>();
    soda_client_ = soda_client.get();
    ON_CALL(*soda_client_, IsInitialized()).WillByDefault([this]() {
      return soda_initialized_;
    });
    ON_CALL(*soda_client_, Reset(testing::_, testing::_, testing::_))
        .WillByDefault([this](const SerializedSodaConfig config, int, int) {
          soda_config_ = config;
          soda_config_.soda_config = nullptr;
          soda_config_.soda_config_size = 0;
          soda_initialized_ = true;
          soda_running_ = true;
        });
    ON_CALL(*soda_client_, Destroy()).WillByDefault([this]() {
      StopSoda();
      soda_initialized_ = false;
    });
    ON_CALL(*soda_client_, MarkDone()).WillByDefault([this]() { StopSoda(); });
    soda_recognizer_->SetSodaClientForTesting(std::move(soda_client));

    soda_recognizer_receiver_.emplace(soda_recognizer_.get());
    recognizer_ = std::make_unique<SodaSpeechRecognizerImpl>(
        /*continuous=*/true, kSampleRate,
        soda_recognizer_receiver_->BindNewPipeAndPassRemote(),
        std::move(recognizer_client_receiver),
        session_client_.BindNewPipeAndPassRemote(), mojo::NullReceiver());
  }

  ~SodaSpeechRecognizerImplSilenceTest() override = default;

  // media::mojom::SpeechRecognitionSessionClient implementation.
  void ResultRetrieved(std::vector<media::mojom::WebSpeechRecognitionResultPtr>
                           results) override {
    ASSERT_FALSE(results.empty());
    ASSERT_FALSE(results[0]->hypotheses.empty());
    last_utterance_ = results[0]->hypotheses[0]->utterance;
    last_audio_start_time_ = results[0]->audio_start_time;
    last_audio_end_time_ = results[0]->audio_end_time;
  }
  void ErrorOccurred(media::mojom::SpeechRecognitionErrorPtr error) override {
    error_ = error->code;
  }
  void Started() override { recognition_started_ = true; }
  void AudioStarted() override { audio_started_ = true; }
  void SoundStarted() override {}
  void SoundEnded() override {}
  void AudioEnded() override { audio_ended_ = true; }
  void Ended() override { recognition_ended_ = true; }

 protected:
  static constexpr int kSampleRate = 16000;

  void AddAudio(int16_t sample) {
    auto audio_data = media::mojom::AudioDataS16::New();
    audio_data->channel_count = 1;
    audio_data->sample_rate = kSampleRate;
    audio_data->frame_count = kSampleRate / 10;
    audio_data->data.resize(audio_data->frame_count, sample);
    recognizer_->AddAudioFromRenderer(std::move(audio_data));
  }

  [[nodiscard]] bool AddSpeechAndWaitForSoda() {
    AddAudio(/*sample=*/1000);
    return base::test::RunUntil([&]() { return soda_running_; });
  }

  [[nodiscard]] bool AddSilenceAndWaitForSodaRelease() {
    environment_.FastForwardBy(base::Seconds(11));
    AddAudio(/*sample=*/0);
    return base::test::RunUntil([&]() { return !soda_initialized_; });
  }

  void SendSodaRecognitionResultAndWait(const std::string& transcription,
                                        base::TimeDelta audio_start_time,
                                        base::TimeDelta audio_end_time) {
    soda::chrome::SodaResponse response;
    response.set_soda_type(soda::chrome::SodaResponse::RECOGNITION);
    auto* result = response.mutable_recognition_result();
    result->set_result_type(soda::chrome::SodaRecognitionResult::FINAL);
    result->add_hypothesis(transcription);
    auto* timing = result->mutable_timing_metrics();
    timing->set_audio_start_time_usec(audio_start_time.InMicroseconds());
    timing->set_event_end_time_usec(audio_end_time.InMicroseconds());
    SendSodaResponse(response);
    ASSERT_TRUE(base::test::RunUntil([&]() {
      return recognition_ended_ ||
             last_utterance_ == base::UTF8ToUTF16(transcription);
    }));
  }

  void SendSodaResponse(const soda::chrome::SodaResponse& response) {
    std::string serialized = response.SerializeAsString();
    soda_config_.callback(serialized.c_str(), serialized.size(),
                          soda_config_.callback_handle);
  }

  void StopSoda() {
    if (std::exchange(soda_running_, false)) {
      soda::chrome::SodaResponse response;
      response.set_soda_type(soda::chrome::SodaResponse::STOP);
      SendSodaResponse(response);
    }
  }

  base::test::TaskEnvironment environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  mojo::Receiver<media::mojom::SpeechRecognitionSessionClient> session_client_{
      this};

  std::unique_ptr<SpeechRecognitionRecognizerImpl> soda_recognizer_;
  raw_ptr<testing::NiceMock<::soda::MockSodaClient>> soda_client_ = nullptr;
  SerializedSodaConfig soda_config_ = {};
  bool soda_initialized_ = false;
  bool soda_running_ = false;
  std::optional<mojo::Receiver<media::mojom::SpeechRecognitionRecognizer>>
      soda_recognizer_receiver_;

  std::unique_ptr<SodaSpeechRecognizerImpl> recognizer_;

  bool recognition_started_ = false;
  bool recognition_ended_ = false;
  bool audio_started_ = false;
  bool audio_ended_ = false;
  std::u16string last_utterance_;
  std::optional<base::TimeDelta> last_audio_start_time_;
  std::optional<base::TimeDelta> last_audio_end_time_;
  media::mojom::SpeechRecognitionErrorCode error_ =
      media::mojom::SpeechRecognitionErrorCode::kNone;
};

TEST_F(SodaSpeechRecognizerImplSilenceTest, SessionSurvivesExtendedSilence) {
  ASSERT_TRUE(base::test::RunUntil([&]() { return recognition_started_; }));

  ASSERT_TRUE(AddSpeechAndWaitForSoda());
  SendSodaRecognitionResultAndWait("before silence", base::Milliseconds(20),
                                   base::Milliseconds(80));
  EXPECT_TRUE(audio_started_);
  EXPECT_EQ(u"before silence", last_utterance_);
  EXPECT_EQ(base::Milliseconds(20), last_audio_start_time_);
  EXPECT_EQ(base::Milliseconds(80), last_audio_end_time_);

  // Releasing SODA for silence should not end the session, and post-silence
  // timestamps should remain offset by the prior audio and dropped silence.
  ASSERT_TRUE(AddSilenceAndWaitForSodaRelease());
  ASSERT_TRUE(AddSpeechAndWaitForSoda());
  SendSodaRecognitionResultAndWait("after silence", base::Milliseconds(10),
                                   base::Milliseconds(90));
  EXPECT_EQ(u"after silence", last_utterance_);
  EXPECT_EQ(base::Milliseconds(210), last_audio_start_time_);
  EXPECT_EQ(base::Milliseconds(290), last_audio_end_time_);
  EXPECT_FALSE(audio_ended_);
  EXPECT_FALSE(recognition_ended_);
  EXPECT_EQ(media::mojom::SpeechRecognitionErrorCode::kNone, error_);

  // Stopping while SODA is released ends the session cleanly.
  ASSERT_TRUE(AddSilenceAndWaitForSodaRelease());
  recognizer_->StopCapture();
  ASSERT_TRUE(base::test::RunUntil([&]() { return recognition_ended_; }));
  EXPECT_TRUE(audio_ended_);
  EXPECT_EQ(media::mojom::SpeechRecognitionErrorCode::kNone, error_);
}

}  // namespace speech
