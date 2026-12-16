// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <memory>
#include <string>
#include <utility>

#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/run_loop.h"
#include "base/task/sequenced_task_runner.h"
#include "base/test/bind.h"
#include "base/test/scoped_feature_list.h"
#include "build/build_config.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/speech/speech_recognition_service.h"
#include "chrome/browser/ttc/app/public/audio_controller.h"
#include "chrome/browser/ttc/core/features.h"
#include "chrome/browser/ttc/core/session_controller.h"
#include "chrome/browser/ttc/core/session_controller_impl.h"
#include "chrome/browser/ttc/core/states.h"
#include "chrome/browser/ttc/core/test_utils.h"
#include "chrome/browser/ttc/core/ttc_keyed_service.h"
#include "chrome/browser/ttc/core/ttc_keyed_service_factory.h"
#include "chrome/services/speech/buildflags/buildflags.h"
#include "chrome/test/base/testing_browser_process.h"
#include "chrome/test/base/testing_profile.h"
#include "components/actor/core/actor_features.h"
#include "components/keyed_service/core/keyed_service.h"
#include "components/live_caption/pref_names.h"
#include "components/prefs/pref_service.h"
#include "components/soda/constants.h"
#include "components/soda/mock_soda_installer.h"
#include "components/soda/soda_util.h"
#include "components/ttc/app/public/conversation.h"
#include "content/public/browser/browser_context.h"
#include "content/public/test/browser_task_environment.h"
#include "media/mojo/mojom/speech_recognition.mojom.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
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

class StubSpeechServiceForSessionTest
    : public speech::SpeechRecognitionService {
 public:
  explicit StubSpeechServiceForSessionTest(int* bind_count)
      : bind_count_(bind_count) {}

  void BindSpeechRecognitionContext(
      mojo::PendingReceiver<media::mojom::SpeechRecognitionContext> receiver)
      override {
    ++(*bind_count_);
  }
  void BindAudioSourceSpeechRecognitionContext(
      mojo::PendingReceiver<media::mojom::AudioSourceSpeechRecognitionContext>
          receiver) override {}

  raw_ptr<int> bind_count_;
};

class TtcSessionControllerSodaTest : public testing::Test {
 protected:
  TtcKeyedService* CreateTtcService(TestingProfile& profile) {
    return static_cast<TtcKeyedService*>(
        TtcKeyedServiceFactory::GetInstance()->SetTestingFactoryAndUse(
            &profile,
            base::BindRepeating(&TtcSessionControllerSodaTest::BuildService,
                                base::Unretained(this))));
  }

  std::unique_ptr<KeyedService> BuildService(content::BrowserContext* context) {
    return std::make_unique<TtcKeyedService>(
        Profile::FromBrowserContext(context),
        base::BindRepeating(
            &TtcSessionControllerSodaTest::CreateMockConversation,
            base::Unretained(this)));
  }

  std::unique_ptr<Conversation> CreateMockConversation(
      SessionController&,
      std::unique_ptr<AudioController> audio_controller) {
    return std::make_unique<testing::NiceMock<MockConversation>>();
  }

  content::BrowserTaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  ScopedNullOutputVolumeMonitor null_volume_monitor_;
};

