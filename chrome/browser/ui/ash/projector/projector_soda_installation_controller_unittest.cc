// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/ash/projector/projector_soda_installation_controller.h"

#include "ash/constants/ash_features.h"
#include "ash/constants/ash_pref_names.h"
#include "ash/public/cpp/locale_update_controller.h"
#include "ash/public/cpp/projector/projector_controller.h"
#include "ash/public/cpp/projector/projector_new_screencast_precondition.h"
#include "ash/public/cpp/projector/speech_recognition_availability.h"
#include "ash/public/cpp/test/mock_projector_client.h"
#include "ash/test/ash_test_helper.h"
#include "ash/webui/projector_app/test/mock_app_client.h"
#include "base/check_deref.h"
#include "base/functional/bind.h"
#include "base/i18n/tag_converters.h"
#include "base/test/scoped_feature_list.h"
#include "chrome/browser/ash/login/test/chrome_user_session_test_environment_delegate.h"
#include "chrome/browser/global_features.h"
#include "chrome/browser/speech/speech_recognition_recognizer_client_impl.h"
#include "chrome/test/base/chrome_ash_test_base.h"
#include "chrome/test/base/testing_browser_process.h"
#include "components/account_id/account_id_literal.h"
#include "components/application_locale_storage/application_locale_storage.h"
#include "components/prefs/pref_service.h"
#include "components/session_manager/test/user_session_test_environment.h"
#include "components/soda/constants.h"
#include "components/soda/mock_soda_installer.h"
#include "components/soda/soda_installer.h"
#include "components/user_manager/user.h"
#include "components/user_manager/user_manager.h"
#include "google_apis/gaia/gaia_id.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace ash {

namespace {

const char kEnglishLocale[] = "en-US";
const char kNonEnglishLocale[] = "fr";

constexpr auto kAccountId =
    AccountIdLiteral::FromUserEmailGaiaId("test-user@example.com",
                                          GaiaId::Literal("1234567890"));

inline void SetLocale(const std::string& locale) {
  TestingBrowserProcess::GetGlobal()
      ->GetFeatures()
      ->application_locale_storage()
      ->SetTag(base::i18n::GetLanguageTagFromString(locale).value());
  LocaleUpdateController::Get()->OnLocaleChanged();
}

}  // namespace

class ProjectorSodaInstallationControllerTest : public ChromeAshTestBase {
 public:
  ProjectorSodaInstallationControllerTest() {
    // TODO: dorianbrandon - Remove finch flag from disabled list.
    scoped_feature_list_.InitWithFeatures(
        {features::kOnDeviceSpeechRecognition},
        {features::kForceEnableServerSideSpeechRecognition,
         features::kInternalServerSideSpeechRecognitionUSMModelFinch});
  }
  ProjectorSodaInstallationControllerTest(
      const ProjectorSodaInstallationControllerTest&) = delete;
  ProjectorSodaInstallationControllerTest& operator=(
      const ProjectorSodaInstallationControllerTest&) = delete;
  ~ProjectorSodaInstallationControllerTest() override = default;

  // ChromeAshTestBase:
  void SetUpInitParams(AshTestHelper::InitParams& init_params) override {
    ChromeAshTestBase::SetUpInitParams(init_params);
    init_params.users.clear();
    init_params.user_session_test_environment_delegate =
        std::make_unique<test::ChromeUserSessionTestEnvironmentDelegate>(
            TestingBrowserProcess::GetGlobal());
  }

