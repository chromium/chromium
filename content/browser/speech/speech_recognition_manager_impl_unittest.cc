// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.
#include "content/browser/speech/speech_recognition_manager_impl.h"

#include <memory>
#include <optional>
#include <utility>

#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/location.h"
#include "base/memory/scoped_refptr.h"
#include "base/run_loop.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "components/soda/mock_soda_installer.h"
#include "components/soda/soda_util.h"
#include "content/browser/speech/fake_speech_recognition_manager_delegate.h"
#include "content/browser/speech/soda_speech_recognition_engine_impl.h"
#include "content/browser/speech/speech_recognizer_impl.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/browser_task_traits.h"
#include "content/public/browser/browser_thread.h"
#include "content/public/browser/permission_controller.h"
#include "content/public/browser/permission_result.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/speech_recognition_audio_forwarder_config.h"
#include "content/public/browser/web_contents.h"
#include "content/public/common/content_features.h"
#include "content/public/test/mock_permission_controller.h"
#include "content/public/test/navigation_simulator.h"
#include "content/public/test/test_renderer_host.h"
#include "content/test/mock_speech_recognition_event_listener.h"
#include "media/audio/audio_system_impl.h"
#include "media/audio/mock_audio_manager.h"
#include "media/audio/test_audio_thread.h"
#include "media/base/audio_capturer_source.h"
#include "media/base/audio_parameters.h"
#include "media/base/limits.h"
#include "media/base/media_switches.h"
#include "media/mojo/mojom/speech_recognition_error.mojom.h"
#include "media/mojo/mojom/speech_recognizer.mojom.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/mojom/permissions/permission.mojom.h"
#include "third_party/blink/public/mojom/permissions/permission_status.mojom.h"
#include "url/gurl.h"

#if BUILDFLAG(IS_CHROMEOS)
#include "ash/constants/ash_features.h"
#endif  // BUILDFLAG(IS_CHROMEOS)

namespace content {

namespace {

class MockCapturerSource : public media::AudioCapturerSource {
 public:
  MockCapturerSource() = default;
  MOCK_METHOD2(Initialize,
               void(const media::AudioParameters& params,
                    CaptureCallback* callback));
  MOCK_METHOD0(Start, void());
  MOCK_METHOD0(Stop, void());
  MOCK_METHOD1(SetAutomaticGainControl, void(bool enable));
  MOCK_METHOD1(SetVolume, void(double volume));
  MOCK_METHOD1(SetOutputDeviceForAec,
               void(const std::string& output_device_id));

 protected:
  ~MockCapturerSource() override = default;
};

struct SpeechRecognitionManagerImplTestFeatures {
  SpeechRecognitionManagerImplTestFeatures() {
    feature_list_.InitWithFeatures(
        /*enabled_features=*/
        {
            media::kOnDeviceWebSpeech,
#if BUILDFLAG(IS_CHROMEOS)
            ash::features::kOnDeviceSpeechRecognition,
#endif  // BUILDFLAG(IS_CHROMEOS)
        },
        /*disabled_features=*/{features::kAudioServiceOutOfProcess});
  }

