// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/soda/soda_installer_impl_chromeos.h"

#include <algorithm>
#include <initializer_list>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "ash/constants/ash_features.h"
#include "ash/constants/ash_pref_names.h"
#include "base/containers/flat_set.h"
#include "base/feature_list.h"
#include "base/json/values_util.h"
#include "base/memory/raw_ptr.h"
#include "base/strings/strcat.h"
#include "base/strings/string_split.h"
#include "base/strings/string_util.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "base/time/time.h"
#include "base/values.h"
#include "chromeos/ash/components/dbus/dlcservice/dlcservice.pb.h"
#include "chromeos/ash/components/dbus/dlcservice/fake_dlcservice_client.h"
#include "components/live_caption/pref_names.h"
#include "components/prefs/testing_pref_service.h"
#include "components/soda/constants.h"
#include "components/soda/pref_names.h"
#include "components/soda/soda_features.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace {
const speech::LanguageCode kEnglishLocale = speech::LanguageCode::kEnUs;
const base::TimeDelta kSodaUninstallTime = base::Days(30);

constexpr char kSodaEnglishLanguageInstallationResult[] =
    "SodaInstaller.Language.en-US.InstallationResult";
constexpr char kSodaChineseTraditionalLanguageInstallationResult[] =
    "SodaInstaller.Language.cmn-Hant-TW.InstallationResult";

base::ListValue MakeLanguageList(
    std::initializer_list<std::string_view> languages) {
  base::ListValue list;
  for (std::string_view language : languages) {
    list.Append(language);
  }
  return list;
}

// Returns the locale part of a language pack's DLC id, e.g. "zh-tw" for
// "cmn-Hant-TW".
std::string GetDlcLocale(std::string_view language) {
  const std::vector<std::string_view> subtags = base::SplitStringPiece(
      language, "-", base::KEEP_WHITESPACE, base::SPLIT_WANT_ALL);
  return base::ToLowerASCII(
      base::StrCat({subtags.front() == "cmn" ? "zh" : subtags.front(), "-",
                    subtags.back()}));
}
}  // namespace

namespace speech {

class SodaInstallerImplChromeOSTest : public testing::Test {
 protected:
  void SetUp() override {
    scoped_feature_list_.InitAndEnableFeature(
        ash::features::kOnDeviceSpeechRecognition);
    soda_installer_impl_ = std::make_unique<SodaInstallerImplChromeOS>();
    pref_service_ = std::make_unique<TestingPrefServiceSimple>();
    soda_installer_impl_->RegisterLocalStatePrefs(pref_service_->registry());
    // Set Dictation pref to true so that SODA will download when calling
    // Init().
    pref_service_->registry()->RegisterBooleanPref(
        ash::prefs::kAccessibilityDictationEnabled, true);
    pref_service_->registry()->RegisterBooleanPref(prefs::kLiveCaptionEnabled,
                                                   true);
    pref_service_->registry()->RegisterBooleanPref(
        prefs::kHeadlessCaptionEnabled, true);
    pref_service_->registry()->RegisterBooleanPref(
        ash::prefs::kProjectorCreationFlowEnabled, true);
    pref_service_->registry()->RegisterStringPref(
        ash::prefs::kProjectorCreationFlowLanguage, kUsEnglishLocale);
    pref_service_->registry()->RegisterStringPref(
        prefs::kLiveCaptionLanguageCode, kUsEnglishLocale);
    pref_service_->registry()->RegisterStringPref(
        ash::prefs::kClassManagementToolsAvailabilitySetting, std::string());
  }

  void TearDown() override {
    soda_installer_impl_.reset();
    pref_service_.reset();
  }

  SodaInstallerImplChromeOS* GetInstance() {
    return soda_installer_impl_.get();
  }

  bool IsSodaInstalled() {
    return soda_installer_impl_->IsSodaInstalled(kEnglishLocale);
  }

  bool IsLanguageInstalled(LanguageCode language) {
    return soda_installer_impl_->IsLanguageInstalled(language);
  }

  bool IsAnyLanguagePackInstalled() {
    return soda_installer_impl_->IsAnyLanguagePackInstalledForTesting();
  }

  bool IsSodaDownloading() {
    return soda_installer_impl_->IsSodaDownloading(kEnglishLocale);
  }

  void Init() {
    soda_installer_impl_->Init(pref_service_.get(), pref_service_.get());
  }

  void InstallSoda() {
    SodaInstaller::GetInstance()->InstallSoda(pref_service_.get());
  }

  void InstallLanguage(std::string_view language) {
    soda_installer_impl_->InstallLanguage(language, pref_service_.get());
  }

  void UninstallLanguage(std::string_view language) {
    soda_installer_impl_->UninstallLanguage(language, pref_service_.get());
  }

  void RunUntilIdle() { task_environment_.RunUntilIdle(); }

  void SetInstallError() {
    fake_dlcservice_client_.set_install_error(dlcservice::kErrorNeedReboot);
  }

  void SetDlcInstallRootPath(std::string_view path) {
    fake_dlcservice_client_.set_install_root_path(path);
  }

  void SetUninstallTimer() {
    SetUninstallTimer(GetLanguageName(kEnglishLocale));
  }

  void SetUninstallTimer(std::string_view language) {
    soda_installer_impl_->SetUninstallTimer(pref_service_.get(), language);
  }

  void DisableAllSodaFeatures() {
    SetDictationEnabled(false);
    SetLiveCaptionEnabled(false);
    SetHeadlessCaptionEnabled(false);
    SetProjectorCreationFlowEnabled(false);
  }

  base::flat_set<std::string> GetExistingDlcIds() {
    base::test::TestFuture<std::string_view, const dlcservice::DlcsWithContent&>
        future;
    fake_dlcservice_client_.GetExistingDlcs(future.GetCallback());
    const dlcservice::DlcsWithContent& dlcs = future.Get<1>();
    base::flat_set<std::string> ids;
    for (const auto& info : dlcs.dlc_infos()) {
      ids.insert(info.id());
    }
    return ids;
  }

  bool WasSodaUsedRecently() {
    return soda_installer_impl_->WasSodaUsedRecently(pref_service_.get());
  }

  base::Time GetScheduledDeletionTime(std::string_view language) const {
    return soda_installer_impl_->GetScheduledDeletionTime(pref_service_.get(),
                                                          language);
  }

  void FastForwardBy(base::TimeDelta delta) {
    task_environment_.FastForwardBy(delta);
  }

  void SetDictationEnabled(bool enabled) {
    pref_service_->SetManagedPref(ash::prefs::kAccessibilityDictationEnabled,
                                  std::make_unique<base::Value>(enabled));
  }

  void SetLiveCaptionEnabled(bool enabled) {
    pref_service_->SetManagedPref(prefs::kLiveCaptionEnabled,
                                  std::make_unique<base::Value>(enabled));
  }

  void SetHeadlessCaptionEnabled(bool enabled) {
    pref_service_->SetManagedPref(prefs::kHeadlessCaptionEnabled,
                                  std::make_unique<base::Value>(enabled));
  }

  void SetProjectorCreationFlowEnabled(bool enabled) {
    pref_service_->SetManagedPref(ash::prefs::kProjectorCreationFlowEnabled,
                                  std::make_unique<base::Value>(enabled));
  }

  void SetSodaInstallerInitialized(bool initialized) {
    soda_installer_impl_->soda_installer_initialized_ = initialized;
  }

  TestingPrefServiceSimple& pref_service() { return *pref_service_; }

  std::unique_ptr<SodaInstallerImplChromeOS> soda_installer_impl_;