  void SetUp() override {
    ChromeAshTestBase::SetUp();

    ASSERT_TRUE(
        ash_test_helper()->user_session_test_environment().AddRegularUser(
            kAccountId));
    ash_test_helper()->user_session_test_environment().LogIn(kAccountId);
    SimulateUserLogin({.account_id = kAccountId});

    soda_installer_ = std::make_unique<speech::MockSodaInstaller>();
    ON_CALL(*soda_installer(), GetAvailableLanguages)
        .WillByDefault(
            testing::Return(std::vector<std::string>({kEnglishLocale})));

    mock_client_ = std::make_unique<MockProjectorClient>();

    ON_CALL(*mock_client_, GetSpeechRecognitionAvailability)
        .WillByDefault(
            [&]() -> ash::SpeechRecognitionAvailability {
              SpeechRecognitionAvailability availability;
              availability.on_device_availability =
                  SpeechRecognitionRecognizerClientImpl::
                      GetOnDeviceSpeechRecognitionAvailability(
                          std::string(TestingBrowserProcess::GetGlobal()
                                          ->GetFeatures()
                                          ->application_locale_storage()
                                          ->GetTag()
                                          .tag_string()));
              return availability;
            });

    projector_controller().SetClient(mock_client_.get());
    mock_app_client_ = std::make_unique<MockAppClient>();

    SetLocale(kEnglishLocale);

    soda_installation_controller_ =
        std::make_unique<ProjectorSodaInstallationController>(
            TestingBrowserProcess::GetGlobal()
                ->GetFeatures()
                ->application_locale_storage(),
            mock_app_client_.get(), &projector_controller());
  }

  void TearDown() override {
    soda_installation_controller_.reset();
    mock_app_client_.reset();
    mock_client_.reset();
    soda_installer_.reset();

    ChromeAshTestBase::TearDown();
  }

  MockAppClient& app_client() { return *mock_app_client_; }
  MockProjectorClient& projector_client() { return *mock_client_; }
  ProjectorController& projector_controller() {
    return *ProjectorController::Get();
  }

  ProjectorSodaInstallationController* soda_installation_controller() {
    return soda_installation_controller_.get();
  }

  speech::MockSodaInstaller* soda_installer() { return soda_installer_.get(); }
  speech::LanguageCode en_us() { return speech::LanguageCode::kEnUs; }
  speech::LanguageCode fr_fr() { return speech::LanguageCode::kFrFr; }

 private:
  std::unique_ptr<speech::MockSodaInstaller> soda_installer_;
  std::unique_ptr<MockProjectorClient> mock_client_;
  std::unique_ptr<MockAppClient> mock_app_client_;

  std::unique_ptr<ProjectorSodaInstallationController>
      soda_installation_controller_;
  base::test::ScopedFeatureList scoped_feature_list_;
};

TEST_F(ProjectorSodaInstallationControllerTest, ShouldDownloadSoda) {
  EXPECT_TRUE(soda_installation_controller()->ShouldDownloadSoda(en_us()));

  // Other languages other than English are not currently supported.
  EXPECT_FALSE(soda_installation_controller()->ShouldDownloadSoda(fr_fr()));
}

TEST_F(ProjectorSodaInstallationControllerTest, UnsupportedLocaleNotAvailable) {
  ON_CALL(*soda_installer(), GetAvailableLanguages)
      .WillByDefault(
          testing::Return(std::vector<std::string>{"en-GB", "xx-YY"}));

  // `LanguageCode::kNone` must never match an unrecognized available-language
  // entry.
  EXPECT_FALSE(soda_installation_controller()->ShouldDownloadSoda(
      speech::LanguageCode::kNone));
  EXPECT_EQ(SpeechRecognitionRecognizerClientImpl::
                GetOnDeviceSpeechRecognitionAvailability("ar"),
            OnDeviceRecognitionAvailability::kUserLanguageNotAvailable);
}

TEST_F(ProjectorSodaInstallationControllerTest,
       RegionalLocaleSupportedAndNotifiesInstall) {
  ON_CALL(*soda_installer(), GetAvailableLanguages)
      .WillByDefault(testing::Return(std::vector<std::string>{"en-GB"}));

  SetLocale("en-GB");
  EXPECT_TRUE(soda_installation_controller()->ShouldDownloadSoda(
      speech::LanguageCode::kEnGb));
  EXPECT_EQ(SpeechRecognitionRecognizerClientImpl::
                GetOnDeviceSpeechRecognitionAvailability("en-GB"),
            OnDeviceRecognitionAvailability::kSodaNotInstalled);

  EXPECT_CALL(app_client(), OnSodaInstalled());
  soda_installer()->NotifySodaInstalledForTesting();
  soda_installer()->NotifySodaInstalledForTesting(speech::LanguageCode::kEnGb);
  EXPECT_EQ(SpeechRecognitionRecognizerClientImpl::
                GetOnDeviceSpeechRecognitionAvailability("en-GB"),
            OnDeviceRecognitionAvailability::kAvailable);
}

