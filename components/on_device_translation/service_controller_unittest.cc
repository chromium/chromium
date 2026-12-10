// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/on_device_translation/service_controller.h"

#include <initializer_list>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "base/files/file_path.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/memory_coordinator/memory_coordinator_features.h"
#include "base/memory_coordinator/memory_limit.h"
#include "base/memory_coordinator/test_memory_consumer_registry.h"
#include "base/strings/strcat.h"
#include "base/strings/string_split.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "components/on_device_translation/public/language_pack.h"
#include "components/on_device_translation/public/mojom/on_device_translation_service.mojom.h"
#include "components/on_device_translation/public/supported_languages.h"
#include "components/on_device_translation/service/service_launcher.h"
#include "components/on_device_translation/service_controller_manager.h"
#include "components/on_device_translation/test/fake_installer.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "mojo/public/cpp/bindings/unique_receiver_set.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/features_generated.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace on_device_translation {
namespace {

using ::testing::_;
using ::testing::ElementsAre;
using ::testing::Pair;
using ::testing::UnorderedElementsAre;
using CreateTranslatorError =
    OnDeviceTranslationController::CreateTranslatorError;
using TranslateError = OnDeviceTranslationController::TranslateError;

class MockServiceLauncher : public OnDeviceTranslationServiceLauncher {
 public:
  ~MockServiceLauncher() override = default;
  MOCK_METHOD(mojo::PendingRemote<mojom::OnDeviceTranslationService>,
              Launch,
              (std::string_view service_display_name_suffix,
               OnDeviceTranslationInstaller* installer,
               const std::vector<LanguagePackPath>& language_packs),
              (override));
  MOCK_METHOD(void,
              UpdateLanguagePacks,
              (mojom::OnDeviceTranslationService & service,
               const std::vector<LanguagePackPath>& language_packs),
              (override));
};

class FakeOnDeviceTranslationService
    : public mojom::OnDeviceTranslationService {
 public:
  FakeOnDeviceTranslationService() = default;
  ~FakeOnDeviceTranslationService() override { Disconnect(); }

  void SetServiceConfig(
      mojom::OnDeviceTranslationServiceConfigPtr config) override {}

  void CreateTranslator(
      const std::string& source_lang,
      const std::string& target_lang,
      mojo::PendingReceiver<mojom::OnDeviceTranslator> receiver,
      CreateTranslatorCallback callback) override {
    // Like the real service, keep translators alive until `ClearTranslators()`
    // and drop them when creating a translator fails.
    if (create_translator_result_ == mojom::CreateTranslatorResult::kSuccess) {
      translators_.Add(
          std::make_unique<FakeTranslator>(this, source_lang, target_lang),
          std::move(receiver));
    }
    std::move(callback).Run(create_translator_result_);
  }

  void CanTranslate(const std::string& source_lang,
                    const std::string& target_lang,
                    CanTranslateCallback callback) override {
    std::move(callback).Run(true);
  }

  void set_create_translator_result(mojom::CreateTranslatorResult result) {
    create_translator_result_ = result;
  }
  void set_hold_translate(bool hold) { hold_translate_ = hold; }
  void AnswerPendingTranslate(const std::string& output) {
    ASSERT_FALSE(pending_translates_.empty());
    auto callback = std::move(pending_translates_.front());
    pending_translates_.erase(pending_translates_.begin());
    std::move(callback).Run(output);
  }
  void ClearTranslators() {
    translators_.Clear();
    pending_translates_.clear();
  }
  void Disconnect() {
    translators_.Clear();
    receiver_.reset();
    pending_translates_.clear();
  }

  mojo::PendingRemote<mojom::OnDeviceTranslationService>
  BindNewPipeAndPassRemote() {
    Disconnect();
    return receiver_.BindNewPipeAndPassRemote();
  }

 private:
  class FakeTranslator : public mojom::OnDeviceTranslator {
   public:
    FakeTranslator(FakeOnDeviceTranslationService* service,
                   std::string source_lang,
                   std::string target_lang)
        : service_(service),
          prefix_(base::StrCat({source_lang, "->", target_lang, ":"})) {}

    void Translate(const std::string& input,
                   TranslateCallback callback) override {
      if (service_->hold_translate_) {
        service_->pending_translates_.push_back(std::move(callback));
        return;
      }
      std::move(callback).Run(base::StrCat({prefix_, input}));
    }

    void SplitSentences(const std::string& input,
                        SplitSentencesCallback callback) override {
      std::move(callback).Run(base::SplitString(
          input, ".", base::TRIM_WHITESPACE, base::SPLIT_WANT_NONEMPTY));
    }

   private:
    raw_ptr<FakeOnDeviceTranslationService> service_;
    std::string prefix_;
  };

  mojo::Receiver<mojom::OnDeviceTranslationService> receiver_{this};
  mojom::CreateTranslatorResult create_translator_result_ =
      mojom::CreateTranslatorResult::kSuccess;
  bool hold_translate_ = false;
  std::vector<mojom::OnDeviceTranslator::TranslateCallback> pending_translates_;
  mojo::UniqueReceiverSet<mojom::OnDeviceTranslator> translators_;
};

class OnDeviceTranslationServiceControllerTest : public testing::Test {
 public:
  OnDeviceTranslationServiceControllerTest() = default;
  ~OnDeviceTranslationServiceControllerTest() override = default;

  void SetUp() override {
    fake_installer_ =
        std::make_unique<FakeOnDeviceTranslationInstaller>(base::FilePath());
    auto launcher = std::make_unique<MockServiceLauncher>();
    mock_launcher_ = launcher.get();
    service_controller_ =
        std::make_unique<OnDeviceTranslationServiceController>(
            std::move(launcher), "test_suffix", fake_installer_.get());
  }

  void TearDown() override {
    mock_launcher_ = nullptr;
    service_controller_.reset();
    fake_installer_.reset();
  }

 protected:
  OnDeviceTranslationController::CanTranslateResult CanTranslate(
      const std::string& source_lang,
      const std::string& target_lang) {
    base::test::TestFuture<OnDeviceTranslationController::CanTranslateResult>
        future;
    service_controller_->CanTranslate(source_lang, target_lang,
                                      future.GetCallback());
    return future.Get();
  }