 private:
  base::test::TaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  std::unique_ptr<TestingPrefServiceSimple> pref_service_;
  ash::FakeDlcserviceClient fake_dlcservice_client_;
  base::test::ScopedFeatureList scoped_feature_list_;
};

TEST_F(SodaInstallerImplChromeOSTest, IsSodaInstalled) {
  base::HistogramTester histogram_tester;

  ASSERT_FALSE(IsSodaInstalled());
  Init();
  ASSERT_FALSE(IsSodaInstalled());
  RunUntilIdle();
  ASSERT_TRUE(IsSodaInstalled());

  // SODA binary and english language installation never failed.
  histogram_tester.ExpectBucketCount(kSodaBinaryInstallationResult, 0, 0);
  histogram_tester.ExpectBucketCount(kSodaEnglishLanguageInstallationResult, 0,
                                     0);

  // SODA binary and english language installation succeeded once.
  histogram_tester.ExpectBucketCount(kSodaBinaryInstallationResult, 1, 1);
  histogram_tester.ExpectBucketCount(kSodaEnglishLanguageInstallationResult, 1,
                                     1);
}

TEST_F(SodaInstallerImplChromeOSTest, IsCorrectChineseLocaleInstalled) {
  base::HistogramTester histogram_tester;

  ASSERT_FALSE(IsSodaInstalled());
  Init();
  ASSERT_FALSE(IsSodaInstalled());
  ASSERT_TRUE(base::test::RunUntil([&]() { return IsSodaInstalled(); }));

  // Chinese-traditional is not installed.
  histogram_tester.ExpectBucketCount(
      kSodaChineseTraditionalLanguageInstallationResult, 1, 0);

  // Also install Chinese-traditional as zh-TW:
  InstallLanguage("zh-TW");
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return IsLanguageInstalled(speech::LanguageCode::kZhTw); }));

  // Now chinese-traditional is installed correctly.
  histogram_tester.ExpectBucketCount(
      kSodaChineseTraditionalLanguageInstallationResult, 1, 1);
  EXPECT_EQ(pref_service().GetList(prefs::kSodaRegisteredLanguagePacks),
            MakeLanguageList({"en-US", "cmn-Hant-TW"}));
}

TEST_F(SodaInstallerImplChromeOSTest, CanonicalizesLanguageInInstallUninstall) {
  base::HistogramTester histogram_tester;
  Init();
  ASSERT_TRUE(base::test::RunUntil([&]() { return IsSodaInstalled(); }));

  InstallLanguage("es");
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return IsLanguageInstalled(speech::LanguageCode::kEsEs); }));
  EXPECT_EQ(pref_service().GetList(prefs::kSodaRegisteredLanguagePacks),
            MakeLanguageList({"en-US", "es-ES"}));
  histogram_tester.ExpectBucketCount(
      "SodaInstaller.Language.es-ES.InstallationResult", 1, 1);

  UninstallLanguage("es");
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return !IsLanguageInstalled(speech::LanguageCode::kEsEs); }));
  EXPECT_EQ(pref_service().GetList(prefs::kSodaRegisteredLanguagePacks),
            MakeLanguageList({"en-US"}));

  // Uninstalling by canonical code also removes an unmigrated alias pref entry.
  pref_service().SetList(prefs::kSodaRegisteredLanguagePacks,
                         MakeLanguageList({"en-US", "es"}));
  UninstallLanguage("es-ES");
  EXPECT_EQ(pref_service().GetList(prefs::kSodaRegisteredLanguagePacks),
            MakeLanguageList({"en-US"}));
}

TEST_F(SodaInstallerImplChromeOSTest, InitLanguagesMigratesPersistedPrefs) {
  pref_service().SetList(prefs::kSodaRegisteredLanguagePacks,
                         MakeLanguageList({"en-US", "es", "es-ES", "zh-TW"}));
  pref_service().SetString(ash::prefs::kProjectorCreationFlowLanguage, "de");

  Init();
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return IsSodaInstalled() &&
           IsLanguageInstalled(speech::LanguageCode::kEsEs) &&
           IsLanguageInstalled(speech::LanguageCode::kZhTw);
  }));

  EXPECT_EQ(
      pref_service().GetString(ash::prefs::kProjectorCreationFlowLanguage),
      "de-DE");
  EXPECT_EQ(pref_service().GetList(prefs::kSodaRegisteredLanguagePacks),
            MakeLanguageList({"en-US", "es-ES", "cmn-Hant-TW"}));
}

TEST_F(SodaInstallerImplChromeOSTest,
       InitLanguagesCanonicalizesEmptyRegisteredList) {
  pref_service().SetList(prefs::kSodaRegisteredLanguagePacks,
                         base::ListValue());
  pref_service().SetString(ash::prefs::kProjectorCreationFlowLanguage, "es");
  pref_service().SetString(prefs::kLiveCaptionLanguageCode, "zh-TW");

  Init();
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return IsLanguageInstalled(speech::LanguageCode::kEsEs) &&
           IsLanguageInstalled(speech::LanguageCode::kZhTw);
  }));

  EXPECT_EQ(
      pref_service().GetString(ash::prefs::kProjectorCreationFlowLanguage),
      "es-ES");
  EXPECT_EQ(pref_service().GetList(prefs::kSodaRegisteredLanguagePacks),
            MakeLanguageList({"es-ES", "cmn-Hant-TW"}));
}

TEST_F(SodaInstallerImplChromeOSTest, IsDownloading) {
  ASSERT_FALSE(IsSodaDownloading());
  Init();
  ASSERT_TRUE(IsSodaDownloading());
  RunUntilIdle();
  ASSERT_FALSE(IsSodaDownloading());
}

TEST_F(SodaInstallerImplChromeOSTest, SubSetCorrect) {
  std::vector<std::string> actual_langs =
      GetInstance()->GetAvailableLanguages();
  auto expected_livecaption_langs =
      GetInstance()->GetLiveCaptionEnabledLanguages();
  EXPECT_THAT(expected_livecaption_langs, ::testing::IsSubsetOf(actual_langs));
}

TEST_F(SodaInstallerImplChromeOSTest, ConchAddOns) {
  base::test::ScopedFeatureList scoped_feature_list_internal;
  scoped_feature_list_internal.InitAndEnableFeature(
      ::speech::kFeatureManagementCrosSodaConchLanguages);
  auto expected_livecaption_langs =
      GetInstance()->GetLiveCaptionEnabledLanguages();
  EXPECT_THAT(expected_livecaption_langs,
              ::testing::IsSupersetOf({"da-DK", "nb-NO", "nl-NL", "sv-SE"}));
}

TEST_F(SodaInstallerImplChromeOSTest, ConchInLiveCaptionFullList) {
  base::test::ScopedFeatureList scoped_feature_list_internal;
  scoped_feature_list_internal.InitAndEnableFeature(
      ::speech::kFeatureManagementCrosSodaConchLanguages);
  soda_installer_impl_.reset();
  soda_installer_impl_ = std::make_unique<SodaInstallerImplChromeOS>();
  std::vector<std::string> enabled_and_available_languages;
  {
    std::vector<std::string> enabled_languages =
        GetInstance()->GetLiveCaptionEnabledLanguages();
    std::vector<std::string> available_languages =
        GetInstance()->GetAvailableLanguages();
    base::flat_set<std::string> available_languages_set(
        std::move(available_languages));
    for (auto& enabled_language : enabled_languages) {
      if (available_languages_set.contains(enabled_language)) {
        enabled_and_available_languages.push_back(std::move(enabled_language));
      }
    }
  }
  EXPECT_THAT(enabled_and_available_languages,
              ::testing::IsSupersetOf({"da-DK", "nb-NO", "nl-NL", "sv-SE"}));
}