class ProjectorSodaInstallationControllerRegionalDisabledTest
    : public ProjectorSodaInstallationControllerTest {
 public:
  ProjectorSodaInstallationControllerRegionalDisabledTest() {
    disable_regional_.InitAndDisableFeature(
        features::kCrosSodaRegionalLanguageCode);
  }

 private:
  base::test::ScopedFeatureList disable_regional_;
};

TEST_F(ProjectorSodaInstallationControllerRegionalDisabledTest,
       RegionalLocaleDisabledByKillSwitch) {
  ON_CALL(*soda_installer(), GetAvailableLanguages)
      .WillByDefault(testing::Return(std::vector<std::string>{"en-GB"}));

  EXPECT_FALSE(soda_installation_controller()->ShouldDownloadSoda(
      speech::LanguageCode::kEnGb));
  EXPECT_EQ(SpeechRecognitionRecognizerClientImpl::
                GetOnDeviceSpeechRecognitionAvailability("en-GB"),
            OnDeviceRecognitionAvailability::kUserLanguageNotAvailable);
}

TEST_F(ProjectorSodaInstallationControllerTest, IsSpeechRecognitionAvailable) {
  EXPECT_FALSE(soda_installation_controller()->IsSodaAvailable(en_us()));

  EXPECT_CALL(app_client(), OnSodaInstalled());
  speech::SodaInstaller::GetInstance()->NotifySodaInstalledForTesting();
  speech::SodaInstaller::GetInstance()->NotifySodaInstalledForTesting(en_us());
  EXPECT_TRUE(soda_installation_controller()->IsSodaAvailable(en_us()));
  EXPECT_FALSE(soda_installation_controller()->IsSodaAvailable(fr_fr()));
}

TEST_F(ProjectorSodaInstallationControllerTest, InstallSoda) {
  CHECK_DEREF(user_manager::UserManager::Get()->FindUserAndModify(kAccountId))
      .GetProfilePrefs()
      ->SetBoolean(prefs::kProjectorCreationFlowEnabled, true);

  // Test case where SODA is already installed.
  soda_installation_controller()->InstallSoda(
      CHECK_DEREF(TestingBrowserProcess::GetGlobal()->local_state()),
      kEnglishLocale);

  EXPECT_CALL(app_client(), OnSodaInstalled());
  speech::SodaInstaller::GetInstance()->NotifySodaInstalledForTesting();
  speech::SodaInstaller::GetInstance()->NotifySodaInstalledForTesting(en_us());
}

// Projector hands `SodaInstaller` the name of a language pack: a bare UI
// locale like "es" resolves to its default pack, and Chinese locales to
// their canonical locale.
TEST_F(ProjectorSodaInstallationControllerTest, InstallSodaLanguageName) {
  PrefService& local_state =
      CHECK_DEREF(TestingBrowserProcess::GetGlobal()->local_state());

  EXPECT_CALL(*soda_installer(), InstallLanguage("es-ES", testing::_));
  soda_installation_controller()->InstallSoda(local_state, "es");

  EXPECT_CALL(*soda_installer(), InstallLanguage("cmn-Hant-TW", testing::_));
  soda_installation_controller()->InstallSoda(local_state, "zh-TW");
}

TEST_F(ProjectorSodaInstallationControllerTest, OnSodaInstallProgress) {
  EXPECT_CALL(app_client(), OnSodaInstallProgress(50));
  speech::SodaInstaller::GetInstance()->NotifySodaProgressForTesting(50);
}