  base::test::TaskEnvironment task_environment_;
  std::unique_ptr<FakeOnDeviceTranslationInstaller> fake_installer_;
  raw_ptr<MockServiceLauncher> mock_launcher_;
  std::unique_ptr<OnDeviceTranslationServiceController> service_controller_;
};

TEST_F(OnDeviceTranslationServiceControllerTest,
       CanTranslateWithRegionalLanguageTags) {
  EXPECT_EQ(CanTranslate("en-US", "es-419"),
            OnDeviceTranslationController::CanTranslateResult::
                kAfterDownloadLibraryAndLanguagePackNotReady);
}

TEST_F(OnDeviceTranslationServiceControllerTest,
       CreateTranslatorWithRegionalLanguageTags) {
  // Before calling CreateTranslator, no language packs should be registered.
  EXPECT_TRUE(fake_installer_->RegisteredLanguagePacks().empty());

  // Call CreateTranslator with regional tags like "en-US" and "es-419".
  service_controller_->CreateTranslator("en-US", "es-419", base::DoNothing());

  // Verify that the language pack for en <-> es was registered for
  // installation.
  EXPECT_THAT(fake_installer_->RegisteredLanguagePacks(),
              UnorderedElementsAre(LanguagePackKey::kEn_Es));
}

TEST_F(OnDeviceTranslationServiceControllerTest,
       CreateTranslatorWithNonEnglishRegionalTags) {
  EXPECT_TRUE(fake_installer_->RegisteredLanguagePacks().empty());

  // Translating between French (fr-FR) and Japanese (ja-JP) requires en-fr and
  // en-ja packs.
  service_controller_->CreateTranslator("fr-FR", "ja-JP", base::DoNothing());

  EXPECT_THAT(
      fake_installer_->RegisteredLanguagePacks(),
      UnorderedElementsAre(LanguagePackKey::kEn_Fr, LanguagePackKey::kEn_Ja));
}

TEST_F(OnDeviceTranslationServiceControllerTest,
       CreateTranslatorFailureRecordsLanguagePairMetric) {
  base::HistogramTester histogram_tester;
  FakeOnDeviceTranslationService fake_service;
  fake_service.set_create_translator_result(
      mojom::CreateTranslatorResult::kErrorFailedToCreateTranslator);

  EXPECT_CALL(*mock_launcher_, Launch)
      .WillOnce(testing::Return(
          testing::ByMove(fake_service.BindNewPipeAndPassRemote())));

  fake_installer_->InitNow(base::DoNothing());
  fake_installer_->InstallLanguagePackNow(LanguagePackKey::kEn_Es);

  base::test::TestFuture<base::expected<
      mojo::PendingRemote<mojom::OnDeviceTranslator>, CreateTranslatorError>>
      future;
  service_controller_->CreateTranslator("en", "es", future.GetCallback());

  EXPECT_FALSE(future.Get().has_value());
  EXPECT_EQ(future.Get().error(),
            CreateTranslatorError::kFailedToCreateTranslator);

  histogram_tester.ExpectUniqueSample(
      "Translate.OnDeviceTranslation.CreateFailed.LanguagePair",
      static_cast<int>(SupportedLanguage::kEn) * 1000 +
          static_cast<int>(SupportedLanguage::kEs),
      1);
}

TEST_F(OnDeviceTranslationServiceControllerTest,
       CreateTranslatorSuccessDoesNotRecordLanguagePairFailureMetric) {
  base::HistogramTester histogram_tester;
  FakeOnDeviceTranslationService fake_service;
  fake_service.set_create_translator_result(
      mojom::CreateTranslatorResult::kSuccess);

  EXPECT_CALL(*mock_launcher_, Launch)
      .WillOnce(testing::Return(
          testing::ByMove(fake_service.BindNewPipeAndPassRemote())));

  fake_installer_->InitNow(base::DoNothing());
  fake_installer_->InstallLanguagePackNow(LanguagePackKey::kEn_Es);

  base::test::TestFuture<base::expected<
      mojo::PendingRemote<mojom::OnDeviceTranslator>, CreateTranslatorError>>
      future;
  service_controller_->CreateTranslator("en", "es", future.GetCallback());

  EXPECT_TRUE(future.Get().has_value());
  histogram_tester.ExpectTotalCount(
      "Translate.OnDeviceTranslation.CreateFailed.LanguagePair", 0);
}

// Tests that a successful translator creation records the engine latency,
// split by whether the service was already running.
TEST_F(OnDeviceTranslationServiceControllerTest,
       CreateTranslatorRecordsEngineLatencyByServiceState) {
  base::HistogramTester histogram_tester;
  FakeOnDeviceTranslationService fake_service;
  EXPECT_CALL(*mock_launcher_, Launch)
      .WillOnce(testing::Return(
          testing::ByMove(fake_service.BindNewPipeAndPassRemote())));
  fake_installer_->InitNow(base::DoNothing());
  fake_installer_->InstallLanguagePackNow(LanguagePackKey::kEn_Es);

  base::test::TestFuture<base::expected<
      mojo::PendingRemote<mojom::OnDeviceTranslator>, CreateTranslatorError>>
      first_future;
  service_controller_->CreateTranslator("en", "es", first_future.GetCallback());
  ASSERT_TRUE(first_future.Get().has_value());
  histogram_tester.ExpectTotalCount(
      "Translate.OnDeviceTranslation.CreateTranslator.EngineLatency."
      "ServiceStarted",
      1);
  histogram_tester.ExpectTotalCount(
      "Translate.OnDeviceTranslation.CreateTranslator.EngineLatency."
      "ServiceRunning",
      0);

  base::test::TestFuture<base::expected<
      mojo::PendingRemote<mojom::OnDeviceTranslator>, CreateTranslatorError>>
      second_future;
  service_controller_->CreateTranslator("es", "en",
                                        second_future.GetCallback());
  ASSERT_TRUE(second_future.Get().has_value());
  histogram_tester.ExpectTotalCount(
      "Translate.OnDeviceTranslation.CreateTranslator.EngineLatency."
      "ServiceStarted",
      1);
  histogram_tester.ExpectTotalCount(
      "Translate.OnDeviceTranslation.CreateTranslator.EngineLatency."
      "ServiceRunning",
      1);
}

TEST_F(OnDeviceTranslationServiceControllerTest,
       CreateTranslatorFailsWhenLibraryInstallFails) {
  FakeOnDeviceTranslationService fake_service;
  EXPECT_CALL(*mock_launcher_, Launch).Times(0);
  fake_installer_->InstallLanguagePackNow(LanguagePackKey::kEn_Es);

  base::test::TestFuture<base::expected<
      mojo::PendingRemote<mojom::OnDeviceTranslator>, CreateTranslatorError>>
      failed_future1;
  base::test::TestFuture<base::expected<
      mojo::PendingRemote<mojom::OnDeviceTranslator>, CreateTranslatorError>>
      failed_future2;
  service_controller_->CreateTranslator("en", "es",
                                        failed_future1.GetCallback());
  service_controller_->CreateTranslator("es", "en",
                                        failed_future2.GetCallback());
  EXPECT_FALSE(failed_future1.IsReady());

  fake_installer_->FailLibraryInstallNow();
  ASSERT_TRUE(failed_future1.IsReady());
  EXPECT_EQ(failed_future1.Get().error(),
            CreateTranslatorError::kLibraryInstallFailed);
  ASSERT_TRUE(failed_future2.IsReady());
  EXPECT_EQ(failed_future2.Get().error(),
            CreateTranslatorError::kLibraryInstallFailed);

  // A later CreateTranslator call retries the install and can succeed.
  EXPECT_CALL(*mock_launcher_, Launch)
      .WillOnce(testing::Return(
          testing::ByMove(fake_service.BindNewPipeAndPassRemote())));
  base::test::TestFuture<base::expected<
      mojo::PendingRemote<mojom::OnDeviceTranslator>, CreateTranslatorError>>
      retry_future;
  service_controller_->CreateTranslator("en", "es", retry_future.GetCallback());
  EXPECT_TRUE(retry_future.Get().has_value());
}

TEST_F(OnDeviceTranslationServiceControllerTest,
       CreateTranslatorFailsWhenLanguagePackDownloadFails) {
  fake_installer_->InitNow(base::DoNothing());

  base::test::TestFuture<base::expected<
      mojo::PendingRemote<mojom::OnDeviceTranslator>, CreateTranslatorError>>
      en_es_future;
  base::test::TestFuture<base::expected<
      mojo::PendingRemote<mojom::OnDeviceTranslator>, CreateTranslatorError>>
      fr_ja_future;
  service_controller_->CreateTranslator("en", "es", en_es_future.GetCallback());
  service_controller_->CreateTranslator("fr", "ja", fr_ja_future.GetCallback());

  fake_installer_->FailLanguagePackInstallNow(LanguagePackKey::kEn_Es);
  ASSERT_TRUE(en_es_future.IsReady());
  EXPECT_EQ(en_es_future.Get().error(),
            CreateTranslatorError::kLanguagePackDownloadFailed);
  // The other request doesn't need the language pack that failed.
  EXPECT_FALSE(fr_ja_future.IsReady());
}

TEST_F(OnDeviceTranslationServiceControllerTest,
       CreateTranslatorRetriesFailedLanguagePack) {
  FakeOnDeviceTranslationService fake_service;
  fake_installer_->InitNow(base::DoNothing());

  base::test::TestFuture<base::expected<
      mojo::PendingRemote<mojom::OnDeviceTranslator>, CreateTranslatorError>>
      failed_future;
  service_controller_->CreateTranslator("en", "es",
                                        failed_future.GetCallback());
  fake_installer_->FailLanguagePackInstallNow(
      LanguagePackKey::kEn_Es, InstallError::kNotEnoughDiskSpace);
  ASSERT_TRUE(failed_future.IsReady());
  EXPECT_EQ(failed_future.Get().error(),
            CreateTranslatorError::kNotEnoughDiskSpace);
  // The failed never-installed language pack is unregistered.
  EXPECT_TRUE(fake_installer_->RegisteredLanguagePacks().empty());

  // The next request registers and downloads the language pack again.
  EXPECT_CALL(*mock_launcher_, Launch)
      .WillOnce(testing::Return(
          testing::ByMove(fake_service.BindNewPipeAndPassRemote())));
  base::test::TestFuture<base::expected<
      mojo::PendingRemote<mojom::OnDeviceTranslator>, CreateTranslatorError>>
      retry_future;
  service_controller_->CreateTranslator("en", "es", retry_future.GetCallback());
  EXPECT_TRUE(retry_future.Get().has_value());
}

TEST_F(OnDeviceTranslationServiceControllerTest,
       CreateTranslatorFailsWhenOffline) {
  base::test::TestFuture<base::expected<
      mojo::PendingRemote<mojom::OnDeviceTranslator>, CreateTranslatorError>>
      library_future;
  service_controller_->CreateTranslator("en", "es",
                                        library_future.GetCallback());
  fake_installer_->FailLibraryInstallNow(InstallError::kOffline);
  EXPECT_EQ(library_future.Get().error(), CreateTranslatorError::kOffline);

  fake_installer_->InitNow(base::DoNothing());
  base::test::TestFuture<base::expected<
      mojo::PendingRemote<mojom::OnDeviceTranslator>, CreateTranslatorError>>
      pack_future;
  service_controller_->CreateTranslator("en", "es", pack_future.GetCallback());
  fake_installer_->FailLanguagePackInstallNow(LanguagePackKey::kEn_Es,
                                              InstallError::kOffline);
  EXPECT_EQ(pack_future.Get().error(), CreateTranslatorError::kOffline);

  base::test::TestFuture<base::expected<
      mojo::PendingRemote<mojom::OnDeviceTranslator>, CreateTranslatorError>>
      data_saver_future;
  service_controller_->CreateTranslator("en", "es",
                                        data_saver_future.GetCallback());
  fake_installer_->FailLanguagePackInstallNow(LanguagePackKey::kEn_Es,
                                              InstallError::kDataSaverEnabled);
  EXPECT_EQ(data_saver_future.Get().error(),
            CreateTranslatorError::kDataSaverEnabled);

  base::test::TestFuture<base::expected<
      mojo::PendingRemote<mojom::OnDeviceTranslator>, CreateTranslatorError>>
      metered_future;
  service_controller_->CreateTranslator("en", "es",
                                        metered_future.GetCallback());
  fake_installer_->FailLanguagePackInstallNow(
      LanguagePackKey::kEn_Es, InstallError::kMeteredConnectionBlocked);
  EXPECT_EQ(metered_future.Get().error(),
            CreateTranslatorError::kMeteredConnectionBlocked);
}

TEST_F(OnDeviceTranslationServiceControllerTest,
       CreateTranslatorRejectsPairExceedingMaxInstalledPacks) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      blink::features::kTranslationAPI,
      {{"TranslationAPIMaxInstalledLanguagePacks", "3"}});

  fake_installer_->InitNow(base::DoNothing());
  fake_installer_->InstallLanguagePackNow(LanguagePackKey::kDe_En);
  fake_installer_->InstallLanguagePackNow(LanguagePackKey::kEn_Fr);

  // Requesting es -> ja needs 2 new packs (en-es and en-ja), which would bring
  // total packs to 4 > 3. Reject up front without registering either pack.
  base::HistogramTester histogram_tester;
  base::test::TestFuture<base::expected<
      mojo::PendingRemote<mojom::OnDeviceTranslator>, CreateTranslatorError>>
      pivot_future;
  service_controller_->CreateTranslator("es", "ja", pivot_future.GetCallback());
  ASSERT_TRUE(pivot_future.IsReady());
  EXPECT_EQ(pivot_future.Get().error(),
            CreateTranslatorError::kExceedsLanguagePackCountLimitation);
  EXPECT_THAT(
      fake_installer_->RegisteredLanguagePacks(),
      UnorderedElementsAre(LanguagePackKey::kDe_En, LanguagePackKey::kEn_Fr));
  histogram_tester.ExpectUniqueSample(
      "Translate.OnDeviceTranslation.DownloadExceedLimit.LanguagePair",
      static_cast<int>(SupportedLanguage::kEs) * 1000 +
          static_cast<int>(SupportedLanguage::kJa),
      1);
  histogram_tester.ExpectTotalCount(
      "Translate.OnDeviceTranslation.Download.LanguagePair", 0);

  // Registering a 3rd pack (en-es) brings registered packs to 3 (not yet
  // installed). A request for a 4th pack (en-ja) must still be rejected.
  service_controller_->CreateTranslator("en", "es", base::DoNothing());
  EXPECT_THAT(
      fake_installer_->RegisteredLanguagePacks(),
      UnorderedElementsAre(LanguagePackKey::kDe_En, LanguagePackKey::kEn_Fr,
                           LanguagePackKey::kEn_Es));

  base::test::TestFuture<base::expected<
      mojo::PendingRemote<mojom::OnDeviceTranslator>, CreateTranslatorError>>
      fourth_pack_future;
  service_controller_->CreateTranslator("en", "ja",
                                        fourth_pack_future.GetCallback());
  ASSERT_TRUE(fourth_pack_future.IsReady());
  EXPECT_EQ(fourth_pack_future.Get().error(),
            CreateTranslatorError::kExceedsLanguagePackCountLimitation);

  // Requesting the already-registered 3rd pack (en-es) stays at 3 and is
  // allowed.
  base::test::TestFuture<base::expected<
      mojo::PendingRemote<mojom::OnDeviceTranslator>, CreateTranslatorError>>
      retry_future;
  service_controller_->CreateTranslator("en", "es", retry_future.GetCallback());
  EXPECT_FALSE(retry_future.IsReady());
}

