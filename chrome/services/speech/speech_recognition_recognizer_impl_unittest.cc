// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/services/speech/speech_recognition_recognizer_impl.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/barrier_closure.h"
#include "base/check.h"
#include "base/compiler_specific.h"
#include "base/containers/flat_map.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/functional/bind.h"
#include "base/native_library.h"
#include "base/path_service.h"
#include "base/run_loop.h"
#include "base/scoped_native_library.h"
#include "base/synchronization/waitable_event.h"
#include "base/task/thread_pool.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "base/threading/thread.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "chrome/services/speech/soda/mock_soda_client.h"
#include "chrome/services/speech/speech_recognition_service_impl.h"
#include "components/soda/buildflags.h"
#include "media/base/media_switches.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

#if !BUILDFLAG(IS_CHROMEOS)
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/ref_counted.h"
#include "base/memory/scoped_refptr.h"
#include "base/task/sequenced_task_runner.h"
#include "base/task/thread_pool/thread_pool_instance.h"
#include "base/threading/sequence_bound.h"
#include "base/threading/thread_restrictions.h"
#include "media/mojo/mojom/speech_recognizer.mojom.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/system/functions.h"
#endif

#if BUILDFLAG(ENABLE_SODA_INTEGRATION_TESTS)
#include "base/containers/span.h"
#include "base/strings/string_util.h"
#include "chrome/services/speech/soda/soda_test_paths.h"
#include "media/audio/wav_audio_handler.h"
#include "media/base/audio_bus.h"
#include "media/base/audio_sample_types.h"
#endif

using ::testing::_;
using ::testing::NiceMock;

namespace speech {

namespace {

constexpr char kPrimaryLanguageName[] = "en-US";
constexpr char kPrimaryLanguageNameLowerCase[] = "en-us";
constexpr char kPrimaryLanguageNameGeneric[] = "en";
constexpr char kPrimaryLanguageNameGenericUpperCase[] = "EN";
constexpr char kSodaTfLiteDelegateStatusHistogram[] =
    "Accessibility.LiveCaption.SodaTfLiteDelegateStatus";

using GetCreateCountFn = int (*)();

DISABLE_CFI_DLSYM int CallGetCreateCount(GetCreateCountFn get_create_count) {
  return get_create_count();
}

struct FakeSodaEnv {
  FakeSodaEnv() {
    base::FilePath exe_dir;
    CHECK(base::PathService::Get(base::DIR_EXE, &exe_dir));
    binary_path = exe_dir.AppendASCII(
        base::GetNativeLibraryName("fake_soda_library_for_testing"));
    CHECK(base::PathExists(binary_path));
    fake_lib = base::ScopedNativeLibrary(binary_path);
    CHECK(fake_lib.is_valid());
    get_create_count = reinterpret_cast<GetCreateCountFn>(
        fake_lib.GetFunctionPointer("GetFakeSodaLibraryCreateCount"));
    CHECK(get_create_count);
    CHECK(temp_dir.CreateUniqueTempDir());
    packs[kPrimaryLanguageName] = AddPack(kPrimaryLanguageName);
  }

  base::FilePath AddPack(std::string_view lang) {
    base::FilePath dir = temp_dir.GetPath().AppendASCII(lang);
    CHECK(base::CreateDirectory(dir));
    return dir;
  }

  int GetCreateCount() const { return CallGetCreateCount(get_create_count); }