TEST_F(TtcSessionControllerSodaTest,
       SpeechCaptureUsesLiveCaptionLanguageOnlyWhenMatchingUiLanguage) {
  base::test::ScopedFeatureList feature_list;
  EnableSpeechCaptureFeatures(feature_list);
  if (!speech::IsOnDeviceSpeechRecognitionSupported()) {
    GTEST_SKIP();
  }

  testing::NiceMock<speech::MockSodaInstaller> mock_soda_installer;
  // Mark both the SODA binary and the English language pack as installed.
  mock_soda_installer.NotifySodaInstalledForTesting();
  mock_soda_installer.NotifySodaInstalledForTesting(
      speech::LanguageCode::kEnUs);

  const std::string saved_locale =
      TestingBrowserProcess::GetGlobal()->GetApplicationLocale();
  base::ScopedClosureRunner restore_locale(base::BindOnce(
      [](std::string locale) {
        TestingBrowserProcess::GetGlobal()->SetApplicationLocale(locale);
      },
      saved_locale));

  auto run_session = [&](std::string_view ui_locale,
                         std::string_view live_caption_locale) {
    // Declared before `profile` so it outlives the keyed speech service.
    int bind_count = 0;
    TestingProfile profile;
    TestingBrowserProcess::GetGlobal()->SetApplicationLocale(
        std::string(ui_locale));
    profile.GetPrefs()->SetString(prefs::kLiveCaptionLanguageCode,
                                  live_caption_locale);

    auto make_stub =
        [&](content::BrowserContext*) -> std::unique_ptr<KeyedService> {
      return std::make_unique<StubSpeechServiceForSessionTest>(&bind_count);
    };
#if BUILDFLAG(ENABLE_BROWSER_SPEECH_SERVICE)
    SpeechRecognitionServiceFactory::GetInstanceForTest()
        ->SetTestingFactoryAndUse(&profile,
                                  base::BindLambdaForTesting(make_stub));
#elif BUILDFLAG(IS_CHROMEOS)
    CrosSpeechRecognitionServiceFactory::GetInstanceForTest()
        ->SetTestingFactoryAndUse(&profile,
                                  base::BindLambdaForTesting(make_stub));
#endif

    TtcKeyedService* service = CreateTtcService(profile);
    SessionControllerImpl controller(*service);
    EXPECT_TRUE(controller.pointer_snapshot_cache());

    Conversation::AudioCaptureTapCallback active_tap;
    auto& mock_conversation =
        static_cast<MockConversation&>(controller.conversation());
    EXPECT_CALL(mock_conversation, SetAudioCaptureTap(testing::_))
        .WillRepeatedly([&](Conversation::AudioCaptureTapCallback tap) {
          active_tap = std::move(tap);
        });

    controller.SetSessionLifecycle(SessionLifecycle::kLive);
    const bool has_tap = static_cast<bool>(active_tap);
    controller.SetSessionLifecycle(SessionLifecycle::kFinished);
    EXPECT_FALSE(active_tap);
    return std::pair(has_tap, bind_count);
  };

  // Same language subtag as UI ("en-US" UI + "en-GB" Live Caption): binds SODA.
  EXPECT_EQ(run_session("en-US", "en-GB"), std::pair(true, 1));
  // Mismatched Live Caption on English UI ("en-US" UI + "es-ES" Live Caption):
  // falls back to UI locale ("en-US") and still binds SODA.
  EXPECT_EQ(run_session("en-US", "es-ES"), std::pair(true, 1));
  // English Live Caption on French UI ("fr" UI + "en-GB" Live Caption):
  // falls back to UI locale ("fr-FR"), which DeicticWordDetector does not
  // support, so speech capture does not start.
  EXPECT_EQ(run_session("fr", "en-GB"), std::pair(false, 0));
}

TEST_F(TtcSessionControllerSodaTest,
       SpeechCaptureStopsMonitorAsynchronouslyWhenSpeechServiceMissing) {
  base::test::ScopedFeatureList feature_list;
  EnableSpeechCaptureFeatures(feature_list);
  if (!speech::IsOnDeviceSpeechRecognitionSupported()) {
    GTEST_SKIP();
  }

  TestingProfile profile;
#if BUILDFLAG(ENABLE_BROWSER_SPEECH_SERVICE)
  SpeechRecognitionServiceFactory::GetInstanceForTest()->SetTestingFactory(
      &profile, {});
#elif BUILDFLAG(IS_CHROMEOS)
  CrosSpeechRecognitionServiceFactory::GetInstanceForTest()->SetTestingFactory(
      &profile, {});
#endif

  const std::string saved_locale =
      TestingBrowserProcess::GetGlobal()->GetApplicationLocale();
  base::ScopedClosureRunner restore_locale(base::BindOnce(
      [](std::string locale) {
        TestingBrowserProcess::GetGlobal()->SetApplicationLocale(locale);
      },
      saved_locale));
  TestingBrowserProcess::GetGlobal()->SetApplicationLocale("en-US");

  TtcKeyedService* service = CreateTtcService(profile);
  SessionControllerImpl controller(*service);
  Conversation::AudioCaptureTapCallback active_tap;
  auto& mock_conversation =
      static_cast<MockConversation&>(controller.conversation());
  EXPECT_CALL(mock_conversation, SetAudioCaptureTap(testing::_))
      .WillRepeatedly([&](Conversation::AudioCaptureTapCallback tap) {
        active_tap = std::move(tap);
      });

  controller.SetSessionLifecycle(SessionLifecycle::kLive);
  // Missing SpeechRecognitionService posts on_unavailable asynchronously, which
  // stops SessionSpeechMonitor and detaches the audio capture tap.
  EXPECT_TRUE(active_tap);
  base::RunLoop run_loop;
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, run_loop.QuitClosure());
  run_loop.Run();
  EXPECT_FALSE(active_tap);

  controller.SetSessionLifecycle(SessionLifecycle::kFinished);
}

}  // namespace
}  // namespace ttc