  base::test::ScopedFeatureList feature_list_;
};

class DeferredRecognitionDelegate
    : public FakeSpeechRecognitionManagerDelegate {
 public:
  DeferredRecognitionDelegate()
      : FakeSpeechRecognitionManagerDelegate(nullptr) {}

  void CheckRecognitionIsAllowed(
      int session_id,
      base::OnceCallback<void(bool ask_user, bool is_allowed)> callback)
      override {
    pending_callback_ = std::move(callback);
  }

  SpeechRecognitionEventListener* GetEventListener() override {
    return nullptr;
  }

  bool HasPendingCallback() const { return !pending_callback_.is_null(); }

  base::OnceCallback<void(bool ask_user, bool is_allowed)> TakeCallback() {
    return std::move(pending_callback_);
  }

 private:
  base::OnceCallback<void(bool ask_user, bool is_allowed)> pending_callback_;
};

}  // namespace

using testing::_;
using testing::NiceMock;

class SpeechRecognitionManagerImplTest
    : private SpeechRecognitionManagerImplTestFeatures,
      public RenderViewHostTestHarness,
      public media::mojom::SpeechRecognitionSessionClient {
 public:
  SpeechRecognitionManagerImplTest() = default;
  ~SpeechRecognitionManagerImplTest() override = default;

  void SetUp() override {
    RenderViewHostTestHarness::SetUp();
    audio_manager_ = std::make_unique<media::MockAudioManager>(
        std::make_unique<media::TestAudioThread>(true));
    audio_manager_->SetInputStreamParameters(
        media::AudioParameters::UnavailableDeviceParams());
    audio_system_ =
        std::make_unique<media::AudioSystemImpl>(audio_manager_.get());
    audio_capturer_source_ =
        base::MakeRefCounted<NiceMock<MockCapturerSource>>();
    SpeechRecognizerImpl::SetAudioEnvironmentForTesting(
        audio_system_.get(), audio_capturer_source_.get());
    mock_service_ = std::make_unique<MockOnDeviceWebSpeechRecognitionService>(
        browser_context());
    manager_ = absl::WrapUnique(
        new SpeechRecognitionManagerImpl(audio_system_.get(), nullptr));
  }

  void TearDown() override {
    SodaSpeechRecognitionEngineImpl::
        SetSpeechRecognitionManagerDelegateForTesting(nullptr);
    receiver_.reset();
    manager_.reset();
    mock_service_.reset();
    SpeechRecognizerImpl::SetAudioEnvironmentForTesting(nullptr, nullptr);
    audio_capturer_source_.reset();
    audio_system_.reset();
    audio_manager_->Shutdown();
    audio_manager_.reset();
    RenderViewHostTestHarness::TearDown();
  }

  // media::mojom::SpeechRecognitionSessionClient:
  void ResultRetrieved(std::vector<media::mojom::WebSpeechRecognitionResultPtr>
                           results) override {}
  void ErrorOccurred(media::mojom::SpeechRecognitionErrorPtr error) override {
    error_ = error->code;
  }
  void Started() override {}
  void AudioStarted() override {}
  void SoundStarted() override {}
  void SoundEnded() override {}
  void AudioEnded() override {}
  void Ended() override { ended_ = true; }

 protected:
  void SetDelegate(std::unique_ptr<SpeechRecognitionManagerDelegate> delegate) {
    manager_->delegate_ = std::move(delegate);
  }

  speech::MockSodaInstaller mock_soda_installer_;
  bool on_device_speech_recognition_supported_ =
      speech::IsOnDeviceSpeechRecognitionSupported();
  std::unique_ptr<media::MockAudioManager> audio_manager_;
  std::unique_ptr<media::AudioSystemImpl> audio_system_;
  scoped_refptr<NiceMock<MockCapturerSource>> audio_capturer_source_;
  std::unique_ptr<MockOnDeviceWebSpeechRecognitionService> mock_service_;
  std::unique_ptr<SpeechRecognitionManagerImpl> manager_;
  mojo::Receiver<media::mojom::SpeechRecognitionSessionClient> receiver_{this};
  NiceMock<MockSpeechRecognitionEventListener> listener_;
  media::mojom::SpeechRecognitionErrorCode error_ =
      media::mojom::SpeechRecognitionErrorCode::kNone;
  bool ended_ = false;
};

// TODO(crbug.com/446260680): Disabled on Windows due to flakiness.
#if BUILDFLAG(IS_WIN)
#define MAYBE_SodaNotInstalled DISABLED_SodaNotInstalled
#else
#define MAYBE_SodaNotInstalled SodaNotInstalled
#endif
TEST_F(SpeechRecognitionManagerImplTest, MAYBE_SodaNotInstalled) {
  if (!on_device_speech_recognition_supported_) {
    return;
  }

  // Set available languages of SODA to "en-US".
  EXPECT_CALL(mock_soda_installer_, GetAvailableLanguages()).WillOnce([]() {
    std::vector<std::string> langs;
    langs.push_back("en-US");
    return langs;
  });

  EXPECT_EQ(speech::GetSodaAvailabilityStatus("en-US"),
            media::mojom::AvailabilityStatus::kDownloadable);
}

TEST_F(SpeechRecognitionManagerImplTest, SodaLanguagesNotAvailable) {
  if (!on_device_speech_recognition_supported_) {
    return;
  }

  mock_soda_installer_.NotifySodaInstalledForTesting();

  // Set available languages of SODA to be empty.
  EXPECT_CALL(mock_soda_installer_, GetAvailableLanguages()).WillOnce([]() {
    return std::vector<std::string>();
  });

  EXPECT_EQ(speech::GetSodaAvailabilityStatus("en-US"),
            media::mojom::AvailabilityStatus::kUnavailable);
}

TEST_F(SpeechRecognitionManagerImplTest, SodaLanguageNotInstalled) {
  if (!on_device_speech_recognition_supported_) {
    return;
  }

  mock_soda_installer_.NotifySodaInstalledForTesting();

  // Set available languages of SODA to "en-US".
  EXPECT_CALL(mock_soda_installer_, GetAvailableLanguages()).WillOnce([]() {
    std::vector<std::string> langs;
    langs.push_back("en-US");
    return langs;
  });

  EXPECT_EQ(speech::GetSodaAvailabilityStatus("en-US"),
            media::mojom::AvailabilityStatus::kDownloadable);
}

TEST_F(SpeechRecognitionManagerImplTest, SodaLanguageInstalled) {
  if (!on_device_speech_recognition_supported_) {
    return;
  }

  mock_soda_installer_.NotifySodaInstalledForTesting();
  mock_soda_installer_.NotifySodaInstalledForTesting(
      speech::LanguageCode::kEnUs);

  // Set available languages of SODA to "en-US".
  EXPECT_CALL(mock_soda_installer_, GetAvailableLanguages()).WillOnce([]() {
    std::vector<std::string> langs;
    langs.push_back("en-US");
    return langs;
  });

  EXPECT_EQ(speech::GetSodaAvailabilityStatus("en-US"),
            media::mojom::AvailabilityStatus::kAvailable);
}

TEST_F(SpeechRecognitionManagerImplTest, SodaLangcodeMatch) {
  if (!on_device_speech_recognition_supported_) {
    return;
  }

  mock_soda_installer_.NotifySodaInstalledForTesting();
  mock_soda_installer_.NotifySodaInstalledForTesting(
      speech::LanguageCode::kEnUs);

  // Set available languages of SODA to "en-US".
  EXPECT_CALL(mock_soda_installer_, GetAvailableLanguages()).WillOnce([]() {
    std::vector<std::string> langs;
    langs.push_back("en-US");
    return langs;
  });

  EXPECT_EQ(speech::GetSodaAvailabilityStatus("en-US"),
            media::mojom::AvailabilityStatus::kAvailable);
}

TEST_F(SpeechRecognitionManagerImplTest, LanguageNotSupportedError) {
  if (!on_device_speech_recognition_supported_) {
    return;
  }

  SpeechRecognitionSessionConfig config;
  config.on_device = true;
  config.on_device_available = false;
  config.allow_cloud_fallback = false;
  config.language = "en-US";

  // Set available languages of SODA to be empty.
  EXPECT_CALL(mock_soda_installer_, GetAvailableLanguages())
      .WillRepeatedly([]() { return std::vector<std::string>(); });
  EXPECT_EQ(speech::GetSodaAvailabilityStatus("en-US"),
            media::mojom::AvailabilityStatus::kUnavailable);

  base::HistogramTester histogram_tester;
  manager_->CreateSession(config, mojo::NullReceiver(),
                          receiver_.BindNewPipeAndPassRemote(), std::nullopt,
                          true);

  EXPECT_TRUE(base::test::RunUntil([&]() {
    return error_ == media::mojom::SpeechRecognitionErrorCode::
                         kLanguageNotSupported &&
           ended_;
  }));
  histogram_tester.ExpectUniqueSample(
      "Accessibility.WebSpeech.SODA.ErrorOccurred",
      media::mojom::SpeechRecognitionErrorCode::kLanguageNotSupported, 1);
}

TEST_F(SpeechRecognitionManagerImplTest, AudioForwarderSampleRateTooHigh) {
  SpeechRecognitionSessionConfig config;
  config.on_device = false;
  config.language = "en-US";

  std::optional<SpeechRecognitionAudioForwarderConfig> audio_forwarder_config(
      std::in_place, mojo::NullReceiver(), /*channel_count=*/1,
      /*sample_rate=*/media::limits::kMaxSampleRate + 1);

  manager_->CreateSession(config, mojo::NullReceiver(),
                          receiver_.BindNewPipeAndPassRemote(),
                          audio_forwarder_config.value());

  EXPECT_TRUE(base::test::RunUntil([&]() {
    return error_ == media::mojom::SpeechRecognitionErrorCode::kAudioCapture &&
           ended_;
  }));
}

TEST_F(SpeechRecognitionManagerImplTest, AudioForwarderSampleRateTooLow) {
  SpeechRecognitionSessionConfig config;
  config.on_device = false;
  config.language = "en-US";

  std::optional<SpeechRecognitionAudioForwarderConfig> audio_forwarder_config(
      std::in_place, mojo::NullReceiver(), /*channel_count=*/1,
      /*sample_rate=*/media::limits::kMinSampleRate - 1);

  manager_->CreateSession(config, mojo::NullReceiver(),
                          receiver_.BindNewPipeAndPassRemote(),
                          audio_forwarder_config.value());

  EXPECT_TRUE(base::test::RunUntil([&]() {
    return error_ == media::mojom::SpeechRecognitionErrorCode::kAudioCapture &&
           ended_;
  }));
}

TEST_F(SpeechRecognitionManagerImplTest, AudioForwarderChannelCountTooLow) {
  SpeechRecognitionSessionConfig config;
  config.on_device = false;
  config.language = "en-US";

  std::optional<SpeechRecognitionAudioForwarderConfig> audio_forwarder_config(
      std::in_place, mojo::NullReceiver(), /*channel_count=*/0, 48000);

  manager_->CreateSession(config, mojo::NullReceiver(),
                          receiver_.BindNewPipeAndPassRemote(),
                          audio_forwarder_config.value());

  EXPECT_TRUE(base::test::RunUntil([&]() {
    return error_ == media::mojom::SpeechRecognitionErrorCode::kAudioCapture &&
           ended_;
  }));
}

TEST_F(SpeechRecognitionManagerImplTest, AudioForwarderChannelCountTooHigh) {
  SpeechRecognitionSessionConfig config;
  config.on_device = false;
  config.language = "en-US";

  std::optional<SpeechRecognitionAudioForwarderConfig> audio_forwarder_config(
      std::in_place, mojo::NullReceiver(),
      /*channel_count=*/media::limits::kMaxChannels + 1, 48000);

  manager_->CreateSession(config, mojo::NullReceiver(),
                          receiver_.BindNewPipeAndPassRemote(),
                          audio_forwarder_config.value());

  EXPECT_TRUE(base::test::RunUntil([&]() {
    return error_ == media::mojom::SpeechRecognitionErrorCode::kAudioCapture &&
           ended_;
  }));
}

TEST_F(SpeechRecognitionManagerImplTest, PhrasesNotSupportedError) {
  SpeechRecognitionSessionConfig config;
  config.on_device = false;
  config.language = "en-US";
  config.recognition_context = media::SpeechRecognitionRecognitionContext();

  base::HistogramTester histogram_tester;
  manager_->CreateSession(config, mojo::NullReceiver(),
                          receiver_.BindNewPipeAndPassRemote(), std::nullopt);

  EXPECT_TRUE(base::test::RunUntil([&]() {
    return error_ ==
               media::mojom::SpeechRecognitionErrorCode::kPhrasesNotSupported &&
           ended_;
  }));
  histogram_tester.ExpectUniqueSample(
      "Accessibility.WebSpeech.Cloud.ErrorOccurred",
      media::mojom::SpeechRecognitionErrorCode::kPhrasesNotSupported, 1);
}

TEST_F(SpeechRecognitionManagerImplTest, ConfigEventListenerThrowsError) {
  SpeechRecognitionSessionConfig config;
  config.on_device = false;
  config.language = "en-US";
  config.recognition_context = media::SpeechRecognitionRecognitionContext();
  config.event_listener = listener_.GetWeakPtr();

  EXPECT_CALL(
      listener_,
      OnRecognitionError(
          _, media::mojom::SpeechRecognitionError(
                 media::mojom::SpeechRecognitionErrorCode::kPhrasesNotSupported,
                 media::mojom::SpeechAudioErrorDetails::kNone)));
  EXPECT_CALL(listener_, OnRecognitionEnd(_));
  manager_->CreateSession(config, mojo::NullReceiver(), mojo::NullRemote(),
                          std::nullopt);
}

TEST_F(SpeechRecognitionManagerImplTest,
       StopCaptureDuringPermissionCheckPreventsStart) {
  auto delegate = std::make_unique<DeferredRecognitionDelegate>();
  DeferredRecognitionDelegate* delegate_ptr = delegate.get();
  SetDelegate(std::move(delegate));

  SpeechRecognitionSessionConfig config;
  config.on_device = false;
  config.language = "en-US";
  config.initial_context.global_id = main_rfh()->GetGlobalId();
  config.event_listener = listener_.GetWeakPtr();

  // Case 1: StopAudioCaptureForSession() arrives while
  // CheckRecognitionIsAllowed() is still pending. Running the permission
  // callback afterward must be ignored without requesting media access or
  // starting recognition.
  {
    const int session_id = manager_->CreateSession(config);
    manager_->StartSession(session_id);
    ASSERT_TRUE(base::test::RunUntil([&]() {
      return delegate_ptr->HasPendingCallback() &&
             SpeechRecognitionManagerImpl::GetSessionTrackerCountForTesting(
                 main_rfh()->GetGlobalId()) == 1;
    }));

    auto permission_cb = delegate_ptr->TakeCallback();
    ASSERT_TRUE(permission_cb);

    EXPECT_CALL(listener_, OnRecognitionStart(session_id)).Times(0);
    EXPECT_CALL(listener_, OnRecognitionEnd(session_id)).Times(1);

    manager_->StopAudioCaptureForSession(session_id);
    std::move(permission_cb).Run(/*ask_user=*/true, /*is_allowed=*/true);
    EXPECT_TRUE(base::test::RunUntil([&]() {
      return SpeechRecognitionManagerImpl::GetSessionTrackerCountForTesting(
                 main_rfh()->GetGlobalId()) == 0;
    }));
  }

  // Case 2: RecognitionAllowedCallback() has already posted EVENT_START, and
  // StopAudioCaptureForSession() arrives before SessionStart() executes.
  {
    const int session_id = manager_->CreateSession(config);
    manager_->StartSession(session_id);
    ASSERT_TRUE(base::test::RunUntil([&]() {
      return delegate_ptr->HasPendingCallback() &&
             SpeechRecognitionManagerImpl::GetSessionTrackerCountForTesting(
                 main_rfh()->GetGlobalId()) == 1;
    }));

    auto permission_cb = delegate_ptr->TakeCallback();
    ASSERT_TRUE(permission_cb);

    EXPECT_CALL(listener_, OnRecognitionStart(session_id)).Times(0);
    EXPECT_CALL(listener_, OnRecognitionEnd(session_id)).Times(1);

    std::move(permission_cb).Run(/*ask_user=*/false, /*is_allowed=*/true);
    manager_->StopAudioCaptureForSession(session_id);
    EXPECT_TRUE(base::test::RunUntil([&]() {
      return SpeechRecognitionManagerImpl::GetSessionTrackerCountForTesting(
                 main_rfh()->GetGlobalId()) == 0;
    }));
  }
}

TEST_F(SpeechRecognitionManagerImplTest, ResultsDroppedAfterAbortRequested) {
  SpeechRecognitionSessionConfig config;
  config.on_device = false;
  config.language = "en-US";
  config.initial_context.global_id = main_rfh()->GetGlobalId();
  config.event_listener = listener_.GetWeakPtr();

  const int session_id = manager_->CreateSession(config);
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return SpeechRecognitionManagerImpl::GetSessionTrackerCountForTesting(
               main_rfh()->GetGlobalId()) == 1;
  }));

  std::vector<media::mojom::WebSpeechRecognitionResultPtr> results;
  results.push_back(media::mojom::WebSpeechRecognitionResult::New());

  EXPECT_CALL(listener_, OnRecognitionResults(session_id, _)).Times(1);
  manager_->OnRecognitionResults(session_id, results);
  testing::Mock::VerifyAndClearExpectations(&listener_);

  // Once AbortSession() sets abort_requested, any recognition result already in
  // flight on the IO thread ahead of EVENT_ABORT must be dropped.
  EXPECT_CALL(listener_, OnRecognitionResults(session_id, _)).Times(0);
  EXPECT_CALL(listener_, OnRecognitionEnd(session_id)).Times(1);
  manager_->AbortSession(session_id);
  manager_->OnRecognitionResults(session_id, results);
  EXPECT_TRUE(base::test::RunUntil([&]() {
    return SpeechRecognitionManagerImpl::GetSessionTrackerCountForTesting(
               main_rfh()->GetGlobalId()) == 0;
  }));
}