  base::FilePath binary_path;
  base::ScopedNativeLibrary fake_lib;
  GetCreateCountFn get_create_count = nullptr;
  base::ScopedTempDir temp_dir;
  base::flat_map<std::string, base::FilePath> packs;
};

}  // namespace

class SpeechRecognitionRecognizerImplTest
    : public testing::Test,
      public media::mojom::SpeechRecognitionRecognizerClient {
 public:
  SpeechRecognitionRecognizerImplTest() = default;
  SpeechRecognitionRecognizerImplTest(
      const SpeechRecognitionRecognizerImplTest&) = delete;
  SpeechRecognitionRecognizerImplTest& operator=(
      const SpeechRecognitionRecognizerImplTest&) = delete;
  ~SpeechRecognitionRecognizerImplTest() override = default;

  // media::mojom::SpeechRecognitionRecognizerClient:
  void OnSpeechRecognitionRecognitionEvent(
      const media::SpeechRecognitionResult& result,
      OnSpeechRecognitionRecognitionEventCallback reply) override {
    last_received_result_ = result;
    ++recognition_event_count_;
    std::move(reply).Run(true);
    if (run_loop_) {
      run_loop_->Quit();
    }
  }
  void OnSpeechRecognitionStopped() override { ++stopped_count_; }
  void OnSpeechRecognitionError() override {}
  void OnLanguageIdentificationEvent(
      media::mojom::LanguageIdentificationEventPtr event) override {
    ++language_identification_event_count_;
  }

  void CreateRecognizer(media::mojom::SpeechRecognitionOptionsPtr options,
                        const std::string& primary_language_name) {
    recognizer_ = std::make_unique<SpeechRecognitionRecognizerImpl>(
        receiver_.BindNewPipeAndPassRemote(), std::move(options),
        base::FilePath(), config_paths_, primary_language_name,
        /*mask_offensive_words=*/true);
    auto soda_client = std::make_unique<NiceMock<::soda::MockSodaClient>>();
    soda_client_ = soda_client.get();
    ON_CALL(*soda_client_, IsInitialized())
        .WillByDefault(testing::Return(true));
    recognizer_->SetSodaClientForTesting(std::move(soda_client));
  }

  void CreateRecognizerWithSodaLibrary(
      media::mojom::SpeechRecognitionOptionsPtr options,
      const base::FilePath& library_path) {
    recognizer_ = std::make_unique<SpeechRecognitionRecognizerImpl>(
        receiver_.BindNewPipeAndPassRemote(), std::move(options),
        base::FilePath(), config_paths_, kPrimaryLanguageName,
        /*mask_offensive_words=*/true);
    recognizer_->CreateSodaClient(library_path);
  }

  media::mojom::SpeechRecognitionOptionsPtr CreateOptions(
      std::optional<media::SpeechRecognitionRecognitionContext>
          recognition_context = std::nullopt) {
    media::mojom::SpeechRecognitionOptionsPtr options =
        media::mojom::SpeechRecognitionOptions::New();
    options->recognition_mode = media::mojom::SpeechRecognitionMode::kCaption;
    options->enable_formatting = false;
    options->recognizer_client_type =
        media::mojom::RecognizerClientType::kLiveCaption;
    options->skip_continuously_empty_audio = false;
    if (recognition_context) {
      options->recognition_context = std::move(*recognition_context);
    }
    return options;
  }

  media::mojom::SpeechRecognitionOptionsPtr CreateOptionsSkippingEmptyAudio() {
    auto options = CreateOptions();
    options->skip_continuously_empty_audio = true;
    return options;
  }

  base::flat_map<std::string, base::FilePath> config_paths() {
    return config_paths_;
  }

 protected:
  static constexpr int kSampleRate = 16000;

  // Sends a TFLITE_DELEGATE_INFO response through the SODA callback, with the
  // XNNPACK delegate feature in the given state.
  void SendTfLiteDelegateInfo(bool delegate_requested,
                              int tflite_session_count,
                              int delegated_session_count) {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitWithFeatureState(media::kSodaXnnpackDelegate,
                                      delegate_requested);
    CreateRecognizer(CreateOptions(), kPrimaryLanguageName);

    SerializedSodaConfig saved_config;
    EXPECT_CALL(*soda_client_, Reset)
        .WillOnce(testing::SaveArg<0>(&saved_config));
    recognizer_->OnLanguagePackInstalled(config_paths());
    ASSERT_EQ(delegate_requested,
              recognizer_->GetExtendedSodaConfigMsgForTesting()
                  ->enable_xnnpack_delegate());

    soda::chrome::SodaResponse response;
    response.set_soda_type(soda::chrome::SodaResponse::TFLITE_DELEGATE_INFO);
    auto* info = response.mutable_tflite_delegate_info();
    info->set_tflite_session_count(tflite_session_count);
    info->set_delegated_session_count(delegated_session_count);
    std::string serialized;
    response.SerializeToString(&serialized);

    saved_config.callback(serialized.c_str(), serialized.size(),
                          saved_config.callback_handle);
  }

  void WaitForRecognitionEvent() {
    run_loop_ = std::make_unique<base::RunLoop>();
    run_loop_->Run();
    run_loop_.reset();
  }

  // Sends a dummy audio buffer to the recognizer to populate the timestamp
  // estimator.
  void SendAudio(SpeechRecognitionRecognizerImpl* recognizer,
                 base::TimeDelta duration,
                 base::TimeDelta media_start_pts,
                 int16_t sample = 0,
                 int sample_rate = kSampleRate) {
    auto audio_buffer = media::mojom::AudioDataS16::New();
    audio_buffer->sample_rate = sample_rate;
    audio_buffer->channel_count = 1;
    audio_buffer->frame_count = duration.InSeconds() * sample_rate;
    audio_buffer->data.resize(audio_buffer->frame_count, sample);
    recognizer->SendAudioToSpeechRecognitionService(std::move(audio_buffer),
                                                    media_start_pts);
  }

  void SendAudioSamples(const std::vector<int16_t>& samples, int sample_rate) {
    auto audio_buffer = media::mojom::AudioDataS16::New();
    audio_buffer->sample_rate = sample_rate;
    audio_buffer->channel_count = 1;
    audio_buffer->frame_count = samples.size();
    audio_buffer->data = samples;
    recognizer_->SendAudioToSpeechRecognitionService(std::move(audio_buffer),
                                                     std::nullopt);
  }

  void SendNonEmptyAudio() {
    SendAudioSamples(std::vector<int16_t>(kSampleRate, 1), kSampleRate);
  }

  void SendEmptyAudio() {
    SendAudioSamples(std::vector<int16_t>(kSampleRate, 0), kSampleRate);
  }

  void SendEmptyAudioPastSilenceThreshold() {
    task_environment_.FastForwardBy(base::Seconds(11));
    SendEmptyAudio();
  }

  // Configures `soda_client_` to emit STOP on `soda_thread_` on Destroy() and
  // MarkDone(), matching the real SODA library.
  void EmulateSodaLibrary() {
    ASSERT_TRUE(soda_thread_.Start());
    ON_CALL(*soda_client_, IsInitialized()).WillByDefault([this]() {
      return soda_initialized_;
    });
    ON_CALL(*soda_client_, Reset(_, _, _))
        .WillByDefault([this](const SerializedSodaConfig config, int, int) {
          StopEmulatedSodaAndWait();
          soda_config_ = config;
          soda_config_.soda_config = nullptr;
          soda_config_.soda_config_size = 0;
          soda_initialized_ = true;
          soda_running_ = true;
        });
    ON_CALL(*soda_client_, Destroy()).WillByDefault([this]() {
      StopEmulatedSodaAndWait();
      soda_initialized_ = false;
    });
    ON_CALL(*soda_client_, MarkDone()).WillByDefault([this]() {
      if (std::exchange(soda_running_, false)) {
        PostSodaResponse(soda_config_, StopResponse());
      }
    });
  }

  void StopEmulatedSodaAndWait() {
    if (std::exchange(soda_running_, false)) {
      PostSodaResponse(soda_config_, StopResponse());
      soda_thread_.FlushForTesting();
    }
  }

  static soda::chrome::SodaResponse StopResponse() {
    soda::chrome::SodaResponse response;
    response.set_soda_type(soda::chrome::SodaResponse::STOP);
    return response;
  }

  static soda::chrome::SodaResponse RecognitionResponse(
      const std::string& transcription) {
    soda::chrome::SodaResponse response;
    response.set_soda_type(soda::chrome::SodaResponse::RECOGNITION);
    auto* result = response.mutable_recognition_result();
    result->set_result_type(soda::chrome::SodaRecognitionResult::FINAL);
    result->add_hypothesis(transcription);
    return response;
  }

  void PostSodaResponse(const SerializedSodaConfig& config,
                        const soda::chrome::SodaResponse& response) {
    soda_thread_.task_runner()->PostTask(
        FROM_HERE,
        base::BindOnce(
            [](SerializedSodaConfig config, const std::string& serialized) {
              config.callback(serialized.c_str(), serialized.size(),
                              config.callback_handle);
            },
            config, response.SerializeAsString()));
  }

  // Flushes `soda_thread_` and waits for queued client events to be delivered.
  void FlushSodaAndClientEvents() {
    if (soda_thread_.IsRunning()) {
      soda_thread_.FlushForTesting();
    }
    const int expected_count = language_identification_event_count_ + 1;
    recognizer_->language_identification_event_callback().Run(
        kPrimaryLanguageName, media::mojom::ConfidenceLevel::kUnknown,
        media::mojom::AsrSwitchResult::kDefaultNoSwitch);
    ASSERT_TRUE(base::test::RunUntil([&]() {
      return language_identification_event_count_ == expected_count;
    }));
  }

  base::test::TaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  base::Thread soda_thread_{"FakeSodaThread"};
  mojo::Receiver<media::mojom::SpeechRecognitionRecognizerClient> receiver_{
      this};
  base::flat_map<std::string, base::FilePath> config_paths_;
  media::SpeechRecognitionResult last_received_result_;
  int recognition_event_count_ = 0;
  int language_identification_event_count_ = 0;
  int stopped_count_ = 0;
  SerializedSodaConfig soda_config_ = {};
  bool soda_initialized_ = false;
  bool soda_running_ = false;
  std::unique_ptr<base::RunLoop> run_loop_;
  std::unique_ptr<SpeechRecognitionRecognizerImpl> recognizer_;
  raw_ptr<NiceMock<::soda::MockSodaClient>> soda_client_ = nullptr;
};

TEST_F(SpeechRecognitionRecognizerImplTest, OnLanguagePackInstalledTest) {
  CreateRecognizer(CreateOptions(), kPrimaryLanguageName);
  EXPECT_CALL(*soda_client_, Reset(_, _, _));
  recognizer_->OnLanguagePackInstalled(config_paths());

  auto* config = recognizer_->GetExtendedSodaConfigMsgForTesting();
  EXPECT_EQ(soda::chrome::ExtendedSodaConfigMsg::CAPTION,
            config->recognition_mode());
  EXPECT_FALSE(config->enable_formatting());
  EXPECT_TRUE(config->mask_offensive_words());
}

TEST_F(SpeechRecognitionRecognizerImplTest, XnnpackDelegateFeatureEnabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(media::kSodaXnnpackDelegate);
  CreateRecognizer(CreateOptions(), kPrimaryLanguageName);
  EXPECT_CALL(*soda_client_, Reset(_, _, _));
  recognizer_->OnLanguagePackInstalled(config_paths());

  EXPECT_TRUE(recognizer_->GetExtendedSodaConfigMsgForTesting()
                  ->enable_xnnpack_delegate());
}

TEST_F(SpeechRecognitionRecognizerImplTest, XnnpackDelegateFeatureDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(media::kSodaXnnpackDelegate);
  CreateRecognizer(CreateOptions(), kPrimaryLanguageName);
  EXPECT_CALL(*soda_client_, Reset(_, _, _));
  recognizer_->OnLanguagePackInstalled(config_paths());

  // The field must stay unset so the serialized config is unchanged.
  EXPECT_FALSE(recognizer_->GetExtendedSodaConfigMsgForTesting()
                   ->has_enable_xnnpack_delegate());
}

TEST_F(SpeechRecognitionRecognizerImplTest,
       OnLanguagePackInstalledTest_MultiLanguageEnabled) {
  base::flat_map<std::string, base::FilePath> multiple_config_paths;
  multiple_config_paths[kPrimaryLanguageName] =
      base::FilePath::FromASCII("/fake/path");
  multiple_config_paths["fr-FR"] = base::FilePath::FromASCII("/fake/path2");

  auto options = CreateOptions();
  options->allow_multi_language = true;
  CreateRecognizer(std::move(options), kPrimaryLanguageName);
  EXPECT_CALL(*soda_client_, Reset(_, _, _));
  recognizer_->OnLanguagePackInstalled(multiple_config_paths);

  auto* config = recognizer_->GetExtendedSodaConfigMsgForTesting();
  EXPECT_EQ(soda::chrome::ExtendedSodaConfigMsg::CAPTION,
            config->recognition_mode());
  EXPECT_TRUE(config->has_multilang_config());
  EXPECT_EQ(
      2u,
      config->multilang_config().multilang_language_pack_directory().size());
  EXPECT_EQ("/fake/path", config->language_pack_directory());
}

TEST_F(SpeechRecognitionRecognizerImplTest,
       OnLanguagePackInstalledTest_MultiLanguageDisabled) {
  base::flat_map<std::string, base::FilePath> multiple_config_paths;
  multiple_config_paths[kPrimaryLanguageName] =
      base::FilePath::FromASCII("/fake/path");
  multiple_config_paths["fr-FR"] = base::FilePath::FromASCII("/fake/path2");

  auto options = CreateOptions();
  options->allow_multi_language = false;
  CreateRecognizer(std::move(options), kPrimaryLanguageName);
  EXPECT_CALL(*soda_client_, Reset(_, _, _));
  recognizer_->OnLanguagePackInstalled(multiple_config_paths);

  auto* config = recognizer_->GetExtendedSodaConfigMsgForTesting();
  EXPECT_EQ(soda::chrome::ExtendedSodaConfigMsg::CAPTION,
            config->recognition_mode());
  EXPECT_FALSE(config->has_multilang_config());
  EXPECT_EQ("/fake/path", config->language_pack_directory());
}

TEST_F(SpeechRecognitionRecognizerImplTest,
       SpeechRecognitionRecognitionContextTest) {
  std::vector<media::SpeechRecognitionPhrase> phrases;
  phrases.emplace_back("test phrase", 2.0);
  CreateRecognizer(
      CreateOptions(media::SpeechRecognitionRecognitionContext(phrases)),
      kPrimaryLanguageName);
  recognizer_->OnLanguagePackInstalled(config_paths());

  auto context =
      recognizer_->GetExtendedSodaConfigMsgForTesting()->recognition_context();
  EXPECT_EQ(1, context.context().size());
  auto context_input = context.context().Get(0);
  EXPECT_EQ("android-speech-api-generic-phrases", context_input.name());
  EXPECT_EQ(1, context_input.phrases().phrase().size());
  auto phrase = context_input.phrases().phrase().Get(0);
  EXPECT_EQ("test phrase", phrase.phrase());
  EXPECT_EQ(2.0, phrase.boost());
}

TEST_F(SpeechRecognitionRecognizerImplTest, UpdateRecognitionContextTest) {
  CreateRecognizer(CreateOptions(), kPrimaryLanguageName);
  media::SpeechRecognitionRecognitionContext context;
  context.phrases.emplace_back("test phrase", 2.0);
  EXPECT_CALL(*soda_client_, UpdateRecognitionContext(_));
  recognizer_->UpdateRecognitionContext(context);
}

TEST_F(SpeechRecognitionRecognizerImplTest,
       PopulatesTimestampsForFinalResults) {
  CreateRecognizer(CreateOptions(), kPrimaryLanguageName);

  // 1. Populate the timestamp estimator.
  // Audio from media time [10s, 12s) corresponds to speech time [0s, 2s).
  SendAudio(recognizer_.get(), base::Seconds(2), base::Seconds(10));

  // 2. Create a final recognition result for speech time [0s, 1.5s).
  media::SpeechRecognitionResult result;
  result.transcription = "hello world";
  result.is_final = true;
  result.timing_information = media::TimingInformation();
  result.timing_information->audio_start_time = base::Seconds(0);
  result.timing_information->audio_end_time = base::Milliseconds(1500);

  // 3. Trigger the event handler to receive the result.
  recognizer_->recognition_event_callback().Run(std::move(result));
  WaitForRecognitionEvent();

  // 4. Verify the timestamps on the received result.
  ASSERT_TRUE(last_received_result_.timing_information.has_value());
  const auto& timestamps =
      last_received_result_.timing_information->originating_media_timestamps;
  ASSERT_TRUE(timestamps.has_value());
  ASSERT_EQ(timestamps->size(), 1u);
  // Should correspond to media time [10s, 11.5s).
  EXPECT_EQ((*timestamps)[0].start, base::Seconds(10));
  EXPECT_EQ((*timestamps)[0].end, base::Seconds(10) + base::Milliseconds(1500));
}

TEST_F(SpeechRecognitionRecognizerImplTest,
       PopulatesTimestampsForNonFinalResults) {
  CreateRecognizer(CreateOptions(), kPrimaryLanguageName);

  // 1. Populate the timestamp estimator.
  // Audio from media time [20s, 25s) corresponds to speech time [0s, 5s).
  SendAudio(recognizer_.get(), base::Seconds(5), base::Seconds(20));

  // 2. Create a non-final recognition result for speech time [1s, 3s).
  media::SpeechRecognitionResult result;
  result.transcription = "testing";
  result.is_final = false;
  result.timing_information = media::TimingInformation();
  result.timing_information->audio_start_time = base::Seconds(1);
  result.timing_information->audio_end_time = base::Seconds(3);

  // 3. Trigger the event handler to receive the result.
  recognizer_->recognition_event_callback().Run(std::move(result));
  WaitForRecognitionEvent();

  // 4. Verify the timestamps on the received result.
  ASSERT_TRUE(last_received_result_.timing_information.has_value());
  const auto& timestamps =
      last_received_result_.timing_information->originating_media_timestamps;
  ASSERT_TRUE(timestamps.has_value());
  ASSERT_EQ(timestamps->size(), 1u);
  // Should correspond to media time [21s, 23s).
  EXPECT_EQ((*timestamps)[0].start, base::Seconds(21));
  EXPECT_EQ((*timestamps)[0].end, base::Seconds(23));

  // 5. Verify the estimator's state was NOT changed.
  // We can do this by sending a final result for the full range [0s, 5s)
  // and checking that it returns the full media range [20s, 25s).
  // If Peek had mutated the state, this would fail.
  media::SpeechRecognitionResult final_result;
  final_result.is_final = true;
  final_result.timing_information = media::TimingInformation();
  final_result.timing_information->audio_start_time = base::Seconds(0);
  final_result.timing_information->audio_end_time = base::Seconds(5);

  recognizer_->recognition_event_callback().Run(std::move(final_result));
  WaitForRecognitionEvent();

  ASSERT_TRUE(last_received_result_.timing_information.has_value());
  const auto& final_timestamps =
      last_received_result_.timing_information->originating_media_timestamps;
  ASSERT_TRUE(final_timestamps.has_value());
  ASSERT_EQ(final_timestamps->size(), 1u);
  EXPECT_EQ((*final_timestamps)[0].start, base::Seconds(20));
  EXPECT_EQ((*final_timestamps)[0].end, base::Seconds(25));
}

TEST_F(SpeechRecognitionRecognizerImplTest,
       HandlesResultsWithInvalidAudioEndTime) {
  CreateRecognizer(CreateOptions(), kPrimaryLanguageName);

  // 1. Populate the timestamp estimator.
  // Audio from media time [10s, 12s) corresponds to speech time [0s, 2s).
  SendAudio(recognizer_.get(), base::Seconds(2), base::Seconds(10));

  // 2. Create a non-final recognition result for speech time [1s, 1s).
  media::SpeechRecognitionResult result;
  result.transcription = "hello world";
  result.is_final = false;
  result.timing_information = media::TimingInformation();
  result.timing_information->audio_start_time = base::Seconds(1);
  result.timing_information->audio_end_time = base::Seconds(1);

  // 3. Trigger the event handler to receive the result.
  recognizer_->recognition_event_callback().Run(std::move(result));
  WaitForRecognitionEvent();

  // 4. Verify the timestamps on the received result.
  ASSERT_TRUE(last_received_result_.timing_information.has_value());
  auto& timestamps =
      last_received_result_.timing_information->originating_media_timestamps;
  ASSERT_FALSE(timestamps.has_value());

  // 5. Create a final recognition result.
  media::SpeechRecognitionResult final_result;
  final_result.is_final = true;
  final_result.timing_information = media::TimingInformation();
  final_result.timing_information->audio_start_time = base::Seconds(2);
  final_result.timing_information->audio_end_time = base::Seconds(2);

  // 6. Trigger the event handler to receive the result.
  recognizer_->recognition_event_callback().Run(std::move(final_result));
  WaitForRecognitionEvent();

  // 7. Verify the timestamps on the received result.
  ASSERT_TRUE(last_received_result_.timing_information.has_value());
  timestamps =
      last_received_result_.timing_information->originating_media_timestamps;
  ASSERT_FALSE(timestamps.has_value());
}

TEST_F(SpeechRecognitionRecognizerImplTest,
       HandlesResultsWithInvertedAndNegativeAudioTimestamps) {
  CreateRecognizer(CreateOptions(), kPrimaryLanguageName);

  // Audio from media time [10s, 12s) corresponds to speech time [0s, 2s).
  SendAudio(recognizer_.get(), base::Seconds(2), base::Seconds(10));

  // 1. Inverted timestamps (`audio_end_time < audio_start_time`).
  // Without clamping, Mojo deserialization fails with
  // VALIDATION_ERROR_DESERIALIZATION_FAILED.
  media::SpeechRecognitionResult inverted_result;
  inverted_result.transcription = "inverted";
  inverted_result.is_final = false;
  inverted_result.timing_information = media::TimingInformation();
  inverted_result.timing_information->audio_start_time = base::Seconds(2);
  inverted_result.timing_information->audio_end_time = base::Seconds(1);

  recognizer_->recognition_event_callback().Run(std::move(inverted_result));
  WaitForRecognitionEvent();

  ASSERT_TRUE(last_received_result_.timing_information.has_value());
  EXPECT_EQ(last_received_result_.timing_information->audio_start_time,
            base::Seconds(2));
  EXPECT_EQ(last_received_result_.timing_information->audio_end_time,
            base::Seconds(2));
  EXPECT_FALSE(last_received_result_.timing_information
                   ->originating_media_timestamps.has_value());

  // 2. Negative start timestamp (`audio_start_time < 0`, `audio_end_time > 0`).
  // Should clamp `audio_start_time` to 0s and compute media timestamps for
  // [0s, 2s) -> [10s, 12s).
  media::SpeechRecognitionResult negative_start_result;
  negative_start_result.transcription = "negative start";
  negative_start_result.is_final = true;
  negative_start_result.timing_information = media::TimingInformation();
  negative_start_result.timing_information->audio_start_time =
      base::Seconds(-1);
  negative_start_result.timing_information->audio_end_time = base::Seconds(2);
  negative_start_result.timing_information->hypothesis_parts =
      std::vector<media::HypothesisParts>{
          media::HypothesisParts({"negative"}, base::Seconds(-1)),
          media::HypothesisParts({"start"}, base::Seconds(5))};

  recognizer_->recognition_event_callback().Run(
      std::move(negative_start_result));
  WaitForRecognitionEvent();

  ASSERT_TRUE(last_received_result_.timing_information.has_value());
  EXPECT_EQ(last_received_result_.timing_information->audio_start_time,
            base::Seconds(0));
  EXPECT_EQ(last_received_result_.timing_information->audio_end_time,
            base::Seconds(2));
  ASSERT_TRUE(last_received_result_.timing_information
                  ->originating_media_timestamps.has_value());
  ASSERT_EQ(last_received_result_.timing_information
                ->originating_media_timestamps->size(),
            1u);
  EXPECT_EQ((*last_received_result_.timing_information
                  ->originating_media_timestamps)[0]
                .start,
            base::Seconds(10));
  EXPECT_EQ((*last_received_result_.timing_information
                  ->originating_media_timestamps)[0]
                .end,
            base::Seconds(12));
  ASSERT_TRUE(
      last_received_result_.timing_information->hypothesis_parts.has_value());
  ASSERT_EQ(last_received_result_.timing_information->hypothesis_parts->size(),
            2u);
  EXPECT_EQ((*last_received_result_.timing_information->hypothesis_parts)[0]
                .hypothesis_part_offset,
            base::Seconds(0));
  EXPECT_EQ((*last_received_result_.timing_information->hypothesis_parts)[1]
                .hypothesis_part_offset,
            base::Seconds(2));
}

TEST_F(SpeechRecognitionRecognizerImplTest, ResetSodaWithDifferentCaseLang) {
  config_paths_[kPrimaryLanguageName] = base::FilePath::FromASCII("/fake/path");
  CreateRecognizer(CreateOptions(), kPrimaryLanguageNameLowerCase);
  EXPECT_CALL(*soda_client_, Reset(_, _, _));
  recognizer_->OnLanguagePackInstalled(config_paths());

  auto* config = recognizer_->GetExtendedSodaConfigMsgForTesting();
  EXPECT_EQ(soda::chrome::ExtendedSodaConfigMsg::CAPTION,
            config->recognition_mode());
  EXPECT_EQ("/fake/path", config->language_pack_directory());
}

TEST_F(SpeechRecognitionRecognizerImplTest, ResetSodaWithGenericLang) {
  config_paths_[kPrimaryLanguageName] = base::FilePath::FromASCII("/fake/path");
  CreateRecognizer(CreateOptions(), kPrimaryLanguageNameGeneric);
  EXPECT_CALL(*soda_client_, Reset(_, _, _));
  recognizer_->OnLanguagePackInstalled(config_paths());

  auto* config = recognizer_->GetExtendedSodaConfigMsgForTesting();
  EXPECT_EQ(soda::chrome::ExtendedSodaConfigMsg::CAPTION,
            config->recognition_mode());
  EXPECT_EQ("/fake/path", config->language_pack_directory());
}

TEST_F(SpeechRecognitionRecognizerImplTest, ResetSodaWithGenericUpperCaseLang) {
  config_paths_[kPrimaryLanguageName] = base::FilePath::FromASCII("/fake/path");
  CreateRecognizer(CreateOptions(), kPrimaryLanguageNameGenericUpperCase);
  EXPECT_CALL(*soda_client_, Reset(_, _, _));
  recognizer_->OnLanguagePackInstalled(config_paths());

  auto* config = recognizer_->GetExtendedSodaConfigMsgForTesting();
  EXPECT_EQ(soda::chrome::ExtendedSodaConfigMsg::CAPTION,
            config->recognition_mode());
  EXPECT_EQ("/fake/path", config->language_pack_directory());
}

TEST_F(SpeechRecognitionRecognizerImplTest, SodaClientRegistryThreadSafety) {
  CreateRecognizer(CreateOptions(), kPrimaryLanguageName);

  SerializedSodaConfig saved_config;
  EXPECT_CALL(*soda_client_, Reset(_, _, _))
      .WillOnce(testing::SaveArg<0>(&saved_config));

  recognizer_->OnLanguagePackInstalled(config_paths());

  // Create a valid dummy response so the callback proceeds to fetching from the
  // registry.
  soda::chrome::SodaResponse response;
  response.set_soda_type(soda::chrome::SodaResponse::RECOGNITION);
  auto* result = response.mutable_recognition_result();
  result->set_result_type(soda::chrome::SodaRecognitionResult::FINAL);
  result->add_hypothesis("UAF test");
  std::string serialized;
  response.SerializeToString(&serialized);

  constexpr int kNumThreads = 20;
  base::WaitableEvent threads_started_event;
  base::RepeatingClosure barrier = base::BarrierClosure(
      kNumThreads, base::BindOnce(&base::WaitableEvent::Signal,
                                  base::Unretained(&threads_started_event)));

  // Launch background tasks to pound the callback.
  for (int i = 0; i < kNumThreads; i++) {
    base::ThreadPool::PostTask(
        FROM_HERE, {base::MayBlock(), base::TaskPriority::BEST_EFFORT},
        base::BindOnce(
            [](SerializedSodaConfig config, std::string serialized,
               base::RepeatingClosure barrier) {
              barrier.Run();
              for (int j = 0; j < 100; j++) {
                config.callback(serialized.c_str(), serialized.size(),
                                config.callback_handle);
              }
            },
            saved_config, serialized, barrier));
  }

  threads_started_event.Wait();

  // Clear the raw_ptr before destroying the recognizer to avoid dangling
  // pointer warnings.
  soda_client_ = nullptr;

  // Concurrently destroy the recognizer.
  recognizer_.reset();

  task_environment_.RunUntilIdle();
}

TEST_F(SpeechRecognitionRecognizerImplTest, EmptyHypothesisDoesNotCrash) {
  CreateRecognizer(CreateOptions(), kPrimaryLanguageName);

  SerializedSodaConfig saved_config;
  EXPECT_CALL(*soda_client_, Reset(_, _, _))
      .WillOnce(testing::SaveArg<0>(&saved_config));

  recognizer_->OnLanguagePackInstalled(config_paths());

  soda::chrome::SodaResponse response;
  response.set_soda_type(soda::chrome::SodaResponse::RECOGNITION);
  auto* result = response.mutable_recognition_result();
  result->set_result_type(soda::chrome::SodaRecognitionResult::FINAL);
  // Do not add any hypothesis to verify bounds check prevents crash.
  std::string serialized;
  response.SerializeToString(&serialized);

  saved_config.callback(serialized.c_str(), serialized.size(),
                        saved_config.callback_handle);

  EXPECT_EQ(0, recognition_event_count_);
  EXPECT_TRUE(last_received_result_.transcription.empty());
}

TEST_F(SpeechRecognitionRecognizerImplTest,
       ForwardsHypothesisPartsFromSodaResponse) {
  CreateRecognizer(CreateOptions(), kPrimaryLanguageName);

  SerializedSodaConfig saved_config;
  EXPECT_CALL(*soda_client_, Reset(_, _, _))
      .WillOnce(testing::SaveArg<0>(&saved_config));
  recognizer_->OnLanguagePackInstalled(config_paths());

  soda::chrome::SodaResponse response;
  response.set_soda_type(soda::chrome::SodaResponse::RECOGNITION);
  auto* result = response.mutable_recognition_result();
  result->set_result_type(soda::chrome::SodaRecognitionResult::FINAL);
  result->add_hypothesis("Click this button");
  auto* timing = result->mutable_timing_metrics();
  timing->set_audio_start_time_usec(base::Seconds(1).InMicroseconds());
  timing->set_event_end_time_usec(base::Milliseconds(2500).InMicroseconds());

  auto* part0 = result->add_hypothesis_part();
  part0->add_text("Click");
  part0->set_alignment_ms(100);
  auto* part1 = result->add_hypothesis_part();
  part1->add_text("this");
  part1->set_alignment_ms(450);
  auto* part2 = result->add_hypothesis_part();
  part2->add_text("button");
  part2->set_alignment_ms(800);

  std::string serialized;
  response.SerializeToString(&serialized);
  saved_config.callback(serialized.c_str(), serialized.size(),
                        saved_config.callback_handle);
  WaitForRecognitionEvent();

  ASSERT_TRUE(last_received_result_.timing_information.has_value());
  EXPECT_EQ(last_received_result_.timing_information->audio_start_time,
            base::Seconds(1));
  EXPECT_EQ(last_received_result_.timing_information->audio_end_time,
            base::Milliseconds(2500));
  ASSERT_TRUE(
      last_received_result_.timing_information->hypothesis_parts.has_value());
  const auto& parts =
      *last_received_result_.timing_information->hypothesis_parts;
  ASSERT_EQ(parts.size(), 3u);
  EXPECT_EQ(parts[0].text, std::vector<std::string>({"Click"}));
  EXPECT_EQ(parts[0].hypothesis_part_offset, base::Milliseconds(100));
  EXPECT_EQ(parts[1].text, std::vector<std::string>({"this"}));
  EXPECT_EQ(parts[1].hypothesis_part_offset, base::Milliseconds(450));
  EXPECT_EQ(parts[2].text, std::vector<std::string>({"button"}));
  EXPECT_EQ(parts[2].hypothesis_part_offset, base::Milliseconds(800));
}

TEST_F(SpeechRecognitionRecognizerImplTest,
       ClampsAndFiltersHypothesisPartsFromSodaResponse) {
  CreateRecognizer(CreateOptions(), kPrimaryLanguageName);

  SerializedSodaConfig saved_config;
  EXPECT_CALL(*soda_client_, Reset(_, _, _))
      .WillOnce(testing::SaveArg<0>(&saved_config));
  recognizer_->OnLanguagePackInstalled(config_paths());

  soda::chrome::SodaResponse response;
  response.set_soda_type(soda::chrome::SodaResponse::RECOGNITION);
  auto* result = response.mutable_recognition_result();
  result->set_result_type(soda::chrome::SodaRecognitionResult::FINAL);
  result->add_hypothesis("a b c");
  auto* timing = result->mutable_timing_metrics();
  timing->set_audio_start_time_usec(base::Seconds(1).InMicroseconds());
  timing->set_event_end_time_usec(base::Milliseconds(2500).InMicroseconds());

  // Empty text part is skipped; negative, backward, and past-end alignments are
  // clamped so Mojo TimingInformation validation succeeds.
  auto* empty_part = result->add_hypothesis_part();
  empty_part->set_alignment_ms(50);

  auto* neg_part = result->add_hypothesis_part();
  neg_part->add_text("a");
  neg_part->set_alignment_ms(-200);

  auto* forward_part = result->add_hypothesis_part();
  forward_part->add_text("b");
  forward_part->set_alignment_ms(900);

  auto* backward_part = result->add_hypothesis_part();
  backward_part->add_text("c");
  backward_part->set_alignment_ms(700);

  auto* late_part = result->add_hypothesis_part();
  late_part->add_text("d");
  late_part->set_alignment_ms(5000);

  std::string serialized;
  response.SerializeToString(&serialized);
  saved_config.callback(serialized.c_str(), serialized.size(),
                        saved_config.callback_handle);
  WaitForRecognitionEvent();

  ASSERT_TRUE(last_received_result_.timing_information.has_value());
  ASSERT_TRUE(
      last_received_result_.timing_information->hypothesis_parts.has_value());
  const auto& parts =
      *last_received_result_.timing_information->hypothesis_parts;
  ASSERT_EQ(parts.size(), 4u);
  EXPECT_EQ(parts[0].text, std::vector<std::string>({"a"}));
  EXPECT_EQ(parts[0].hypothesis_part_offset, base::Milliseconds(0));
  EXPECT_EQ(parts[1].text, std::vector<std::string>({"b"}));
  EXPECT_EQ(parts[1].hypothesis_part_offset, base::Milliseconds(900));
  EXPECT_EQ(parts[2].text, std::vector<std::string>({"c"}));
  EXPECT_EQ(parts[2].hypothesis_part_offset, base::Milliseconds(900));
  EXPECT_EQ(parts[3].text, std::vector<std::string>({"d"}));
  EXPECT_EQ(parts[3].hypothesis_part_offset, base::Milliseconds(1500));
}

TEST_F(SpeechRecognitionRecognizerImplTest,
       RecordsNotDelegatedWhenNotRequested) {
  base::HistogramTester histogram_tester;
  SendTfLiteDelegateInfo(/*delegate_requested=*/false,
                         /*tflite_session_count=*/4,
                         /*delegated_session_count=*/0);
  histogram_tester.ExpectUniqueSample(kSodaTfLiteDelegateStatusHistogram,
                                      /*kNotDelegated*/ 0, 1);
}

TEST_F(SpeechRecognitionRecognizerImplTest,
       RecordsSuccessWhenAllSessionsDelegated) {
  base::HistogramTester histogram_tester;
  SendTfLiteDelegateInfo(/*delegate_requested=*/true,
                         /*tflite_session_count=*/4,
                         /*delegated_session_count=*/4);
  histogram_tester.ExpectUniqueSample(kSodaTfLiteDelegateStatusHistogram,
                                      /*kDelegateSuccess*/ 1, 1);
}

TEST_F(SpeechRecognitionRecognizerImplTest,
       RecordsFallbackWhenSomeSessionsNotDelegated) {
  base::HistogramTester histogram_tester;
  SendTfLiteDelegateInfo(/*delegate_requested=*/true,
                         /*tflite_session_count=*/4,
                         /*delegated_session_count=*/3);
  histogram_tester.ExpectUniqueSample(kSodaTfLiteDelegateStatusHistogram,
                                      /*kDelegateFallback*/ 2, 1);
}

TEST_F(SpeechRecognitionRecognizerImplTest, SkipsRecordingWithoutSessions) {
  base::HistogramTester histogram_tester;
  SendTfLiteDelegateInfo(/*delegate_requested=*/true,
                         /*tflite_session_count=*/0,
                         /*delegated_session_count=*/0);
  histogram_tester.ExpectTotalCount(kSodaTfLiteDelegateStatusHistogram, 0);
}

TEST_F(SpeechRecognitionRecognizerImplTest, DestroySodaWhenClientDisconnects) {
  CreateRecognizer(CreateOptions(), kPrimaryLanguageName);

  // Disconnecting the client remote should release the SODA instance and
  // prevent subsequent ResetSoda() calls from re-initializing it.
  base::RunLoop run_loop;
  EXPECT_CALL(*soda_client_, Destroy()).WillOnce([&]() { run_loop.Quit(); });
  receiver_.reset();
  run_loop.Run();

  EXPECT_CALL(*soda_client_, Reset(_, _, _)).Times(0);
  recognizer_->OnLanguagePackInstalled(config_paths());
}

TEST_F(SpeechRecognitionRecognizerImplTest,
       DoNotResetUninitializedSodaOnLanguagePackInstalled) {
  CreateRecognizer(CreateOptions(), kPrimaryLanguageName);
  ON_CALL(*soda_client_, IsInitialized()).WillByDefault(testing::Return(false));

  base::flat_map<std::string, base::FilePath> updated_paths;
  updated_paths[kPrimaryLanguageName] = base::FilePath::FromASCII("/new/path");

  // Updating language pack paths while SODA is uninitialized should not
  // eagerly initialize SODA.
  EXPECT_CALL(*soda_client_, Reset(_, _, _)).Times(0);
  recognizer_->OnLanguagePackInstalled(updated_paths);

  // When audio finally arrives, SODA should be initialized with the updated
  // config paths.
  EXPECT_CALL(*soda_client_, Reset(_, _, _)).Times(1);
  SendAudio(recognizer_.get(), base::Seconds(1), base::Seconds(0));
  EXPECT_EQ("/new/path", recognizer_->GetExtendedSodaConfigMsgForTesting()
                             ->language_pack_directory());
}

TEST_F(SpeechRecognitionRecognizerImplTest, DestroySodaOnContinuousSilence) {
  auto options = CreateOptions();
  options->skip_continuously_empty_audio = true;
  CreateRecognizer(std::move(options), kPrimaryLanguageName);

  // Send silent audio within the 10-second threshold; SODA should not be
  // destroyed yet.
  EXPECT_CALL(*soda_client_, Destroy()).Times(0);
  SendAudio(recognizer_.get(), base::Seconds(1), base::Seconds(0));

  // Advance past the 10-second silence threshold and send another silent
  // buffer; SODA should be destroyed and no audio forwarded to SODA.
  task_environment_.FastForwardBy(base::Seconds(11));
  EXPECT_CALL(*soda_client_, Destroy()).Times(1);
  EXPECT_CALL(*soda_client_, AddAudio(_, _)).Times(0);
  SendAudio(recognizer_.get(), base::Seconds(1), base::Seconds(11));
}

TEST_F(SpeechRecognitionRecognizerImplTest,
       OnLanguageChangedToInstalledLanguage) {
  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());
  config_paths_[kPrimaryLanguageName] = base::FilePath::FromASCII("/fake/en");
  config_paths_["fr-FR"] = temp_dir.GetPath();
  CreateRecognizer(CreateOptions(), kPrimaryLanguageName);

