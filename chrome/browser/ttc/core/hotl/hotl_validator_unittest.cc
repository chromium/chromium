// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ttc/core/hotl/hotl_validator.h"

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/memory/weak_ptr.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "base/test/bind.h"
#include "base/test/gtest_util.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "chrome/browser/actor/actor_test_util.h"
#include "chrome/browser/ttc/core/features.h"
#include "chrome/browser/ttc/core/hotl/hotl_speech_recognizer.h"
#include "chrome/browser/ttc/core/session_journal_impl.h"
#include "chrome/browser/ttc/core/test_utils.h"
#include "chrome/grit/generated_resources.h"
#include "components/actor/core/aggregated_journal.h"
#include "components/actor/core/task_id.h"
#include "components/actor/public/mojom/actor_types.mojom.h"
#include "media/base/audio_parameters.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/l10n/l10n_util.h"

namespace ttc {

namespace {

using ::actor::ActorJournalRecorder;
using ::actor::mojom::JournalEntryType;
using ::testing::Contains;
using ::testing::ElementsAre;
using ::testing::Field;
using ::testing::IsEmpty;
using ::testing::NiceMock;
using ::testing::Pair;
using ::testing::SizeIs;

class HotlValidatorTest : public testing::Test {
 protected:
  base::test::TaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  actor::AggregatedJournal aggregated_journal_;
  ActorJournalRecorder recorder_{aggregated_journal_};
  SessionJournalImpl journal_{aggregated_journal_, actor::TaskId(1)};
};

TEST_F(HotlValidatorTest, ApproveResolvesApprovedAndJournalsAsyncSlice) {
  base::test::TestFuture<HotlValidator::Outcome> future;
  {
    HotlValidator validator(journal_, future.GetCallback());
    validator.Answer(/*approved=*/true);
    task_environment_.FastForwardBy(kHotlConfirmationTimeout.Get());
    EXPECT_EQ(
        future.Get(),
        (HotlValidator::Outcome{.result = HotlValidator::Result::kApproved}));
  }

  const std::vector<ActorJournalRecorder::Entry> entries =
      recorder_.GetEntries("TtcHotlConfirmation");
  ASSERT_THAT(entries, SizeIs(2));
  EXPECT_EQ(entries[0].type, JournalEntryType::kBegin);
  EXPECT_THAT(
      entries[0].details,
      Contains(Pair("timeout_ms",
                    base::NumberToString(
                        kHotlConfirmationTimeout.Get().InMilliseconds()))));
  EXPECT_EQ(entries[1].type, JournalEntryType::kEnd);
  EXPECT_THAT(entries[1].details, Contains(Pair("outcome", "approved")));
  EXPECT_THAT(entries[1].details, Contains(Pair("source", "button")));
}

TEST_F(HotlValidatorTest, DenyResolvesDeniedAndJournalsAsyncSlice) {
  base::test::TestFuture<HotlValidator::Outcome> future;
  HotlValidator validator(journal_, future.GetCallback());

  validator.Answer(/*approved=*/false);

  EXPECT_EQ(future.Get(),
            (HotlValidator::Outcome{.result = HotlValidator::Result::kDenied}));
  const std::vector<ActorJournalRecorder::Entry> entries =
      recorder_.GetEntries("TtcHotlConfirmation");
  ASSERT_THAT(entries, SizeIs(2));
  EXPECT_EQ(entries[1].type, JournalEntryType::kEnd);
  EXPECT_THAT(entries[1].details, Contains(Pair("outcome", "denied")));
  EXPECT_THAT(entries[1].details, Contains(Pair("source", "button")));
}

TEST_F(HotlValidatorTest, TimeoutResolvesTimedOutAndJournalsAsyncSlice) {
  base::test::TestFuture<HotlValidator::Outcome> future;
  HotlValidator validator(journal_, future.GetCallback());

  task_environment_.FastForwardBy(kHotlConfirmationTimeout.Get() -
                                  base::Milliseconds(1));
  EXPECT_FALSE(future.IsReady());
  task_environment_.FastForwardBy(base::Milliseconds(1));

  EXPECT_EQ(
      future.Get(),
      (HotlValidator::Outcome{.result = HotlValidator::Result::kTimedOut}));
  const std::vector<ActorJournalRecorder::Entry> entries =
      recorder_.GetEntries("TtcHotlConfirmation");
  ASSERT_THAT(entries, SizeIs(2));
  EXPECT_EQ(entries[1].type, JournalEntryType::kEnd);
  EXPECT_THAT(entries[1].details, Contains(Pair("outcome", "timeout")));
  EXPECT_THAT(entries[1].details, Contains(Pair("source", "timeout")));
}

TEST_F(HotlValidatorTest, DestroyingWhilePendingDropsCallbackAndLogsCancelled) {
  base::test::TestFuture<HotlValidator::Outcome> future;
  auto validator =
      std::make_unique<HotlValidator>(journal_, future.GetCallback());

  validator.reset();
  task_environment_.FastForwardBy(kHotlConfirmationTimeout.Get());

  EXPECT_FALSE(future.IsReady());
  const std::vector<ActorJournalRecorder::Entry> entries =
      recorder_.GetEntries("TtcHotlConfirmation");
  ASSERT_THAT(entries, SizeIs(2));
  EXPECT_EQ(entries[0].type, JournalEntryType::kBegin);
  EXPECT_EQ(entries[1].type, JournalEntryType::kEnd);
  EXPECT_THAT(entries[1].details, Contains(Pair("outcome", "cancelled")));
}

TEST_F(HotlValidatorTest, CallbackCanDestroyValidatorOnAnswer) {
  std::unique_ptr<HotlValidator> validator;
  std::optional<HotlValidator::Outcome> observed;
  validator = std::make_unique<HotlValidator>(
      journal_, base::BindLambdaForTesting([&](HotlValidator::Outcome outcome) {
        validator.reset();
        observed = std::move(outcome);
      }));

  validator->Answer(/*approved=*/true);

  EXPECT_EQ(
      observed,
      (HotlValidator::Outcome{.result = HotlValidator::Result::kApproved}));
  EXPECT_FALSE(validator);
}

TEST_F(HotlValidatorTest, CallbackCanDestroyValidatorOnTimeout) {
  std::unique_ptr<HotlValidator> validator;
  base::test::TestFuture<HotlValidator::Outcome> future;
  validator = std::make_unique<HotlValidator>(
      journal_, base::BindLambdaForTesting([&](HotlValidator::Outcome outcome) {
        validator.reset();
        future.SetValue(std::move(outcome));
      }));

  task_environment_.FastForwardBy(kHotlConfirmationTimeout.Get());

  EXPECT_EQ(
      future.Get(),
      (HotlValidator::Outcome{.result = HotlValidator::Result::kTimedOut}));
  EXPECT_FALSE(validator);
}

TEST_F(HotlValidatorTest, CallbackCanReplaceValidator) {
  std::unique_ptr<HotlValidator> validator;
  base::test::TestFuture<HotlValidator::Outcome> second;
  validator = std::make_unique<HotlValidator>(
      journal_, base::BindLambdaForTesting([&](HotlValidator::Outcome outcome) {
        EXPECT_EQ(
            outcome,
            (HotlValidator::Outcome{.result = HotlValidator::Result::kDenied}));
        validator =
            std::make_unique<HotlValidator>(journal_, second.GetCallback());
      }));

  validator->Answer(/*approved=*/false);
  ASSERT_TRUE(validator);
  validator->Answer(/*approved=*/true);

  EXPECT_EQ(
      second.Get(),
      (HotlValidator::Outcome{.result = HotlValidator::Result::kApproved}));
}

TEST_F(HotlValidatorTest, AnswerAfterResolveCheckFails) {
  base::test::TestFuture<HotlValidator::Outcome> future;
  HotlValidator validator(journal_, future.GetCallback());
  validator.Answer(/*approved=*/true);

  EXPECT_CHECK_DEATH(validator.Answer(/*approved=*/false));
}

TEST_F(HotlValidatorTest, WithoutRecognizerDoesNotLogSpeechStarted) {
  base::test::TestFuture<HotlValidator::Outcome> future;
  HotlValidator validator(journal_, future.GetCallback());

  validator.Answer(/*approved=*/true);

  EXPECT_EQ(
      future.Get(),
      (HotlValidator::Outcome{.result = HotlValidator::Result::kApproved}));
  EXPECT_THAT(recorder_.GetEntries("TtcHotlSpeechStarted"), IsEmpty());
}

class FakeHotlSpeechRecognizer : public HotlSpeechRecognizer {
 public:
  // HotlSpeechRecognizer:
  void Start(std::string_view locale,
             TranscriptCallback on_transcript,
             ErrorCallback on_error) override {
    locale_ = std::string(locale);
    on_transcript_ = std::move(on_transcript);
    on_error_ = std::move(on_error);
  }
  void Stop() override {
    on_transcript_.Reset();
    on_error_.Reset();
  }
  void PushAudioChunk(base::span<const int16_t> pcm_data,
                      const media::AudioParameters& params) override {
    pushed_samples_ += pcm_data.size();
  }