TEST_F(SpeechRecognitionManagerImplTest,
       FallsBackToCloudAfterOnDeviceRecognitionError) {
  SetDelegate(std::make_unique<FakeSpeechRecognitionManagerDelegate>(
      mock_service_.get()));

  SpeechRecognitionSessionConfig config;
  config.on_device = true;
  config.on_device_available = true;
  config.allow_cloud_fallback = true;
  config.language = "en-US";
  config.initial_context.global_id = main_rfh()->GetGlobalId();
  config.event_listener = listener_.GetWeakPtr();

  EXPECT_TRUE(manager_->UseOnDeviceSpeechRecognition(config));

  // User-initiated abort should not mark on-device recognition as failed.
  int aborted_session_id = manager_->CreateSession(
      config, mojo::NullReceiver(), mojo::NullRemote(), std::nullopt,
      /*can_render_frame_use_on_device=*/true);
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return mock_service_->HasBoundRecognizer(); }));
  manager_->AbortSession(aborted_session_id);
  manager_->OnRecognitionError(
      aborted_session_id,
      media::mojom::SpeechRecognitionError(
          media::mojom::SpeechRecognitionErrorCode::kAborted,
          media::mojom::SpeechAudioErrorDetails::kNone));
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return !mock_service_->HasBoundRecognizer(); }));
  EXPECT_TRUE(manager_->UseOnDeviceSpeechRecognition(config));

  // Mid-session crash/error after recognition results have already been
  // produced should not permanently disable on-device recognition.
  int post_result_error_session_id = manager_->CreateSession(
      config, mojo::NullReceiver(), mojo::NullRemote(), std::nullopt,
      /*can_render_frame_use_on_device=*/true);
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return mock_service_->HasBoundRecognizer(); }));
  std::vector<media::mojom::WebSpeechRecognitionResultPtr> results;
  auto result = media::mojom::WebSpeechRecognitionResult::New();
  result->hypotheses.push_back(media::mojom::SpeechRecognitionHypothesis::New(
      u"hello", /*confidence=*/1.0));
  results.push_back(std::move(result));
  manager_->OnRecognitionResults(post_result_error_session_id, results);
  manager_->OnRecognitionError(
      post_result_error_session_id,
      media::mojom::SpeechRecognitionError(
          media::mojom::SpeechRecognitionErrorCode::kAborted,
          media::mojom::SpeechAudioErrorDetails::kNone));
  manager_->AbortSession(post_result_error_session_id);
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return !mock_service_->HasBoundRecognizer(); }));
  EXPECT_TRUE(manager_->UseOnDeviceSpeechRecognition(config));

  // Utility-process disconnect during SODA initialization (before StartSession
  // and before any results are produced) aborts the session upon starting and
  // marks on-device recognition as failed so subsequent sessions fall back to
  // cloud.
  int failed_session_id = manager_->CreateSession(
      config, mojo::NullReceiver(), mojo::NullRemote(), std::nullopt,
      /*can_render_frame_use_on_device=*/true);
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return mock_service_->HasBoundRecognizer(); }));
  mock_service_->ResetRecognizerReceiver();
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return !mock_service_->HasActiveContext(); }));

  bool error_received = false;
  EXPECT_CALL(
      listener_,
      OnRecognitionError(failed_session_id,
                         media::mojom::SpeechRecognitionError(
                             media::mojom::SpeechRecognitionErrorCode::kAborted,
                             media::mojom::SpeechAudioErrorDetails::kNone)))
      .WillOnce([&]() { error_received = true; });
  manager_->StartSession(failed_session_id);
  ASSERT_TRUE(base::test::RunUntil([&]() { return error_received; }));
  EXPECT_FALSE(manager_->UseOnDeviceSpeechRecognition(config));

  // Sessions with allow_cloud_fallback = false (processLocally = true) still
  // use on-device recognition.
  SpeechRecognitionSessionConfig local_only_config = config;
  local_only_config.allow_cloud_fallback = false;
  EXPECT_TRUE(manager_->UseOnDeviceSpeechRecognition(local_only_config));
}