  base::RunLoop run_loop;
  EXPECT_CALL(*soda_client_, Reset(_, _, _)).WillOnce([&]() {
    run_loop.Quit();
  });
  recognizer_->OnLanguageChanged("fr-FR");
  run_loop.Run();

  EXPECT_EQ(temp_dir.GetPath().AsUTF8Unsafe(),
            recognizer_->GetExtendedSodaConfigMsgForTesting()
                ->language_pack_directory());
}

TEST_F(SpeechRecognitionRecognizerImplTest,
       OnLanguageChangedToUninstalledLanguage) {
  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());
  config_paths_[kPrimaryLanguageName] = base::FilePath::FromASCII("/fake/en");
  config_paths_["fr-FR"] = temp_dir.GetPath().AppendASCII("nonexistent");
  config_paths_["de-DE"] = temp_dir.GetPath();
  CreateRecognizer(CreateOptions(), kPrimaryLanguageName);

  // Switching to a language whose pack is not in `config_paths_` ("es-ES") or
  // whose directory does not exist on disk ("fr-FR") should not reset SODA or
  // change the active language. Follow with a valid switch ("de-DE") on the
  // same sequenced `task_runner_` to flush the "fr-FR" check deterministically.
  base::RunLoop run_loop;
  EXPECT_CALL(*soda_client_, Reset(_, _, _)).WillOnce([&]() {
    run_loop.Quit();
  });
  recognizer_->OnLanguageChanged("es-ES");
  recognizer_->OnLanguageChanged("fr-FR");
  recognizer_->OnLanguageChanged("de-DE");
  run_loop.Run();

  EXPECT_EQ("de-DE", recognizer_->primary_language_name());
  EXPECT_EQ(temp_dir.GetPath().AsUTF8Unsafe(),
            recognizer_->GetExtendedSodaConfigMsgForTesting()
                ->language_pack_directory());
}

