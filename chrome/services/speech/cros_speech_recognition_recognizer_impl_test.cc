// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/services/speech/cros_speech_recognition_recognizer_impl.h"

#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "ash/constants/ash_features.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/run_loop.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "base/time/time.h"
#include "chromeos/services/machine_learning/public/cpp/fake_service_connection.h"
#include "chromeos/services/machine_learning/public/cpp/service_connection.h"
#include "chromeos/services/machine_learning/public/mojom/soda.mojom.h"
#include "components/soda/mock_soda_installer.h"
#include "content/browser/speech/fake_speech_recognition_manager_delegate.h"
#include "media/mojo/mojom/audio_data.mojom.h"
#include "media/mojo/mojom/speech_recognition.mojom.h"
#include "media/mojo/mojom/speech_recognition_recognition_context.h"
#include "media/mojo/mojom/speech_recognition_result.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace speech {
namespace {

class CrosSpeechRecognitionRecognizerImplTest : public testing::Test {
  void SetUp() override {}
};

TEST_F(CrosSpeechRecognitionRecognizerImplTest, EmptyLangs) {
  chromeos::machine_learning::mojom::SodaMultilangConfigPtr expected =
      chromeos::machine_learning::mojom::SodaMultilangConfig::New();
  auto actual =
      CrosSpeechRecognitionRecognizerImpl::AddLiveCaptionLanguagesToConfig(
          "en-US", base::flat_map<std::string, base::FilePath>(),
          {"en-US", "en-AU"});
  EXPECT_EQ(expected, actual);
}

TEST_F(CrosSpeechRecognitionRecognizerImplTest, FilledLangs) {
  chromeos::machine_learning::mojom::SodaMultilangConfigPtr expected =
      chromeos::machine_learning::mojom::SodaMultilangConfig::New();
  base::flat_map<std::string, base::FilePath> config_paths;
  config_paths["en-AU"] = base::FilePath::FromASCII("/fake/path/aus");
  config_paths["en-US"] = base::FilePath::FromASCII("/fake/path/usa");
  config_paths["es-US"] = base::FilePath::FromASCII("/fake/path/espusa");
  config_paths["es-ES"] = base::FilePath::FromASCII("/fake/path/espesp");
  config_paths["fr-FR"] = base::FilePath::FromASCII("/fake/path/frafra");

  auto actual =
      CrosSpeechRecognitionRecognizerImpl::AddLiveCaptionLanguagesToConfig(
          "en-US", config_paths, {"en-US", "es-US", "fr-FR"});
  expected->locale_to_language_pack_map["es-US"] = "/fake/path/espusa";
  expected->locale_to_language_pack_map["fr-FR"] = "/fake/path/frafra";
  EXPECT_EQ(expected, actual);
}

class FakeSpeechRecognitionRecognizerClient
    : public media::mojom::SpeechRecognitionRecognizerClient {
 public:
  FakeSpeechRecognitionRecognizerClient() = default;

  FakeSpeechRecognitionRecognizerClient(
      const FakeSpeechRecognitionRecognizerClient&) = delete;
  FakeSpeechRecognitionRecognizerClient& operator=(
      const FakeSpeechRecognitionRecognizerClient&) = delete;

  ~FakeSpeechRecognitionRecognizerClient() override = default;

  // media::mojom::SpeechRecognitionRecognizerClient:
  void OnSpeechRecognitionRecognitionEvent(
      const media::SpeechRecognitionResult& result,
      OnSpeechRecognitionRecognitionEventCallback reply) override {
    last_result_ = result;
    std::move(reply).Run(true);
    if (quit_closure_) {
      std::move(quit_closure_).Run();
    }
  }
  void OnSpeechRecognitionStopped() override {}
  void OnSpeechRecognitionError() override {}
  void OnLanguageIdentificationEvent(
      media::mojom::LanguageIdentificationEventPtr event) override {}

  media::SpeechRecognitionResult WaitForResult() {
    base::RunLoop run_loop;
    quit_closure_ = run_loop.QuitClosure();
    run_loop.Run();
    return last_result_;
  }

 private:
  media::SpeechRecognitionResult last_result_;
  base::OnceClosure quit_closure_;
};

class FakeMachineLearningServiceConnection
    : public chromeos::machine_learning::FakeServiceConnectionImpl {
 public:
  explicit FakeMachineLearningServiceConnection(
      base::OnceCallback<void(chromeos::machine_learning::mojom::SodaConfigPtr
                                  soda_config)> soda_config_cb)
      : soda_config_cb_(std::move(soda_config_cb)) {}

  FakeMachineLearningServiceConnection(
      const FakeMachineLearningServiceConnection&) = delete;
  FakeMachineLearningServiceConnection& operator=(
      const FakeMachineLearningServiceConnection&) = delete;

  ~FakeMachineLearningServiceConnection() override = default;

  void LoadSpeechRecognizer(
      chromeos::machine_learning::mojom::SodaConfigPtr soda_config,
      mojo::PendingRemote<chromeos::machine_learning::mojom::SodaClient>
          soda_client,
      mojo::PendingReceiver<chromeos::machine_learning::mojom::SodaRecognizer>
          soda_recognizer,
      chromeos::machine_learning::mojom::MachineLearningService::
          LoadSpeechRecognizerCallback callback) override {
    if (soda_config_cb_) {
      std::move(soda_config_cb_).Run(std::move(soda_config));
    }
    std::move(callback).Run(
        chromeos::machine_learning::mojom::LoadModelResult::OK);
  }

 private:
  base::OnceCallback<void(
      chromeos::machine_learning::mojom::SodaConfigPtr soda_config)>
      soda_config_cb_;
};

using CrosSpeechRecognitionRecognizerImplMaskOffensiveWordsTest =
    testing::TestWithParam<bool>;

TEST_P(CrosSpeechRecognitionRecognizerImplMaskOffensiveWordsTest,
       SetMaskOffensiveWords) {
  base::test::TaskEnvironment task_environment;
  base::test::ScopedFeatureList features{
      ash::features::kOnDeviceSpeechRecognition};
  base::test::TestFuture<chromeos::machine_learning::mojom::SodaConfigPtr>
      test_future;
  FakeMachineLearningServiceConnection fake_service_connection(
      test_future.GetCallback());
  fake_service_connection.Initialize();
  chromeos::machine_learning::ServiceConnection::
      UseFakeServiceConnectionForTesting(&fake_service_connection);
  speech::MockSodaInstaller soda_installer;
  FakeSpeechRecognitionRecognizerClient recognizer_client;
  mojo::Receiver<media::mojom::SpeechRecognitionRecognizerClient> receiver_{
      &recognizer_client};
  CrosSpeechRecognitionRecognizerImpl recognizer(
      receiver_.BindNewPipeAndPassRemote(),
      media::mojom::SpeechRecognitionOptions::New(
          /*recognition_mode*/ media::mojom::SpeechRecognitionMode::kCaption,
          /*enable_formatting=*/false, /*language=*/"en-US",
          /*is_server_based=*/false,
          media::mojom::RecognizerClientType::kLiveCaption),
      base::FilePath(), base::flat_map<std::string, base::FilePath>(), "en-US",
      /*mask_offensive_words=*/GetParam());

  recognizer.AddAudio(
      media::mojom::AudioDataS16::New(/*channel_count=*/1,
                                      /*sample_rate=*/1,
                                      /*frame_count=*/1,
                                      /*data=*/std::vector<int16_t>{1}));
  chromeos::machine_learning::mojom::SodaConfigPtr config = test_future.Take();

  EXPECT_EQ(config->mask_offensive_words, GetParam());
}

INSTANTIATE_TEST_SUITE_P(
    CrosSpeechRecognitionRecognizerImplMaskOffensiveWordsTestSuite,
    CrosSpeechRecognitionRecognizerImplMaskOffensiveWordsTest,
    testing::Bool());

TEST_F(CrosSpeechRecognitionRecognizerImplTest, RespectsAllowMultiLanguage) {
  base::test::TaskEnvironment task_environment;
  base::test::ScopedFeatureList features{
      ash::features::kOnDeviceSpeechRecognition};
  testing::NiceMock<speech::MockSodaInstaller> soda_installer;

  // `CrosSpeechRecognitionRecognizerImpl` builds `multi_lang_config` from
  // `GetLiveCaptionEnabledLanguages()`, which includes "es-ES" by default.
  base::flat_map<std::string, base::FilePath> config_paths;
  config_paths["en-US"] = base::FilePath::FromASCII("/fake/en-us");
  config_paths["es-ES"] = base::FilePath::FromASCII("/fake/es-es");

  auto run_with_options = [&](bool allow_multi_language,
                              media::mojom::RecognizerClientType client_type) {
    base::test::TestFuture<chromeos::machine_learning::mojom::SodaConfigPtr>
        test_future;
    FakeMachineLearningServiceConnection fake_service_connection(
        test_future.GetCallback());
    fake_service_connection.Initialize();
    chromeos::machine_learning::ServiceConnection::
        UseFakeServiceConnectionForTesting(&fake_service_connection);
    // Clear the global fake before `fake_service_connection` goes out of
    // scope.
    base::ScopedClosureRunner reset_fake_service_connection(base::BindOnce([] {
      chromeos::machine_learning::ServiceConnection::
          UseFakeServiceConnectionForTesting(nullptr);
    }));

    FakeSpeechRecognitionRecognizerClient recognizer_client;
    mojo::Receiver<media::mojom::SpeechRecognitionRecognizerClient> receiver(
        &recognizer_client);
    auto options = media::mojom::SpeechRecognitionOptions::New(
        media::mojom::SpeechRecognitionMode::kCaption,
        /*enable_formatting=*/false, /*language=*/"en-US",
        /*is_server_based=*/false, client_type);
    options->allow_multi_language = allow_multi_language;

    CrosSpeechRecognitionRecognizerImpl recognizer(
        receiver.BindNewPipeAndPassRemote(), std::move(options),
        base::FilePath::FromASCII("/fake/libsoda"), config_paths, "en-US",
        /*mask_offensive_words=*/false);
    recognizer.AddAudio(
        media::mojom::AudioDataS16::New(/*channel_count=*/1,
                                        /*sample_rate=*/16000,
                                        /*frame_count=*/1,
                                        /*data=*/std::vector<int16_t>{1}));
    return test_future.Take();
  };

  auto multilang_config = run_with_options(
      /*allow_multi_language=*/true,
      media::mojom::RecognizerClientType::kLiveCaption);
  ASSERT_FALSE(multilang_config->multi_lang_config.is_null());
  EXPECT_TRUE(
      multilang_config->multi_lang_config->locale_to_language_pack_map.contains(
          "es-ES"));

  auto single_lang_ttc_config = run_with_options(
      /*allow_multi_language=*/false, media::mojom::RecognizerClientType::kTtc);
  EXPECT_TRUE(single_lang_ttc_config->multi_lang_config.is_null());
}

TEST_F(CrosSpeechRecognitionRecognizerImplTest,
       PreservesAudioTimestampsAcrossDroppedSilenceAndReset) {
  base::test::TaskEnvironment task_environment{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  base::test::ScopedFeatureList features{
      ash::features::kOnDeviceSpeechRecognition};
  testing::NiceMock<speech::MockSodaInstaller> soda_installer;
  FakeMachineLearningServiceConnection fake_service_connection(
      base::DoNothing());
  fake_service_connection.Initialize();
  chromeos::machine_learning::ServiceConnection::
      UseFakeServiceConnectionForTesting(&fake_service_connection);
  base::ScopedClosureRunner reset_fake_service_connection(base::BindOnce([] {
    chromeos::machine_learning::ServiceConnection::
        UseFakeServiceConnectionForTesting(nullptr);
  }));

  base::flat_map<std::string, base::FilePath> config_paths;
  config_paths["en-US"] = base::FilePath::FromASCII("/fake/en-us");
  FakeSpeechRecognitionRecognizerClient recognizer_client;
  mojo::Receiver<media::mojom::SpeechRecognitionRecognizerClient> receiver(
      &recognizer_client);
  auto options = media::mojom::SpeechRecognitionOptions::New(
      media::mojom::SpeechRecognitionMode::kCaption,
      /*enable_formatting=*/false, /*language=*/"en-US",
      /*is_server_based=*/false,
      media::mojom::RecognizerClientType::kLiveCaption);
  options->skip_continuously_empty_audio = true;

  CrosSpeechRecognitionRecognizerImpl recognizer(
      receiver.BindNewPipeAndPassRemote(), std::move(options),
      base::FilePath::FromASCII("/fake/libsoda"), config_paths, "en-US",
      /*mask_offensive_words=*/false);

  auto send_audio = [&](int seconds, int sample_rate, int16_t sample) {
    const int frames = seconds * sample_rate;
    recognizer.AddAudio(media::mojom::AudioDataS16::New(
        /*channel_count=*/1, sample_rate, frames,
        std::vector<int16_t>(frames, sample)));
  };
  auto emit_event =
      [&](base::TimeDelta start, base::TimeDelta end,
          std::optional<std::vector<media::HypothesisParts>> hypothesis_parts =
              std::nullopt) {
        media::SpeechRecognitionResult result("hello", /*is_final=*/true);
        result.timing_information = media::TimingInformation();
        result.timing_information->audio_start_time = start;
        result.timing_information->audio_end_time = end;
        result.timing_information->hypothesis_parts =
            std::move(hypothesis_parts);
        recognizer.recognition_event_callback().Run(std::move(result));
        return recognizer_client.WaitForResult();
      };

  // 2s speech, then 3s dropped silence at SODA time 2s (SODA stays alive),
  // then 1s speech at the same sample rate.
  send_audio(/*seconds=*/2, /*sample_rate=*/16000, /*sample=*/1);
  task_environment.FastForwardBy(base::Seconds(11));
  send_audio(/*seconds=*/3, /*sample_rate=*/16000, /*sample=*/0);
  send_audio(/*seconds=*/1, /*sample_rate=*/16000, /*sample=*/1);

  // A delayed pre-gap final is not shifted by the dropped silence.
  media::SpeechRecognitionResult pre_silence =
      emit_event(base::Milliseconds(500), base::Milliseconds(1800));
  ASSERT_TRUE(pre_silence.timing_information.has_value());
  EXPECT_EQ(pre_silence.timing_information->audio_start_time,
            base::Milliseconds(500));
  EXPECT_EQ(pre_silence.timing_information->audio_end_time,
            base::Milliseconds(1800));

  // A final straddling the 2s gap keeps its start and shifts only the end
  // and post-gap hypothesis part offsets.
  media::SpeechRecognitionResult spanning = emit_event(
      base::Milliseconds(1500), base::Milliseconds(2500),
      std::vector<media::HypothesisParts>{
          media::HypothesisParts({"hello"}, base::Milliseconds(0)),
          media::HypothesisParts({"world"}, base::Milliseconds(600))});
  ASSERT_TRUE(spanning.timing_information.has_value());
  EXPECT_EQ(spanning.timing_information->audio_start_time,
            base::Milliseconds(1500));
  EXPECT_EQ(spanning.timing_information->audio_end_time,
            base::Milliseconds(5500));
  ASSERT_TRUE(spanning.timing_information->hypothesis_parts.has_value());
  ASSERT_EQ(spanning.timing_information->hypothesis_parts->size(), 2u);
  EXPECT_EQ((*spanning.timing_information->hypothesis_parts)[0]
                .hypothesis_part_offset,
            base::Milliseconds(0));
  EXPECT_EQ((*spanning.timing_information->hypothesis_parts)[1]
                .hypothesis_part_offset,
            base::Milliseconds(3600));

  // A post-gap final is shifted by the 3s dropped silence.
  media::SpeechRecognitionResult post_silence =
      emit_event(base::Milliseconds(2200), base::Milliseconds(2800));
  ASSERT_TRUE(post_silence.timing_information.has_value());
  EXPECT_EQ(post_silence.timing_information->audio_start_time,
            base::Milliseconds(5200));
  EXPECT_EQ(post_silence.timing_information->audio_end_time,
            base::Milliseconds(5800));

  // Changing sample rate resets CrosSodaClient; offset snapshots 6s (2+3+1).
  send_audio(/*seconds=*/1, /*sample_rate=*/48000, /*sample=*/1);
  media::SpeechRecognitionResult post_reset =
      emit_event(base::Milliseconds(100), base::Milliseconds(900));
  ASSERT_TRUE(post_reset.timing_information.has_value());
  EXPECT_EQ(post_reset.timing_information->audio_start_time,
            base::Milliseconds(6100));
  EXPECT_EQ(post_reset.timing_information->audio_end_time,
            base::Milliseconds(6900));
}

}  // namespace
}  // namespace speech