TEST_F(SodaInstallerImplChromeOSTest, AlwaysUsePreloadedSodaModelEnUs) {
  {
    base::test::ScopedFeatureList scoped_feature_list_internal;
    scoped_feature_list_internal.InitAndEnableFeature(
        ::speech::kFeatureManagementCrosSodaConchLanguages);
    soda_installer_impl_.reset();
    soda_installer_impl_ = std::make_unique<SodaInstallerImplChromeOS>();
    EXPECT_EQ(GetInstance()->GetLanguageDlcNameForLocale(kUsEnglishLocale),
              "libsoda-model-en-us-cnch24d3");
  }

  base::test::ScopedFeatureList scoped_feature_list_internal;
  scoped_feature_list_internal.InitWithFeatures(
      {::speech::kFeatureManagementCrosSodaConchLanguages,
       ::speech::kAlwaysUsePreloadedSodaModelEnUsForTesting},
      {});
  soda_installer_impl_.reset();
  soda_installer_impl_ = std::make_unique<SodaInstallerImplChromeOS>();
  EXPECT_EQ(GetInstance()->GetLanguageDlcNameForLocale(kUsEnglishLocale),
            "libsoda-model-en-us-df24d2");
  EXPECT_EQ(GetInstance()->GetLanguageDlcNameForLocale("da-DK"),
            "libsoda-model-da-dk-cnch24d3");
  EXPECT_THAT(GetInstance()->GetLiveCaptionEnabledLanguages(),
              ::testing::IsSupersetOf({"da-DK", "nb-NO", "nl-NL", "sv-SE"}));
}

TEST_F(SodaInstallerImplChromeOSTest, IsAnyLanguagePackInstalled) {
  ASSERT_FALSE(IsAnyLanguagePackInstalled());
  Init();
  ASSERT_FALSE(IsAnyLanguagePackInstalled());
  RunUntilIdle();
  ASSERT_TRUE(IsAnyLanguagePackInstalled());
}

TEST_F(SodaInstallerImplChromeOSTest, SodaInstallError) {
  ASSERT_FALSE(IsSodaInstalled());
  ASSERT_FALSE(IsSodaDownloading());
  SetInstallError();
  Init();
  ASSERT_FALSE(IsSodaInstalled());
  ASSERT_TRUE(IsSodaDownloading());
  RunUntilIdle();
  ASSERT_FALSE(IsSodaInstalled());
  ASSERT_FALSE(IsSodaDownloading());
}

TEST_F(SodaInstallerImplChromeOSTest, LanguagePackError) {
  ASSERT_FALSE(IsLanguageInstalled(kEnglishLocale));
  ASSERT_FALSE(IsSodaDownloading());
  SetInstallError();
  Init();
  ASSERT_FALSE(IsLanguageInstalled(kEnglishLocale));
  ASSERT_TRUE(IsSodaDownloading());
  RunUntilIdle();
  ASSERT_FALSE(IsLanguageInstalled(kEnglishLocale));
  ASSERT_FALSE(IsSodaDownloading());
}

TEST_F(SodaInstallerImplChromeOSTest, InstallSodaForTesting) {
  ASSERT_FALSE(IsSodaInstalled());
  ASSERT_FALSE(IsSodaDownloading());
  ASSERT_FALSE(IsLanguageInstalled(kEnglishLocale));
  ASSERT_FALSE(IsSodaDownloading());

  // Install just the binary.
  GetInstance()->NotifySodaInstalledForTesting();
  ASSERT_FALSE(IsSodaDownloading());

  // Now install the language pack.
  GetInstance()->NotifySodaInstalledForTesting(kEnglishLocale);
  ASSERT_TRUE(IsSodaInstalled());
  ASSERT_FALSE(IsSodaDownloading());
  ASSERT_TRUE(IsLanguageInstalled(kEnglishLocale));
  ASSERT_FALSE(IsSodaDownloading());
}

TEST_F(SodaInstallerImplChromeOSTest, UninstallSodaForTesting) {
  Init();
  RunUntilIdle();
  ASSERT_TRUE(IsSodaInstalled());
  ASSERT_TRUE(IsLanguageInstalled(kEnglishLocale));
  GetInstance()->UninstallSodaForTesting();
  ASSERT_FALSE(IsSodaInstalled());
  ASSERT_FALSE(IsLanguageInstalled(kEnglishLocale));
}

TEST_F(SodaInstallerImplChromeOSTest, UninstallLanguage) {
  Init();
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return IsSodaInstalled() && IsLanguageInstalled(kEnglishLocale);
  }));

  // Uninstall the default locale.
  UninstallLanguage(kUsEnglishLocale);
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return !IsLanguageInstalled(kEnglishLocale); }));

  // Now do the same for a chinese locale which requires special treatment.
  InstallLanguage("zh-TW");
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return IsLanguageInstalled(speech::LanguageCode::kZhTw); }));
  UninstallLanguage("zh-TW");
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return !IsLanguageInstalled(speech::LanguageCode::kZhTw); }));
}

TEST_F(SodaInstallerImplChromeOSTest, SodaProgressForTesting) {
  ASSERT_FALSE(IsSodaInstalled());
  ASSERT_FALSE(IsSodaDownloading());
  ASSERT_FALSE(IsLanguageInstalled(kEnglishLocale));
  Init();
  GetInstance()->NotifySodaProgressForTesting(50);
  ASSERT_FALSE(IsSodaInstalled());
  ASSERT_FALSE(IsAnyLanguagePackInstalled());
  ASSERT_TRUE(IsSodaDownloading());
  RunUntilIdle();
}

TEST_F(SodaInstallerImplChromeOSTest, GetLanguagePath) {
  // Before installation, GetLanguagePath should return an empty path.
  ASSERT_TRUE(GetInstance()->GetLanguagePath(kUsEnglishLocale).empty());
  SetDlcInstallRootPath("/some/where");
  Init();
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return IsSodaInstalled() && IsLanguageInstalled(kEnglishLocale);
  }));
  // After installation, GetLanguagePath should return a non-empty path.
  ASSERT_FALSE(GetInstance()->GetLanguagePath(kUsEnglishLocale).empty());

  // Test for Chinese locale.
  ASSERT_TRUE(GetInstance()->GetLanguagePath("zh-TW").empty());
  InstallLanguage("zh-TW");
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return IsLanguageInstalled(speech::LanguageCode::kZhTw); }));
  ASSERT_FALSE(GetInstance()->GetLanguagePath("zh-TW").empty());
}

TEST_F(SodaInstallerImplChromeOSTest, GetLanguageDlcNameForLocale) {
  Init();
  EXPECT_FALSE(
      GetInstance()->GetLanguageDlcNameForLocale(kUsEnglishLocale).empty());
  EXPECT_FALSE(GetInstance()->GetLanguageDlcNameForLocale("zh-TW").empty());
}

// Pins the DLC each locale installs.
TEST_F(SodaInstallerImplChromeOSTest, DefaultLanguageDlcNames) {
  EXPECT_EQ(GetInstance()->GetLanguageDlcNameForLocale("en-US"),
            "libsoda-model-en-us-df24d2");
  EXPECT_EQ(GetInstance()->GetLanguageDlcNameForLocale("en-GB"),
            "libsoda-model-en-gb-df24d2");
  EXPECT_EQ(GetInstance()->GetLanguageDlcNameForLocale("es-ES"),
            "libsoda-model-es-es-df24d2");
  EXPECT_EQ(GetInstance()->GetLanguageDlcNameForLocale("es-US"),
            "libsoda-model-es-us-df24d2");
  EXPECT_EQ(GetInstance()->GetLanguageDlcNameForLocale("zh-TW"),
            "libsoda-model-zh-tw-df24d2");
  EXPECT_EQ(GetInstance()->GetLanguageDlcNameForLocale("cmn-Hant-TW"),
            "libsoda-model-zh-tw-df24d2");
  EXPECT_EQ(GetInstance()->GetLanguageDlcNameForLocale("zh-CN"),
            "libsoda-model-zh-cn-df24d2");
  // A bare language installs its default language pack.
  EXPECT_EQ(GetInstance()->GetLanguageDlcNameForLocale("de"),
            "libsoda-model-de-de-df24d2");
  EXPECT_EQ(GetInstance()->GetLanguageDlcNameForLocale("es"),
            "libsoda-model-es-es-df24d2");
}