TEST_F(SpeechRecognitionManagerImplTest,
       AudioForwarderUsesImeModeForSpokenPunctuationGrammar) {
  SetDelegate(std::make_unique<FakeSpeechRecognitionManagerDelegate>(
      mock_service_.get()));

  SpeechRecognitionSessionConfig config;
  config.on_device = true;
  config.on_device_available = true;
  config.allow_cloud_fallback = true;
  config.language = "en-US";
  config.grammars.emplace_back(GURL("https://example.com/reserved/spoken_punc"),
                               1.0);
  config.initial_context.global_id = main_rfh()->GetGlobalId();

  mojo::Remote<media::mojom::SpeechRecognitionSession> session_remote;
  mojo::PendingRemote<media::mojom::SpeechRecognitionSessionClient>
      client_remote;
  auto client_receiver = client_remote.InitWithNewPipeAndPassReceiver();
  mojo::Remote<media::mojom::SpeechRecognitionAudioForwarder> forwarder_remote;
  EXPECT_EQ(0, manager_->CreateSession(
                   config, session_remote.BindNewPipeAndPassReceiver(),
                   std::move(client_remote),
                   std::make_optional<SpeechRecognitionAudioForwarderConfig>(
                       forwarder_remote.BindNewPipeAndPassReceiver(),
                       /*channel_count=*/1,
                       /*sample_rate=*/16000),
                   /*can_render_frame_use_on_device=*/true));
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return mock_service_->last_web_speech_recognizer_options() != nullptr;
  }));
  EXPECT_EQ(
      mock_service_->last_web_speech_recognizer_options()->recognition_mode,
      media::mojom::SpeechRecognitionMode::kIme);
}

