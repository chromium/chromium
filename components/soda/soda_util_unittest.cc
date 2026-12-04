// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/soda/soda_util.h"

#include <string>
#include <vector>

#include "base/test/scoped_feature_list.h"
#include "build/build_config.h"
#include "components/soda/constants.h"
#include "components/soda/mock_soda_installer.h"
#include "media/base/media_switches.h"
#include "media/mojo/mojom/speech_recognizer.mojom.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

#if BUILDFLAG(IS_CHROMEOS)
#include "ash/constants/ash_features.h"
#endif

#if (BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_MAC)) && defined(ARCH_CPU_X86_FAMILY)
#include "base/cpu.h"
#endif

namespace speech {

namespace {

using media::mojom::AvailabilityStatus;
using testing::Return;

class SodaAvailabilityStatusTest : public testing::Test {
 public:
  void SetUp() override {
    std::vector<base::test::FeatureRef> enabled_features = {
        media::kOnDeviceWebSpeech};
#if BUILDFLAG(IS_CHROMEOS)
    enabled_features.push_back(ash::features::kOnDeviceSpeechRecognition);
#endif
    scoped_feature_list_.InitWithFeatures(enabled_features, {});
    if (!IsOnDeviceSpeechRecognitionSupported()) {
      GTEST_SKIP() << "On-device speech recognition is not supported.";
    }
  }