TEST_F(OnDeviceTranslationServiceControllerTest,
       FailedLanguagePackDownloadFreesCapSlotForAnotherPack) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      blink::features::kTranslationAPI,
      {{"TranslationAPIMaxInstalledLanguagePacks", "3"}});

  fake_installer_->InitNow(base::DoNothing());
  fake_installer_->InstallLanguagePackNow(LanguagePackKey::kDe_En);
  fake_installer_->InstallLanguagePackNow(LanguagePackKey::kEn_Fr);

  // Start downloading a 3rd pack (en-es), filling the cap so a 4th pack
  // (en-ja) is rejected while en-es is registered.
  base::test::TestFuture<base::expected<
      mojo::PendingRemote<mojom::OnDeviceTranslator>, CreateTranslatorError>>
      en_es_future;
  service_controller_->CreateTranslator("en", "es", en_es_future.GetCallback());
  ASSERT_THAT(
      fake_installer_->RegisteredLanguagePacks(),
      UnorderedElementsAre(LanguagePackKey::kDe_En, LanguagePackKey::kEn_Fr,
                           LanguagePackKey::kEn_Es));

  base::test::TestFuture<base::expected<
      mojo::PendingRemote<mojom::OnDeviceTranslator>, CreateTranslatorError>>
      rejected_future;
  service_controller_->CreateTranslator("en", "ja",
                                        rejected_future.GetCallback());
  ASSERT_TRUE(rejected_future.IsReady());
  EXPECT_EQ(rejected_future.Get().error(),
            CreateTranslatorError::kExceedsLanguagePackCountLimitation);

  // Failing the never-installed en-es download unregisters it and frees the
  // cap slot so en-ja can now be installed.
  fake_installer_->FailLanguagePackInstallNow(LanguagePackKey::kEn_Es);
  ASSERT_TRUE(en_es_future.IsReady());
  EXPECT_EQ(en_es_future.Get().error(),
            CreateTranslatorError::kLanguagePackDownloadFailed);
  EXPECT_THAT(
      fake_installer_->RegisteredLanguagePacks(),
      UnorderedElementsAre(LanguagePackKey::kDe_En, LanguagePackKey::kEn_Fr));

  FakeOnDeviceTranslationService fake_service;
  EXPECT_CALL(*mock_launcher_, Launch)
      .WillOnce(testing::Return(
          testing::ByMove(fake_service.BindNewPipeAndPassRemote())));
  base::test::TestFuture<base::expected<
      mojo::PendingRemote<mojom::OnDeviceTranslator>, CreateTranslatorError>>
      en_ja_future;
  service_controller_->CreateTranslator("en", "ja", en_ja_future.GetCallback());
  EXPECT_TRUE(en_ja_future.Get().has_value());
  EXPECT_THAT(
      fake_installer_->InstalledLanguagePacks(),
      UnorderedElementsAre(LanguagePackKey::kDe_En, LanguagePackKey::kEn_Fr,
                           LanguagePackKey::kEn_Ja));
}