// Pins the Conch DLC names.
TEST_F(SodaInstallerImplChromeOSTest, ConchLanguageDlcNames) {
  base::test::ScopedFeatureList scoped_feature_list_internal;
  scoped_feature_list_internal.InitAndEnableFeature(
      ::speech::kFeatureManagementCrosSodaConchLanguages);

  EXPECT_EQ(GetInstance()->GetLanguageDlcNameForLocale("en-US"),
            "libsoda-model-en-us-cnch24d3");
  EXPECT_EQ(GetInstance()->GetLanguageDlcNameForLocale("es-ES"),
            "libsoda-model-es-es-cnch24d3");
  EXPECT_EQ(GetInstance()->GetLanguageDlcNameForLocale("fr-CH"),
            "libsoda-model-fr-ch-cnch24d3");
  EXPECT_EQ(GetInstance()->GetLanguageDlcNameForLocale("da-DK"),
            "libsoda-model-da-dk-cnch24d3");
  // Chinese has no Conch pack and keeps the default one.
  EXPECT_EQ(GetInstance()->GetLanguageDlcNameForLocale("zh-TW"),
            "libsoda-model-zh-tw-df24d2");
}

// Every language pack's DLC id must be named after its locale, with and
// without the Conch languages, so that a mistyped id fails here instead of at
// install time.
TEST_F(SodaInstallerImplChromeOSTest, AvailableLanguagesHaveDlcs) {
  for (const bool conch : {false, true}) {
    SCOPED_TRACE(conch);
    base::test::ScopedFeatureList scoped_feature_list_internal;
    scoped_feature_list_internal.InitWithFeatureState(
        ::speech::kFeatureManagementCrosSodaConchLanguages, conch);
    for (const std::string& language : GetInstance()->GetAvailableLanguages()) {
      const std::string prefix =
          base::StrCat({"libsoda-model-", GetDlcLocale(language), "-"});
      EXPECT_THAT(GetInstance()->GetLanguageDlcNameForLocale(language),
                  ::testing::AnyOf(prefix + "df24d2", prefix + "cnch24d3"))
          << language;
    }
  }
}

// Every available ChromeOS language pack must round-trip through
// `GetLanguageCode()` and `GetLanguageName()`, and install under that same
// `LanguageCode` in `SodaInstallerImplChromeOS`, with and without Conch packs.
TEST_F(SodaInstallerImplChromeOSTest, AvailableLanguagesRoundTripLanguageCode) {
  for (const bool conch : {false, true}) {
    SCOPED_TRACE(conch);
    GetInstance()->UninstallSodaForTesting();
    base::test::ScopedFeatureList scoped_feature_list_internal;
    scoped_feature_list_internal.InitWithFeatureState(
        kFeatureManagementCrosSodaConchLanguages, conch);
    for (const std::string& language : GetInstance()->GetAvailableLanguages()) {
      const LanguageCode code = GetLanguageCode(language);
      ASSERT_NE(code, LanguageCode::kNone) << language;
      EXPECT_EQ(GetLanguageName(code), language);
      ASSERT_FALSE(IsLanguageInstalled(code)) << language;
      InstallLanguage(language);
      ASSERT_TRUE(base::test::RunUntil([&]() {
        return IsLanguageInstalled(code);
      })) << language;
    }
  }
}

TEST_F(SodaInstallerImplChromeOSTest, LanguagePackForTesting) {
  LanguageCode fr_fr = LanguageCode::kFrFr;
  ASSERT_FALSE(IsLanguageInstalled(fr_fr));
  Init();
  RunUntilIdle();
  ASSERT_FALSE(IsLanguageInstalled(fr_fr));
  GetInstance()->NotifySodaProgressForTesting(50, fr_fr);
  ASSERT_TRUE(GetInstance()->IsSodaDownloading(fr_fr));
  ASSERT_FALSE(IsLanguageInstalled(fr_fr));
  GetInstance()->NotifySodaInstalledForTesting(fr_fr);
  ASSERT_TRUE(IsLanguageInstalled(fr_fr));
}

TEST_F(SodaInstallerImplChromeOSTest, LanguagePackErrorForTesting) {
  LanguageCode fr_fr = LanguageCode::kFrFr;
  ASSERT_FALSE(IsLanguageInstalled(fr_fr));
  Init();
  RunUntilIdle();
  ASSERT_FALSE(IsLanguageInstalled(fr_fr));
  GetInstance()->NotifySodaProgressForTesting(50, fr_fr);
  ASSERT_TRUE(GetInstance()->IsSodaDownloading(fr_fr));
  ASSERT_FALSE(IsLanguageInstalled(fr_fr));
  GetInstance()->NotifySodaErrorForTesting(fr_fr);
  ASSERT_FALSE(IsLanguageInstalled(fr_fr));
  ASSERT_FALSE(GetInstance()->IsSodaDownloading(fr_fr));
}

TEST_F(SodaInstallerImplChromeOSTest, UninstallSodaAfterThirtyDays) {
  Init();
  RunUntilIdle();
  ASSERT_TRUE(IsSodaInstalled());
  // Turn off features that use SODA so that the uninstall timer can be set.
  SetDictationEnabled(false);
  SetLiveCaptionEnabled(false);
  SetHeadlessCaptionEnabled(false);
  SetProjectorCreationFlowEnabled(false);
  SetUninstallTimer();
  ASSERT_TRUE(IsSodaInstalled());
  // If 30 days pass without the uninstall time being pushed, SODA will be
  // uninstalled the next time Init() is called.
  // Set SodaInstaller initialized state to false to mimic a browser shutdown.
  SetSodaInstallerInitialized(false);
  FastForwardBy(kSodaUninstallTime);
  ASSERT_TRUE(IsSodaInstalled());
  // The uninstallation process doesn't start until Init() is called again.
  Init();
  RunUntilIdle();
  ASSERT_FALSE(IsSodaInstalled());
}

TEST_F(SodaInstallerImplChromeOSTest, ReinstallSoda) {
  Init();
  RunUntilIdle();
  ASSERT_TRUE(IsSodaInstalled());
  // Turn off features that use SODA so that the uninstall timer can be set.
  SetDictationEnabled(false);
  SetLiveCaptionEnabled(false);
  SetHeadlessCaptionEnabled(false);
  SetProjectorCreationFlowEnabled(false);
  SetUninstallTimer();
  ASSERT_TRUE(IsSodaInstalled());
  // If 30 days pass without the uninstall time being pushed, SODA will be
  // uninstalled the next time Init() is called.
  // Set SodaInstaller initialized state to false to mimic a browser shutdown.
  SetSodaInstallerInitialized(false);
  FastForwardBy(kSodaUninstallTime);
  ASSERT_TRUE(IsSodaInstalled());
  // The uninstallation process doesn't start until Init() is called again.
  Init();
  RunUntilIdle();
  ASSERT_FALSE(IsSodaInstalled());
  // Enable live caption and reinstall SODA.
  SetLiveCaptionEnabled(true);
  Init();
  RunUntilIdle();
  ASSERT_TRUE(IsSodaInstalled());
}

// Tests that SODA stays installed if thirty days pass and a feature using SODA
// is enabled.
TEST_F(SodaInstallerImplChromeOSTest,
       SodaStaysInstalledAfterThirtyDaysIfFeatureEnabled) {
  Init();
  RunUntilIdle();
  ASSERT_TRUE(IsSodaInstalled());
  // Turn off Dictation, but keep live caption enabled. This should prevent
  // SODA from automatically uninstalling.
  SetDictationEnabled(false);
  SetUninstallTimer();
  ASSERT_TRUE(IsSodaInstalled());
  // Set SodaInstaller initialized state to false to mimic a browser shutdown.
  SetSodaInstallerInitialized(false);
  FastForwardBy(kSodaUninstallTime);
  ASSERT_TRUE(IsSodaInstalled());
  Init();
  RunUntilIdle();
  ASSERT_TRUE(IsSodaInstalled());
}