TEST_F(SpeechRecognitionManagerImplTest,
       OuterEmbedderPermissionRevocationAbortsNestedInnerSession) {
  NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents(), GURL("https://outer.example.com/"));
  RenderFrameHost* outer_rfh = main_rfh();

  RenderFrameHost* outer_child =
      RenderFrameHostTester::For(outer_rfh)->AppendChild("middle");
  std::unique_ptr<WebContents> middle_contents = CreateTestWebContents();
  WebContents* middle_contents_ptr = middle_contents.get();
  web_contents()->AttachInnerWebContents(std::move(middle_contents),
                                         outer_child, /*is_full_page=*/false);
  NavigationSimulator::NavigateAndCommitFromBrowser(
      middle_contents_ptr, GURL("https://middle.example.com/"));
  RenderFrameHost* middle_rfh = middle_contents_ptr->GetPrimaryMainFrame();

  RenderFrameHost* middle_child =
      RenderFrameHostTester::For(middle_rfh)->AppendChild("inner");
  std::unique_ptr<WebContents> inner_contents = CreateTestWebContents();
  WebContents* inner_contents_ptr = inner_contents.get();
  middle_contents_ptr->AttachInnerWebContents(
      std::move(inner_contents), middle_child, /*is_full_page=*/false);
  NavigationSimulator::NavigateAndCommitFromBrowser(
      inner_contents_ptr, GURL("https://inner.example.com/"));
  RenderFrameHost* inner_rfh = inner_contents_ptr->GetPrimaryMainFrame();

  auto mock_controller = std::make_unique<NiceMock<MockPermissionController>>();
  auto* mock_controller_ptr = mock_controller.get();
  browser_context()->SetPermissionControllerForTesting(
      std::move(mock_controller));

  const auto is_audio_capture = testing::Truly(
      [](const blink::mojom::PermissionDescriptorPtr& descriptor) {
        return descriptor &&
               descriptor->name == blink::mojom::PermissionName::AUDIO_CAPTURE;
      });
  ON_CALL(*mock_controller_ptr,
          GetPermissionResultForCurrentDocument(is_audio_capture, middle_rfh))
      .WillByDefault(testing::Return(
          PermissionResult(blink::mojom::PermissionStatus::ASK)));
  ON_CALL(*mock_controller_ptr,
          GetPermissionResultForCurrentDocument(is_audio_capture, outer_rfh))
      .WillByDefault(testing::Return(
          PermissionResult(blink::mojom::PermissionStatus::GRANTED)));

  base::RepeatingCallback<void(PermissionResult)> inner_cb;
  base::RepeatingCallback<void(PermissionResult)> middle_cb;
  base::RepeatingCallback<void(PermissionResult)> outer_cb;
  EXPECT_CALL(*mock_controller_ptr,
              SubscribeToPermissionResultChange(
                  is_audio_capture, nullptr, inner_rfh,
                  GURL("https://inner.example.com/"), false, _))
      .WillOnce([&](blink::mojom::PermissionDescriptorPtr, RenderProcessHost*,
                    RenderFrameHost*, const GURL&, bool,
                    const base::RepeatingCallback<void(PermissionResult)>& cb) {
        inner_cb = cb;
        return mock_controller_ptr->CreateSubscription(
            PermissionController::SubscriptionId(1));
      });
  EXPECT_CALL(*mock_controller_ptr,
              SubscribeToPermissionResultChange(
                  is_audio_capture, nullptr, middle_rfh,
                  GURL("https://middle.example.com/"), false, _))
      .WillOnce([&](blink::mojom::PermissionDescriptorPtr, RenderProcessHost*,
                    RenderFrameHost*, const GURL&, bool,
                    const base::RepeatingCallback<void(PermissionResult)>& cb) {
        middle_cb = cb;
        return mock_controller_ptr->CreateSubscription(
            PermissionController::SubscriptionId(2));
      });
  EXPECT_CALL(*mock_controller_ptr,
              SubscribeToPermissionResultChange(
                  is_audio_capture, nullptr, outer_rfh,
                  GURL("https://outer.example.com/"), false, _))
      .WillOnce([&](blink::mojom::PermissionDescriptorPtr, RenderProcessHost*,
                    RenderFrameHost*, const GURL&, bool,
                    const base::RepeatingCallback<void(PermissionResult)>& cb) {
        outer_cb = cb;
        return mock_controller_ptr->CreateSubscription(
            PermissionController::SubscriptionId(3));
      });

  SpeechRecognitionSessionConfig config;
  config.on_device = false;
  config.language = "en-US";
  config.initial_context.global_id = inner_rfh->GetGlobalId();
  config.event_listener = listener_.GetWeakPtr();

  const int session_id = manager_->CreateSession(config);
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return inner_cb && middle_cb && outer_cb &&
           SpeechRecognitionManagerImpl::GetSessionTrackerCountForTesting(
               inner_rfh->GetGlobalId()) == 1;
  }));

  // `middle_rfh` started at ASK (never held GRANTED), so ASK -> DENIED must
  // not abort the nested inner session.
  EXPECT_CALL(listener_, OnRecognitionError(_, _)).Times(0);
  EXPECT_CALL(listener_, OnRecognitionEnd(_)).Times(0);
  middle_cb.Run(PermissionResult(blink::mojom::PermissionStatus::DENIED));
  for (int i = 0; i < 3; ++i) {
    base::RunLoop run_loop;
    GetIOThreadTaskRunner({})->PostTaskAndReply(FROM_HERE, base::DoNothing(),
                                                run_loop.QuitClosure());
    run_loop.Run();
  }
  EXPECT_EQ(1, SpeechRecognitionManagerImpl::GetSessionTrackerCountForTesting(
                   inner_rfh->GetGlobalId()));
  testing::Mock::VerifyAndClearExpectations(&listener_);

  // Revoking the outermost embedder that held GRANTED must abort the session
  // and immediately release all subscriptions (verified before teardown).
  EXPECT_CALL(*mock_controller_ptr,
              UnsubscribeFromPermissionResultChange(
                  PermissionController::SubscriptionId(1)))
      .Times(1);
  EXPECT_CALL(*mock_controller_ptr,
              UnsubscribeFromPermissionResultChange(
                  PermissionController::SubscriptionId(2)))
      .Times(1);
  EXPECT_CALL(*mock_controller_ptr,
              UnsubscribeFromPermissionResultChange(
                  PermissionController::SubscriptionId(3)))
      .Times(1);

  bool revoked_error = false;
  bool ended = false;
  EXPECT_CALL(
      listener_,
      OnRecognitionError(
          session_id, media::mojom::SpeechRecognitionError(
                          media::mojom::SpeechRecognitionErrorCode::kNotAllowed,
                          media::mojom::SpeechAudioErrorDetails::kNone)))
      .WillOnce([&]() { revoked_error = true; });
  EXPECT_CALL(listener_, OnRecognitionEnd(session_id)).WillOnce([&]() {
    ended = true;
  });

  outer_cb.Run(PermissionResult(blink::mojom::PermissionStatus::DENIED));
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return revoked_error && ended &&
           SpeechRecognitionManagerImpl::GetSessionTrackerCountForTesting(
               inner_rfh->GetGlobalId()) == 0;
  }));
  testing::Mock::VerifyAndClearExpectations(mock_controller_ptr);
}