  // Like SodaHotlSpeechRecognizer, copies the callback first because the
  // handler may destroy `this`.
  void SendTranscript(std::u16string_view transcript, bool is_final = true) {
    TranscriptCallback callback = on_transcript_;
    callback.Run(transcript, is_final);
  }
  void Fail() {
    ErrorCallback callback = std::move(on_error_);
    Stop();
    std::move(callback).Run();
  }

  const std::string& locale() const { return locale_; }
  size_t pushed_samples() const { return pushed_samples_; }
  base::WeakPtr<FakeHotlSpeechRecognizer> GetWeakPtr() {
    return weak_ptr_factory_.GetWeakPtr();
  }

 private:
  std::string locale_;
  TranscriptCallback on_transcript_;
  ErrorCallback on_error_;
  size_t pushed_samples_ = 0;
  base::WeakPtrFactory<FakeHotlSpeechRecognizer> weak_ptr_factory_{this};
};

class HotlValidatorSpeechTest : public HotlValidatorTest {
 protected:
  HotlValidatorSpeechTest() {
    ON_CALL(conversation_, SetHotlAudioSink)
        .WillByDefault([this](Conversation::HotlAudioSinkCallback sink) {
          audio_sink_ = std::move(sink);
        });
  }

  std::unique_ptr<HotlSpeechRecognizer> CreateRecognizer() {
    auto recognizer = std::make_unique<FakeHotlSpeechRecognizer>();
    recognizer_ = recognizer->GetWeakPtr();
    return recognizer;
  }