TEST_F(OnDeviceTranslationServiceControllerTest,
       CreateTranslatorAllowsInstalledPacksAtOrAboveLimit) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      blink::features::kTranslationAPI,
      {{"TranslationAPIMaxInstalledLanguagePacks", "2"}});

  FakeOnDeviceTranslationService fake_service;
  EXPECT_CALL(*mock_launcher_, Launch)
      .WillOnce(testing::Return(
          testing::ByMove(fake_service.BindNewPipeAndPassRemote())));

  fake_installer_->InitNow(base::DoNothing());
  fake_installer_->InstallLanguagePackNow(LanguagePackKey::kDe_En);
  fake_installer_->InstallLanguagePackNow(LanguagePackKey::kEn_Es);
  fake_installer_->InstallLanguagePackNow(LanguagePackKey::kEn_Fr);

  // Even when 3 packs are already installed and the cap is lowered to 2, using
  // an already-installed pair (de -> fr) requires no new download and succeeds.
  base::test::TestFuture<base::expected<
      mojo::PendingRemote<mojom::OnDeviceTranslator>, CreateTranslatorError>>
      future;
  service_controller_->CreateTranslator("de", "fr", future.GetCallback());
  EXPECT_TRUE(future.Get().has_value());
}

TEST_F(OnDeviceTranslationServiceControllerTest,
       CreateTranslatorAllowsRetryOfRegisteredPackAboveLimit) {
  fake_installer_->InitNow(base::DoNothing());
  fake_installer_->InstallLanguagePackNow(LanguagePackKey::kDe_En);
  fake_installer_->InstallLanguagePackNow(LanguagePackKey::kEn_Es);

  // Leave `en-ja` registered without being installed (for example, resumed
  // from desktop startup or waiting on `UPDATE_IN_PROGRESS`) before the cap is
  // lowered.
  fake_installer_->RegisterLanguagePack(LanguagePackKey::kEn_Ja);
  ASSERT_EQ(fake_installer_->RegisteredLanguagePacks().size(), 3u);
  ASSERT_FALSE(fake_installer_->InstalledLanguagePacks().contains(
      LanguagePackKey::kEn_Ja));

  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      blink::features::kTranslationAPI,
      {{"TranslationAPIMaxInstalledLanguagePacks", "2"}});

  // Retrying the already-registered `en-ja` pack does not raise the count and
  // is allowed even above the lowered cap.
  base::test::TestFuture<base::expected<
      mojo::PendingRemote<mojom::OnDeviceTranslator>, CreateTranslatorError>>
      retry_future;
  service_controller_->CreateTranslator("en", "ja", retry_future.GetCallback());
  EXPECT_FALSE(retry_future.IsReady());

  // Requesting an unregistered pack (`en-fr`) is rejected.
  base::test::TestFuture<base::expected<
      mojo::PendingRemote<mojom::OnDeviceTranslator>, CreateTranslatorError>>
      new_pack_future;
  service_controller_->CreateTranslator("en", "fr",
                                        new_pack_future.GetCallback());
  ASSERT_TRUE(new_pack_future.IsReady());
  EXPECT_EQ(new_pack_future.Get().error(),
            CreateTranslatorError::kExceedsLanguagePackCountLimitation);
}

TEST_F(OnDeviceTranslationServiceControllerTest,
       UnavailableWhenLibraryIsNotSupported) {
  fake_installer_->set_supported(false);
  EXPECT_CALL(*mock_launcher_, Launch).Times(0);

  EXPECT_EQ(
      CanTranslate("en", "es"),
      OnDeviceTranslationController::CanTranslateResult::kNoUnsupportedDevice);

  base::test::TestFuture<base::expected<
      mojo::PendingRemote<mojom::OnDeviceTranslator>, CreateTranslatorError>>
      create_future;
  service_controller_->CreateTranslator("en", "es",
                                        create_future.GetCallback());
  ASSERT_TRUE(create_future.IsReady());
  EXPECT_EQ(create_future.Get().error(),
            CreateTranslatorError::kUnsupportedDevice);

  // No language pack download starts.
  EXPECT_TRUE(fake_installer_->RegisteredLanguagePacks().empty());
}

TEST_F(OnDeviceTranslationServiceControllerTest,
       LibraryInstallFailureIgnoredWhenLibraryIsInstalled) {
  fake_installer_->InitNow(base::DoNothing());

  base::test::TestFuture<base::expected<
      mojo::PendingRemote<mojom::OnDeviceTranslator>, CreateTranslatorError>>
      future;
  // The language pack is still downloading.
  service_controller_->CreateTranslator("en", "es", future.GetCallback());
  fake_installer_->FailLibraryInstallNow();
  EXPECT_FALSE(future.IsReady());
}

TEST_F(OnDeviceTranslationServiceControllerTest,
       NewLanguagePackIsAddedToRunningService) {
  FakeOnDeviceTranslationService fake_service;
  fake_installer_->InitNow(base::DoNothing());
  fake_installer_->InstallLanguagePackNow(LanguagePackKey::kEn_Es);
  EXPECT_CALL(*mock_launcher_,
              Launch(_, _, ElementsAre(Pair(LanguagePackKey::kEn_Es, _))))
      .WillOnce(testing::Return(
          testing::ByMove(fake_service.BindNewPipeAndPassRemote())));
  base::test::TestFuture<base::expected<
      mojo::PendingRemote<mojom::OnDeviceTranslator>, CreateTranslatorError>>
      en_es_future;
  service_controller_->CreateTranslator("en", "es", en_es_future.GetCallback());
  ASSERT_TRUE(en_es_future.Get().has_value());
  ASSERT_TRUE(service_controller_->IsServiceRunning());

  // A new language pack goes to the running service, after the packs that the
  // service already has.
  EXPECT_CALL(
      *mock_launcher_,
      UpdateLanguagePacks(_, ElementsAre(Pair(LanguagePackKey::kEn_Es, _),
                                         Pair(LanguagePackKey::kEn_Ja, _))));
  fake_installer_->InstallLanguagePackNow(LanguagePackKey::kEn_Ja);
  EXPECT_TRUE(service_controller_->IsServiceRunning());

  // An update of a language pack that the service has keeps the service.
  fake_installer_->InstallLanguagePackNow(LanguagePackKey::kEn_Es);
  EXPECT_TRUE(service_controller_->IsServiceRunning());

  // The next translator comes from the same service.
  EXPECT_CALL(*mock_launcher_, Launch).Times(0);
  base::test::TestFuture<base::expected<
      mojo::PendingRemote<mojom::OnDeviceTranslator>, CreateTranslatorError>>
      en_ja_future;
  service_controller_->CreateTranslator("en", "ja", en_ja_future.GetCallback());
  EXPECT_TRUE(en_ja_future.Get().has_value());
}

// Tests that the running service keeps the paths that it got for its packs
// when a newer version of a pack is installed. The service may have read some
// files of the old version already.
TEST_F(OnDeviceTranslationServiceControllerTest,
       RunningServiceKeepsPathsOfItsLanguagePacks) {
  FakeOnDeviceTranslationService fake_service;
  const base::FilePath old_en_es_path(FILE_PATH_LITERAL("/packs/en_es/1"));
  const base::FilePath new_en_es_path(FILE_PATH_LITERAL("/packs/en_es/2"));
  const base::FilePath en_ja_path(FILE_PATH_LITERAL("/packs/en_ja/1"));
  fake_installer_->InitNow(base::DoNothing());
  fake_installer_->SetLanguagePackPath(LanguagePackKey::kEn_Es, old_en_es_path);
  fake_installer_->SetLanguagePackPath(LanguagePackKey::kEn_Ja, en_ja_path);
  fake_installer_->InstallLanguagePackNow(LanguagePackKey::kEn_Es);
  EXPECT_CALL(
      *mock_launcher_,
      Launch(_, _, ElementsAre(Pair(LanguagePackKey::kEn_Es, old_en_es_path))))
      .WillOnce(testing::Return(
          testing::ByMove(fake_service.BindNewPipeAndPassRemote())));
  base::test::TestFuture<base::expected<
      mojo::PendingRemote<mojom::OnDeviceTranslator>, CreateTranslatorError>>
      future;
  service_controller_->CreateTranslator("en", "es", future.GetCallback());
  ASSERT_TRUE(future.Get().has_value());

  // A newer version of en-es lands, then en-ja.
  fake_installer_->SetLanguagePackPath(LanguagePackKey::kEn_Es, new_en_es_path);
  fake_installer_->InstallLanguagePackNow(LanguagePackKey::kEn_Es);
  EXPECT_CALL(*mock_launcher_,
              UpdateLanguagePacks(
                  _, ElementsAre(Pair(LanguagePackKey::kEn_Es, old_en_es_path),
                                 Pair(LanguagePackKey::kEn_Ja, en_ja_path))));
  fake_installer_->InstallLanguagePackNow(LanguagePackKey::kEn_Ja);
  EXPECT_TRUE(service_controller_->IsServiceRunning());
}

