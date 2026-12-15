// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ttc/core/speech/soda_speech_installer.h"

#include <string>
#include <string_view>

#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/test/scoped_feature_list.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/ttc/core/features.h"
#include "chrome/test/base/testing_browser_process.h"
#include "chrome/test/base/testing_profile.h"
#include "components/actor/core/actor_features.h"
#include "components/live_caption/pref_names.h"
#include "components/prefs/pref_service.h"
#include "components/soda/constants.h"
#include "components/soda/mock_soda_installer.h"
#include "components/soda/pref_names.h"
#include "components/soda/soda_util.h"
#include "content/public/test/browser_task_environment.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

#if BUILDFLAG(IS_CHROMEOS)
#include "ash/constants/ash_features.h"
#endif

namespace ttc {
namespace {

void EnableGetPointerSpeechFeatures(base::test::ScopedFeatureList& features) {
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

void EnableHotlSpeechFeatures(base::test::ScopedFeatureList& features) {
  features.InitWithFeatures(
      {
          kTtc,
          kTtcHotlClickConfirmation,
#if BUILDFLAG(IS_CHROMEOS)
          ash::features::kOnDeviceSpeechRecognition,
#endif
      },
      {actor::kActorGetPointerTool});
}

class SodaSpeechInstallerTest : public testing::Test {
 protected:
  content::BrowserTaskEnvironment task_environment_;
};

TEST_F(SodaSpeechInstallerTest, IsTtcOnDeviceSpeechEnabled) {
  {
    base::test::ScopedFeatureList features;
    features.InitWithFeatures({kTtc, actor::kActorGetPointerTool},
                              {kTtcHotlClickConfirmation});
    EXPECT_FALSE(IsTtcOnDeviceSpeechEnabled());
    EXPECT_FALSE(ShouldPrecacheSodaForLanguage("en-US"));
    EXPECT_FALSE(ShouldPrecacheSodaForLanguage("ja-JP"));
  }
  {
    base::test::ScopedFeatureList features;
    EnableGetPointerSpeechFeatures(features);
    EXPECT_TRUE(IsTtcOnDeviceSpeechEnabled());
    EXPECT_TRUE(ShouldPrecacheSodaForLanguage("en-US"));
    EXPECT_TRUE(ShouldPrecacheSodaForLanguage("en-GB"));
    EXPECT_FALSE(ShouldPrecacheSodaForLanguage("ja-JP"));
    EXPECT_FALSE(ShouldPrecacheSodaForLanguage("tlh"));
  }
  {
    base::test::ScopedFeatureList features;
    EnableHotlSpeechFeatures(features);
    EXPECT_TRUE(IsTtcOnDeviceSpeechEnabled());
    EXPECT_TRUE(ShouldPrecacheSodaForLanguage("en-US"));
    EXPECT_TRUE(ShouldPrecacheSodaForLanguage("ja-JP"));
  }
}

TEST_F(SodaSpeechInstallerTest,
       PrecachesSodaWhenGetPointerSpeechCaptureEnabled) {
  base::test::ScopedFeatureList features;
  EnableGetPointerSpeechFeatures(features);
  if (!speech::IsOnDeviceSpeechRecognitionSupported()) {
    GTEST_SKIP();
  }

  TestingProfile profile;
  testing::NiceMock<speech::MockSodaInstaller> mock_soda_installer;

  EXPECT_FALSE(IsTtcSodaReadyForLanguage(GetTtcRecognitionLanguage(profile)));
  EXPECT_CALL(mock_soda_installer,
              InstallSoda(g_browser_process->local_state()))
      .Times(1);
  EXPECT_CALL(mock_soda_installer,
              InstallLanguage(std::string_view("en-US"),
                              g_browser_process->local_state()))
      .Times(1);

  EXPECT_TRUE(PrecacheSodaForTtc(profile));
}

TEST_F(SodaSpeechInstallerTest, SkipsInstallWhenOnDeviceSpeechDisabled) {
  base::test::ScopedFeatureList features;
  features.InitWithFeatures({kTtc, actor::kActorGetPointerTool},
                            {kTtcHotlClickConfirmation});
  TestingProfile profile;
  testing::NiceMock<speech::MockSodaInstaller> mock_soda_installer;

  EXPECT_CALL(mock_soda_installer, InstallSoda(testing::_)).Times(0);
  EXPECT_CALL(mock_soda_installer, InstallLanguage(testing::_, testing::_))
      .Times(0);

  EXPECT_FALSE(PrecacheSodaForTtc(profile));
}

TEST_F(SodaSpeechInstallerTest,
       GatesSpeechCaptureInstallByDeicticLanguageAndTracksReadiness) {
  base::test::ScopedFeatureList features;
  EnableGetPointerSpeechFeatures(features);
  if (!speech::IsOnDeviceSpeechRecognitionSupported()) {
    GTEST_SKIP();
  }

  TestingProfile profile;
  testing::NiceMock<speech::MockSodaInstaller> mock_soda_installer;

  const std::string original_locale =
      TestingBrowserProcess::GetGlobal()->GetApplicationLocale();
  base::ScopedClosureRunner restore_locale(base::BindOnce(
      [](std::string locale) {
        TestingBrowserProcess::GetGlobal()->SetApplicationLocale(locale);
      },
      original_locale));

  // UI locale "ja" resolves to "ja-JP", which DeicticWordDetector does not
  // support, so precaching skips SODA download when HOTL is disabled.
  TestingBrowserProcess::GetGlobal()->SetApplicationLocale("ja");
  EXPECT_EQ(GetTtcRecognitionLanguage(profile), "ja-JP");
  ASSERT_EQ(prefs::GetLiveCaptionLanguageCode(profile.GetPrefs()), "en-US");
  EXPECT_CALL(mock_soda_installer, InstallSoda(testing::_)).Times(0);
  EXPECT_CALL(mock_soda_installer, InstallLanguage(testing::_, testing::_))
      .Times(0);
  EXPECT_FALSE(PrecacheSodaForTtc(profile));
  EXPECT_FALSE(PrecacheSodaForTtc("tlh"));
  testing::Mock::VerifyAndClearExpectations(&mock_soda_installer);

  // UI locale "en-GB" is supported by DeicticWordDetector and resolves to the
  // "en-US" default SODA pack.
  TestingBrowserProcess::GetGlobal()->SetApplicationLocale("en-GB");
  EXPECT_EQ(GetTtcRecognitionLanguage(profile), "en-US");
  EXPECT_CALL(mock_soda_installer,
              InstallSoda(g_browser_process->local_state()))
      .Times(1);
  EXPECT_CALL(mock_soda_installer,
              InstallLanguage(std::string_view("en-US"),
                              g_browser_process->local_state()))
      .Times(1);
  EXPECT_TRUE(PrecacheSodaForTtc(profile));
  testing::Mock::VerifyAndClearExpectations(&mock_soda_installer);

  // Readiness requires both SODA binary and target language pack.
  mock_soda_installer.NotifySodaInstalledForTesting();
  EXPECT_FALSE(IsTtcSodaReadyForLanguage(GetTtcRecognitionLanguage(profile)));
  mock_soda_installer.NotifySodaInstalledForTesting(
      speech::LanguageCode::kEnUs);
  EXPECT_TRUE(IsTtcSodaReadyForLanguage(GetTtcRecognitionLanguage(profile)));

  const base::Time old_time = base::Time::Now() - base::Days(1);
  g_browser_process->local_state()->SetTime(
      prefs::kSodaEnUsScheduledDeletionTime, old_time);

  EXPECT_CALL(mock_soda_installer, InstallSoda(testing::_)).Times(0);
  EXPECT_CALL(mock_soda_installer, InstallLanguage(testing::_, testing::_))
      .Times(0);
  EXPECT_TRUE(PrecacheSodaForTtc(profile));
  EXPECT_GT(g_browser_process->local_state()->GetTime(
                prefs::kSodaEnUsScheduledDeletionTime),
            old_time);

  // Unsupported explicit Live Caption language is skipped when HOTL is off,
  // while supported English variants reuse the installed English pack.
  profile.GetPrefs()->SetString(prefs::kLiveCaptionLanguageCode, "fr-CA");
  EXPECT_EQ(GetTtcRecognitionLanguage(profile), "fr-CA");
  EXPECT_FALSE(PrecacheSodaForTtc(profile));

  profile.GetPrefs()->SetString(prefs::kLiveCaptionLanguageCode, "en-GB");
  EXPECT_EQ(GetTtcRecognitionLanguage(profile), "en-GB");
  EXPECT_TRUE(PrecacheSodaForTtc(profile));
  EXPECT_TRUE(IsTtcSodaReadyForLanguage(GetTtcRecognitionLanguage(profile)));
}

TEST_F(SodaSpeechInstallerTest,
       AvoidsDuplicateInstallWhileBinaryOrLanguageDownloading) {
  base::test::ScopedFeatureList features;
  EnableGetPointerSpeechFeatures(features);
  if (!speech::IsOnDeviceSpeechRecognitionSupported()) {
    GTEST_SKIP();
  }

  testing::NiceMock<speech::MockSodaInstaller> mock_soda_installer;

  // Binary already downloading: InstallSoda is skipped while InstallLanguage
  // still kicks off once.
  mock_soda_installer.NotifySodaProgressForTesting(50,
                                                   speech::LanguageCode::kNone);
  EXPECT_CALL(mock_soda_installer, InstallSoda(testing::_)).Times(0);
  EXPECT_CALL(mock_soda_installer,
              InstallLanguage(std::string_view("en-US"),
                              g_browser_process->local_state()))
      .Times(1);
  EXPECT_TRUE(PrecacheSodaForTtc("en-US"));
  testing::Mock::VerifyAndClearExpectations(&mock_soda_installer);

  // Language pack also downloading: neither InstallSoda nor InstallLanguage is
  // re-invoked.
  mock_soda_installer.NotifySodaProgressForTesting(25,
                                                   speech::LanguageCode::kEnUs);
  EXPECT_CALL(mock_soda_installer, InstallSoda(testing::_)).Times(0);
  EXPECT_CALL(mock_soda_installer, InstallLanguage(testing::_, testing::_))
      .Times(0);
  EXPECT_TRUE(PrecacheSodaForTtc("en-US"));
}

TEST_F(SodaSpeechInstallerTest,
       PrecachesNonDeicticSodaLanguageWhenHotlEnabled) {
  base::test::ScopedFeatureList features;
  EnableHotlSpeechFeatures(features);
  if (!speech::IsOnDeviceSpeechRecognitionSupported()) {
    GTEST_SKIP();
  }

  testing::NiceMock<speech::MockSodaInstaller> mock_soda_installer;

  EXPECT_CALL(mock_soda_installer,
              InstallSoda(g_browser_process->local_state()))
      .Times(1);
  EXPECT_CALL(mock_soda_installer,
              InstallLanguage(std::string_view("ja-JP"),
                              g_browser_process->local_state()))
      .Times(1);
  EXPECT_TRUE(PrecacheSodaForTtc("ja-JP"));
  EXPECT_FALSE(PrecacheSodaForTtc("tlh"));
}

TEST_F(SodaSpeechInstallerTest, FiltersRelevantInstallErrors) {
  EXPECT_TRUE(
      IsRelevantSodaInstallErrorForTtc("ja-JP", speech::LanguageCode::kNone));
  EXPECT_TRUE(
      IsRelevantSodaInstallErrorForTtc("ja-JP", speech::LanguageCode::kJaJp));
  EXPECT_FALSE(
      IsRelevantSodaInstallErrorForTtc("ja-JP", speech::LanguageCode::kDeDe));
  EXPECT_FALSE(
      IsRelevantSodaInstallErrorForTtc("ja-JP", speech::LanguageCode::kEnUs));
}

}  // namespace
}  // namespace ttc