 protected:
  base::test::ScopedFeatureList scoped_feature_list_;
  testing::NiceMock<MockSodaInstaller> mock_soda_installer_;
};

}  // namespace

TEST(SodaUtilTest, IsOnDeviceSpeechRecognitionSupported) {
#if BUILDFLAG(IS_CHROMEOS)
  {
    base::test::ScopedFeatureList scoped_feature_list;
    scoped_feature_list.InitAndEnableFeature(
        ash::features::kOnDeviceSpeechRecognition);
    EXPECT_TRUE(IsOnDeviceSpeechRecognitionSupported());
  }
  {
    base::test::ScopedFeatureList scoped_feature_list;
    scoped_feature_list.InitAndDisableFeature(
        ash::features::kOnDeviceSpeechRecognition);
    EXPECT_FALSE(IsOnDeviceSpeechRecognitionSupported());
  }
#elif BUILDFLAG(IS_LINUX)
#if defined(ARCH_CPU_X86_FAMILY)
  EXPECT_EQ(IsOnDeviceSpeechRecognitionSupported(), base::CPU().has_sse41());
#else
  EXPECT_FALSE(IsOnDeviceSpeechRecognitionSupported());
#endif
#elif BUILDFLAG(IS_MAC)
#if defined(ARCH_CPU_X86_FAMILY)
  EXPECT_EQ(IsOnDeviceSpeechRecognitionSupported(), base::CPU().has_avx());
#elif defined(ARCH_CPU_ARM_FAMILY)
  EXPECT_TRUE(IsOnDeviceSpeechRecognitionSupported());
#else
  EXPECT_FALSE(IsOnDeviceSpeechRecognitionSupported());
#endif
#elif BUILDFLAG(IS_WIN)
  EXPECT_TRUE(IsOnDeviceSpeechRecognitionSupported());
#else
  EXPECT_FALSE(IsOnDeviceSpeechRecognitionSupported());
#endif
}

TEST_F(SodaAvailabilityStatusTest, ChineseTraditionalAndSimplified) {
  ON_CALL(mock_soda_installer_, GetAvailableLanguages())
      .WillByDefault(
          Return(std::vector<std::string>{"cmn-Hans-CN", "cmn-Hant-TW"}));

  // Initially both Chinese language packs are downloadable.
  EXPECT_EQ(GetSodaAvailabilityStatus("cmn-Hant-TW"),
            AvailabilityStatus::kDownloadable);
  EXPECT_EQ(GetSodaAvailabilityStatus("zh-TW"),
            AvailabilityStatus::kDownloadable);
  EXPECT_EQ(GetSodaAvailabilityStatus("cmn-Hans-CN"),
            AvailabilityStatus::kDownloadable);
  EXPECT_EQ(GetSodaAvailabilityStatus("zh-CN"),
            AvailabilityStatus::kDownloadable);

  // Installing only Traditional Chinese must make cmn-Hant-TW (and its zh-TW
  // aliases) available without affecting Simplified Chinese.
  mock_soda_installer_.NotifySodaInstalledForTesting(LanguageCode::kNone);
  mock_soda_installer_.NotifySodaInstalledForTesting(LanguageCode::kZhTw);
  EXPECT_EQ(GetSodaAvailabilityStatus("cmn-Hant-TW"),
            AvailabilityStatus::kAvailable);
  EXPECT_EQ(GetSodaAvailabilityStatus("zh-TW"), AvailabilityStatus::kAvailable);
  EXPECT_EQ(GetSodaAvailabilityStatus("zh-Hant-TW"),
            AvailabilityStatus::kAvailable);
  EXPECT_EQ(GetSodaAvailabilityStatus("cmn-Hans-CN"),
            AvailabilityStatus::kDownloadable);
  EXPECT_EQ(GetSodaAvailabilityStatus("zh-CN"),
            AvailabilityStatus::kDownloadable);

  // Downloading Simplified Chinese reports kDownloading only for Simplified.
  mock_soda_installer_.NotifySodaProgressForTesting(50, LanguageCode::kZhCn);
  EXPECT_EQ(GetSodaAvailabilityStatus("cmn-Hans-CN"),
            AvailabilityStatus::kDownloading);
  EXPECT_EQ(GetSodaAvailabilityStatus("zh-CN"),
            AvailabilityStatus::kDownloading);
  EXPECT_EQ(GetSodaAvailabilityStatus("cmn-Hant-TW"),
            AvailabilityStatus::kAvailable);

  // Installing only Simplified Chinese must not mark Traditional Chinese as
  // available.
  mock_soda_installer_.UninstallSodaForTesting();
  mock_soda_installer_.NotifySodaInstalledForTesting(LanguageCode::kNone);
  mock_soda_installer_.NotifySodaInstalledForTesting(LanguageCode::kZhCn);
  EXPECT_EQ(GetSodaAvailabilityStatus("cmn-Hans-CN"),
            AvailabilityStatus::kAvailable);
  EXPECT_EQ(GetSodaAvailabilityStatus("zh-CN"), AvailabilityStatus::kAvailable);
  EXPECT_EQ(GetSodaAvailabilityStatus("cmn-Hant-TW"),
            AvailabilityStatus::kDownloadable);
  EXPECT_EQ(GetSodaAvailabilityStatus("zh-TW"),
            AvailabilityStatus::kDownloadable);
}

TEST_F(SodaAvailabilityStatusTest, SubtagMatchingAndRegionalVariants) {
  ON_CALL(mock_soda_installer_, GetAvailableLanguages())
      .WillByDefault(
          Return(std::vector<std::string>{"en-AU", "en-US", "fr-FR"}));

  EXPECT_EQ(GetSodaAvailabilityStatus("en-US"),
            AvailabilityStatus::kDownloadable);
  EXPECT_EQ(GetSodaAvailabilityStatus("en-AU"),
            AvailabilityStatus::kDownloadable);
  EXPECT_EQ(GetSodaAvailabilityStatus("en"), AvailabilityStatus::kDownloadable);
  EXPECT_EQ(GetSodaAvailabilityStatus("fr-CA"),
            AvailabilityStatus::kDownloadable);

  mock_soda_installer_.NotifySodaInstalledForTesting(LanguageCode::kNone);
  mock_soda_installer_.NotifySodaInstalledForTesting(LanguageCode::kEnUs);
  EXPECT_EQ(GetSodaAvailabilityStatus("en-US"), AvailabilityStatus::kAvailable);
  EXPECT_EQ(GetSodaAvailabilityStatus("en-AU"), AvailabilityStatus::kAvailable);
  EXPECT_EQ(GetSodaAvailabilityStatus("en"), AvailabilityStatus::kAvailable);

  mock_soda_installer_.NotifySodaProgressForTesting(50, LanguageCode::kFrFr);
  EXPECT_EQ(GetSodaAvailabilityStatus("fr-CA"),
            AvailabilityStatus::kDownloading);
  EXPECT_EQ(GetSodaAvailabilityStatus("fr"), AvailabilityStatus::kDownloading);
}

TEST_F(SodaAvailabilityStatusTest, UnavailableLanguages) {
  ON_CALL(mock_soda_installer_, GetAvailableLanguages())
      .WillByDefault(Return(std::vector<std::string>{"en-US", "cmn-Hans-CN"}));

  EXPECT_EQ(GetSodaAvailabilityStatus("xx-XX"),
            AvailabilityStatus::kUnavailable);
  EXPECT_EQ(GetSodaAvailabilityStatus(""), AvailabilityStatus::kUnavailable);
  // Supported by SODA constants, but not in GetAvailableLanguages().
  EXPECT_EQ(GetSodaAvailabilityStatus("fr-FR"),
            AvailabilityStatus::kUnavailable);
  // Traditional Chinese must remain unavailable when only Simplified Chinese
  // is available, even if Simplified Chinese is installed.
  mock_soda_installer_.NotifySodaInstalledForTesting(LanguageCode::kNone);
  mock_soda_installer_.NotifySodaInstalledForTesting(LanguageCode::kZhCn);
  EXPECT_EQ(GetSodaAvailabilityStatus("cmn-Hant-TW"),
            AvailabilityStatus::kUnavailable);
  EXPECT_EQ(GetSodaAvailabilityStatus("zh-TW"),
            AvailabilityStatus::kUnavailable);
}

}  // namespace speech