// Tests that a new pack restarts the service, instead of crashing, when its
// path isn't known yet because the library is not ready.
TEST_F(OnDeviceTranslationServiceControllerTest,
       NewLanguagePackWithoutLibraryStopsRunningService) {
  FakeOnDeviceTranslationService fake_service;
  fake_installer_->InitNow(base::DoNothing());
  fake_installer_->InstallLanguagePackNow(LanguagePackKey::kEn_Es);
  EXPECT_CALL(*mock_launcher_, Launch)
      .WillOnce(testing::Return(
          testing::ByMove(fake_service.BindNewPipeAndPassRemote())));
  base::test::TestFuture<base::expected<
      mojo::PendingRemote<mojom::OnDeviceTranslator>, CreateTranslatorError>>
      future;
  service_controller_->CreateTranslator("en", "es", future.GetCallback());
  ASSERT_TRUE(future.Get().has_value());

  fake_installer_->ResetInit();
  EXPECT_CALL(*mock_launcher_, UpdateLanguagePacks).Times(0);
  fake_installer_->InstallLanguagePackNow(LanguagePackKey::kEn_Ja);
  EXPECT_FALSE(service_controller_->IsServiceRunning());
}

TEST_F(OnDeviceTranslationServiceControllerTest,
       UninstalledLanguagePackStopsRunningService) {
  FakeOnDeviceTranslationService fake_service;
  fake_installer_->InitNow(base::DoNothing());
  fake_installer_->InstallLanguagePackNow(LanguagePackKey::kEn_Es);
  EXPECT_CALL(*mock_launcher_, Launch)
      .WillOnce(testing::Return(
          testing::ByMove(fake_service.BindNewPipeAndPassRemote())));
  base::test::TestFuture<base::expected<
      mojo::PendingRemote<mojom::OnDeviceTranslator>, CreateTranslatorError>>
      future;
  service_controller_->CreateTranslator("en", "es", future.GetCallback());
  ASSERT_TRUE(future.Get().has_value());

  EXPECT_CALL(*mock_launcher_, UpdateLanguagePacks).Times(0);
  fake_installer_->UnInstallLanguagePack(LanguagePackKey::kEn_Es);
  EXPECT_FALSE(service_controller_->IsServiceRunning());
}

TEST_F(OnDeviceTranslationServiceControllerTest,
       CanTranslateReflectsDownloadBlockers) {
  using CanTranslateResult = OnDeviceTranslationController::CanTranslateResult;
  fake_installer_->InitNow(base::DoNothing());
  fake_installer_->InstallLanguagePackNow(LanguagePackKey::kEn_Fr);

  for (const auto& [install_error, expected_result] :
       std::initializer_list<std::pair<InstallError, CanTranslateResult>>{
           {InstallError::kNotEnoughDiskSpace,
            CanTranslateResult::kNoNotEnoughDiskSpace},
           {InstallError::kDataSaverEnabled,
            CanTranslateResult::kNoDataSaverEnabled},
           {InstallError::kMeteredConnectionBlocked,
            CanTranslateResult::kNoMeteredConnectionBlocked},
       }) {
    fake_installer_->set_download_eligibility_error(install_error);
    // Uninstalled pair reports the download blocker; installed pair needs no
    // download and remains kReadily.
    EXPECT_EQ(CanTranslate("en", "es"), expected_result);
    EXPECT_EQ(CanTranslate("en", "fr"), CanTranslateResult::kReadily);
  }
}

// Tests of the service lifetime, with mock time.
class OnDeviceTranslationServiceControllerLifetimeTest : public testing::Test {
 protected:
  void CreateController(base::TimeDelta idle_timeout) {
    fake_installer_ =
        std::make_unique<FakeOnDeviceTranslationInstaller>(base::FilePath());
    fake_installer_->InitNow(base::DoNothing());
    fake_installer_->InstallLanguagePackNow(LanguagePackKey::kEn_Es);
    auto launcher = std::make_unique<MockServiceLauncher>();
    EXPECT_CALL(*launcher, Launch).WillRepeatedly([this]() {
      ++launch_count_;
      return fake_service_.BindNewPipeAndPassRemote();
    });
    service_controller_ =
        std::make_unique<OnDeviceTranslationServiceController>(
            std::move(launcher), "test_suffix", fake_installer_.get());
    service_controller_->SetServiceIdleTimeoutForTesting(idle_timeout);
  }

  void TearDown() override {
    external_translators_.clear();
    service_controller_.reset();
  }

  void CreateTranslator() {
    base::test::TestFuture<base::expected<
        mojo::PendingRemote<mojom::OnDeviceTranslator>, CreateTranslatorError>>
        future;
    service_controller_->CreateTranslator("en", "es", future.GetCallback());
    auto result = future.Take();
    ASSERT_TRUE(result.has_value());
    external_translators_.push_back(std::move(*result));
    ASSERT_TRUE(service_controller_->IsServiceRunning());
    // Let the service report its idle state.
    task_environment_.RunUntilIdle();
  }

  void DisconnectTranslators() {
    external_translators_.clear();
    fake_service_.ClearTranslators();
    task_environment_.RunUntilIdle();
  }

  static constexpr base::TimeDelta kIdleTimeout = base::Minutes(1);

  base::test::TaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  base::TestMemoryConsumerRegistry memory_consumer_registry_;
  FakeOnDeviceTranslationService fake_service_;
  int launch_count_ = 0;
  std::unique_ptr<FakeOnDeviceTranslationInstaller> fake_installer_;
  std::unique_ptr<OnDeviceTranslationServiceController> service_controller_;
  std::vector<mojo::PendingRemote<mojom::OnDeviceTranslator>>
      external_translators_;
};

TEST_F(OnDeviceTranslationServiceControllerLifetimeTest,
       ZeroTimeoutShutsDownImmediatelyWhenIdle) {
  CreateController(base::TimeDelta());
  CreateTranslator();
  ASSERT_TRUE(service_controller_->IsServiceRunning());

  DisconnectTranslators();
  EXPECT_FALSE(service_controller_->IsServiceRunning());
}

TEST_F(OnDeviceTranslationServiceControllerLifetimeTest,
       IdleServiceShutsDownAfterTimeout) {
  CreateController(kIdleTimeout);
  CreateTranslator();
  DisconnectTranslators();

  task_environment_.FastForwardBy(kIdleTimeout - base::Seconds(1));
  EXPECT_TRUE(service_controller_->IsServiceRunning());
  task_environment_.FastForwardBy(base::Seconds(2));
  EXPECT_FALSE(service_controller_->IsServiceRunning());
}

TEST_F(OnDeviceTranslationServiceControllerLifetimeTest,
       ReuseInsideIdleWindowKeepsServiceAndCancelsTimeout) {
  CreateController(kIdleTimeout);
  CreateTranslator();
  DisconnectTranslators();
  ASSERT_EQ(launch_count_, 1);

  task_environment_.FastForwardBy(kIdleTimeout - base::Seconds(1));
  ASSERT_TRUE(service_controller_->IsServiceRunning());

  CreateTranslator();
  EXPECT_EQ(launch_count_, 1);

  task_environment_.FastForwardBy(kIdleTimeout * 2);
  EXPECT_TRUE(service_controller_->IsServiceRunning());
}

TEST_F(OnDeviceTranslationServiceControllerLifetimeTest,
       BusyServiceStaysRunning) {
  CreateController(kIdleTimeout);
  CreateTranslator();

  memory_consumer_registry_.NotifyUpdateMemoryLimitAndRelease(
      base::MemoryLimit::ModeratePressureThreshold());
  task_environment_.FastForwardBy(kIdleTimeout * 2);
  EXPECT_TRUE(service_controller_->IsServiceRunning());
}

TEST_F(OnDeviceTranslationServiceControllerLifetimeTest,
       IdleServiceShutsDownOnMemoryPressure) {
  CreateController(kIdleTimeout);
  CreateTranslator();
  DisconnectTranslators();
  ASSERT_TRUE(service_controller_->IsServiceRunning());

  memory_consumer_registry_.NotifyUpdateMemoryLimitAndRelease(
      base::MemoryLimit::ModeratePressureThreshold());
  EXPECT_FALSE(service_controller_->IsServiceRunning());
}