TEST_F(SpeechRecognitionManagerImplTest,
       SubframeEmbeddedGuestObservesOuterMainFramePermission) {
  NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents(), GURL("https://outer.example.com/"));
  RenderFrameHost* outer_rfh = main_rfh();

  RenderFrameHost* outer_subframe =
      RenderFrameHostTester::For(outer_rfh)->AppendChild("subframe");
  outer_subframe = NavigationSimulator::NavigateAndCommitFromDocument(
      GURL("https://subframe.example.com/"), outer_subframe);

  RenderFrameHost* placeholder =
      RenderFrameHostTester::For(outer_subframe)->AppendChild("guest");
  std::unique_ptr<WebContents> inner_contents = CreateTestWebContents();
  WebContents* inner_contents_ptr = inner_contents.get();
  web_contents()->AttachInnerWebContents(std::move(inner_contents), placeholder,
                                         /*is_full_page=*/false);
  NavigationSimulator::NavigateAndCommitFromBrowser(
      inner_contents_ptr, GURL("https://inner.example.com/"));
  RenderFrameHost* inner_rfh = inner_contents_ptr->GetPrimaryMainFrame();
  ASSERT_EQ(outer_subframe, inner_rfh->GetParentOrOuterDocumentOrEmbedder());

  auto mock_controller = std::make_unique<NiceMock<MockPermissionController>>();
  auto* mock_controller_ptr = mock_controller.get();
  browser_context()->SetPermissionControllerForTesting(
      std::move(mock_controller));

  const auto is_audio_capture = testing::Truly(
      [](const blink::mojom::PermissionDescriptorPtr& descriptor) {
        return descriptor &&
               descriptor->name == blink::mojom::PermissionName::AUDIO_CAPTURE;
      });
  EXPECT_CALL(*mock_controller_ptr, GetPermissionResultForCurrentDocument(
                                        is_audio_capture, outer_subframe))
      .Times(0);
  EXPECT_CALL(*mock_controller_ptr,
              SubscribeToPermissionResultChange(_, _, outer_subframe, _, _, _))
      .Times(0);
  EXPECT_CALL(*mock_controller_ptr, GetPermissionResultForCurrentDocument(
                                        is_audio_capture, outer_rfh))
      .WillOnce(testing::Return(
          PermissionResult(blink::mojom::PermissionStatus::GRANTED)));

  base::RepeatingCallback<void(PermissionResult)> inner_cb;
  base::RepeatingCallback<void(PermissionResult)> outer_cb;
  EXPECT_CALL(*mock_controller_ptr,
              SubscribeToPermissionResultChange(
                  is_audio_capture, nullptr, inner_rfh,
                  GURL("https://inner.example.com/"), false, _))
      .WillOnce([&](blink::mojom::PermissionDescriptorPtr, RenderProcessHost*,
                    RenderFrameHost*, const GURL&, bool,
                    const base::RepeatingCallback<void(PermissionResult)>& cb) {
        inner_cb = cb;
        return mock_controller_ptr->CreateSubscription(
            PermissionController::SubscriptionId(1));
      });
  EXPECT_CALL(*mock_controller_ptr,
              SubscribeToPermissionResultChange(
                  is_audio_capture, nullptr, outer_rfh,
                  GURL("https://outer.example.com/"), false, _))
      .WillOnce([&](blink::mojom::PermissionDescriptorPtr, RenderProcessHost*,
                    RenderFrameHost*, const GURL&, bool,
                    const base::RepeatingCallback<void(PermissionResult)>& cb) {
        outer_cb = cb;
        return mock_controller_ptr->CreateSubscription(
            PermissionController::SubscriptionId(2));
      });

  SpeechRecognitionSessionConfig config;
  config.on_device = false;
  config.language = "en-US";
  config.initial_context.global_id = inner_rfh->GetGlobalId();
  config.event_listener = listener_.GetWeakPtr();

  const int session_id = manager_->CreateSession(config);
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return inner_cb && outer_cb &&
           SpeechRecognitionManagerImpl::GetSessionTrackerCountForTesting(
               inner_rfh->GetGlobalId()) == 1;
  }));

  EXPECT_CALL(*mock_controller_ptr,
              UnsubscribeFromPermissionResultChange(
                  PermissionController::SubscriptionId(1)))
      .Times(1);
  EXPECT_CALL(*mock_controller_ptr,
              UnsubscribeFromPermissionResultChange(
                  PermissionController::SubscriptionId(2)))
      .Times(1);

  bool revoked_error = false;
  bool ended = false;
  EXPECT_CALL(
      listener_,
      OnRecognitionError(
          session_id, media::mojom::SpeechRecognitionError(
                          media::mojom::SpeechRecognitionErrorCode::kNotAllowed,
                          media::mojom::SpeechAudioErrorDetails::kNone)))
      .WillOnce([&]() { revoked_error = true; });
  EXPECT_CALL(listener_, OnRecognitionEnd(session_id)).WillOnce([&]() {
    ended = true;
  });

  outer_cb.Run(PermissionResult(blink::mojom::PermissionStatus::DENIED));
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return revoked_error && ended &&
           SpeechRecognitionManagerImpl::GetSessionTrackerCountForTesting(
               inner_rfh->GetGlobalId()) == 0;
  }));
  testing::Mock::VerifyAndClearExpectations(mock_controller_ptr);
}

}  // namespace content