TEST_F(SodaInstallerImplChromeOSTest,
       UninstallRegionalLanguageAndSodaAfterThirtyDays) {
  base::HistogramTester histogram_tester;
  Init();
  InstallLanguage("en-GB");
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return IsSodaInstalled() && IsLanguageInstalled(LanguageCode::kEnGb);
  }));
  EXPECT_TRUE(pref_service()
                  .GetDict(prefs::kSodaRegionalScheduledDeletionTimes)
                  .contains("en-GB"));
  EXPECT_THAT(GetExistingDlcIds(), testing::UnorderedElementsAre(
                                       "libsoda", "libsoda-model-en-us-df24d2",
                                       "libsoda-model-en-gb-df24d2"));

  DisableAllSodaFeatures();
  SetUninstallTimer("en-US");
  SetUninstallTimer("en-GB");
  // Add an orphan regional timer entry not in `kSodaRegisteredLanguagePacks` so
  // `UnregisterLanguages()` clearing the dict during `UninstallSoda()` is
  // exercised.
  SetUninstallTimer("fr-CA");
  EXPECT_TRUE(WasSodaUsedRecently());

  // Once the 30-day window elapses, both packs, libsoda, and any orphan
  // regional timer entries are cleared.
  SetSodaInstallerInitialized(false);
  FastForwardBy(kSodaUninstallTime);
  Init();
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return !GetInstance()->IsSodaBinaryInstalled() &&
           !IsLanguageInstalled(kEnglishLocale) &&
           !IsLanguageInstalled(LanguageCode::kEnGb);
  }));

  EXPECT_TRUE(GetExistingDlcIds().empty());
  EXPECT_TRUE(
      pref_service().GetList(prefs::kSodaRegisteredLanguagePacks).empty());
  EXPECT_TRUE(pref_service()
                  .GetDict(prefs::kSodaRegionalScheduledDeletionTimes)
                  .empty());
  EXPECT_FALSE(WasSodaUsedRecently());
  histogram_tester.ExpectBucketCount(
      GetUninstalledDueToExpirationMetricForLanguage("en-GB"), true, 1);

  // Reinstalling the expired regional pack records the redownload metric and
  // schedules a fresh deletion timer.
  SetDictationEnabled(true);
  InstallLanguage("en-GB");
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return IsLanguageInstalled(LanguageCode::kEnGb); }));
  EXPECT_TRUE(pref_service()
                  .GetDict(prefs::kSodaRegionalScheduledDeletionTimes)
                  .contains("en-GB"));
  histogram_tester.ExpectBucketCount(
      GetRedownloadedAfterExpirationMetricForLanguage("en-GB"), true, 1);
}

TEST_F(SodaInstallerImplChromeOSTest,
       RegionalLanguageKeptWhileUsedRecentlyAndExpiresLater) {
  Init();
  InstallLanguage("en-GB");
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return IsSodaInstalled() && IsLanguageInstalled(LanguageCode::kEnGb);
  }));

  DisableAllSodaFeatures();
  FastForwardBy(kSodaUninstallTime / 2);
  // Refresh only the regional pack's timer using lowercase input to verify
  // case-insensitive canonicalization to the "en-GB" dict key.
  const base::Time expected_en_gb_deletion_time =
      base::Time::Now() + kSodaUninstallTime;
  SetUninstallTimer("en-gb");
  const base::DictValue& regional_times =
      pref_service().GetDict(prefs::kSodaRegionalScheduledDeletionTimes);
  EXPECT_EQ(regional_times.size(), 1u);
  EXPECT_EQ(base::ValueToTime(regional_times.Find("en-GB")),
            expected_en_gb_deletion_time);

  // At day 30, en-US expires while en-GB keeps SODA alive.
  SetSodaInstallerInitialized(false);
  FastForwardBy(kSodaUninstallTime / 2);
  Init();
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return GetInstance()->IsSodaBinaryInstalled() &&
           !IsLanguageInstalled(kEnglishLocale) &&
           IsLanguageInstalled(LanguageCode::kEnGb);
  }));

  EXPECT_TRUE(WasSodaUsedRecently());
  EXPECT_EQ(pref_service().GetList(prefs::kSodaRegisteredLanguagePacks),
            MakeLanguageList({"en-GB"}));
  EXPECT_EQ(GetScheduledDeletionTime("en-GB"), expected_en_gb_deletion_time);

  // At day 45, en-GB's deletion window elapses and en-GB and libsoda uninstall.
  SetSodaInstallerInitialized(false);
  FastForwardBy(kSodaUninstallTime / 2);
  Init();
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return !GetInstance()->IsSodaBinaryInstalled() &&
           !IsLanguageInstalled(LanguageCode::kEnGb);
  }));

  EXPECT_TRUE(GetExistingDlcIds().empty());
  EXPECT_TRUE(
      pref_service().GetList(prefs::kSodaRegisteredLanguagePacks).empty());
  EXPECT_TRUE(pref_service()
                  .GetDict(prefs::kSodaRegionalScheduledDeletionTimes)
                  .empty());
  EXPECT_FALSE(WasSodaUsedRecently());
}

TEST_F(SodaInstallerImplChromeOSTest,
       PreexistingRegionalLanguageWithoutTimerGetsSeededAndExpires) {
  DisableAllSodaFeatures();
  pref_service().SetList(prefs::kSodaRegisteredLanguagePacks,
                         MakeLanguageList({"en-GB"}));
  ASSERT_TRUE(pref_service()
                  .GetDict(prefs::kSodaRegionalScheduledDeletionTimes)
                  .empty());

  // First Init() seeds a 30-day timer instead of leaving the pack stuck
  // indefinitely or uninstalling it immediately on upgrade.
  const base::Time expected_deletion_time =
      base::Time::Now() + kSodaUninstallTime;
  Init();
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return GetInstance()->IsSodaBinaryInstalled() &&
           IsLanguageInstalled(LanguageCode::kEnGb);
  }));

  const base::Value* seeded_time =
      pref_service()
          .GetDict(prefs::kSodaRegionalScheduledDeletionTimes)
          .Find("en-GB");
  ASSERT_NE(seeded_time, nullptr);
  EXPECT_EQ(base::ValueToTime(seeded_time), expected_deletion_time);
  EXPECT_TRUE(WasSodaUsedRecently());

  // Once the seeded 30-day window elapses, both en-GB and libsoda uninstall.
  SetSodaInstallerInitialized(false);
  FastForwardBy(kSodaUninstallTime);
  Init();
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return !GetInstance()->IsSodaBinaryInstalled() &&
           !IsLanguageInstalled(LanguageCode::kEnGb);
  }));

  EXPECT_TRUE(GetExistingDlcIds().empty());
  EXPECT_TRUE(
      pref_service().GetList(prefs::kSodaRegisteredLanguagePacks).empty());
  EXPECT_TRUE(pref_service()
                  .GetDict(prefs::kSodaRegionalScheduledDeletionTimes)
                  .empty());
  EXPECT_FALSE(WasSodaUsedRecently());
}

TEST_F(SodaInstallerImplChromeOSTest,
       UninstallRegionalLanguageClearsScheduledDeletionTime) {
  Init();
  InstallLanguage("en-GB");
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return IsSodaInstalled() && IsLanguageInstalled(LanguageCode::kEnGb);
  }));
  ASSERT_TRUE(pref_service()
                  .GetDict(prefs::kSodaRegionalScheduledDeletionTimes)
                  .contains("en-GB"));

  // Non-regional and unsupported locales do not write to the regional dict.
  SetUninstallTimer("en-US");
  SetUninstallTimer("xx-YY");
  EXPECT_EQ(
      pref_service().GetDict(prefs::kSodaRegionalScheduledDeletionTimes).size(),
      1u);

  UninstallLanguage("en-GB");
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return !IsLanguageInstalled(LanguageCode::kEnGb); }));
  EXPECT_TRUE(pref_service()
                  .GetDict(prefs::kSodaRegionalScheduledDeletionTimes)
                  .empty());

  // Uninstalling a regional locale that has a timer entry but is not in
  // `kSodaRegisteredLanguagePacks` still clears the dict entry.
  SetUninstallTimer("fr-CA");
  ASSERT_TRUE(pref_service()
                  .GetDict(prefs::kSodaRegionalScheduledDeletionTimes)
                  .contains("fr-CA"));
  UninstallLanguage("fr-CA");
  EXPECT_TRUE(pref_service()
                  .GetDict(prefs::kSodaRegionalScheduledDeletionTimes)
                  .empty());
}