TEST_F(SpeechRecognitionRecognizerImplTest,
       OnLanguageChangedToSameOrInvalidLanguage) {
  config_paths_[kPrimaryLanguageName] = base::FilePath::FromASCII("/fake/en");
  CreateRecognizer(CreateOptions(), kPrimaryLanguageName);

  EXPECT_CALL(*soda_client_, Reset(_, _, _)).Times(0);
  recognizer_->OnLanguageChanged(kPrimaryLanguageName);
  recognizer_->OnLanguageChanged("invalid-language");
}

TEST_F(SpeechRecognitionRecognizerImplTest,
       DoNotResetUninitializedSodaOnLanguageChanged) {
  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());
  config_paths_[kPrimaryLanguageName] = base::FilePath::FromASCII("/fake/en");
  config_paths_["fr-FR"] = temp_dir.GetPath();
  CreateRecognizer(CreateOptions(), kPrimaryLanguageName);
  ON_CALL(*soda_client_, IsInitialized()).WillByDefault(testing::Return(false));

  // Changing language while SODA is uninitialized should update the primary
  // language without eagerly initializing SODA.
  EXPECT_CALL(*soda_client_, Reset(_, _, _)).Times(0);
  recognizer_->OnLanguageChanged("fr-FR");
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return recognizer_->primary_language_name() == "fr-FR"; }));

  // When audio arrives, SODA should be initialized with the new language.
  EXPECT_CALL(*soda_client_, Reset(_, _, _)).Times(1);
  SendAudio(recognizer_.get(), base::Seconds(1), base::Seconds(0));
  EXPECT_EQ(temp_dir.GetPath().AsUTF8Unsafe(),
            recognizer_->GetExtendedSodaConfigMsgForTesting()
                ->language_pack_directory());
}

