// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ttc/core/speech/session_speech_monitor.h"

#include <stdint.h>

#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/test/bind.h"
#include "base/test/gtest_util.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/task_environment.h"
#include "base/time/time.h"
#include "chrome/browser/ttc/core/speech/fake_speech_source.h"
#include "chrome/browser/ttc/core/states.h"
#include "chrome/browser/ttc/core/test_utils.h"
#include "components/ttc/app/public/conversation.h"
#include "media/base/audio_parameters.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace ttc {
namespace {

using ::testing::_;
using ::testing::ElementsAre;
using ::testing::IsEmpty;

struct DetectedEvent {
  uint64_t slot_id = 0;
  std::string word;
  base::TimeTicks time;

  bool operator==(const DetectedEvent&) const = default;
};

class SessionSpeechMonitorTest : public testing::Test {
 protected:
  SessionSpeechMonitorTest() {
    ON_CALL(conversation_, SetAudioCaptureTap(_))
        .WillByDefault([this](Conversation::AudioCaptureTapCallback tap) {
          tap_ = std::move(tap);
        });
  }

  // Creates a monitor, which starts to listen at once, in place of the one
  // before it, if any.
  void CreateMonitor(std::string_view locale = "en-US",
                     base::TimeDelta speech_lag = base::Milliseconds(400)) {
    source_ = nullptr;
    monitor_.reset();
    on_detected_.Reset();
    on_updated_.Reset();
    detected_.clear();
    updated_.clear();
    retracted_.clear();
    auto source = std::make_unique<FakeSpeechSource>();
    source_ = source.get();
    monitor_ = std::make_unique<SessionSpeechMonitor>(
        conversation_, std::move(source), locale, speech_lag,
        base::BindLambdaForTesting([this](uint64_t slot_id,
                                          std::string_view word,
                                          base::TimeTicks time) {
          detected_.push_back({slot_id, std::string(word), time});
          if (on_detected_) {
            on_detected_.Run();
          }
        }),
        base::BindLambdaForTesting(
            [this](uint64_t slot_id) { retracted_.push_back(slot_id); }),
        base::BindLambdaForTesting([this](uint64_t slot_id,
                                          std::string_view word,
                                          base::TimeTicks time) {
          updated_.push_back({slot_id, std::string(word), time});
          if (on_updated_) {
            on_updated_.Run();
          }
        }));
  }

  void Push100MsAudio() {
    const media::AudioParameters params(
        media::AudioParameters::AUDIO_PCM_LOW_LATENCY,
        media::ChannelLayoutConfig::Mono(), 16000, 1600);
    const std::vector<int16_t> chunk(1600, 0);
    tap_.Run(chunk, params);
  }