  std::unique_ptr<HotlValidator> StartSpeechValidator(
      HotlValidator::ResultCallback callback) {
    return std::make_unique<HotlValidator>(
        journal_, std::move(callback),
        HotlValidator::RecognizerOptions(conversation_, CreateRecognizer(),
                                         "en-US"));
  }

  // Expects one resolution journaled with `outcome` and `source`.
  void ExpectResolved(std::string_view outcome, std::string_view source) {
    const std::vector<ActorJournalRecorder::Entry> entries =
        recorder_.GetEntries("TtcHotlConfirmation");
    ASSERT_THAT(entries, SizeIs(2));
    EXPECT_EQ(entries[0].type, JournalEntryType::kBegin);
    EXPECT_EQ(entries[1].type, JournalEntryType::kEnd);
    EXPECT_THAT(entries[1].details, Contains(Pair("outcome", outcome)));
    EXPECT_THAT(entries[1].details, Contains(Pair("source", source)));
  }

  // Expects the transcripts journaled so far to match `results`.
  void ExpectTranscriptResults(std::vector<std::string> results) {
    std::vector<std::string> actual;
    for (const ActorJournalRecorder::Entry& entry :
         recorder_.GetEntries("TtcHotlTranscriptMatched")) {
      actual.push_back(entry.details.at("result"));
    }
    EXPECT_EQ(actual, results);
  }