TEST_F(OnDeviceTranslationServiceControllerLifetimeTest,
       UsesShortIdleTimeoutUnderExistingMemoryPressure) {
  CreateController(kIdleTimeout);

  // Sustained memory pressure is active before a burst of calls.
  memory_consumer_registry_.NotifyUpdateMemoryLimitAndRelease(
      base::MemoryLimit::ModeratePressureThreshold());

  base::test::TestFuture<base::expected<void, CreateTranslatorError>> prep;
  service_controller_->PrepareTranslator("en", "es", prep.GetCallback());
  ASSERT_TRUE(prep.Get().has_value());
  ASSERT_EQ(launch_count_, 1);
  ASSERT_TRUE(service_controller_->IsServiceRunning());

  // A back-to-back call within the short grace window reuses the running
  // service instead of killing and relaunching it on every call.
  task_environment_.FastForwardBy(base::Seconds(1));
  base::test::TestFuture<base::expected<std::string, TranslateError>> tr;
  service_controller_->Translate("en", "es", "hello", tr.GetCallback());
  EXPECT_EQ(tr.Get(), base::ok(std::string("en->es:hello")));
  EXPECT_EQ(launch_count_, 1);
  EXPECT_TRUE(service_controller_->IsServiceRunning());

  // Once the burst ends, the service shuts down after the short grace period
  // rather than waiting the full `kIdleTimeout`.
  task_environment_.FastForwardBy(base::Seconds(2));
  EXPECT_FALSE(service_controller_->IsServiceRunning());
}

TEST_F(OnDeviceTranslationServiceControllerLifetimeTest,
       KeepsIdleServiceAfterMemoryPressureRecovers) {
  CreateController(kIdleTimeout);
  CreateTranslator();

  memory_consumer_registry_.NotifyUpdateMemoryLimitAndRelease(
      base::MemoryLimit::ModeratePressureThreshold());
  memory_consumer_registry_.NotifyUpdateMemoryLimit(
      base::MemoryLimit::NoPressureThreshold());

  DisconnectTranslators();
  task_environment_.FastForwardBy(kIdleTimeout - base::Seconds(1));
  EXPECT_TRUE(service_controller_->IsServiceRunning());
  task_environment_.FastForwardBy(base::Seconds(2));
  EXPECT_FALSE(service_controller_->IsServiceRunning());
}

// Tests that an availability request gets its answer even if the controller
// goes away while the library state loads.
TEST_F(OnDeviceTranslationServiceControllerTest,
       CanTranslateAnswersAfterControllerIsGone) {
  fake_installer_->InitNow(base::DoNothing());
  fake_installer_->set_defer_load_library_state(true);
  base::test::TestFuture<OnDeviceTranslationController::CanTranslateResult>
      future;
  service_controller_->CanTranslate("en", "es", future.GetCallback());
  EXPECT_FALSE(future.IsReady());

  mock_launcher_ = nullptr;
  service_controller_.reset();
  fake_installer_->FinishLoadLibraryState();
  EXPECT_EQ(future.Get(), OnDeviceTranslationController::CanTranslateResult::
                              kAfterDownloadLanguagePackNotReady);
}

// Tests that a cold-start `CreateTranslator()` waits for `LoadLibraryState()`
// before registering language packs, and rejects if the device turns out to be
// unsupported.
TEST_F(OnDeviceTranslationServiceControllerTest,
       CreateTranslatorWaitsForLibraryStateBeforeDownloadingPacks) {
  fake_installer_->set_defer_load_library_state(true);
  base::test::TestFuture<base::expected<
      mojo::PendingRemote<mojom::OnDeviceTranslator>, CreateTranslatorError>>
      future;
  service_controller_->CreateTranslator("en", "es", future.GetCallback());
  EXPECT_FALSE(future.IsReady());
  EXPECT_FALSE(service_controller_->IsIdle());
  EXPECT_TRUE(fake_installer_->RegisteredLanguagePacks().empty());

  fake_installer_->set_supported(false);
  fake_installer_->FinishLoadLibraryState();
  ASSERT_FALSE(future.Get().has_value());
  EXPECT_EQ(future.Get().error(), CreateTranslatorError::kUnsupportedDevice);
  EXPECT_TRUE(service_controller_->IsIdle());
  EXPECT_TRUE(fake_installer_->RegisteredLanguagePacks().empty());
}

// Tests that a `CreateTranslator()` call waiting for `LoadLibraryState()`
// settles if the controller is destroyed first.
TEST_F(OnDeviceTranslationServiceControllerTest,
       CreateTranslatorSettlesWhenControllerDestroyedDuringLibraryLoad) {
  fake_installer_->set_defer_load_library_state(true);
  base::test::TestFuture<base::expected<
      mojo::PendingRemote<mojom::OnDeviceTranslator>, CreateTranslatorError>>
      future;
  service_controller_->CreateTranslator("en", "es", future.GetCallback());
  EXPECT_FALSE(future.IsReady());

  mock_launcher_ = nullptr;
  service_controller_.reset();
  fake_installer_->FinishLoadLibraryState();
  ASSERT_FALSE(future.Get().has_value());
  EXPECT_EQ(future.Get().error(),
            CreateTranslatorError::kExceedsServiceCountLimitation);
}

TEST_F(OnDeviceTranslationServiceControllerLifetimeTest,
       PrepareAndTranslateLifecycle) {
  CreateController(kIdleTimeout);

  base::test::TestFuture<base::expected<void, CreateTranslatorError>> prep;
  service_controller_->PrepareTranslator("en", "es", prep.GetCallback());
  ASSERT_TRUE(prep.Get().has_value());
  EXPECT_EQ(launch_count_, 1);
  EXPECT_TRUE(service_controller_->IsServiceRunning());
  EXPECT_TRUE(service_controller_->IsIdle());

  // Translate and SplitSentences reuse the warm service and cached pipe.
  base::test::TestFuture<base::expected<std::string, TranslateError>> tr1;
  service_controller_->Translate("en", "es", "hello", tr1.GetCallback());
  EXPECT_EQ(tr1.Get(), base::ok(std::string("en->es:hello")));
  EXPECT_EQ(launch_count_, 1);

  base::test::TestFuture<
      base::expected<std::vector<std::string>, TranslateError>>
      split;
  service_controller_->SplitSentences("en", "es", "a. b.", split.GetCallback());
  ASSERT_TRUE(split.Get().has_value());
  EXPECT_THAT(split.Get().value(), ElementsAre("a", "b"));
  EXPECT_EQ(launch_count_, 1);

  // Idle timeout shuts down the service; the next Translate relaunches it.
  task_environment_.FastForwardBy(kIdleTimeout + base::Seconds(1));
  EXPECT_FALSE(service_controller_->IsServiceRunning());

  base::test::TestFuture<base::expected<std::string, TranslateError>> tr2;
  service_controller_->Translate("en", "es", "again", tr2.GetCallback());
  EXPECT_EQ(tr2.Get(), base::ok(std::string("en->es:again")));
  EXPECT_EQ(launch_count_, 2);

  // Memory pressure ends the idle service immediately; next call relaunches.
  memory_consumer_registry_.NotifyUpdateMemoryLimitAndRelease(
      base::MemoryLimit::ModeratePressureThreshold());
  EXPECT_FALSE(service_controller_->IsServiceRunning());
  memory_consumer_registry_.NotifyUpdateMemoryLimit(
      base::MemoryLimit::NoPressureThreshold());

  base::test::TestFuture<base::expected<std::string, TranslateError>> tr3;
  service_controller_->Translate("en", "es", "after", tr3.GetCallback());
  EXPECT_EQ(tr3.Get(), base::ok(std::string("en->es:after")));
  EXPECT_EQ(launch_count_, 3);
}