  base::test::TaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  testing::NiceMock<MockConversation> conversation_;
  Conversation::AudioCaptureTapCallback tap_;
  std::unique_ptr<SessionSpeechMonitor> monitor_;
  raw_ptr<FakeSpeechSource> source_ = nullptr;
  std::vector<DetectedEvent> detected_;
  std::vector<DetectedEvent> updated_;
  std::vector<uint64_t> retracted_;
  // If set, run after each detected or updated word is recorded.
  base::RepeatingClosure on_detected_;
  base::RepeatingClosure on_updated_;
};

TEST_F(SessionSpeechMonitorTest, ForwardsAudioAndUsesSpeechLag) {
  CreateMonitor("en-US", base::Milliseconds(400));
  EXPECT_TRUE(source_->is_started());
  EXPECT_EQ(source_->locale(), "en-US");
  ASSERT_TRUE(tap_);

  Push100MsAudio();
  EXPECT_EQ(source_->pushed_chunk_count(), 1u);
  EXPECT_EQ(source_->pushed_sample_count(), 1600u);

  const base::TimeTicks now = base::TimeTicks::Now();
  source_->EmitHypothesis("what is this", /*is_final=*/false);
  EXPECT_THAT(detected_, ElementsAre(DetectedEvent{
                             1, "this", now - base::Milliseconds(400)}));
  EXPECT_THAT(retracted_, IsEmpty());

  source_->EmitHypothesis("what is that", /*is_final=*/true);
  EXPECT_THAT(retracted_, ElementsAre(1));
  EXPECT_EQ(detected_.size(), 2u);
  EXPECT_EQ(detected_[1].word, "that");
}

TEST_F(SessionSpeechMonitorTest, UsesAudioEndTimeWhenProvided) {
  CreateMonitor("en-US", base::Milliseconds(400));

  // Push 500 ms of audio; the last chunk arrives at t0 + 500 ms.
  const base::TimeTicks t0 = base::TimeTicks::Now();
  for (int i = 0; i < 5; ++i) {
    task_environment_.FastForwardBy(base::Milliseconds(100));
    Push100MsAudio();
  }

  // Hypothesis arrives 150 ms later with `audio_end_time` = 300 ms -> t0 + 300
  // ms.
  task_environment_.FastForwardBy(base::Milliseconds(150));
  source_->EmitHypothesis("look here", /*is_final=*/true,
                          /*audio_end_time=*/base::Milliseconds(300));
  EXPECT_THAT(detected_, ElementsAre(DetectedEvent{
                             1, "here", t0 + base::Milliseconds(300)}));

  // `audio_end_time` past the total audio pushed is clamped to when the last
  // audio was pushed: no audio has come in since.
  source_->EmitHypothesis("and there", /*is_final=*/true,
                          /*audio_end_time=*/base::Seconds(10));
  ASSERT_EQ(detected_.size(), 2u);
  EXPECT_EQ(detected_[1],
            (DetectedEvent{2, "there", t0 + base::Milliseconds(500)}));
}

TEST_F(SessionSpeechMonitorTest, SuppressesCallbacksWhileModelSpeaks) {
  CreateMonitor();

  source_->EmitHypothesis("look at this", /*is_final=*/false);
  ASSERT_EQ(detected_.size(), 1u);
  EXPECT_EQ(detected_[0].word, "this");

  // While the model speaks, the detector stays in sync with the open segment
  // so echoed words are not reported and already-reported words are not
  // duplicated when the user resumes the same segment.
  monitor_->OnSpeakerChanged(Speaker::kModel);
  source_->EmitHypothesis("look at this echo here", /*is_final=*/false);
  EXPECT_EQ(detected_.size(), 1u);
  EXPECT_THAT(retracted_, IsEmpty());

  monitor_->OnSpeakerChanged(Speaker::kUser);
  source_->EmitHypothesis("look at this echo here and that", /*is_final=*/true);
  EXPECT_THAT(retracted_, IsEmpty());
  ASSERT_EQ(detected_.size(), 2u);
  EXPECT_EQ(detected_[1].word, "that");

  // Retractions triggered by revisions during model speech are also suppressed
  // so playback echo does not drop the user's cached snapshot.
  source_->EmitHypothesis("click this", /*is_final=*/false);
  ASSERT_EQ(detected_.size(), 3u);
  monitor_->OnSpeakerChanged(Speaker::kModel);
  source_->EmitHypothesis("click something else", /*is_final=*/true);
  EXPECT_THAT(retracted_, IsEmpty());
}

TEST_F(SessionSpeechMonitorTest, SegmentResetClearsDetectorAndAudioClock) {
  CreateMonitor("en-US", base::Milliseconds(400));

  for (int i = 0; i < 3; ++i) {
    task_environment_.FastForwardBy(base::Milliseconds(100));
    Push100MsAudio();
  }
  source_->EmitHypothesis("look at this", /*is_final=*/false);
  ASSERT_EQ(detected_.size(), 1u);
  EXPECT_EQ(detected_[0].slot_id, 1u);

  // Recognizer restarts mid-segment without a final result: the old slot is
  // not retracted, the next segment's "this" gets a fresh slot id, and the
  // audio clock restarts from the next pushed chunk.
  source_->EmitSegmentReset();
  const base::TimeTicks t_restart = base::TimeTicks::Now();
  task_environment_.FastForwardBy(base::Milliseconds(100));
  Push100MsAudio();
  task_environment_.FastForwardBy(base::Milliseconds(50));

  source_->EmitHypothesis("look at this", /*is_final=*/true,
                          /*audio_end_time=*/base::Milliseconds(80));
  EXPECT_THAT(retracted_, IsEmpty());
  ASSERT_EQ(detected_.size(), 2u);
  EXPECT_EQ(detected_[1],
            (DetectedEvent{2, "this", t_restart + base::Milliseconds(80)}));
}

// The constructor requires a language that the detector supports. The session
// makes no monitor for any other.
TEST_F(SessionSpeechMonitorTest, UnsupportedLocaleIsNotAllowed) {
  EXPECT_CHECK_DEATH(CreateMonitor("fr-FR"));
}

TEST_F(SessionSpeechMonitorTest, UnavailableSourceDetachesTap) {
  CreateMonitor();
  ASSERT_TRUE(tap_);

  source_->EmitUnavailable();
  EXPECT_FALSE(source_->is_started());
  EXPECT_FALSE(tap_);
  EXPECT_EQ(source_->stop_count(), 1u);
}

TEST_F(SessionSpeechMonitorTest, StopDetachesTapAndStopsSource) {
  CreateMonitor();
  ASSERT_TRUE(tap_);
  // Stop with audio pushed and a segment open. The word that was detected in
  // it is not retracted.
  task_environment_.FastForwardBy(base::Milliseconds(100));
  Push100MsAudio();
  source_->EmitHypothesis("look at this", /*is_final=*/false);
  ASSERT_EQ(detected_.size(), 1u);

  monitor_->Stop();
  EXPECT_FALSE(source_->is_started());
  EXPECT_FALSE(tap_);
  EXPECT_EQ(source_->stop_count(), 1u);
  EXPECT_THAT(retracted_, IsEmpty());

  // Stopping again, as the destructor does, changes nothing.
  monitor_->Stop();
  EXPECT_EQ(source_->stop_count(), 1u);
}

// A word callback may stop the monitor, or destroy it. The words that are left
// in the hypothesis are then not reported.
TEST_F(SessionSpeechMonitorTest, WordCallbackMayStopOrDestroyMonitor) {
  CreateMonitor();
  on_detected_ = base::BindLambdaForTesting([this]() { monitor_->Stop(); });
  source_->EmitHypothesis("compare this with that", /*is_final=*/false);
  EXPECT_EQ(detected_.size(), 1u);
  EXPECT_FALSE(tap_);

  detected_.clear();
  CreateMonitor();
  FakeSpeechSource* const source = source_;
  on_detected_ = base::BindLambdaForTesting([this]() {
    source_ = nullptr;
    monitor_.reset();
  });
  source->EmitHypothesis("compare this with that", /*is_final=*/false);
  EXPECT_EQ(detected_.size(), 1u);
  EXPECT_FALSE(monitor_);
}

TEST_F(SessionSpeechMonitorTest, RecordsWordsDetectedAndRetractedPerTurn) {
  base::HistogramTester turn_histograms;
  CreateMonitor();

  // Turn 1: the user speaks with no deictic words, and the model answers.
  monitor_->OnSpeakerChanged(Speaker::kUser);
  source_->EmitHypothesis("open a new tab", /*is_final=*/true);
  monitor_->OnSpeakerChanged(Speaker::kIdle);
  monitor_->OnSpeakerChanged(Speaker::kModel);
  monitor_->OnSpeakerChanged(Speaker::kIdle);
  // A change of speaker does not end the turn by itself.
  turn_histograms.ExpectTotalCount("Ttc.GetPointer.Speech.WordsDetectedPerTurn",
                                   0);
  monitor_->OnTurnEnded();
  turn_histograms.ExpectBucketCount(
      "Ttc.GetPointer.Speech.WordsDetectedPerTurn", 0, 1);
  turn_histograms.ExpectBucketCount(
      "Ttc.GetPointer.Speech.WordsRetractedPerTurn", 0, 1);

  // Turn 2: two words detected, one retracted. The user then interrupts the
  // model, which continues the turn, and says one more word.
  monitor_->OnSpeakerChanged(Speaker::kUser);
  source_->EmitHypothesis("look at this and that", /*is_final=*/false);
  source_->EmitHypothesis("look at this and the", /*is_final=*/true);
  monitor_->OnSpeakerChanged(Speaker::kModel);
  // Echo while model speaks is not counted.
  source_->EmitHypothesis("this is a button", /*is_final=*/true);
  monitor_->OnSpeakerChanged(Speaker::kUser);
  source_->EmitHypothesis("click here", /*is_final=*/true);
  monitor_->OnSpeakerChanged(Speaker::kModel);
  monitor_->OnSpeakerChanged(Speaker::kIdle);
  turn_histograms.ExpectTotalCount("Ttc.GetPointer.Speech.WordsDetectedPerTurn",
                                   1);
  monitor_->OnTurnEnded();
  turn_histograms.ExpectBucketCount(
      "Ttc.GetPointer.Speech.WordsDetectedPerTurn", 3, 1);
  turn_histograms.ExpectBucketCount(
      "Ttc.GetPointer.Speech.WordsRetractedPerTurn", 1, 1);

  // Turn 3: a word is heard before the user is reported to be speaking, then
  // the session stops mid-turn, which records the turn.
  source_->EmitHypothesis("and this one", /*is_final=*/false);
  monitor_->Stop();
  turn_histograms.ExpectBucketCount(
      "Ttc.GetPointer.Speech.WordsDetectedPerTurn", 1, 1);
  turn_histograms.ExpectBucketCount(
      "Ttc.GetPointer.Speech.WordsRetractedPerTurn", 0, 2);
  turn_histograms.ExpectTotalCount("Ttc.GetPointer.Speech.WordsDetectedPerTurn",
                                   3);
  turn_histograms.ExpectTotalCount(
      "Ttc.GetPointer.Speech.WordsRetractedPerTurn", 3);
}

TEST_F(SessionSpeechMonitorTest,
       SkipsTurnWordMetricsWithoutActiveUserTurnAndStopsOnce) {
  base::HistogramTester turn_histograms;

  // A session with no user turn (including a model greeting) records nothing.
  CreateMonitor();
  monitor_->OnSpeakerChanged(Speaker::kModel);
  monitor_->OnSpeakerChanged(Speaker::kIdle);
  monitor_->OnTurnEnded();
  monitor_->Stop();
  turn_histograms.ExpectTotalCount("Ttc.GetPointer.Speech.WordsDetectedPerTurn",
                                   0);

  // Turns after the recognizer becomes unavailable do not record synthetic
  // 0-word turns.
  CreateMonitor();
  source_->EmitUnavailable();
  monitor_->OnSpeakerChanged(Speaker::kUser);
  monitor_->OnSpeakerChanged(Speaker::kModel);
  monitor_->OnSpeakerChanged(Speaker::kIdle);
  monitor_->OnTurnEnded();
  turn_histograms.ExpectTotalCount("Ttc.GetPointer.Speech.WordsDetectedPerTurn",
                                   0);

  // Stopping synchronously inside a word callback records only the words
  // reported up to that point, and does not double-flush on destruction.
  CreateMonitor();
  on_detected_ = base::BindLambdaForTesting([this]() { monitor_->Stop(); });
  source_->EmitHypothesis("compare this with that", /*is_final=*/false);
  source_ = nullptr;
  monitor_.reset();
  turn_histograms.ExpectUniqueSample(
      "Ttc.GetPointer.Speech.WordsDetectedPerTurn", 1, 1);
}

TEST_F(SessionSpeechMonitorTest,
       UsesPerWordTimingsForContractionsAndRefinesOnFinal) {
  CreateMonitor("en-US", base::Milliseconds(400));

  const base::TimeTicks t0 = base::TimeTicks::Now();
  for (int i = 0; i < 10; ++i) {
    task_environment_.FastForwardBy(base::Milliseconds(100));
    Push100MsAudio();
  }

  // Partial arrives with only segment-level audio_end_time (end of "button").
  source_->EmitHypothesis("click this button", /*is_final=*/false,
                          /*audio_end_time=*/base::Milliseconds(900));
  EXPECT_THAT(detected_, ElementsAre(DetectedEvent{
                             1, "this", t0 + base::Milliseconds(900)}));
  EXPECT_THAT(updated_, IsEmpty());

  // Final delivers per-word timings and inserts a prefix word so "this"
  // shifts from token 1 to token 2 ("please click this button"), refining its
  // time to 300 + min(75, 105) = 375ms.
  source_->EmitHypothesis(
      "please click this button", /*is_final=*/true,
      /*audio_end_time=*/base::Milliseconds(900),
      /*word_timings=*/
      {
          {"please", base::Milliseconds(50), base::Milliseconds(150)},
          {"click", base::Milliseconds(150), base::Milliseconds(300)},
          {"this", base::Milliseconds(300), base::Milliseconds(510)},
          {"button", base::Milliseconds(510), base::Milliseconds(900)},
      });

  EXPECT_THAT(updated_, ElementsAre(DetectedEvent{
                            1, "this", t0 + base::Milliseconds(375)}));
  EXPECT_THAT(detected_, ElementsAre(DetectedEvent{
                             1, "this", t0 + base::Milliseconds(900)}));
  EXPECT_THAT(retracted_, IsEmpty());

  // Next segment with a contraction: "that's" tokenizes to ["that", "s"] and
  // still maps to its exact per-word timing [510ms, 590ms] -> anchor 550ms.
  source_->EmitHypothesis(
      "click that's button", /*is_final=*/true,
      /*audio_end_time=*/base::Milliseconds(950),
      /*word_timings=*/
      {
          {"click", base::Milliseconds(150), base::Milliseconds(510)},
          {"that's", base::Milliseconds(510), base::Milliseconds(590)},
          {"button", base::Milliseconds(590), base::Milliseconds(950)},
      });
  EXPECT_THAT(
      detected_,
      ElementsAre(DetectedEvent{1, "this", t0 + base::Milliseconds(900)},
                  DetectedEvent{2, "that", t0 + base::Milliseconds(550)}));
}

TEST_F(SessionSpeechMonitorTest, WordTimeUpdateCallbackMayStopMonitor) {
  CreateMonitor();
  const base::TimeTicks t0 = base::TimeTicks::Now();
  for (int i = 0; i < 6; ++i) {
    task_environment_.FastForwardBy(base::Milliseconds(100));
    Push100MsAudio();
  }
  source_->EmitHypothesis("this and that", /*is_final=*/false,
                          base::Milliseconds(500));
  ASSERT_EQ(detected_.size(), 2u);

  on_updated_ = base::BindLambdaForTesting([this]() { monitor_->Stop(); });
  source_->EmitHypothesis(
      "this and that", /*is_final=*/true, base::Milliseconds(550),
      {{"this", base::Milliseconds(100), base::Milliseconds(200)},
       {"and", base::Milliseconds(200), base::Milliseconds(300)},
       {"that", base::Milliseconds(300), base::Milliseconds(500)}});
  EXPECT_EQ(updated_.size(), 1u);
  EXPECT_EQ(updated_[0],
            (DetectedEvent{1, "this", t0 + base::Milliseconds(150)}));
  EXPECT_FALSE(tap_);
}

TEST_F(SessionSpeechMonitorTest,
       ResyncsMismatchedPartsWithoutMisaligningRepeatedDeicticWords) {
  CreateMonitor("en-US", base::Milliseconds(400));

  const base::TimeTicks t0 = base::TimeTicks::Now();
  for (int i = 0; i < 10; ++i) {
    task_environment_.FastForwardBy(base::Milliseconds(100));
    Push100MsAudio();
  }

  // Case 1: Extra token ("uh") in formatted hypothesis resyncs onto the
  // following multi-token run ("this button"), aligning "this" to [300, 500].
  source_->EmitHypothesis("click this button", /*is_final=*/false,
                          /*audio_end_time=*/base::Milliseconds(900));
  ASSERT_EQ(detected_.size(), 1u);

  source_->EmitHypothesis(
      "click uh this button", /*is_final=*/true,
      /*audio_end_time=*/base::Milliseconds(900),
      /*word_timings=*/
      {
          {"click", base::Milliseconds(100), base::Milliseconds(300)},
          {"this", base::Milliseconds(300), base::Milliseconds(500)},
          {"button", base::Milliseconds(500), base::Milliseconds(900)},
      });
  EXPECT_THAT(updated_, ElementsAre(DetectedEvent{
                            1, "this", t0 + base::Milliseconds(375)}));
  updated_.clear();

  // Case 2: Repeated word ("look at this and this one") when SODA omits the
  // first "this" ([look, at, and, this, one]). Lookahead must align the second
  // "this" with [600, 700] (-> 650ms) and leave the first "this" unaligned so
  // it keeps its fallback timing instead of stealing the second copy's time.
  source_->EmitHypothesis("look at this and this one", /*is_final=*/false,
                          /*audio_end_time=*/base::Milliseconds(900));
  ASSERT_EQ(detected_.size(), 3u);

  source_->EmitHypothesis(
      "look at this and this one", /*is_final=*/true,
      /*audio_end_time=*/base::Milliseconds(950),
      /*word_timings=*/
      {
          {"look", base::Milliseconds(100), base::Milliseconds(200)},
          {"at", base::Milliseconds(200), base::Milliseconds(300)},
          {"and", base::Milliseconds(300), base::Milliseconds(600)},
          {"this", base::Milliseconds(600), base::Milliseconds(700)},
          {"one", base::Milliseconds(700), base::Milliseconds(950)},
      });
  EXPECT_THAT(updated_, ElementsAre(DetectedEvent{
                            3, "this", t0 + base::Milliseconds(650)}));
}

}  // namespace
}  // namespace ttc