  NiceMock<MockConversation> conversation_;
  Conversation::HotlAudioSinkCallback audio_sink_;
  base::WeakPtr<FakeHotlSpeechRecognizer> recognizer_;
};

TEST_F(HotlValidatorSpeechTest, ConstructorListensAndRoutesAudio) {
  base::test::TestFuture<HotlValidator::Outcome> future;
  auto validator = StartSpeechValidator(future.GetCallback());

  ASSERT_TRUE(recognizer_);
  EXPECT_EQ(recognizer_->locale(), "en-US");
  ASSERT_TRUE(audio_sink_);
  const media::AudioParameters kParams(
      media::AudioParameters::AUDIO_PCM_LOW_LATENCY,
      media::ChannelLayoutConfig::Mono(), /*sample_rate=*/16000,
      /*frames_per_buffer=*/160);
  const int16_t samples[] = {1, 2, 3, 4};
  audio_sink_.Run(samples, kParams);
  EXPECT_EQ(recognizer_->pushed_samples(), 4u);
  EXPECT_THAT(recorder_.GetEntries("TtcHotlSpeechStarted"),
              ElementsAre(Field(&ActorJournalRecorder::Entry::details,
                                Contains(Pair("locale", "en-US")))));
}

TEST_F(HotlValidatorSpeechTest, SpokenYesApproves) {
  base::test::TestFuture<HotlValidator::Outcome> future;
  auto validator = StartSpeechValidator(future.GetCallback());

  recognizer_->SendTranscript(
      l10n_util::GetStringUTF16(IDS_TTC_CONFIRMATION_YES));

  EXPECT_EQ(
      future.Get(),
      (HotlValidator::Outcome{.result = HotlValidator::Result::kApproved}));
  EXPECT_FALSE(recognizer_);
  EXPECT_FALSE(audio_sink_);
  ExpectTranscriptResults({"yes"});
  ExpectResolved("approved", "speech");
}

TEST_F(HotlValidatorTest, DefaultOutcomeFailsClosed) {
  const HotlValidator::Outcome default_outcome;
  EXPECT_EQ(default_outcome.result, HotlValidator::Result::kDenied);
  EXPECT_EQ(default_outcome.transcript, std::nullopt);
}

TEST_F(HotlValidatorSpeechTest, SpokenNoDeniesAndSanitizesTranscript) {
  base::test::TestFuture<HotlValidator::Outcome> future;
  auto validator = StartSpeechValidator(future.GetCallback());

  const std::u16string no = l10n_util::GetStringUTF16(IDS_TTC_CONFIRMATION_NO);
  std::u16string raw =
      u"\u3000" + no + u"\n\t\u0085don't\u202E\u2066\u200Bclick\u009B";
  raw.push_back(u'\0');
  raw += u"now  ";
  recognizer_->SendTranscript(raw);

  EXPECT_EQ(future.Get(),
            (HotlValidator::Outcome{
                .result = HotlValidator::Result::kDenied,
                .transcript = base::UTF16ToUTF8(no) + " don'tclick now"}));
  EXPECT_FALSE(recognizer_);
  EXPECT_FALSE(audio_sink_);
  ExpectTranscriptResults({"no"});
  ExpectResolved("denied", "speech");

  // Long spoken denials are truncated cleanly at a UTF-8 byte boundary.
  base::test::TestFuture<HotlValidator::Outcome> truncated;
  validator = StartSpeechValidator(truncated.GetCallback());
  recognizer_->SendTranscript(no + u" " + std::u16string(300, u'\u00e9'));
  const HotlValidator::Outcome truncated_outcome = truncated.Get();
  EXPECT_EQ(truncated_outcome.result, HotlValidator::Result::kDenied);
  ASSERT_TRUE(truncated_outcome.transcript.has_value());
  EXPECT_LE(truncated_outcome.transcript->size(), 512u);
  EXPECT_GT(truncated_outcome.transcript->size(), 256u);
  EXPECT_TRUE(base::IsStringUTF8(*truncated_outcome.transcript));
}

TEST_F(HotlValidatorSpeechTest, AmbiguousSpeechAbortsWithSanitizedTranscript) {
  base::test::TestFuture<HotlValidator::Outcome> future;
  auto validator = StartSpeechValidator(future.GetCallback());

  // Empty, whitespace-only, control-character-only, and punctuation-only
  // transcripts are ignored and do not resolve the confirmation.
  recognizer_->SendTranscript(u"");
  recognizer_->SendTranscript(u"   ");
  recognizer_->SendTranscript(u"\u3000\t\n");
  recognizer_->SendTranscript(std::u16string(u"\n\r\0", 3));
  recognizer_->SendTranscript(u".");
  recognizer_->SendTranscript(u"?");
  recognizer_->SendTranscript(u"\u2026");
  task_environment_.FastForwardBy(kHotlAmbiguousSpeechDebounce.Get());
  EXPECT_FALSE(future.IsReady());
  ASSERT_TRUE(recognizer_);
  EXPECT_TRUE(audio_sink_);

  recognizer_->SendTranscript(u"\u3000zebra\n4921\t");
  task_environment_.FastForwardBy(kHotlAmbiguousSpeechDebounce.Get() -
                                  base::Milliseconds(1));
  EXPECT_FALSE(future.IsReady());
  task_environment_.FastForwardBy(base::Milliseconds(1));

  EXPECT_EQ(future.Get(),
            (HotlValidator::Outcome{.result = HotlValidator::Result::kAmbiguous,
                                    .transcript = "zebra 4921"}));
  EXPECT_FALSE(recognizer_);
  EXPECT_FALSE(audio_sink_);
  const std::vector<ActorJournalRecorder::Entry> matched =
      recorder_.GetEntries("TtcHotlTranscriptMatched");
  ASSERT_THAT(matched, SizeIs(8));
  EXPECT_THAT(matched[4].details, ElementsAre(Pair("result", "ignored")));
  EXPECT_THAT(matched[7].details, ElementsAre(Pair("result", "ambiguous")));
  ExpectResolved("ambiguous", "speech");

  // Long ambiguous transcripts are truncated cleanly at a UTF-8 byte boundary.
  base::test::TestFuture<HotlValidator::Outcome> truncated;
  validator = StartSpeechValidator(truncated.GetCallback());
  recognizer_->SendTranscript(std::u16string(300, u'\u00e9'));
  task_environment_.FastForwardBy(kHotlAmbiguousSpeechDebounce.Get());
  const HotlValidator::Outcome truncated_outcome = truncated.Get();
  EXPECT_EQ(truncated_outcome.result, HotlValidator::Result::kAmbiguous);
  ASSERT_TRUE(truncated_outcome.transcript.has_value());
  EXPECT_LE(truncated_outcome.transcript->size(), 512u);
  EXPECT_GT(truncated_outcome.transcript->size(), 256u);
  EXPECT_TRUE(base::IsStringUTF8(*truncated_outcome.transcript));
}

TEST_F(HotlValidatorSpeechTest,
       AmbiguousDebounceAllowsFillerBeforeYesAndConcatenatesSegments) {
  const base::TimeDelta debounce = kHotlAmbiguousSpeechDebounce.Get();
  ASSERT_TRUE(debounce.is_positive());

  // A hesitation filler followed by "yes" within the debounce window approves.
  base::test::TestFuture<HotlValidator::Outcome> approved;
  auto validator = StartSpeechValidator(approved.GetCallback());
  recognizer_->SendTranscript(u"um", /*is_final=*/true);
  task_environment_.FastForwardBy(debounce - base::Milliseconds(1));
  EXPECT_FALSE(approved.IsReady());

  recognizer_->SendTranscript(
      l10n_util::GetStringUTF16(IDS_TTC_CONFIRMATION_YES), /*is_final=*/true);
  EXPECT_EQ(
      approved.Get(),
      (HotlValidator::Outcome{.result = HotlValidator::Result::kApproved}));

  // Pause-split ambiguous segments concatenate and non-empty partials extend
  // the debounce window until speech finishes.
  base::test::TestFuture<HotlValidator::Outcome> combined;
  validator = StartSpeechValidator(combined.GetCallback());
  recognizer_->SendTranscript(u"actually", /*is_final=*/true);
  task_environment_.FastForwardBy(debounce / 2);
  recognizer_->SendTranscript(u"click the", /*is_final=*/false);
  task_environment_.FastForwardBy(debounce - base::Milliseconds(1));
  EXPECT_FALSE(combined.IsReady());

  recognizer_->SendTranscript(u"click the second one", /*is_final=*/true);
  task_environment_.FastForwardBy(debounce - base::Milliseconds(1));
  EXPECT_FALSE(combined.IsReady());
  task_environment_.FastForwardBy(base::Milliseconds(1));
  EXPECT_EQ(
      combined.Get(),
      (HotlValidator::Outcome{.result = HotlValidator::Result::kAmbiguous,
                              .transcript = "actually click the second one"}));
}

TEST_F(HotlValidatorSpeechTest,
       ConfirmationTimeoutFlushesPendingAmbiguousTranscript) {
  const base::TimeDelta timeout = kHotlConfirmationTimeout.Get();
  const base::TimeDelta half_debounce = kHotlAmbiguousSpeechDebounce.Get() / 2;
  ASSERT_GT(timeout, half_debounce);

  base::test::TestFuture<HotlValidator::Outcome> future;
  auto validator = StartSpeechValidator(future.GetCallback());

  task_environment_.FastForwardBy(timeout - half_debounce);
  recognizer_->SendTranscript(u"click the blue one", /*is_final=*/true);
  EXPECT_FALSE(future.IsReady());

  // Reaching the overall timeout resolves the buffered ambiguous speech rather
  // than discarding it as a silent timeout.
  task_environment_.FastForwardBy(half_debounce);
  EXPECT_EQ(future.Get(),
            (HotlValidator::Outcome{.result = HotlValidator::Result::kAmbiguous,
                                    .transcript = "click the blue one"}));
  ExpectResolved("ambiguous", "speech");
}

TEST_F(HotlValidatorSpeechTest, ZeroAmbiguousDebounceResolvesImmediately) {
  base::test::ScopedFeatureList features;
  features.InitAndEnableFeatureWithParameters(
      kTtcHotlClickConfirmation, {{"ambiguous_speech_debounce", "0s"}});

  base::test::TestFuture<HotlValidator::Outcome> future;
  auto validator = StartSpeechValidator(future.GetCallback());
  recognizer_->SendTranscript(u"zebra 4921", /*is_final=*/true);
  EXPECT_TRUE(future.IsReady());
  EXPECT_EQ(future.Get(),
            (HotlValidator::Outcome{.result = HotlValidator::Result::kAmbiguous,
                                    .transcript = "zebra 4921"}));
}

TEST_F(HotlValidatorSpeechTest,
       SpeechErrorDuringAmbiguousDebounceKeepsConfirmationOpen) {
  base::test::TestFuture<HotlValidator::Outcome> future;
  auto validator = StartSpeechValidator(future.GetCallback());

  recognizer_->SendTranscript(u"actually", /*is_final=*/true);
  recognizer_->Fail();
  task_environment_.FastForwardBy(kHotlAmbiguousSpeechDebounce.Get());
  EXPECT_FALSE(future.IsReady());

  validator->Answer(/*approved=*/true);
  EXPECT_EQ(
      future.Get(),
      (HotlValidator::Outcome{.result = HotlValidator::Result::kApproved}));
}

TEST_F(HotlValidatorSpeechTest,
       PartialTranscriptsDoNotResolveAndHideRawTextWithoutDebugTools) {
  base::test::ScopedFeatureList debug_tools;
  debug_tools.InitAndDisableFeature(kTtcDebugTools);

  base::test::TestFuture<HotlValidator::Outcome> future;
  auto validator = StartSpeechValidator(future.GetCallback());

  recognizer_->SendTranscript(
      l10n_util::GetStringUTF16(IDS_TTC_CONFIRMATION_YES), /*is_final=*/false);
  recognizer_->SendTranscript(
      l10n_util::GetStringUTF16(IDS_TTC_CONFIRMATION_NO), /*is_final=*/false);
  recognizer_->SendTranscript(u"wait", /*is_final=*/false);

  EXPECT_FALSE(future.IsReady());
  ASSERT_TRUE(recognizer_);
  EXPECT_TRUE(audio_sink_);
  EXPECT_THAT(recorder_.GetEntries("TtcHotlTranscriptMatched"), IsEmpty());

  const std::vector<ActorJournalRecorder::Entry> partials =
      recorder_.GetEntries("TtcHotlTranscriptPartial");
  ASSERT_THAT(partials, SizeIs(3));
  EXPECT_THAT(partials[0].details, IsEmpty());
  EXPECT_THAT(partials[1].details, IsEmpty());
  EXPECT_THAT(partials[2].details, IsEmpty());

  recognizer_->SendTranscript(
      l10n_util::GetStringUTF16(IDS_TTC_CONFIRMATION_YES), /*is_final=*/true);
  EXPECT_EQ(
      future.Get(),
      (HotlValidator::Outcome{.result = HotlValidator::Result::kApproved}));
  ExpectTranscriptResults({"yes"});
  ExpectResolved("approved", "speech");
}

TEST_F(HotlValidatorSpeechTest, DebugToolsLogsRawPartialAndFinalTranscripts) {
  base::test::ScopedFeatureList debug_tools;
  debug_tools.InitAndEnableFeature(kTtcDebugTools);

  base::test::TestFuture<HotlValidator::Outcome> first;
  auto validator = StartSpeechValidator(first.GetCallback());

  recognizer_->SendTranscript(u"ye", /*is_final=*/false);
  recognizer_->SendTranscript(u"wait S\u00ed", /*is_final=*/true);
  task_environment_.FastForwardBy(kHotlAmbiguousSpeechDebounce.Get());
  EXPECT_EQ(first.Get(),
            (HotlValidator::Outcome{.result = HotlValidator::Result::kAmbiguous,
                                    .transcript = "wait S\xc3\xad"}));

  base::test::TestFuture<HotlValidator::Outcome> second;
  validator = StartSpeechValidator(second.GetCallback());
  const std::u16string yes =
      l10n_util::GetStringUTF16(IDS_TTC_CONFIRMATION_YES);
  recognizer_->SendTranscript(yes, /*is_final=*/true);
  EXPECT_EQ(
      second.Get(),
      (HotlValidator::Outcome{.result = HotlValidator::Result::kApproved}));

  const std::vector<ActorJournalRecorder::Entry> partials =
      recorder_.GetEntries("TtcHotlTranscriptPartial");
  ASSERT_THAT(partials, SizeIs(1));
  EXPECT_THAT(partials[0].details, ElementsAre(Pair("transcript", "ye")));

  const std::vector<ActorJournalRecorder::Entry> matched =
      recorder_.GetEntries("TtcHotlTranscriptMatched");
  ASSERT_THAT(matched, SizeIs(2));
  EXPECT_THAT(matched[0].details, testing::UnorderedElementsAre(
                                      Pair("result", "ambiguous"),
                                      Pair("transcript", "wait S\xc3\xad")));
  EXPECT_THAT(
      matched[1].details,
      testing::UnorderedElementsAre(
          Pair("result", "yes"), Pair("transcript", base::UTF16ToUTF8(yes))));

  // Verify denied final transcript also logs raw text and "no" result.
  base::test::TestFuture<HotlValidator::Outcome> third;
  validator = StartSpeechValidator(third.GetCallback());
  const std::u16string no = l10n_util::GetStringUTF16(IDS_TTC_CONFIRMATION_NO);
  recognizer_->SendTranscript(no, /*is_final=*/true);
  EXPECT_EQ(third.Get(),
            (HotlValidator::Outcome{.result = HotlValidator::Result::kDenied,
                                    .transcript = base::UTF16ToUTF8(no)}));

  const std::vector<ActorJournalRecorder::Entry> all_matched =
      recorder_.GetEntries("TtcHotlTranscriptMatched");
  ASSERT_THAT(all_matched, SizeIs(3));
  EXPECT_THAT(
      all_matched[2].details,
      testing::UnorderedElementsAre(Pair("result", "no"),
                                    Pair("transcript", base::UTF16ToUTF8(no))));
}

TEST_F(HotlValidatorSpeechTest, CallbackCanReplaceValidatorFromSpokenAnswer) {
  std::unique_ptr<HotlValidator> validator;
  base::test::TestFuture<HotlValidator::Outcome> second;
  const std::u16string no = l10n_util::GetStringUTF16(IDS_TTC_CONFIRMATION_NO);
  validator = StartSpeechValidator(
      base::BindLambdaForTesting([&](HotlValidator::Outcome outcome) {
        EXPECT_EQ(outcome, (HotlValidator::Outcome{
                               .result = HotlValidator::Result::kDenied,
                               .transcript = base::UTF16ToUTF8(no)}));
        validator = StartSpeechValidator(second.GetCallback());
      }));
  base::WeakPtr<FakeHotlSpeechRecognizer> first = recognizer_;

  first->SendTranscript(no);

  EXPECT_FALSE(first);
  ASSERT_TRUE(recognizer_);
  ASSERT_TRUE(audio_sink_);
  EXPECT_THAT(recorder_.GetEntries("TtcHotlSpeechStarted"), SizeIs(2));
  recognizer_->SendTranscript(
      l10n_util::GetStringUTF16(IDS_TTC_CONFIRMATION_YES));
  EXPECT_EQ(
      second.Get(),
      (HotlValidator::Outcome{.result = HotlValidator::Result::kApproved}));
}

TEST_F(HotlValidatorSpeechTest, SpeechErrorKeepsConfirmationOpen) {
  base::test::TestFuture<HotlValidator::Outcome> future;
  auto validator = StartSpeechValidator(future.GetCallback());

  recognizer_->Fail();

  EXPECT_FALSE(future.IsReady());
  EXPECT_FALSE(recognizer_);
  EXPECT_FALSE(audio_sink_);
  EXPECT_THAT(recorder_.GetEntries("TtcHotlSpeechUnavailable"), SizeIs(1));
  task_environment_.FastForwardBy(kHotlConfirmationTimeout.Get());
  EXPECT_EQ(
      future.Get(),
      (HotlValidator::Outcome{.result = HotlValidator::Result::kTimedOut}));
  ExpectResolved("timeout", "timeout");
}

TEST_F(HotlValidatorSpeechTest, TimeoutStopsSpeech) {
  base::test::TestFuture<HotlValidator::Outcome> future;
  auto validator = StartSpeechValidator(future.GetCallback());

  task_environment_.FastForwardBy(kHotlConfirmationTimeout.Get());

  EXPECT_EQ(
      future.Get(),
      (HotlValidator::Outcome{.result = HotlValidator::Result::kTimedOut}));
  EXPECT_FALSE(recognizer_);
  EXPECT_FALSE(audio_sink_);
}

TEST_F(HotlValidatorSpeechTest, DestroyingWhilePendingClearsAudioSink) {
  base::test::TestFuture<HotlValidator::Outcome> future;
  auto validator = StartSpeechValidator(future.GetCallback());

  validator.reset();

  EXPECT_FALSE(recognizer_);
  EXPECT_FALSE(audio_sink_);
  EXPECT_FALSE(future.IsReady());
  const std::vector<ActorJournalRecorder::Entry> entries =
      recorder_.GetEntries("TtcHotlConfirmation");
  ASSERT_THAT(entries, SizeIs(2));
  EXPECT_EQ(entries[1].type, JournalEntryType::kEnd);
  EXPECT_THAT(entries[1].details, Contains(Pair("outcome", "cancelled")));
}

}  // namespace

}  // namespace ttc