TEST_F(SpeechRecognitionRecognizerImplTest,
       SilenceReleaseDoesNotNotifyClientOfStop) {
  CreateRecognizer(CreateOptionsSkippingEmptyAudio(), kPrimaryLanguageName);
  EmulateSodaLibrary();

  SendNonEmptyAudio();
  ASSERT_TRUE(soda_initialized_);

  EXPECT_CALL(*soda_client_, Destroy()).Times(1);
  EXPECT_CALL(*soda_client_, AddAudio(_, _)).Times(0);
  SendEmptyAudioPastSilenceThreshold();
  FlushSodaAndClientEvents();
  EXPECT_FALSE(soda_initialized_);
  EXPECT_EQ(0, stopped_count_);
}

TEST_F(SpeechRecognitionRecognizerImplTest,
       ResultsQueuedBeforeReleaseAreStillDelivered) {
  CreateRecognizer(CreateOptionsSkippingEmptyAudio(), kPrimaryLanguageName);
  EmulateSodaLibrary();

  SendNonEmptyAudio();
  task_environment_.FastForwardBy(base::Seconds(11));

  // Queue a result before SODA is released for silence.
  PostSodaResponse(soda_config_, RecognitionResponse("queued"));
  soda_thread_.FlushForTesting();
  ASSERT_EQ(0, recognition_event_count_);

  SendEmptyAudio();
  EXPECT_FALSE(soda_initialized_);

  FlushSodaAndClientEvents();
  EXPECT_EQ(1, recognition_event_count_);
  EXPECT_EQ("queued", last_received_result_.transcription);
  EXPECT_EQ(0, stopped_count_);
}

TEST_F(SpeechRecognitionRecognizerImplTest,
       ResumesRecognitionAcrossSilenceCycles) {
  CreateRecognizer(CreateOptionsSkippingEmptyAudio(), kPrimaryLanguageName);
  EmulateSodaLibrary();

  EXPECT_CALL(*soda_client_, Reset(_, _, _)).Times(3);
  EXPECT_CALL(*soda_client_, Destroy()).Times(2);

  SendNonEmptyAudio();
  for (int cycle = 1; cycle <= 2; ++cycle) {
    SCOPED_TRACE(cycle);
    const SerializedSodaConfig released_soda_config = soda_config_;
    SendEmptyAudioPastSilenceThreshold();
    EXPECT_FALSE(soda_initialized_);

    SendNonEmptyAudio();
    EXPECT_TRUE(soda_initialized_);
    EXPECT_NE(released_soda_config.callback_handle,
              soda_config_.callback_handle);

    // Stale responses from the released instance are dropped.
    PostSodaResponse(released_soda_config, RecognitionResponse("stale"));
    PostSodaResponse(released_soda_config, StopResponse());
    FlushSodaAndClientEvents();
    EXPECT_EQ(cycle - 1, recognition_event_count_);

    PostSodaResponse(soda_config_, RecognitionResponse("fresh"));
    FlushSodaAndClientEvents();
    EXPECT_EQ(cycle, recognition_event_count_);
    EXPECT_EQ("fresh", last_received_result_.transcription);
  }
  EXPECT_EQ(0, stopped_count_);
}

TEST_F(SpeechRecognitionRecognizerImplTest,
       MarkDoneWhileReleasedNotifiesClientOnce) {
  CreateRecognizer(CreateOptionsSkippingEmptyAudio(), kPrimaryLanguageName);
  EmulateSodaLibrary();

  SendNonEmptyAudio();
  SendEmptyAudioPastSilenceThreshold();
  FlushSodaAndClientEvents();
  ASSERT_FALSE(soda_initialized_);
  ASSERT_EQ(0, stopped_count_);

  EXPECT_CALL(*soda_client_, MarkDone()).Times(0);
  recognizer_->MarkDone();
  recognizer_->MarkDone();
  FlushSodaAndClientEvents();
  EXPECT_EQ(1, stopped_count_);

  // Audio arriving after MarkDone() is ignored.
  EXPECT_CALL(*soda_client_, Reset(_, _, _)).Times(0);
  EXPECT_CALL(*soda_client_, AddAudio(_, _)).Times(0);
  SendNonEmptyAudio();
  FlushSodaAndClientEvents();
  EXPECT_EQ(1, stopped_count_);
}