TEST_F(ProjectorSodaInstallationControllerTest, OnSodaInstallErrorUnspecified) {
  NewScreencastPrecondition soda_install_error(
      NewScreencastPreconditionState::kDisabled,
      {NewScreencastPreconditionReason::kSodaInstallationErrorUnspecified});
  EXPECT_CALL(projector_client(),
              OnNewScreencastPreconditionChanged(soda_install_error));
  speech::SodaInstaller::GetInstance()->NotifySodaErrorForTesting(
      en_us(), speech::SodaInstaller::ErrorCode::kUnspecifiedError);
  EXPECT_EQ(projector_controller().GetNewScreencastPrecondition(),
            soda_install_error);
}

TEST_F(ProjectorSodaInstallationControllerTest, OnSodaInstallErrorNeedsReboot) {
  NewScreencastPrecondition soda_install_error(
      NewScreencastPreconditionState::kDisabled,
      {NewScreencastPreconditionReason::kSodaInstallationErrorNeedsReboot});
  EXPECT_CALL(projector_client(),
              OnNewScreencastPreconditionChanged(soda_install_error));
  speech::SodaInstaller::GetInstance()->NotifySodaErrorForTesting(
      en_us(), speech::SodaInstaller::ErrorCode::kNeedsReboot);
  EXPECT_EQ(projector_controller().GetNewScreencastPrecondition(),
            soda_install_error);
}

// Prevents a regression to b/228899579.
TEST_F(ProjectorSodaInstallationControllerTest,
       OnLocaleChangedBeforeSodaInstall) {
  NewScreencastPrecondition locale_not_supported(
      NewScreencastPreconditionState::kDisabled,
      {NewScreencastPreconditionReason::kUserLocaleNotSupported});
  EXPECT_CALL(projector_client(),
              OnNewScreencastPreconditionChanged(locale_not_supported));

  // The locale changes to the user's preferences after sign in but before SODA
  // finishes installing.
  SetLocale(kNonEnglishLocale);
  speech::SodaInstaller::GetInstance()->NotifySodaInstalledForTesting();
  speech::SodaInstaller::GetInstance()->NotifySodaInstalledForTesting(en_us());
  EXPECT_TRUE(soda_installation_controller()->IsSodaAvailable(en_us()));
  EXPECT_FALSE(soda_installation_controller()->IsSodaAvailable(fr_fr()));

  EXPECT_EQ(projector_controller().GetNewScreencastPrecondition(),
            locale_not_supported);
}

// Prevents a regression to b/227626179.
TEST_F(ProjectorSodaInstallationControllerTest,
       OnLocaleChangedAfterSodaInstall) {
  ON_CALL(projector_client(), IsDriveFsMounted)
      .WillByDefault(testing::Return(true));
  EXPECT_CALL(projector_client(),
              OnNewScreencastPreconditionChanged(NewScreencastPrecondition(
                  NewScreencastPreconditionState::kEnabled,
                  {NewScreencastPreconditionReason::kEnabledBySoda})));

  speech::SodaInstaller::GetInstance()->NotifySodaInstalledForTesting();
  speech::SodaInstaller::GetInstance()->NotifySodaInstalledForTesting(en_us());
  EXPECT_TRUE(soda_installation_controller()->IsSodaAvailable(en_us()));
  EXPECT_FALSE(soda_installation_controller()->IsSodaAvailable(fr_fr()));

  NewScreencastPrecondition locale_not_supported(
      NewScreencastPreconditionState::kDisabled,
      {NewScreencastPreconditionReason::kUserLocaleNotSupported});

  EXPECT_CALL(projector_client(),
              OnNewScreencastPreconditionChanged(locale_not_supported));

  // The locale changes to the user's preferences after sign in but after SODA
  // finishes installing.
  SetLocale(kNonEnglishLocale);

  EXPECT_EQ(projector_controller().GetNewScreencastPrecondition(),
            locale_not_supported);
}

}  // namespace ash