TEST_F(SodaInstallerImplChromeOSTest,
       HandlesNonCanonicalCaseRegionalLanguageEntry) {
  base::HistogramTester histogram_tester;
  SetDlcInstallRootPath("/some/where");
  pref_service().SetList(prefs::kSodaRegisteredLanguagePacks,
                         MakeLanguageList({"en-gb"}));
  Init();
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return GetInstance()->IsSodaBinaryInstalled() &&
           IsLanguageInstalled(LanguageCode::kEnGb);
  }));
  EXPECT_FALSE(GetInstance()->GetLanguagePath("en-gb").empty());
  EXPECT_EQ(GetInstance()->GetLanguageDlcNameForLocale("en-gb"),
            "libsoda-model-en-gb-df24d2");
  EXPECT_TRUE(pref_service()
                  .GetDict(prefs::kSodaRegionalScheduledDeletionTimes)
                  .contains("en-GB"));

  DisableAllSodaFeatures();
  SetSodaInstallerInitialized(false);
  FastForwardBy(kSodaUninstallTime);
  Init();
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return !GetInstance()->IsSodaBinaryInstalled() &&
           !IsLanguageInstalled(LanguageCode::kEnGb);
  }));

  EXPECT_TRUE(
      pref_service().GetList(prefs::kSodaRegisteredLanguagePacks).empty());
  EXPECT_TRUE(pref_service()
                  .GetDict(prefs::kSodaRegionalScheduledDeletionTimes)
                  .empty());
  EXPECT_TRUE(GetExistingDlcIds().empty());
  histogram_tester.ExpectBucketCount(
      GetUninstalledDueToExpirationMetricForLanguage("en-GB"), true, 1);
}

TEST_F(SodaInstallerImplChromeOSTest,
       RegionalAutoUninstallKillSwitchDisablesTrackingAndSeed) {
  base::test::ScopedFeatureList disabled_feature;
  disabled_feature.InitAndDisableFeature(kCrosSodaRegionalAutoUninstall);

  DisableAllSodaFeatures();
  pref_service().SetList(prefs::kSodaRegisteredLanguagePacks,
                         MakeLanguageList({"en-GB"}));

  SetUninstallTimer("en-GB");
  EXPECT_TRUE(pref_service()
                  .GetDict(prefs::kSodaRegionalScheduledDeletionTimes)
                  .empty());

  Init();
  EXPECT_TRUE(pref_service()
                  .GetDict(prefs::kSodaRegionalScheduledDeletionTimes)
                  .empty());
  EXPECT_FALSE(WasSodaUsedRecently());
  EXPECT_FALSE(GetInstance()->IsSodaBinaryInstalled());
  EXPECT_EQ(pref_service().GetList(prefs::kSodaRegisteredLanguagePacks),
            MakeLanguageList({"en-GB"}));
}

TEST_F(SodaInstallerImplChromeOSTest, GraceWindowInitDoesNotExtendTimers) {
  Init();
  InstallLanguage("en-GB");
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return IsSodaInstalled() && IsLanguageInstalled(LanguageCode::kEnGb);
  }));

  DisableAllSodaFeatures();
  const base::Time expected_deletion_time =
      base::Time::Now() + kSodaUninstallTime;
  SetUninstallTimer("en-US");
  SetUninstallTimer("en-GB");

  // Session restart mid-window remounts both packs without pushing back their
  // scheduled deletion times.
  GetInstance()->UninstallSodaForTesting();
  ASSERT_FALSE(GetInstance()->IsSodaBinaryInstalled());
  ASSERT_FALSE(IsLanguageInstalled(kEnglishLocale));
  ASSERT_FALSE(IsLanguageInstalled(LanguageCode::kEnGb));
  FastForwardBy(kSodaUninstallTime / 2);
  Init();
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return IsSodaInstalled() && IsLanguageInstalled(LanguageCode::kEnGb);
  }));
  EXPECT_EQ(GetScheduledDeletionTime("en-US"), expected_deletion_time);
  EXPECT_EQ(GetScheduledDeletionTime("en-GB"), expected_deletion_time);

  // Remaining half of the original 30-day window elapses and both packs and
  // libsoda uninstall.
  SetSodaInstallerInitialized(false);
  FastForwardBy(kSodaUninstallTime / 2);
  Init();
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return !GetInstance()->IsSodaBinaryInstalled() &&
           !IsLanguageInstalled(kEnglishLocale) &&
           !IsLanguageInstalled(LanguageCode::kEnGb);
  }));

  EXPECT_TRUE(GetExistingDlcIds().empty());
  EXPECT_TRUE(
      pref_service().GetList(prefs::kSodaRegisteredLanguagePacks).empty());
  EXPECT_TRUE(pref_service()
                  .GetDict(prefs::kSodaRegionalScheduledDeletionTimes)
                  .empty());
  EXPECT_FALSE(WasSodaUsedRecently());
}

TEST_F(SodaInstallerImplChromeOSTest,
       GraceWindowSkipsUntimedDefaultEnUsAndCleansUpOnLastExpiration) {
  base::HistogramTester histogram_tester;
  DisableAllSodaFeatures();
  // `kSodaRegisteredLanguagePacks` defaults to `["en-US"]` with no deletion
  // timer.
  ASSERT_EQ(pref_service().GetList(prefs::kSodaRegisteredLanguagePacks),
            MakeLanguageList({"en-US"}));
  ASSERT_TRUE(GetScheduledDeletionTime("en-US").is_null());

  // On-demand consumer (such as Recorder) installs French without enabling any
  // feature in `IsAnyFeatureUsingSodaEnabled()`.
  const base::Time expected_fr_deletion_time =
      base::Time::Now() + kSodaUninstallTime;
  InstallSoda();
  InstallLanguage("fr-FR");
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return GetInstance()->IsSodaBinaryInstalled() &&
           IsLanguageInstalled(LanguageCode::kFrFr);
  }));
  EXPECT_FALSE(IsLanguageInstalled(kEnglishLocale));
  EXPECT_THAT(
      GetExistingDlcIds(),
      testing::UnorderedElementsAre("libsoda", "libsoda-model-fr-fr-df24d2"));

  // Mid-window restart remounts `fr-FR` without extending its timer or
  // downloading the untimed default `en-US` pack.
  GetInstance()->UninstallSodaForTesting();
  ASSERT_FALSE(GetInstance()->IsSodaBinaryInstalled());
  ASSERT_FALSE(IsLanguageInstalled(LanguageCode::kFrFr));
  FastForwardBy(kSodaUninstallTime / 2);
  Init();
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return GetInstance()->IsSodaBinaryInstalled() &&
           IsLanguageInstalled(LanguageCode::kFrFr);
  }));
  EXPECT_FALSE(IsLanguageInstalled(kEnglishLocale));
  EXPECT_TRUE(GetScheduledDeletionTime("en-US").is_null());
  EXPECT_EQ(GetScheduledDeletionTime("fr-FR"), expected_fr_deletion_time);
  EXPECT_THAT(
      GetExistingDlcIds(),
      testing::UnorderedElementsAre("libsoda", "libsoda-model-fr-fr-df24d2"));

  // At day 30, `fr-FR` expires, the untimed default `en-US` entry is cleared
  // without recording an expiration metric for `en-US`, and `libsoda`
  // uninstalls.
  SetSodaInstallerInitialized(false);
  FastForwardBy(kSodaUninstallTime / 2);
  Init();
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return !GetInstance()->IsSodaBinaryInstalled() &&
           !IsLanguageInstalled(LanguageCode::kFrFr);
  }));

  EXPECT_TRUE(GetExistingDlcIds().empty());
  EXPECT_TRUE(
      pref_service().GetList(prefs::kSodaRegisteredLanguagePacks).empty());
  EXPECT_FALSE(WasSodaUsedRecently());
  histogram_tester.ExpectBucketCount(
      GetUninstalledDueToExpirationMetricForLanguage("fr-FR"), true, 1);
  histogram_tester.ExpectTotalCount(
      GetUninstalledDueToExpirationMetricForLanguage("en-US"), 0);
}