TEST_F(SpeechRecognitionRecognizerImplTest,
       DropsAudioAfterClientDisconnectForTtcClient) {
  media::mojom::SpeechRecognitionOptionsPtr options = CreateOptions();
  options->recognizer_client_type = media::mojom::RecognizerClientType::kTtc;
  CreateRecognizer(std::move(options), kPrimaryLanguageName);

  // Client disconnect can arrive before queued audio on the unassociated pipe.
  ON_CALL(*soda_client_, IsInitialized()).WillByDefault(testing::Return(false));
  base::RunLoop disconnect_loop;
  EXPECT_CALL(*soda_client_, Destroy()).WillOnce([&]() {
    disconnect_loop.Quit();
  });
  receiver_.reset();
  disconnect_loop.Run();

  EXPECT_CALL(*soda_client_, Destroy()).Times(0);
  EXPECT_CALL(*soda_client_, Reset(_, _, _)).Times(0);
  EXPECT_CALL(*soda_client_, AddAudio(_, _)).Times(0);
  SendNonEmptyAudio();

  // Clear `soda_client_` (`raw_ptr`) before destroying `recognizer_`.
  soda_client_ = nullptr;
  recognizer_.reset();
}

TEST_F(SpeechRecognitionRecognizerImplTest,
       GatesLiveCaptionSessionHistogramOnLiveCaptionClient) {
  {
    base::HistogramTester histogram_tester;
    media::mojom::SpeechRecognitionOptionsPtr ttc_options = CreateOptions();
    ttc_options->recognizer_client_type =
        media::mojom::RecognizerClientType::kTtc;
    CreateRecognizer(std::move(ttc_options), kPrimaryLanguageName);
    soda_client_ = nullptr;
    recognizer_.reset();
    receiver_.reset();
    histogram_tester.ExpectTotalCount(
        "Accessibility.LiveCaption.en-US.SessionContainsRecognizedSpeech", 0);
  }

  {
    base::HistogramTester histogram_tester;
    CreateRecognizer(CreateOptions(), kPrimaryLanguageName);
    soda_client_ = nullptr;
    recognizer_.reset();
    receiver_.reset();
    histogram_tester.ExpectUniqueSample(
        "Accessibility.LiveCaption.en-US.SessionContainsRecognizedSpeech",
        false, 1);
  }
}

#if !BUILDFLAG(IS_CHROMEOS)
namespace {

media::mojom::AudioDataS16Ptr CreateNonEmptyAudioBuffer(int sample_rate) {
  auto buffer = media::mojom::AudioDataS16::New();
  buffer->sample_rate = sample_rate;
  buffer->channel_count = 1;
  buffer->frame_count = sample_rate;
  buffer->data.assign(sample_rate, 1);
  return buffer;
}

struct DummyRecognizerClient {
  DummyRecognizerClient() : receiver(remote.InitWithNewPipeAndPassReceiver()) {}

  mojo::PendingRemote<media::mojom::SpeechRecognitionRecognizerClient> remote;
  mojo::PendingReceiver<media::mojom::SpeechRecognitionRecognizerClient>
      receiver;
};

void FlushCurrentSequence() {
  base::RunLoop run_loop;
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, run_loop.QuitClosure());
  run_loop.Run();
}

struct TestServiceHarness {
  TestServiceHarness(const base::FilePath& binary_path,
                     const base::flat_map<std::string, base::FilePath>& packs,
                     const std::string& default_language = kPrimaryLanguageName)
      : service(std::make_unique<SpeechRecognitionServiceImpl>(
            service_remote.BindNewPipeAndPassReceiver())) {
    service_remote->SetSodaPaths(binary_path, packs, default_language);
  }

  ~TestServiceHarness() {
    context.reset();
    audio_context.reset();
    service.reset();
    base::ThreadPoolInstance::Get()->FlushForTesting();
    FlushCurrentSequence();
  }

  void BindContext() {
    service_remote->BindSpeechRecognitionContext(
        context.BindNewPipeAndPassReceiver());
  }

  void BindAudioContext() {
    service_remote->BindAudioSourceSpeechRecognitionContext(
        audio_context.BindNewPipeAndPassReceiver());
  }

  const base::SequenceBound<SpeechRecognitionServiceImpl>& worker() const {
    return service->off_main_thread_service_for_testing();
  }

  mojo::Remote<media::mojom::SpeechRecognitionService> service_remote;
  std::unique_ptr<SpeechRecognitionServiceImpl> service;
  mojo::Remote<media::mojom::SpeechRecognitionContext> context;
  mojo::Remote<media::mojom::AudioSourceSpeechRecognitionContext> audio_context;
};

// Blocks `service`'s background sequence until destroyed.
class ScopedSequenceBlocker {
 public:
  explicit ScopedSequenceBlocker(
      const base::SequenceBound<SpeechRecognitionServiceImpl>& service) {
    service.PostTaskWithThisObject(base::BindOnce(
        [](scoped_refptr<State> state, SpeechRecognitionServiceImpl*) {
          base::ScopedAllowBaseSyncPrimitivesForTesting allow;
          state->entered.Signal();
          state->release.Wait();
        },
        state_));
    state_->entered.Wait();
  }

  ~ScopedSequenceBlocker() { state_->release.Signal(); }

 private:
  struct State : base::RefCountedThreadSafe<State> {
    base::WaitableEvent entered;
    base::WaitableEvent release;

   private:
    friend class base::RefCountedThreadSafe<State>;
    ~State() = default;
  };

  scoped_refptr<State> state_ = base::MakeRefCounted<State>();
};

}  // namespace

TEST_F(SpeechRecognitionRecognizerImplTest,
       ServiceImplRequiresInstalledLanguagePackAndValidClientType) {
  FakeSodaEnv env;
  base::flat_map<std::string, base::FilePath> installed_packs;
  installed_packs["fr-FR"] = env.AddPack("fr-FR");

  TestServiceHarness harness(env.binary_path, installed_packs, "fr-FR");
  harness.BindContext();

  auto try_bind = [&](media::mojom::RecognizerClientType client_type,
                      const std::string& language) {
    mojo::Remote<media::mojom::SpeechRecognitionRecognizer> recognizer;
    DummyRecognizerClient client;
    auto options = CreateOptions();
    options->language = language;
    options->recognizer_client_type = client_type;

    base::test::TestFuture<bool> future;
    harness.context->BindRecognizer(recognizer.BindNewPipeAndPassReceiver(),
                                    std::move(client.remote),
                                    std::move(options), future.GetCallback());
    EXPECT_FALSE(future.Get());
    recognizer.FlushForTesting();
    return recognizer.is_connected();
  };

  // Missing `en-US` pack drops the receiver cleanly instead of hanging.
  EXPECT_FALSE(try_bind(media::mojom::RecognizerClientType::kTtc, "en-US"));

  // Once `en-US` is registered, both exact (`en-US`) and subtag (`en-GB`) bind.
  installed_packs[kPrimaryLanguageName] = env.packs[kPrimaryLanguageName];
  harness.service_remote->SetSodaConfigPaths(installed_packs);
  EXPECT_TRUE(try_bind(media::mojom::RecognizerClientType::kTtc, "en-US"));
  EXPECT_TRUE(try_bind(media::mojom::RecognizerClientType::kTtc, "en-GB"));

  // Disallowed client types report a bad Mojo message.
  base::test::TestFuture<std::string> bad_message;
  mojo::ScopedDefaultProcessErrorHandlerForTesting error_handler(
      bad_message.GetSequenceBoundRepeatingCallback<const std::string&>());
  mojo::Remote<media::mojom::SpeechRecognitionRecognizer> bad_recognizer;
  DummyRecognizerClient bad_client;
  auto bad_options = CreateOptions();
  bad_options->language = "en-US";
  bad_options->recognizer_client_type =
      media::mojom::RecognizerClientType::kDictation;
  base::test::TestFuture<bool> ignored_future;
  harness.context->BindRecognizer(
      bad_recognizer.BindNewPipeAndPassReceiver(), std::move(bad_client.remote),
      std::move(bad_options), ignored_future.GetCallback());
  EXPECT_EQ("Invalid SpeechRecognitionOptions provided", bad_message.Get());
  base::ThreadPoolInstance::Get()->FlushForTesting();
}

TEST_F(SpeechRecognitionRecognizerImplTest,
       OffMainThreadRunsRecognizerAndConfigUpdatesOffMainSequence) {
  base::test::ScopedFeatureList feature_list(media::kSodaOffMainThread);
  FakeSodaEnv env;
  const int initial_create_count = env.GetCreateCount();

  TestServiceHarness harness(env.binary_path, env.packs);
  ASSERT_TRUE(harness.worker());

  // Confirm the worker runs on a different sequence than the test main thread.
  const auto main_runner = base::SequencedTaskRunner::GetCurrentDefault();
  base::test::TestFuture<bool> runs_on_main;
  harness.worker().PostTaskWithThisObject(base::BindOnce(
      [](scoped_refptr<base::SequencedTaskRunner> main_runner,
         base::OnceCallback<void(bool)> reply, SpeechRecognitionServiceImpl*) {
        std::move(reply).Run(main_runner->RunsTasksInCurrentSequence());
      },
      main_runner, runs_on_main.GetSequenceBoundCallback()));
  EXPECT_FALSE(runs_on_main.Get());

  harness.BindContext();
  mojo::Remote<media::mojom::SpeechRecognitionRecognizer> recognizer;
  base::test::TestFuture<bool> bind_future;
  harness.context->BindRecognizer(recognizer.BindNewPipeAndPassReceiver(),
                                  receiver_.BindNewPipeAndPassRemote(),
                                  CreateOptions(), bind_future.GetCallback());
  EXPECT_FALSE(bind_future.Get());

  // Blocking the background sequence must not block the service main sequence.
  {
    ScopedSequenceBlocker blocker(harness.worker());
    harness.service_remote->SetSodaParams(/*mask_offensive_words=*/false);
    harness.service_remote.FlushForTesting();
  }

  // Sending audio initializes SODA on the background sequence; updating config
  // paths notifies the recognizer and resets SODA.
  recognizer->SendAudioToSpeechRecognitionService(
      CreateNonEmptyAudioBuffer(kSampleRate), std::nullopt);
  recognizer.FlushForTesting();
  EXPECT_EQ(initial_create_count + 1, env.GetCreateCount());

  env.packs["fr-FR"] = env.AddPack("fr-FR");
  harness.service_remote->SetSodaConfigPaths(env.packs);
  harness.service_remote.FlushForTesting();
  harness.worker().FlushPostedTasksForTesting();
  EXPECT_EQ(initial_create_count + 2, env.GetCreateCount());

  // `ResetSoda()` emits a STOP from tearing down the previous fake SODA
  // instance, and `MarkDone()` emits a second STOP from the new instance.
  recognizer->MarkDone();
  ASSERT_TRUE(base::test::RunUntil([&]() { return stopped_count_ == 2; }));
}

