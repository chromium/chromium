// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ttc/core/speech/soda_speech_source.h"

#include <stdint.h>

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/location.h"
#include "base/run_loop.h"
#include "base/task/sequenced_task_runner.h"
#include "base/test/bind.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/ttc/core/features.h"
#include "chrome/browser/ttc/core/speech/session_speech_monitor.h"
#include "chrome/browser/ttc/core/test_utils.h"
#include "chrome/services/speech/buildflags/buildflags.h"
#include "chrome/test/base/testing_profile.h"
#include "components/actor/core/actor_features.h"
#include "components/soda/constants.h"
#include "components/soda/mock_soda_installer.h"
#include "components/soda/soda_util.h"
#include "content/public/test/browser_task_environment.h"
#include "media/base/audio_parameters.h"
#include "media/base/channel_layout.h"
#include "media/mojo/mojom/audio_data.mojom.h"
#include "media/mojo/mojom/speech_recognition.mojom.h"
#include "media/mojo/mojom/speech_recognition_result.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

#if BUILDFLAG(ENABLE_BROWSER_SPEECH_SERVICE)
#include "chrome/browser/speech/speech_recognition_service_factory.h"
#elif BUILDFLAG(IS_CHROMEOS)
#include "ash/constants/ash_features.h"
#include "chrome/browser/speech/cros_speech_recognition_service_factory.h"
#endif

namespace ttc {
namespace {

struct RecordedHypothesis {
  std::string text;
  bool is_final = false;
  std::optional<base::TimeDelta> audio_end_time;
  std::vector<SpeechSource::WordTiming> word_timings;
};

class FakeSpeechRecognitionService
    : public media::mojom::SpeechRecognitionContext,
      public media::mojom::SpeechRecognitionRecognizer {
 public:
  FakeSpeechRecognitionService() = default;
  ~FakeSpeechRecognitionService() override = default;

  void BindContext(
      mojo::PendingReceiver<media::mojom::SpeechRecognitionContext> receiver) {
    context_receiver_.reset();
    context_receiver_.Bind(std::move(receiver));
  }

  // media::mojom::SpeechRecognitionContext:
  void BindRecognizer(
      mojo::PendingReceiver<media::mojom::SpeechRecognitionRecognizer> receiver,
      mojo::PendingRemote<media::mojom::SpeechRecognitionRecognizerClient>
          client,
      media::mojom::SpeechRecognitionOptionsPtr options,
      BindRecognizerCallback callback) override {
    recognizer_receiver_.reset();
    recognizer_receiver_.Bind(std::move(receiver));
    client_remote_.reset();
    client_remote_.Bind(std::move(client));
    last_options_ = std::move(options);
    ++bind_recognizer_count_;
    std::move(callback).Run(/*is_multichannel_supported=*/false);
  }

  void BindWebSpeechRecognizer(
      mojo::PendingReceiver<media::mojom::SpeechRecognitionSession>,
      mojo::PendingRemote<media::mojom::SpeechRecognitionSessionClient>,
      mojo::PendingReceiver<media::mojom::SpeechRecognitionAudioForwarder>,
      int32_t,
      int32_t,
      media::mojom::SpeechRecognitionOptionsPtr,
      bool) override {}

  // media::mojom::SpeechRecognitionRecognizer:
  void SendAudioToSpeechRecognitionService(
      media::mojom::AudioDataS16Ptr buffer,
      std::optional<base::TimeDelta> media_start_pts) override {
    received_buffers_.push_back(std::move(buffer));
  }
  void MarkDone() override {}
  void OnLanguageChanged(const std::string& language) override {}
  void OnMaskOffensiveWordsChanged(bool mask_offensive_words) override {}
  void UpdateRecognitionContext(
      const media::SpeechRecognitionRecognitionContext&) override {}

  void SendRecognitionResult(media::SpeechRecognitionResult result) {
    base::test::TestFuture<bool> reply;
    client_remote_->OnSpeechRecognitionRecognitionEvent(std::move(result),
                                                        reply.GetCallback());
    EXPECT_TRUE(reply.Get());
  }

  void SendError() {
    client_remote_->OnSpeechRecognitionError();
    client_remote_.FlushForTesting();
  }

  void SendStopped() {
    client_remote_->OnSpeechRecognitionStopped();
    client_remote_.FlushForTesting();
  }

  void DisconnectRecognizer() {
    recognizer_receiver_.reset();
    client_remote_.reset();
  }

  void FlushForTesting() {
    if (context_receiver_.is_bound()) {
      context_receiver_.FlushForTesting();
    }
    if (recognizer_receiver_.is_bound()) {
      recognizer_receiver_.FlushForTesting();
    }
  }

  int bind_recognizer_count() const { return bind_recognizer_count_; }
  const media::mojom::SpeechRecognitionOptions* last_options() const {
    return last_options_.get();
  }
  const std::vector<media::mojom::AudioDataS16Ptr>& received_buffers() const {
    return received_buffers_;
  }

 private:
  mojo::Receiver<media::mojom::SpeechRecognitionContext> context_receiver_{
      this};
  mojo::Receiver<media::mojom::SpeechRecognitionRecognizer>
      recognizer_receiver_{this};
  mojo::Remote<media::mojom::SpeechRecognitionRecognizerClient> client_remote_;
  media::mojom::SpeechRecognitionOptionsPtr last_options_;
  int bind_recognizer_count_ = 0;
  std::vector<media::mojom::AudioDataS16Ptr> received_buffers_;
};

void EnableSpeechCaptureFeatures(base::test::ScopedFeatureList& features) {
  features.InitWithFeaturesAndParameters(
      {
          {kTtc, {}},
          {actor::kActorGetPointerTool, {{"speech_capture", "true"}}},
#if BUILDFLAG(IS_CHROMEOS)
          {ash::features::kOnDeviceSpeechRecognition, {}},
#endif
      },
      {kTtcHotlClickConfirmation});
}

class SodaSpeechSourceTest : public testing::Test {
 protected:
  std::unique_ptr<SodaSpeechSource> CreateSource() {
    return SodaSpeechSource::CreateForTesting(base::BindRepeating(
        &FakeSpeechRecognitionService::BindContext, base::Unretained(&fake_)));
  }