TEST_F(OnDeviceTranslationServiceControllerLifetimeTest,
       TranslateRejectsMissingPackAndHandlesCrash) {
  CreateController(kIdleTimeout);

  base::test::TestFuture<base::expected<std::string, TranslateError>> missing;
  service_controller_->Translate("en", "ja", "hi", missing.GetCallback());
  EXPECT_EQ(missing.Get(), base::unexpected(TranslateError::kFailed));
  EXPECT_EQ(launch_count_, 0);
  EXPECT_FALSE(fake_installer_->RegisteredLanguagePacks().contains(
      LanguagePackKey::kEn_Ja));

  base::test::TestFuture<base::expected<std::string, TranslateError>> same;
  service_controller_->Translate("en", "en", "hi", same.GetCallback());
  EXPECT_EQ(same.Get(), base::unexpected(TranslateError::kFailed));
  EXPECT_EQ(launch_count_, 0);

  // An in-flight Translate keeps the controller busy; crashing settles it with
  // kServiceCrashed, and a subsequent call launches a fresh service.
  fake_service_.set_hold_translate(true);
  base::test::TestFuture<base::expected<std::string, TranslateError>> crashed;
  service_controller_->Translate("en", "es", "boom", crashed.GetCallback());
  task_environment_.RunUntilIdle();
  EXPECT_FALSE(service_controller_->IsIdle());
  fake_service_.Disconnect();
  EXPECT_EQ(crashed.Get(), base::unexpected(TranslateError::kServiceCrashed));
  EXPECT_FALSE(service_controller_->IsServiceRunning());

  fake_service_.set_hold_translate(false);
  base::test::TestFuture<base::expected<std::string, TranslateError>> ok;
  service_controller_->Translate("en", "es", "ok", ok.GetCallback());
  EXPECT_EQ(ok.Get(), base::ok(std::string("en->es:ok")));
  EXPECT_EQ(launch_count_, 2);
}

// Tests that `CreateTranslator()` rejects same-language pairs instead of
// launching the service with an empty language pack list.
TEST_F(OnDeviceTranslationServiceControllerTest,
       CreateTranslatorRejectsSameLanguagePair) {
  fake_installer_->InitNow(base::DoNothing());
  EXPECT_CALL(*mock_launcher_, Launch).Times(0);

  base::test::TestFuture<base::expected<
      mojo::PendingRemote<mojom::OnDeviceTranslator>, CreateTranslatorError>>
      future;
  service_controller_->CreateTranslator("en", "en", future.GetCallback());

  ASSERT_FALSE(future.Get().has_value());
  EXPECT_EQ(future.Get().error(), CreateTranslatorError::kNotSupportedLanguage);
  EXPECT_FALSE(service_controller_->IsServiceRunning());
  EXPECT_TRUE(fake_installer_->RegisteredLanguagePacks().empty());
}

class ServiceControllerManagerTest : public testing::Test {
 protected:
  void SetUp() override {
    feature_list_.InitAndEnableFeatureWithParameters(
        blink::features::kTranslationAPI,
        {{"TranslationAPIMaxServiceCount", "2"},
         {"TranslationAPIServiceIdleTimeout", "20s"}});
    fake_installer_ =
        std::make_unique<FakeOnDeviceTranslationInstaller>(base::FilePath());
    fake_installer_->InitNow(base::DoNothing());
    fake_installer_->InstallLanguagePackNow(LanguagePackKey::kEn_Es);
    CreateManager();
  }

  void TearDown() override {
    manager_.reset();
    services_.clear();
    busy_translates_.clear();
    fake_installer_.reset();
  }

  void CreateManager() {
    manager_ = std::make_unique<ServiceControllerManager>(
        base::BindRepeating(&ServiceControllerManagerTest::CreateLauncher,
                            base::Unretained(this)));
    manager_->SetInstallerForTesting(fake_installer_.get());
  }

  // Returns whether `PrepareTranslator()` succeeds for `origin`.
  bool PrepareTranslator(const url::Origin& origin) {
    base::test::TestFuture<base::expected<void, CreateTranslatorError>> future;
    manager_->PrepareTranslator(origin, "en", "es", future.GetCallback());
    return future.Get().has_value();
  }

  // Starts a service for `origin` and holds one `Translate()` call in flight so
  // the controller stays busy until the service answers or disconnects.
  base::test::TestFuture<base::expected<std::string, TranslateError>>*
  StartBusyTranslate(const url::Origin& origin) {
    EXPECT_TRUE(PrepareTranslator(origin));
    services_.back()->set_hold_translate(true);
    auto& future = busy_translates_.emplace_back(
        std::make_unique<base::test::TestFuture<
            base::expected<std::string, TranslateError>>>());
    manager_->Translate(origin, "en", "es", "busy", future->GetCallback());
    task_environment_.RunUntilIdle();
    EXPECT_FALSE(future->IsReady());
    return future.get();
  }

  OnDeviceTranslationController::CanTranslateResult CanTranslate(
      const url::Origin& origin) {
    base::test::TestFuture<OnDeviceTranslationController::CanTranslateResult>
        future;
    manager_->CanTranslate(origin, "en", "es", future.GetCallback());
    return future.Get();
  }

  // Ends the service that was launched `index`-th and waits for `origin` to
  // observe the disconnect.
  void EndService(size_t index, const url::Origin& origin) {
    services_.at(index).reset();
    ASSERT_TRUE(base::test::RunUntil(
        [&] { return !manager_->IsServiceRunning(origin); }));
  }

  base::test::ScopedFeatureList feature_list_;
  base::test::SingleThreadTaskEnvironment task_environment_;
  base::TestMemoryConsumerRegistry memory_consumer_registry_;
  std::unique_ptr<FakeOnDeviceTranslationInstaller> fake_installer_;
  std::vector<std::unique_ptr<FakeOnDeviceTranslationService>> services_;
  std::unique_ptr<ServiceControllerManager> manager_;
  std::vector<std::unique_ptr<
      base::test::TestFuture<base::expected<std::string, TranslateError>>>>
      busy_translates_;
  // The result of `CreateTranslator()` in the services launched next.
  mojom::CreateTranslatorResult create_translator_result_ =
      mojom::CreateTranslatorResult::kSuccess;

 private:
  std::unique_ptr<OnDeviceTranslationServiceLauncher> CreateLauncher() {
    auto launcher = std::make_unique<MockServiceLauncher>();
    EXPECT_CALL(*launcher, Launch).WillRepeatedly([this]() {
      auto& service = services_.emplace_back(
          std::make_unique<FakeOnDeviceTranslationService>());
      service->set_create_translator_result(create_translator_result_);
      return service->BindNewPipeAndPassRemote();
    });
    return launcher;
  }
};

// Tests that destroying a controller settles the requests that wait in it.
TEST_F(ServiceControllerManagerTest,
       DestroyingControllerRejectsPendingRequest) {
  const auto origin = url::Origin::Create(GURL("https://a.test"));
  fake_installer_->set_install_language_packs_automatically(false);
  base::test::TestFuture<base::expected<void, CreateTranslatorError>>
      pending_future;
  manager_->PrepareTranslator(origin, "en", "ja", pending_future.GetCallback());
  task_environment_.RunUntilIdle();
  ASSERT_FALSE(pending_future.IsReady());

  manager_.reset();
  ASSERT_TRUE(pending_future.IsReady());
  EXPECT_EQ(pending_future.Get().error(),
            CreateTranslatorError::kExceedsServiceCountLimitation);
}

TEST_F(ServiceControllerManagerTest, RefusesNewOriginWhenAllServicesRun) {
  const auto origin_a = url::Origin::Create(GURL("https://a.test"));
  const auto origin_b = url::Origin::Create(GURL("https://b.test"));
  const auto origin_c = url::Origin::Create(GURL("https://c.test"));
  StartBusyTranslate(origin_a);
  StartBusyTranslate(origin_b);
  EXPECT_FALSE(PrepareTranslator(origin_c));
  EXPECT_TRUE(manager_->IsServiceRunning(origin_a));
  EXPECT_TRUE(manager_->IsServiceRunning(origin_b));
}

// Tests that a new origin replaces a controller whose service ended, even when
// it isn't the least recently used one.
TEST_F(ServiceControllerManagerTest, ReplacesControllerWithoutService) {
  const auto origin_a = url::Origin::Create(GURL("https://a.test"));
  const auto origin_b = url::Origin::Create(GURL("https://b.test"));
  const auto origin_c = url::Origin::Create(GURL("https://c.test"));
  StartBusyTranslate(origin_a);
  EXPECT_TRUE(PrepareTranslator(origin_b));

  // The service of `origin_b` ends, for example after its idle timeout. The
  // least recently used controller, the one of `origin_a`, still runs.
  EndService(1, origin_b);
  ASSERT_FALSE(manager_->IsServiceRunning(origin_b));
  ASSERT_TRUE(manager_->IsServiceRunning(origin_a));

  EXPECT_TRUE(PrepareTranslator(origin_c));
  EXPECT_TRUE(manager_->IsServiceRunning(origin_a));
  EXPECT_TRUE(manager_->IsServiceRunning(origin_c));
}