TEST_F(SpeechRecognitionRecognizerImplTest,
       OffMainThreadSerializesConfigUpdateBeforeBindRecognizer) {
  base::test::ScopedFeatureList feature_list(media::kSodaOffMainThread);
  FakeSodaEnv env;
  base::flat_map<std::string, base::FilePath> installed_packs;
  installed_packs["fr-FR"] = env.AddPack("fr-FR");

  TestServiceHarness harness(env.binary_path, installed_packs, "fr-FR");
  harness.BindContext();

  // `en-US` is not registered yet, so binding on the open context pipe fails.
  {
    mojo::Remote<media::mojom::SpeechRecognitionRecognizer> recognizer;
    DummyRecognizerClient client;
    auto options = CreateOptions();
    options->language = kPrimaryLanguageName;
    base::test::TestFuture<bool> bind_future;
    harness.context->BindRecognizer(
        recognizer.BindNewPipeAndPassReceiver(), std::move(client.remote),
        std::move(options), bind_future.GetCallback());
    EXPECT_FALSE(bind_future.Get());
    recognizer.FlushForTesting();
    EXPECT_FALSE(recognizer.is_connected());
  }

  // Queue a config update on the service pipe followed immediately by a bind on
  // the already-open context pipe while the worker is blocked. Both must
  // dispatch through the main sequence in order so the bind sees the updated
  // config paths.
  installed_packs[kPrimaryLanguageName] = env.packs[kPrimaryLanguageName];
  mojo::Remote<media::mojom::SpeechRecognitionRecognizer> recognizer;
  DummyRecognizerClient client;
  base::test::TestFuture<bool> bind_future;
  {
    ScopedSequenceBlocker blocker(harness.worker());
    harness.service_remote->SetSodaConfigPaths(installed_packs);
    auto options = CreateOptions();
    options->language = kPrimaryLanguageName;
    harness.context->BindRecognizer(
        recognizer.BindNewPipeAndPassReceiver(), std::move(client.remote),
        std::move(options), bind_future.GetCallback());
    FlushCurrentSequence();
  }
  EXPECT_FALSE(bind_future.Get());
  recognizer.FlushForTesting();
  EXPECT_TRUE(recognizer.is_connected());
}

TEST_F(SpeechRecognitionRecognizerImplTest,
       OffMainThreadDisabledRunsOnMainSequence) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(media::kSodaOffMainThread);
  FakeSodaEnv env;

  TestServiceHarness harness(env.binary_path, env.packs);
  EXPECT_FALSE(harness.worker());
  harness.BindContext();

  mojo::Remote<media::mojom::SpeechRecognitionRecognizer> recognizer;
  base::test::TestFuture<bool> bind_future;
  harness.context->BindRecognizer(recognizer.BindNewPipeAndPassReceiver(),
                                  receiver_.BindNewPipeAndPassRemote(),
                                  CreateOptions(), bind_future.GetCallback());
  EXPECT_FALSE(bind_future.Get());

  recognizer->SendAudioToSpeechRecognitionService(
      CreateNonEmptyAudioBuffer(kSampleRate), std::nullopt);
  recognizer->MarkDone();
  ASSERT_TRUE(base::test::RunUntil([&]() { return stopped_count_ == 1; }));
}

TEST_F(SpeechRecognitionRecognizerImplTest,
       OffMainThreadMissingPathsResetsService) {
  base::test::ScopedFeatureList feature_list(media::kSodaOffMainThread);
  FakeSodaEnv env;
  const base::FilePath missing_binary =
      env.temp_dir.GetPath().AppendASCII("nonexistent_soda_binary");

  // BindRecognizer with missing paths disconnects both context receiver sets,
  // the recognizer, and the service.
  {
    TestServiceHarness harness(missing_binary, env.packs);
    harness.BindContext();
    harness.BindAudioContext();

    mojo::Remote<media::mojom::SpeechRecognitionRecognizer> recognizer;
    DummyRecognizerClient client;
    harness.context->BindRecognizer(recognizer.BindNewPipeAndPassReceiver(),
                                    std::move(client.remote), CreateOptions(),
                                    base::DoNothing());
    ASSERT_TRUE(base::test::RunUntil([&]() {
      return !harness.service_remote.is_connected() &&
             !harness.context.is_connected() &&
             !harness.audio_context.is_connected() &&
             !recognizer.is_connected();
    }));

    // Late context binds arriving after missing-files teardown are dropped.
    mojo::Remote<media::mojom::SpeechRecognitionContext> late_context;
    harness.service->BindSpeechRecognitionContext(
        late_context.BindNewPipeAndPassReceiver());
    ASSERT_TRUE(
        base::test::RunUntil([&]() { return !late_context.is_connected(); }));
  }

  // Queued BindAudioSourceFetcher calls with missing paths disconnect both
  // context receiver sets and the service without dropping callbacks on an open
  // receiver.
  {
    TestServiceHarness harness(missing_binary, env.packs);
    harness.BindContext();
    harness.BindAudioContext();

    mojo::Remote<media::mojom::AudioSourceFetcher> first_fetcher;
    mojo::Remote<media::mojom::AudioSourceFetcher> second_fetcher;
    DummyRecognizerClient first_client;
    DummyRecognizerClient second_client;
    {
      ScopedSequenceBlocker blocker(harness.worker());
      harness.audio_context->BindAudioSourceFetcher(
          first_fetcher.BindNewPipeAndPassReceiver(),
          std::move(first_client.remote), CreateOptions(), base::DoNothing());
      harness.audio_context->BindAudioSourceFetcher(
          second_fetcher.BindNewPipeAndPassReceiver(),
          std::move(second_client.remote), CreateOptions(), base::DoNothing());
      FlushCurrentSequence();
    }
    ASSERT_TRUE(base::test::RunUntil([&]() {
      return !harness.service_remote.is_connected() &&
             !harness.context.is_connected() &&
             !harness.audio_context.is_connected() &&
             !first_fetcher.is_connected() && !second_fetcher.is_connected();
    }));
  }

  // Destroying the main-thread service while `ResetReceivers()` is queued on
  // the main sequence safely cancels the callback via WeakPtr.
  {
    TestServiceHarness harness(missing_binary, env.packs);
    harness.BindContext();

    mojo::Remote<media::mojom::SpeechRecognitionRecognizer> recognizer;
    DummyRecognizerClient client;
    harness.context->BindRecognizer(recognizer.BindNewPipeAndPassReceiver(),
                                    std::move(client.remote), CreateOptions(),
                                    base::DoNothing());
    FlushCurrentSequence();
    base::ThreadPoolInstance::Get()->FlushForTesting();
    harness.service.reset();
    // Drain the queued main-sequence `ResetReceivers()` task after destruction.
    FlushCurrentSequence();
    ASSERT_TRUE(base::test::RunUntil([&]() {
      return !harness.service_remote.is_connected() &&
             !harness.context.is_connected() && !recognizer.is_connected();
    }));
  }
}

TEST_F(SpeechRecognitionRecognizerImplTest,
       OffMainThreadServiceDestroyedWhileRecognizerActiveAndInFlight) {
  base::test::ScopedFeatureList feature_list(media::kSodaOffMainThread);
  FakeSodaEnv env;

  TestServiceHarness harness(env.binary_path, env.packs);
  harness.BindContext();

  mojo::Remote<media::mojom::SpeechRecognitionRecognizer> first_recognizer;
  base::test::TestFuture<bool> first_future;
  harness.context->BindRecognizer(first_recognizer.BindNewPipeAndPassReceiver(),
                                  receiver_.BindNewPipeAndPassRemote(),
                                  CreateOptions(), first_future.GetCallback());
  EXPECT_FALSE(first_future.Get());

  // Queue a config update and a second bind while the worker is blocked, then
  // destroy the service before they execute.
  mojo::Remote<media::mojom::SpeechRecognitionRecognizer> second_recognizer;
  DummyRecognizerClient second_client;
  {
    ScopedSequenceBlocker blocker(harness.worker());
    harness.service->SetSodaConfigPaths(env.packs);
    harness.context->BindRecognizer(
        second_recognizer.BindNewPipeAndPassReceiver(),
        std::move(second_client.remote), CreateOptions(), base::DoNothing());
    FlushCurrentSequence();
    harness.service.reset();
  }
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return !harness.context.is_connected(); }));

  // The already-created recognizer remains functional after service teardown.
  first_recognizer->SendAudioToSpeechRecognitionService(
      CreateNonEmptyAudioBuffer(kSampleRate), std::nullopt);
  first_recognizer->MarkDone();
  ASSERT_TRUE(base::test::RunUntil([&]() { return stopped_count_ == 1; }));
}

TEST_F(SpeechRecognitionRecognizerImplTest,
       OffMainThreadWebSpeechAndAudioSourceFetcherWork) {
  base::test::ScopedFeatureList feature_list(media::kSodaOffMainThread);
  FakeSodaEnv env;
  const int initial_create_count = env.GetCreateCount();

  TestServiceHarness harness(env.binary_path, env.packs);

  // Web Speech session and recognizer both run on the background sequence.
  harness.BindContext();
  mojo::Remote<media::mojom::SpeechRecognitionSession> session;
  mojo::PendingRemote<media::mojom::SpeechRecognitionSessionClient>
      session_client;
  auto session_client_receiver =
      session_client.InitWithNewPipeAndPassReceiver();
  mojo::Remote<media::mojom::SpeechRecognitionAudioForwarder> audio_forwarder;
  harness.context->BindWebSpeechRecognizer(
      session.BindNewPipeAndPassReceiver(), std::move(session_client),
      audio_forwarder.BindNewPipeAndPassReceiver(), /*channel_count=*/1,
      kSampleRate, CreateOptions(), /*continuous=*/true);
  session.FlushForTesting();
  EXPECT_TRUE(session.is_connected());

  audio_forwarder->AddAudioFromRenderer(CreateNonEmptyAudioBuffer(kSampleRate));
  audio_forwarder.FlushForTesting();
  base::ThreadPoolInstance::Get()->FlushForTesting();
  EXPECT_EQ(initial_create_count + 1, env.GetCreateCount());

  session->Abort();
  session.FlushForTesting();
  session.reset();
  audio_forwarder.reset();

  // AudioSourceFetcher also binds on the background sequence.
  harness.BindAudioContext();
  mojo::Remote<media::mojom::AudioSourceFetcher> fetcher;
  base::test::TestFuture<bool> bind_future;
  harness.audio_context->BindAudioSourceFetcher(
      fetcher.BindNewPipeAndPassReceiver(),
      receiver_.BindNewPipeAndPassRemote(), CreateOptions(),
      bind_future.GetCallback());
  EXPECT_FALSE(bind_future.Get());
  fetcher.FlushForTesting();
  EXPECT_TRUE(fetcher.is_connected());
}
#endif  // !BUILDFLAG(IS_CHROMEOS)