  void StartAndWait(
      SodaSpeechSource& source,
      SpeechSource::HypothesisCallback on_hypothesis,
      SpeechSource::UnavailableCallback on_unavailable,
      std::string_view locale = "en-US",
      SpeechSource::SegmentResetCallback on_segment_reset = base::DoNothing()) {
    const int previous_bindings = fake_.bind_recognizer_count();
    source.Start(locale, std::move(on_hypothesis), std::move(on_segment_reset),
                 std::move(on_unavailable));
    ASSERT_TRUE(base::test::RunUntil(
        [&] { return fake_.bind_recognizer_count() > previous_bindings; }));
  }

  void FlushPostedTasks() {
    base::RunLoop run_loop;
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, run_loop.QuitClosure());
    run_loop.Run();
  }

  content::BrowserTaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  FakeSpeechRecognitionService fake_;
  const media::AudioParameters mono_params_{
      media::AudioParameters::AUDIO_PCM_LOW_LATENCY,
      media::ChannelLayoutConfig::Mono(), /*sample_rate=*/16000,
      /*frames_per_buffer=*/1600};
};

TEST_F(SodaSpeechSourceTest, StreamsPartialAndFinalHypothesesWithAudioEndTime) {
  std::unique_ptr<SodaSpeechSource> source = CreateSource();
  std::vector<RecordedHypothesis> hypotheses;
  StartAndWait(*source,
               base::BindLambdaForTesting(
                   [&](const SpeechSource::Hypothesis& hypothesis) {
                     hypotheses.push_back(
                         {std::string(hypothesis.text), hypothesis.is_final,
                          hypothesis.audio_end_time, hypothesis.word_timings});
                   }),
               base::DoNothing());

  ASSERT_TRUE(fake_.last_options());
  EXPECT_EQ(fake_.last_options()->recognizer_client_type,
            media::mojom::RecognizerClientType::kTtc);
  EXPECT_EQ(fake_.last_options()->language, "en-US");
  EXPECT_FALSE(fake_.last_options()->is_server_based);

  // Empty partial results are dropped, whereas empty finals pass through for
  // retraction.
  fake_.SendRecognitionResult(
      media::SpeechRecognitionResult("", /*is_final=*/false));
  EXPECT_TRUE(hypotheses.empty());

  media::TimingInformation timing;
  timing.audio_start_time = base::Milliseconds(100);
  timing.audio_end_time = base::Milliseconds(450);
  fake_.SendRecognitionResult(
      media::SpeechRecognitionResult("click this", /*is_final=*/false, timing));

  fake_.SendRecognitionResult(
      media::SpeechRecognitionResult("", /*is_final=*/true));

  ASSERT_EQ(hypotheses.size(), 2u);
  EXPECT_EQ(hypotheses[0].text, "click this");
  EXPECT_FALSE(hypotheses[0].is_final);
  EXPECT_EQ(hypotheses[0].audio_end_time, base::Milliseconds(450));
  EXPECT_TRUE(hypotheses[0].word_timings.empty());
  EXPECT_EQ(hypotheses[1].text, "");
  EXPECT_TRUE(hypotheses[1].is_final);
  EXPECT_FALSE(hypotheses[1].audio_end_time.has_value());
}

TEST_F(SodaSpeechSourceTest, ForwardsWordTimingsFromHypothesisParts) {
  std::unique_ptr<SodaSpeechSource> source = CreateSource();
  std::vector<RecordedHypothesis> hypotheses;
  StartAndWait(*source,
               base::BindLambdaForTesting(
                   [&](const SpeechSource::Hypothesis& hypothesis) {
                     hypotheses.push_back(
                         {std::string(hypothesis.text), hypothesis.is_final,
                          hypothesis.audio_end_time, hypothesis.word_timings});
                   }),
               base::DoNothing());

  // Push 200 ms of audio before the segment's parts arrive.
  const std::vector<int16_t> chunk_200ms(3200, 1);
  source->PushAudioChunk(chunk_200ms, mono_params_);
  fake_.FlushForTesting();

  media::TimingInformation timing;
  timing.audio_start_time = base::Milliseconds(200);
  timing.audio_end_time = base::Milliseconds(1500);
  timing.hypothesis_parts = std::vector<media::HypothesisParts>{
      media::HypothesisParts({"Click"}, base::Milliseconds(0)),
      media::HypothesisParts({""}, base::Milliseconds(100)),
      media::HypothesisParts({"that"}, base::Milliseconds(250)),
      media::HypothesisParts({"button"}, base::Milliseconds(700)),
  };
  fake_.SendRecognitionResult(media::SpeechRecognitionResult(
      "Click that button", /*is_final=*/true, timing));

  ASSERT_EQ(hypotheses.size(), 1u);
  EXPECT_TRUE(hypotheses[0].is_final);
  EXPECT_EQ(hypotheses[0].audio_end_time, base::Milliseconds(1500));
  ASSERT_EQ(hypotheses[0].word_timings.size(), 3u);
  EXPECT_EQ(hypotheses[0].word_timings[0],
            (SpeechSource::WordTiming{"Click", base::Milliseconds(200),
                                      base::Milliseconds(450)}));
  EXPECT_EQ(hypotheses[0].word_timings[1],
            (SpeechSource::WordTiming{"that", base::Milliseconds(450),
                                      base::Milliseconds(900)}));
  EXPECT_EQ(hypotheses[0].word_timings[2],
            (SpeechSource::WordTiming{"button", base::Milliseconds(900),
                                      base::Milliseconds(1500)}));
}

TEST_F(SodaSpeechSourceTest,
       ObservesAsyncDownloadAndOffsetsAudioEndTimeByDroppedAudio) {
  base::test::ScopedFeatureList features;
  EnableSpeechCaptureFeatures(features);
  if (!speech::IsOnDeviceSpeechRecognitionSupported()) {
    GTEST_SKIP();
  }

  TestingProfile profile;
  testing::NiceMock<speech::MockSodaInstaller> mock_soda_installer;
  EXPECT_CALL(mock_soda_installer,
              InstallSoda(g_browser_process->local_state()))
      .Times(1);
  EXPECT_CALL(mock_soda_installer,
              InstallLanguage(std::string_view("en-US"),
                              g_browser_process->local_state()))
      .Times(1);

  testing::NiceMock<MockConversation> conversation;
  Conversation::AudioCaptureTapCallback tap;
  ON_CALL(conversation, SetAudioCaptureTap(testing::_))
      .WillByDefault([&](Conversation::AudioCaptureTapCallback cb) {
        tap = std::move(cb);
      });

  auto source_ptr = SodaSpeechSource::CreateForTesting(
      profile, base::BindRepeating(&FakeSpeechRecognitionService::BindContext,
                                   base::Unretained(&fake_)));
  SodaSpeechSource* raw_source = source_ptr.get();

  std::vector<base::TimeTicks> detected_times;
  const base::TimeTicks t0 = base::TimeTicks::Now();
  SessionSpeechMonitor monitor(
      conversation, std::move(source_ptr), "en-US", base::Milliseconds(400),
      base::BindLambdaForTesting(
          [&](uint64_t, std::string_view, base::TimeTicks time) {
            detected_times.push_back(time);
          }),
      base::DoNothing());
  ASSERT_TRUE(tap);
  EXPECT_TRUE(raw_source->is_started_for_testing());
  EXPECT_FALSE(raw_source->is_recognizer_bound_for_testing());
  EXPECT_TRUE(raw_source->is_observing_soda_installer_for_testing());
  EXPECT_EQ(fake_.bind_recognizer_count(), 0);

  // Push 500 ms of audio (5 x 100 ms chunks) while SODA is still downloading.
  const std::vector<int16_t> chunk_100ms(1600, 42);
  for (int i = 0; i < 5; ++i) {
    task_environment_.AdvanceClock(base::Milliseconds(100));
    tap.Run(chunk_100ms, mono_params_);
  }
  EXPECT_TRUE(fake_.received_buffers().empty());

  // Binary alone or an unrelated language pack finishing must not bind.
  mock_soda_installer.NotifySodaInstalledForTesting();
  mock_soda_installer.NotifySodaInstalledForTesting(
      speech::LanguageCode::kFrFr);
  EXPECT_EQ(fake_.bind_recognizer_count(), 0);
  EXPECT_TRUE(raw_source->is_observing_soda_installer_for_testing());

  mock_soda_installer.NotifySodaInstalledForTesting(
      speech::LanguageCode::kEnUs);
  fake_.FlushForTesting();
  ASSERT_EQ(fake_.bind_recognizer_count(), 1);
  EXPECT_TRUE(raw_source->is_recognizer_bound_for_testing());
  EXPECT_FALSE(raw_source->is_observing_soda_installer_for_testing());

  // Push 300 ms more audio after bind (t0 + 500ms .. t0 + 800ms).
  for (int i = 0; i < 3; ++i) {
    task_environment_.AdvanceClock(base::Milliseconds(100));
    tap.Run(chunk_100ms, mono_params_);
  }
  fake_.FlushForTesting();
  ASSERT_EQ(fake_.received_buffers().size(), 3u);

  // Service reports audio_end_time = 200 ms relative to post-bind stream start,
  // which must map to t0 + 500ms (dropped pre-bind audio) + 200ms = t0 + 700ms.
  media::TimingInformation timing;
  timing.audio_start_time = base::Milliseconds(50);
  timing.audio_end_time = base::Milliseconds(200);
  fake_.SendRecognitionResult(
      media::SpeechRecognitionResult("this", /*is_final=*/true, timing));

  ASSERT_EQ(detected_times.size(), 1u);
  EXPECT_EQ(detected_times[0], t0 + base::Milliseconds(700));
  monitor.Stop();
}

TEST_F(SodaSpeechSourceTest, InvokesUnavailableOnRelevantInstallFailure) {
  base::test::ScopedFeatureList features;
  EnableSpeechCaptureFeatures(features);
  if (!speech::IsOnDeviceSpeechRecognitionSupported()) {
    GTEST_SKIP();
  }

  testing::NiceMock<speech::MockSodaInstaller> mock_soda_installer;

  // Unrelated language error is ignored; matching language error triggers
  // unavailable.
  {
    TestingProfile profile;
    std::unique_ptr<SodaSpeechSource> source =
        SodaSpeechSource::CreateForTesting(
            profile,
            base::BindRepeating(&FakeSpeechRecognitionService::BindContext,
                                base::Unretained(&fake_)));

    int unavailable_calls = 0;
    source->Start("en-US", base::DoNothing(), base::DoNothing(),
                  base::BindLambdaForTesting([&] { ++unavailable_calls; }));

    mock_soda_installer.NotifySodaErrorForTesting(speech::LanguageCode::kDeDe);
    EXPECT_EQ(unavailable_calls, 0);
    EXPECT_TRUE(source->is_started_for_testing());

    mock_soda_installer.NotifySodaErrorForTesting(speech::LanguageCode::kEnUs);
    EXPECT_EQ(unavailable_calls, 1);
    EXPECT_FALSE(source->is_started_for_testing());
  }

  // Binary install error (LanguageCode::kNone) also triggers unavailable.
  {
    TestingProfile profile;
    std::unique_ptr<SodaSpeechSource> source =
        SodaSpeechSource::CreateForTesting(
            profile,
            base::BindRepeating(&FakeSpeechRecognitionService::BindContext,
                                base::Unretained(&fake_)));

    int unavailable_calls = 0;
    source->Start("en-US", base::DoNothing(), base::DoNothing(),
                  base::BindLambdaForTesting([&] { ++unavailable_calls; }));
    mock_soda_installer.NotifySodaErrorForTesting(speech::LanguageCode::kNone);
    EXPECT_EQ(unavailable_calls, 1);
    EXPECT_FALSE(source->is_started_for_testing());
  }

  // Profile destroyed while waiting on SodaInstaller reports unavailable on
  // the next installer notification without crashing.
  {
    auto profile = std::make_unique<TestingProfile>();
    std::unique_ptr<SodaSpeechSource> source =
        SodaSpeechSource::CreateForTesting(
            *profile,
            base::BindRepeating(&FakeSpeechRecognitionService::BindContext,
                                base::Unretained(&fake_)));
    int unavailable_calls = 0;
    source->Start("en-US", base::DoNothing(), base::DoNothing(),
                  base::BindLambdaForTesting([&] { ++unavailable_calls; }));
    EXPECT_TRUE(source->is_observing_soda_installer_for_testing());

    profile.reset();
    mock_soda_installer.NotifySodaInstalledForTesting(
        speech::LanguageCode::kEnUs);
    mock_soda_installer.NotifySodaInstalledForTesting();
    EXPECT_EQ(unavailable_calls, 1);
    EXPECT_FALSE(source->is_started_for_testing());
    EXPECT_FALSE(source->is_observing_soda_installer_for_testing());
  }
}

TEST_F(SodaSpeechSourceTest,
       DoesNotInvokeUnavailableSynchronouslyWhenInstallerOrServiceMissing) {
  // Profile without SpeechRecognitionService posts unavailable asynchronously.
  {
    TestingProfile profile;
#if BUILDFLAG(ENABLE_BROWSER_SPEECH_SERVICE)
    SpeechRecognitionServiceFactory::GetInstanceForTest()->SetTestingFactory(
        &profile, {});
#elif BUILDFLAG(IS_CHROMEOS)
    CrosSpeechRecognitionServiceFactory::GetInstanceForTest()
        ->SetTestingFactory(&profile, {});
#endif
    SodaSpeechSource source(profile);
    int unavailable_calls = 0;
    source.Start("en-US", base::DoNothing(), base::NullCallback(),
                 base::BindLambdaForTesting([&] { ++unavailable_calls; }));
    EXPECT_EQ(unavailable_calls, 0);
    FlushPostedTasks();
    EXPECT_EQ(unavailable_calls, 1);
    EXPECT_FALSE(source.is_started_for_testing());
  }

  // Missing SodaInstaller posts unavailable asynchronously, and Stop() cancels
  // it cleanly.
  base::test::ScopedFeatureList features;
  EnableSpeechCaptureFeatures(features);
  if (speech::IsOnDeviceSpeechRecognitionSupported()) {
    TestingProfile profile;
    std::unique_ptr<SodaSpeechSource> source =
        SodaSpeechSource::CreateForTesting(
            profile,
            base::BindRepeating(&FakeSpeechRecognitionService::BindContext,
                                base::Unretained(&fake_)));
    int unavailable_calls = 0;
    source->Start("en-US", base::DoNothing(), base::DoNothing(),
                  base::BindLambdaForTesting([&] { ++unavailable_calls; }));
    EXPECT_EQ(unavailable_calls, 0);
    EXPECT_TRUE(source->is_started_for_testing());

    FlushPostedTasks();
    EXPECT_EQ(unavailable_calls, 1);
    EXPECT_FALSE(source->is_started_for_testing());

    source->Start("en-US", base::DoNothing(), base::DoNothing(),
                  base::BindLambdaForTesting([&] { ++unavailable_calls; }));
    source->Stop();
    FlushPostedTasks();
    EXPECT_EQ(unavailable_calls, 1);
  }
}

TEST_F(SodaSpeechSourceTest,
       PostsUnavailableAsynchronouslyWhenLanguageCannotInstall) {
  // With only speech_capture enabled (HOTL off), "ja-JP" is unsupported by
  // DeicticWordDetector and "tlh" is unsupported everywhere; neither may
  // observe SodaInstaller indefinitely.
  {
    base::test::ScopedFeatureList features;
    EnableSpeechCaptureFeatures(features);
    if (!speech::IsOnDeviceSpeechRecognitionSupported()) {
      GTEST_SKIP();
    }

    TestingProfile profile;
    testing::NiceMock<speech::MockSodaInstaller> mock_soda_installer;
    EXPECT_CALL(mock_soda_installer, InstallSoda(testing::_)).Times(0);
    EXPECT_CALL(mock_soda_installer, InstallLanguage(testing::_, testing::_))
        .Times(0);

    std::unique_ptr<SodaSpeechSource> source =
        SodaSpeechSource::CreateForTesting(
            profile,
            base::BindRepeating(&FakeSpeechRecognitionService::BindContext,
                                base::Unretained(&fake_)));

    for (std::string_view locale : {"ja-JP", "tlh"}) {
      int unavailable_calls = 0;
      source->Start(locale, base::DoNothing(), base::DoNothing(),
                    base::BindLambdaForTesting([&] { ++unavailable_calls; }));
      EXPECT_EQ(unavailable_calls, 0);
      EXPECT_TRUE(source->is_started_for_testing());
      EXPECT_FALSE(source->is_observing_soda_installer_for_testing());

      FlushPostedTasks();
      EXPECT_EQ(unavailable_calls, 1);
      EXPECT_FALSE(source->is_started_for_testing());
      EXPECT_FALSE(source->is_observing_soda_installer_for_testing());
    }
  }

  // Even when HOTL allows non-deictic languages, a tag unsupported by SODA
  // ("tlh") fails without observing SodaInstaller.
  {
    base::test::ScopedFeatureList features;
    features.InitWithFeatures(
        {
            kTtc,
            kTtcHotlClickConfirmation,
#if BUILDFLAG(IS_CHROMEOS)
            ash::features::kOnDeviceSpeechRecognition,
#endif
        },
        {actor::kActorGetPointerTool});
    if (!speech::IsOnDeviceSpeechRecognitionSupported()) {
      GTEST_SKIP();
    }

    TestingProfile profile;
    testing::NiceMock<speech::MockSodaInstaller> mock_soda_installer;
    EXPECT_CALL(mock_soda_installer, InstallSoda(testing::_)).Times(0);
    EXPECT_CALL(mock_soda_installer, InstallLanguage(testing::_, testing::_))
        .Times(0);

    std::unique_ptr<SodaSpeechSource> source =
        SodaSpeechSource::CreateForTesting(
            profile,
            base::BindRepeating(&FakeSpeechRecognitionService::BindContext,
                                base::Unretained(&fake_)));
    int unavailable_calls = 0;
    source->Start("tlh", base::DoNothing(), base::DoNothing(),
                  base::BindLambdaForTesting([&] { ++unavailable_calls; }));
    EXPECT_EQ(unavailable_calls, 0);
    EXPECT_FALSE(source->is_observing_soda_installer_for_testing());

    FlushPostedTasks();
    EXPECT_EQ(unavailable_calls, 1);
    EXPECT_FALSE(source->is_started_for_testing());
    EXPECT_FALSE(source->is_observing_soda_installer_for_testing());
  }
}

TEST_F(SodaSpeechSourceTest, ReentrantStopAndDestructionAreSafe) {
  // Re-entrant Stop() from inside on_unavailable and on_hypothesis, as well as
  // OnSpeechRecognitionStopped().
  {
    std::unique_ptr<SodaSpeechSource> source = CreateSource();
    int unavailable_calls = 0;
    StartAndWait(*source,
                 base::BindLambdaForTesting(
                     [&](const SpeechSource::Hypothesis&) { source->Stop(); }),
                 base::BindLambdaForTesting([&] {
                   ++unavailable_calls;
                   source->Stop();
                 }));
    fake_.SendRecognitionResult(
        media::SpeechRecognitionResult("this", /*is_final=*/false));
    EXPECT_FALSE(source->is_started_for_testing());
    EXPECT_EQ(unavailable_calls, 0);

    StartAndWait(*source, base::DoNothing(), base::BindLambdaForTesting([&] {
                   ++unavailable_calls;
                   source->Stop();
                 }));
    fake_.SendError();
    EXPECT_EQ(unavailable_calls, 1);
    EXPECT_FALSE(source->is_started_for_testing());
    source->Stop();

    StartAndWait(*source, base::DoNothing(),
                 base::BindLambdaForTesting([&] { ++unavailable_calls; }));
    fake_.SendStopped();
    EXPECT_EQ(unavailable_calls, 2);
    EXPECT_FALSE(source->is_started_for_testing());
  }

  // Destroying the source directly inside on_hypothesis and on_unavailable.
  {
    std::unique_ptr<SodaSpeechSource> owned_source = CreateSource();
    int hypotheses = 0;
    StartAndWait(
        *owned_source,
        base::BindLambdaForTesting([&](const SpeechSource::Hypothesis&) {
          ++hypotheses;
          owned_source.reset();
        }),
        base::DoNothing());
    fake_.SendRecognitionResult(
        media::SpeechRecognitionResult("this", /*is_final=*/false));
    EXPECT_EQ(hypotheses, 1);
    EXPECT_FALSE(owned_source);
  }
  {
    std::unique_ptr<SodaSpeechSource> owned_source = CreateSource();
    int unavailable_calls = 0;
    StartAndWait(*owned_source, base::DoNothing(),
                 base::BindLambdaForTesting([&] {
                   ++unavailable_calls;
                   owned_source.reset();
                 }));
    fake_.SendError();
    EXPECT_EQ(unavailable_calls, 1);
    EXPECT_FALSE(owned_source);
  }

  // Disconnect fires on_unavailable, whereas destruction while active does not.
  {
    std::unique_ptr<SodaSpeechSource> source = CreateSource();
    int unavailable_calls = 0;
    StartAndWait(*source, base::DoNothing(),
                 base::BindLambdaForTesting([&] { ++unavailable_calls; }));
    fake_.DisconnectRecognizer();
    ASSERT_TRUE(base::test::RunUntil([&] { return unavailable_calls == 1; }));
  }
  {
    int unavailable_calls = 0;
    {
      std::unique_ptr<SodaSpeechSource> temp = CreateSource();
      StartAndWait(*temp, base::DoNothing(),
                   base::BindLambdaForTesting([&] { ++unavailable_calls; }));
    }
    FlushPostedTasks();
    EXPECT_EQ(unavailable_calls, 0);
  }
}

}  // namespace
}  // namespace ttc