TEST_F(SodaInstallerImplChromeOSTest,
       GraceWindowKeepsOtherTimedPackAliveWhileUntimedDefaultPresent) {
  DisableAllSodaFeatures();
  InstallSoda();
  InstallLanguage("fr-FR");
  InstallLanguage("es-ES");
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return GetInstance()->IsSodaBinaryInstalled() &&
           IsLanguageInstalled(LanguageCode::kFrFr) &&
           IsLanguageInstalled(LanguageCode::kEsEs);
  }));

  // Refresh `es-ES` at day 15 so it outlives `fr-FR` by 15 days.
  FastForwardBy(kSodaUninstallTime / 2);
  const base::Time expected_es_deletion_time =
      base::Time::Now() + kSodaUninstallTime;
  SetUninstallTimer("es-ES");

  // At day 30, `fr-FR` expires while `es-ES` is remounted and keeps `libsoda`
  // alive, and untimed `en-US` is still not downloaded.
  GetInstance()->UninstallSodaForTesting();
  ASSERT_FALSE(GetInstance()->IsSodaBinaryInstalled());
  ASSERT_FALSE(IsLanguageInstalled(LanguageCode::kEsEs));
  FastForwardBy(kSodaUninstallTime / 2);
  Init();
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return GetInstance()->IsSodaBinaryInstalled() &&
           !IsLanguageInstalled(LanguageCode::kFrFr) &&
           IsLanguageInstalled(LanguageCode::kEsEs);
  }));
  EXPECT_FALSE(IsLanguageInstalled(kEnglishLocale));
  EXPECT_EQ(GetScheduledDeletionTime("es-ES"), expected_es_deletion_time);
  EXPECT_THAT(
      GetExistingDlcIds(),
      testing::UnorderedElementsAre("libsoda", "libsoda-model-es-es-df24d2"));

  // At day 45, `es-ES` expires, untimed `en-US` is cleared, and `libsoda`
  // uninstalls.
  SetSodaInstallerInitialized(false);
  FastForwardBy(kSodaUninstallTime / 2);
  Init();
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return !GetInstance()->IsSodaBinaryInstalled() &&
           !IsLanguageInstalled(LanguageCode::kEsEs);
  }));

  EXPECT_TRUE(GetExistingDlcIds().empty());
  EXPECT_TRUE(
      pref_service().GetList(prefs::kSodaRegisteredLanguagePacks).empty());
  EXPECT_FALSE(WasSodaUsedRecently());
}

TEST_F(SodaInstallerImplChromeOSTest,
       GraceWindowDoesNotDropUntimedRegionalPackWhenRegionalKillSwitchOff) {
  base::test::ScopedFeatureList disabled_regional;
  disabled_regional.InitAndDisableFeature(kCrosSodaRegionalAutoUninstall);

  DisableAllSodaFeatures();
  pref_service().SetList(prefs::kSodaRegisteredLanguagePacks,
                         MakeLanguageList({"en-GB"}));
  InstallSoda();
  InstallLanguage("fr-FR");
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return GetInstance()->IsSodaBinaryInstalled() &&
           IsLanguageInstalled(LanguageCode::kFrFr);
  }));

  // When `fr-FR` expires, the untimed regional `en-GB` entry is preserved
  // because `kCrosSodaRegionalAutoUninstall` is disabled.
  SetSodaInstallerInitialized(false);
  FastForwardBy(kSodaUninstallTime);
  Init();
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return !IsLanguageInstalled(LanguageCode::kFrFr); }));

  EXPECT_TRUE(GetInstance()->IsSodaBinaryInstalled());
  EXPECT_EQ(pref_service().GetList(prefs::kSodaRegisteredLanguagePacks),
            MakeLanguageList({"en-GB"}));
}

TEST_F(SodaInstallerImplChromeOSTest,
       GraceWindowCleanupKillSwitchRestoresLegacyRearming) {
  base::test::ScopedFeatureList disabled_cleanup;
  disabled_cleanup.InitAndDisableFeature(kCrosSodaGraceWindowCleanup);

  Init();
  ASSERT_TRUE(base::test::RunUntil([&]() { return IsSodaInstalled(); }));

  DisableAllSodaFeatures();
  SetUninstallTimer("en-US");

  // With the kill switch disabled, mid-window `Init()` re-arms the timer to
  // 30 days from day 15.
  SetSodaInstallerInitialized(false);
  FastForwardBy(kSodaUninstallTime / 2);
  const base::Time expected_rearmed_time =
      base::Time::Now() + kSodaUninstallTime;
  Init();
  ASSERT_TRUE(base::test::RunUntil([&]() { return IsSodaInstalled(); }));
  EXPECT_EQ(GetScheduledDeletionTime("en-US"), expected_rearmed_time);

  // At day 30, SODA stays installed because the timer was pushed to day 45.
  SetSodaInstallerInitialized(false);
  FastForwardBy(kSodaUninstallTime / 2);
  Init();
  ASSERT_TRUE(base::test::RunUntil([&]() { return IsSodaInstalled(); }));
}

TEST_F(SodaInstallerImplChromeOSTest,
       GraceWindowCleanupKillSwitchPreservesUntimedDefaultOnExpiration) {
  base::test::ScopedFeatureList disabled_cleanup;
  disabled_cleanup.InitAndDisableFeature(kCrosSodaGraceWindowCleanup);

  DisableAllSodaFeatures();
  InstallSoda();
  InstallLanguage("fr-FR");
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return GetInstance()->IsSodaBinaryInstalled() &&
           IsLanguageInstalled(LanguageCode::kFrFr);
  }));

  // With the kill switch disabled, expiring `fr-FR` leaves the untimed default
  // `en-US` entry registered so `libsoda` is not uninstalled.
  SetSodaInstallerInitialized(false);
  FastForwardBy(kSodaUninstallTime);
  Init();
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return !IsLanguageInstalled(LanguageCode::kFrFr); }));

  EXPECT_TRUE(GetInstance()->IsSodaBinaryInstalled());
  EXPECT_EQ(pref_service().GetList(prefs::kSodaRegisteredLanguagePacks),
            MakeLanguageList({"en-US"}));
}

TEST_F(SodaInstallerImplChromeOSTest,
       GraceWindowReclaimsPreviouslyLeakedUntimedDefaultAfterPriorExpiration) {
  DisableAllSodaFeatures();
  InstallSoda();
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return GetInstance()->IsSodaBinaryInstalled(); }));
  // Simulate a device whose last timed pack expired on an earlier milestone,
  // leaving the untimed default `en-US` entry and `libsoda` on disk.
  pref_service().SetList(prefs::kSodaLanguagePacksRemovedDueToExpiration,
                         MakeLanguageList({"fr-FR"}));
  ASSERT_EQ(pref_service().GetList(prefs::kSodaRegisteredLanguagePacks),
            MakeLanguageList({"en-US"}));
  ASSERT_TRUE(GetScheduledDeletionTime("en-US").is_null());

  Init();
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return !GetInstance()->IsSodaBinaryInstalled(); }));

  EXPECT_TRUE(GetExistingDlcIds().empty());
  EXPECT_TRUE(
      pref_service().GetList(prefs::kSodaRegisteredLanguagePacks).empty());

  // Subsequent restarts are a no-op once the untimed default is cleared.
  SetSodaInstallerInitialized(false);
  Init();
  EXPECT_FALSE(GetInstance()->IsSodaBinaryInstalled());
  EXPECT_TRUE(GetExistingDlcIds().empty());
}