TEST_F(SpeechRecognitionRecognizerImplTest,
       PreservesAudioTimestampsAcrossSilenceRelease) {
  CreateRecognizer(CreateOptionsSkippingEmptyAudio(), kPrimaryLanguageName);
  EmulateSodaLibrary();

  auto response_with_timing = [](const std::string& text, base::TimeDelta start,
                                 base::TimeDelta end) {
    auto response = RecognitionResponse(text);
    auto* timing =
        response.mutable_recognition_result()->mutable_timing_metrics();
    timing->set_audio_start_time_usec(start.InMicroseconds());
    timing->set_event_end_time_usec(end.InMicroseconds());
    return response;
  };

  // Send 2s of speech at media PTS [10s, 12s).
  SendAudio(recognizer_.get(), base::Seconds(2), base::Seconds(10),
            /*sample=*/1);
  ASSERT_TRUE(soda_initialized_);

  PostSodaResponse(soda_config_,
                   response_with_timing("before", base::Milliseconds(500),
                                        base::Milliseconds(1500)));
  WaitForRecognitionEvent();
  ASSERT_TRUE(last_received_result_.timing_information.has_value());
  EXPECT_EQ(last_received_result_.timing_information->audio_start_time,
            base::Milliseconds(500));
  EXPECT_EQ(last_received_result_.timing_information->audio_end_time,
            base::Milliseconds(1500));

  // Drop 3s of silence past the 10s threshold so SODA is released.
  task_environment_.FastForwardBy(base::Seconds(11));
  SendAudio(recognizer_.get(), base::Seconds(3), base::Seconds(12),
            /*sample=*/0);
  FlushSodaAndClientEvents();
  ASSERT_FALSE(soda_initialized_);

  // Resume with 2s of speech at media PTS [25s, 27s); SODA resets its internal
  // clock to 0, while recognizer audio timestamps stay offset by 5s (2s + 3s)
  // and originating_media_timestamps remain anchored to [25s, 27s).
  SendAudio(recognizer_.get(), base::Seconds(2), base::Seconds(25),
            /*sample=*/1);
  ASSERT_TRUE(soda_initialized_);

  PostSodaResponse(soda_config_,
                   response_with_timing("after", base::Milliseconds(200),
                                        base::Milliseconds(1200)));
  WaitForRecognitionEvent();
  ASSERT_TRUE(last_received_result_.timing_information.has_value());
  const auto& timing = *last_received_result_.timing_information;
  EXPECT_EQ(timing.audio_start_time, base::Milliseconds(5200));
  EXPECT_EQ(timing.audio_end_time, base::Milliseconds(6200));
  ASSERT_TRUE(timing.originating_media_timestamps.has_value());
  ASSERT_EQ(timing.originating_media_timestamps->size(), 1u);
  EXPECT_EQ((*timing.originating_media_timestamps)[0].start,
            base::Milliseconds(25200));
  EXPECT_EQ((*timing.originating_media_timestamps)[0].end,
            base::Milliseconds(26200));
}

TEST_F(SpeechRecognitionRecognizerImplTest,
       PreservesAudioTimestampsAcrossAudioPropertyChange) {
  CreateRecognizer(CreateOptions(), kPrimaryLanguageName);
  EmulateSodaLibrary();
  ON_CALL(*soda_client_, DidAudioPropertyChange(testing::_, testing::_))
      .WillByDefault(
          [](int sample_rate, int) { return sample_rate != kSampleRate; });

  SendAudio(recognizer_.get(), base::Seconds(3), base::Seconds(0),
            /*sample=*/1, kSampleRate);
  ASSERT_TRUE(soda_initialized_);

  // Switching to 48kHz resets SODA; subsequent timestamps stay offset by 3s.
  SendAudio(recognizer_.get(), base::Seconds(2), base::Seconds(3),
            /*sample=*/1, /*sample_rate=*/48000);
  ASSERT_TRUE(soda_initialized_);

  auto response = RecognitionResponse("resampled");
  auto* timing =
      response.mutable_recognition_result()->mutable_timing_metrics();
  timing->set_audio_start_time_usec(base::Milliseconds(400).InMicroseconds());
  timing->set_event_end_time_usec(base::Milliseconds(1100).InMicroseconds());
  PostSodaResponse(soda_config_, response);
  WaitForRecognitionEvent();

  ASSERT_TRUE(last_received_result_.timing_information.has_value());
  EXPECT_EQ(last_received_result_.timing_information->audio_start_time,
            base::Milliseconds(3400));
  EXPECT_EQ(last_received_result_.timing_information->audio_end_time,
            base::Milliseconds(4100));
}

TEST_F(SpeechRecognitionRecognizerImplTest,
       MarkDoneAfterInitialSilenceNotifiesClient) {
  CreateRecognizer(CreateOptionsSkippingEmptyAudio(), kPrimaryLanguageName);
  EmulateSodaLibrary();

  // Drop silent audio past the threshold before SODA is ever initialized.
  EXPECT_CALL(*soda_client_, Reset(_, _, _)).Times(0);
  SendEmptyAudioPastSilenceThreshold();
  ASSERT_FALSE(soda_initialized_);

  EXPECT_CALL(*soda_client_, MarkDone()).Times(0);
  recognizer_->MarkDone();
  FlushSodaAndClientEvents();
  EXPECT_EQ(1, stopped_count_);
}

TEST_F(SpeechRecognitionRecognizerImplTest,
       MarkDoneDuringSpeechForwardsSodaStop) {
  CreateRecognizer(CreateOptionsSkippingEmptyAudio(), kPrimaryLanguageName);
  EmulateSodaLibrary();

  SendNonEmptyAudio();
  EXPECT_CALL(*soda_client_, MarkDone()).Times(1);
  recognizer_->MarkDone();
  FlushSodaAndClientEvents();
  EXPECT_EQ(1, stopped_count_);

  // SODA is not released for silence after MarkDone().
  EXPECT_CALL(*soda_client_, Destroy()).Times(0);
  SendEmptyAudioPastSilenceThreshold();
  FlushSodaAndClientEvents();
  EXPECT_EQ(1, stopped_count_);
}

TEST_F(SpeechRecognitionRecognizerImplTest, SilenceReleaseWithRealSodaClient) {
  FakeSodaEnv env;
  const int initial_create_count = env.GetCreateCount();

  CreateRecognizerWithSodaLibrary(CreateOptionsSkippingEmptyAudio(),
                                  env.binary_path);

  SendNonEmptyAudio();
  EXPECT_EQ(initial_create_count + 1, env.GetCreateCount());

  SendEmptyAudioPastSilenceThreshold();
  FlushSodaAndClientEvents();
  EXPECT_EQ(0, stopped_count_);

  SendNonEmptyAudio();
  EXPECT_EQ(initial_create_count + 2, env.GetCreateCount());

  recognizer_->MarkDone();
  FlushSodaAndClientEvents();
  EXPECT_EQ(1, stopped_count_);
}

#if BUILDFLAG(ENABLE_SODA_INTEGRATION_TESTS)

TEST_F(SpeechRecognitionRecognizerImplTest, SilenceReleaseWithRealSodaLibrary) {
#if BUILDFLAG(IS_MAC) && defined(ARCH_CPU_ARM64)
  // TODO(crbug.com/40753481): Enable test once arm64 macOS binary is available
  // in CIPD.
  GTEST_SKIP()
      << "SODA test binary for arm64 macOS is currently being rolled in CIPD.";
#else
  base::FilePath test_data_dir;
  ASSERT_TRUE(
      base::PathService::Get(base::DIR_SRC_TEST_DATA_ROOT, &test_data_dir));
  const base::FilePath soda_resources_dir =
      test_data_dir.Append(base::FilePath(::soda::kSodaResourcePath));
  const base::FilePath libsoda_path = soda_resources_dir.Append(
      base::FilePath(::soda::kSodaTestBinaryRelativePath));
  ASSERT_TRUE(base::PathExists(libsoda_path));
  config_paths_[kPrimaryLanguageName] = soda_resources_dir.Append(
      base::FilePath(::soda::kSodaLanguagePackRelativePath));
  ASSERT_TRUE(base::PathExists(config_paths_[kPrimaryLanguageName]));

  std::string wav_data;
  ASSERT_TRUE(base::ReadFileToString(soda_resources_dir.Append(base::FilePath(
                                         ::soda::kSodaTestAudioRelativePath)),
                                     &wav_data));
  auto handler = media::WavAudioHandler::Create(base::as_byte_span(wav_data));
  ASSERT_TRUE(handler);
  ASSERT_EQ(1, handler->GetNumChannels());
  auto bus = media::AudioBus::Create(handler->GetNumChannels(),
                                     handler->total_frames_for_testing());
  size_t frames_written = 0u;
  ASSERT_TRUE(handler->CopyTo(bus.get(), &frames_written));
  std::vector<int16_t> speech(bus->frames());
  bus->ToInterleaved<media::SignedInt16SampleTypeTraits>(speech);
  const int sample_rate = handler->GetSampleRate();

  CreateRecognizerWithSodaLibrary(CreateOptionsSkippingEmptyAudio(),
                                  libsoda_path);

  SendAudioSamples(speech, sample_rate);
  task_environment_.FastForwardBy(base::Seconds(11));
  SendAudioSamples(std::vector<int16_t>(sample_rate, 0), sample_rate);
  FlushSodaAndClientEvents();
  EXPECT_EQ(0, stopped_count_);

  SendAudioSamples(speech, sample_rate);
  SendAudioSamples(speech, sample_rate);
  recognizer_->MarkDone();
  ASSERT_TRUE(base::test::RunUntil([&]() { return stopped_count_ > 0; }));
  EXPECT_EQ(1, stopped_count_);
  EXPECT_TRUE(last_received_result_.is_final);
  std::string transcription =
      base::ToLowerASCII(last_received_result_.transcription);
  std::erase_if(transcription,
                [](char c) { return base::IsAsciiPunctuation(c); });
  EXPECT_EQ("hey google hey google", transcription);
#endif
}

#endif  // BUILDFLAG(ENABLE_SODA_INTEGRATION_TESTS)

}  // namespace speech