// Tests that a new origin replaces a controller whose service runs without a
// translator, for example because `CreateTranslator()` failed in it. Such a
// service only ends after the idle timeout, and must not hold a slot until
// then.
TEST_F(ServiceControllerManagerTest,
       ReplacesControllerWhoseServiceHasNoTranslator) {
  const auto origin_a = url::Origin::Create(GURL("https://a.test"));
  const auto origin_b = url::Origin::Create(GURL("https://b.test"));
  const auto origin_c = url::Origin::Create(GURL("https://c.test"));
  StartBusyTranslate(origin_a);

  create_translator_result_ =
      mojom::CreateTranslatorResult::kErrorFailedToCreateTranslator;
  EXPECT_FALSE(PrepareTranslator(origin_b));
  task_environment_.RunUntilIdle();
  ASSERT_TRUE(manager_->IsServiceRunning(origin_b));

  create_translator_result_ = mojom::CreateTranslatorResult::kSuccess;
  EXPECT_TRUE(PrepareTranslator(origin_c));
  EXPECT_TRUE(manager_->IsServiceRunning(origin_a));
  EXPECT_FALSE(manager_->IsServiceRunning(origin_b));
  EXPECT_TRUE(manager_->IsServiceRunning(origin_c));
}

// Tests that an availability probe from a third origin reports service limits
// when all controllers are busy and leaves a warm idle service running when a
// slot is reclaimable.
TEST_F(ServiceControllerManagerTest, CanTranslateKeepsIdleService) {
  const auto origin_a = url::Origin::Create(GURL("https://a.test"));
  const auto origin_b = url::Origin::Create(GURL("https://b.test"));
  const auto origin_c = url::Origin::Create(GURL("https://c.test"));
  StartBusyTranslate(origin_a);
  auto* busy_b = StartBusyTranslate(origin_b);

  EXPECT_EQ(CanTranslate(origin_c),
            OnDeviceTranslationController::CanTranslateResult::
                kNoExceedsServiceCountLimitation);

  // Finish the active call on `origin_b` so its service becomes idle while
  // staying warm in memory.
  services_.at(1)->AnswerPendingTranslate("en->es:busy");
  ASSERT_TRUE(busy_b->Wait());
  ASSERT_TRUE(manager_->IsServiceRunning(origin_a));
  ASSERT_TRUE(manager_->IsServiceRunning(origin_b));

  EXPECT_EQ(CanTranslate(origin_c),
            OnDeviceTranslationController::CanTranslateResult::kReadily);
  EXPECT_TRUE(manager_->IsServiceRunning(origin_a));
  EXPECT_TRUE(manager_->IsServiceRunning(origin_b));

  // A subsequent `PrepareTranslator()` call from `origin_c` still reclaims
  // `origin_b`.
  EXPECT_TRUE(PrepareTranslator(origin_c));
  EXPECT_TRUE(manager_->IsServiceRunning(origin_a));
  EXPECT_FALSE(manager_->IsServiceRunning(origin_b));
  EXPECT_TRUE(manager_->IsServiceRunning(origin_c));
}

// Tests that a controller with a request that waits for a download is kept,
// even when its service isn't running.
TEST_F(ServiceControllerManagerTest, KeepsControllerWithPendingRequest) {
  const auto origin_a = url::Origin::Create(GURL("https://a.test"));
  const auto origin_b = url::Origin::Create(GURL("https://b.test"));
  const auto origin_c = url::Origin::Create(GURL("https://c.test"));
  StartBusyTranslate(origin_a);

  // The en-ja language pack isn't installed, so the request waits.
  fake_installer_->set_install_language_packs_automatically(false);
  base::test::TestFuture<base::expected<void, CreateTranslatorError>>
      pending_future;
  manager_->PrepareTranslator(origin_b, "en", "ja",
                              pending_future.GetCallback());
  ASSERT_FALSE(pending_future.IsReady());
  ASSERT_FALSE(manager_->IsServiceRunning(origin_b));

  EXPECT_FALSE(PrepareTranslator(origin_c));
  EXPECT_FALSE(pending_future.IsReady());

  // The request still completes once the language pack is installed.
  fake_installer_->InstallLanguagePackNow(LanguagePackKey::kEn_Ja);
  EXPECT_TRUE(pending_future.Get().has_value());
}

// Tests that critical memory pressure with `kLRUCacheMemoryConsumer` enabled
// does not shrink the controller cache or evict busy services.
TEST_F(ServiceControllerManagerTest,
       KeepsBusyControllersUnderCriticalMemoryPressure) {
  manager_.reset();
  feature_list_.Reset();
  feature_list_.InitWithFeaturesAndParameters(
      {{blink::features::kTranslationAPI,
        {{"TranslationAPIMaxServiceCount", "2"},
         {"TranslationAPIServiceIdleTimeout", "20s"}}},
       {base::kLRUCacheMemoryConsumer, {}}},
      {});
  CreateManager();

  const auto origin_a = url::Origin::Create(GURL("https://a.test"));
  const auto origin_b = url::Origin::Create(GURL("https://b.test"));
  const auto origin_c = url::Origin::Create(GURL("https://c.test"));
  StartBusyTranslate(origin_a);
  StartBusyTranslate(origin_b);

  memory_consumer_registry_.NotifyUpdateMemoryLimitAndRelease(
      base::MemoryLimit::CriticalPressureThreshold());

  EXPECT_EQ(CanTranslate(origin_c),
            OnDeviceTranslationController::CanTranslateResult::
                kNoExceedsServiceCountLimitation);
  EXPECT_FALSE(PrepareTranslator(origin_c));
  EXPECT_TRUE(manager_->IsServiceRunning(origin_a));
  EXPECT_TRUE(manager_->IsServiceRunning(origin_b));
}

TEST_F(ServiceControllerManagerTest,
       IdleControllerEvictedAndBusyControllerBlocks) {
  const auto origin_a = url::Origin::Create(GURL("https://a.test"));
  const auto origin_b = url::Origin::Create(GURL("https://b.test"));
  const auto origin_c = url::Origin::Create(GURL("https://c.test"));

  auto prepare = [this](const url::Origin& origin) {
    base::test::TestFuture<base::expected<void, CreateTranslatorError>> future;
    manager_->PrepareTranslator(origin, "en", "es", future.GetCallback());
    return future.Get().has_value();
  };
  auto translate = [this](const url::Origin& origin, const std::string& input) {
    base::test::TestFuture<base::expected<std::string, TranslateError>> future;
    manager_->Translate(origin, "en", "es", input, future.GetCallback());
    return future.Get();
  };

  ASSERT_TRUE(prepare(origin_a));
  ASSERT_TRUE(prepare(origin_b));
  ASSERT_TRUE(manager_->IsServiceRunning(origin_a));
  ASSERT_TRUE(manager_->IsServiceRunning(origin_b));

  // Both origins are idle, so origin_c immediately evicts origin_a and runs.
  EXPECT_EQ(translate(origin_c, "hi"), base::ok(std::string("en->es:hi")));
  EXPECT_FALSE(manager_->IsServiceRunning(origin_a));
  EXPECT_TRUE(manager_->IsServiceRunning(origin_b));
  EXPECT_TRUE(manager_->IsServiceRunning(origin_c));

  // Hold active calls on origin_b and origin_c; origin_a is now blocked until
  // one finishes.
  services_.at(1)->set_hold_translate(true);
  services_.at(2)->set_hold_translate(true);
  base::test::TestFuture<base::expected<std::string, TranslateError>> held_b;
  base::test::TestFuture<base::expected<std::string, TranslateError>> held_c;
  manager_->Translate(origin_b, "en", "es", "b", held_b.GetCallback());
  manager_->Translate(origin_c, "en", "es", "c", held_c.GetCallback());
  task_environment_.RunUntilIdle();

  EXPECT_EQ(translate(origin_a, "blocked"),
            base::unexpected(TranslateError::kExceedsServiceCountLimitation));

  services_.at(1)->AnswerPendingTranslate("en->es:b");
  EXPECT_EQ(held_b.Get(), base::ok(std::string("en->es:b")));
  EXPECT_EQ(translate(origin_a, "now-ok"),
            base::ok(std::string("en->es:now-ok")));
  services_.at(2)->AnswerPendingTranslate("en->es:c");
  EXPECT_EQ(held_c.Get(), base::ok(std::string("en->es:c")));
}

}  // namespace
}  // namespace on_device_translation