TEST_F(SodaInstallerImplChromeOSTest,
       GraceWindowSeedsUntimedRegionalPackAndClearsBothWithDefaultEnUs) {
  DisableAllSodaFeatures();
  pref_service().SetList(prefs::kSodaRegisteredLanguagePacks,
                         MakeLanguageList({"en-GB", "en-US"}));
  ASSERT_TRUE(GetScheduledDeletionTime("en-GB").is_null());
  ASSERT_TRUE(GetScheduledDeletionTime("en-US").is_null());

  // First `Init()` seeds a 30-day timer for `en-GB` and mounts it while
  // leaving untimed `en-US` null and uninstalled.
  const base::Time expected_en_gb_deletion_time =
      base::Time::Now() + kSodaUninstallTime;
  Init();
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return GetInstance()->IsSodaBinaryInstalled() &&
           IsLanguageInstalled(LanguageCode::kEnGb);
  }));
  EXPECT_EQ(GetScheduledDeletionTime("en-GB"), expected_en_gb_deletion_time);
  EXPECT_TRUE(GetScheduledDeletionTime("en-US").is_null());
  EXPECT_FALSE(IsLanguageInstalled(kEnglishLocale));
  EXPECT_THAT(
      GetExistingDlcIds(),
      testing::UnorderedElementsAre("libsoda", "libsoda-model-en-gb-df24d2"));

  // At day 30, `en-GB` expires, untimed `en-US` is cleared, and `libsoda`
  // uninstalls.
  SetSodaInstallerInitialized(false);
  FastForwardBy(kSodaUninstallTime);
  Init();
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return !GetInstance()->IsSodaBinaryInstalled() &&
           !IsLanguageInstalled(LanguageCode::kEnGb);
  }));

  EXPECT_TRUE(GetExistingDlcIds().empty());
  EXPECT_TRUE(
      pref_service().GetList(prefs::kSodaRegisteredLanguagePacks).empty());
  EXPECT_TRUE(pref_service()
                  .GetDict(prefs::kSodaRegionalScheduledDeletionTimes)
                  .empty());
  EXPECT_FALSE(WasSodaUsedRecently());
}

TEST_F(SodaInstallerImplChromeOSTest,
       GraceWindowPreservesUntimedDefaultAndUnsupportedEntryAfterExpiration) {
  DisableAllSodaFeatures();
  pref_service().SetList(prefs::kSodaRegisteredLanguagePacks,
                         MakeLanguageList({"en-US", "unsupported"}));
  const base::Time expected_fr_deletion_time =
      base::Time::Now() + kSodaUninstallTime;
  InstallSoda();
  InstallLanguage("fr-FR");
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return GetInstance()->IsSodaBinaryInstalled() &&
           IsLanguageInstalled(LanguageCode::kFrFr);
  }));
  ASSERT_EQ(pref_service().GetList(prefs::kSodaRegisteredLanguagePacks),
            MakeLanguageList({"en-US", "unsupported", "fr-FR"}));
  ASSERT_TRUE(GetScheduledDeletionTime("en-US").is_null());
  ASSERT_TRUE(GetScheduledDeletionTime("unsupported").is_null());

  // Mid-window restart mounts only timed `fr-FR` and skips untimed `en-US` and
  // `unsupported`.
  GetInstance()->UninstallSodaForTesting();
  ASSERT_FALSE(GetInstance()->IsSodaBinaryInstalled());
  ASSERT_FALSE(IsLanguageInstalled(LanguageCode::kFrFr));
  FastForwardBy(kSodaUninstallTime / 2);
  Init();
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return GetInstance()->IsSodaBinaryInstalled() &&
           IsLanguageInstalled(LanguageCode::kFrFr);
  }));
  EXPECT_FALSE(IsLanguageInstalled(kEnglishLocale));
  EXPECT_EQ(GetScheduledDeletionTime("fr-FR"), expected_fr_deletion_time);

  // At day 30, `fr-FR` is removed while `en-US` and `unsupported` stay
  // registered with null deletion times.
  SetSodaInstallerInitialized(false);
  FastForwardBy(kSodaUninstallTime / 2);
  Init();
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return !IsLanguageInstalled(LanguageCode::kFrFr); }));

  EXPECT_TRUE(GetInstance()->IsSodaBinaryInstalled());
  EXPECT_THAT(GetExistingDlcIds(), testing::UnorderedElementsAre("libsoda"));
  EXPECT_EQ(pref_service().GetList(prefs::kSodaRegisteredLanguagePacks),
            MakeLanguageList({"en-US", "unsupported"}));
  EXPECT_TRUE(GetScheduledDeletionTime("en-US").is_null());
  EXPECT_TRUE(GetScheduledDeletionTime("unsupported").is_null());
  EXPECT_FALSE(WasSodaUsedRecently());
}

TEST_F(SodaInstallerImplChromeOSTest,
       GraceWindowClearsUnavailableConchPackAndDefaultEnUsOnExpiration) {
  base::test::ScopedFeatureList disabled_conch;
  disabled_conch.InitAndDisableFeature(
      kFeatureManagementCrosSodaConchLanguages);

  DisableAllSodaFeatures();
  pref_service().SetList(prefs::kSodaRegisteredLanguagePacks,
                         MakeLanguageList({"da-DK", "en-US"}));
  const base::Time expected_fr_deletion_time =
      base::Time::Now() + kSodaUninstallTime;
  InstallSoda();
  InstallLanguage("fr-FR");
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return GetInstance()->IsSodaBinaryInstalled() &&
           IsLanguageInstalled(LanguageCode::kFrFr);
  }));
  ASSERT_EQ(pref_service().GetList(prefs::kSodaRegisteredLanguagePacks),
            MakeLanguageList({"da-DK", "en-US", "fr-FR"}));
  ASSERT_TRUE(GetScheduledDeletionTime("da-DK").is_null());
  ASSERT_TRUE(GetScheduledDeletionTime("en-US").is_null());

  // Mid-window restart mounts only timed `fr-FR` without attempting to install
  // unavailable `da-DK` or untimed `en-US`.
  GetInstance()->UninstallSodaForTesting();
  ASSERT_FALSE(GetInstance()->IsSodaBinaryInstalled());
  ASSERT_FALSE(IsLanguageInstalled(LanguageCode::kFrFr));
  FastForwardBy(kSodaUninstallTime / 2);
  Init();
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return GetInstance()->IsSodaBinaryInstalled() &&
           IsLanguageInstalled(LanguageCode::kFrFr);
  }));
  EXPECT_FALSE(IsLanguageInstalled(kEnglishLocale));
  EXPECT_EQ(GetScheduledDeletionTime("fr-FR"), expected_fr_deletion_time);

  // At day 30, `fr-FR` expires, unavailable `da-DK` is unregistered, untimed
  // `en-US` is cleared, and `libsoda` uninstalls.
  SetSodaInstallerInitialized(false);
  FastForwardBy(kSodaUninstallTime / 2);
  Init();
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return !GetInstance()->IsSodaBinaryInstalled() &&
           !IsLanguageInstalled(LanguageCode::kFrFr);
  }));

  EXPECT_TRUE(GetExistingDlcIds().empty());
  EXPECT_TRUE(
      pref_service().GetList(prefs::kSodaRegisteredLanguagePacks).empty());
  EXPECT_FALSE(WasSodaUsedRecently());
}

}  // namespace speech
