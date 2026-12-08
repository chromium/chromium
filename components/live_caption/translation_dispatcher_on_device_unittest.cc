// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/live_caption/translation_dispatcher_on_device.h"

#include <utility>

#include "base/functional/bind.h"
#include "base/location.h"
#include "base/memory/raw_ptr.h"
#include "base/run_loop.h"
#include "base/task/sequenced_task_runner.h"
#include "base/test/gmock_callback_support.h"
#include "base/test/gmock_expected_support.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/test_future.h"
#include "components/on_device_translation/service_controller.h"
#include "components/on_device_translation/test/fake_installer.h"
#include "components/on_device_translation/test/fake_translator.h"
#include "components/prefs/testing_pref_service.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/test_browser_context.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace captions {
namespace {

using ::on_device_translation::FakeOnDeviceTranslationInstaller;
using ::on_device_translation::OnDeviceTranslationController;
using ::testing::_;

class MockOnDeviceTranslationServiceController
    : public OnDeviceTranslationController {
 public:
  ~MockOnDeviceTranslationServiceController() override = default;
  MOCK_METHOD(void,
              CreateTranslator,
              (const std::string& source_lang,
               const std::string& target_lang,
               CreateTranslatorCallback callback),
              (override));
  MOCK_METHOD(void,
              CanTranslate,
              (const std::string& source_lang,
               const std::string& target_lang,
               CanTranslateCallback callback),
              (override));
  bool IsServiceRunning() const override { return true; }
  bool IsIdle() const override { return false; }
};

class TranslationDispatcherOnDeviceTest : public testing::Test {
 public:
  void SetUp() override {
    fake_installer_ =
        std::make_unique<FakeOnDeviceTranslationInstaller>(base::FilePath());
  }

  std::unique_ptr<TranslationDispatcherOnDevice> CreateTranslationDispatcher(
      std::unique_ptr<OnDeviceTranslationController> translation_controller) {
    return std::make_unique<TranslationDispatcherOnDevice>(
        std::move(translation_controller));
  }

  void OnTranslated(const TranslateEvent& result) {
    if (result.has_value()) {
      translated_text_ = result.value();
    }
  }

 protected:
  content::BrowserTaskEnvironment task_environment_;
  TestingPrefServiceSimple local_state_;
  std::string translated_text_;
  std::unique_ptr<on_device_translation::FakeTranslator> fake_translator_;
  std::unique_ptr<FakeOnDeviceTranslationInstaller> fake_installer_;

  TranslationDispatcherOnDeviceTest() = default;
};

TEST_F(TranslationDispatcherOnDeviceTest, GetTranslationSuccess) {
  base::RunLoop run_loop;
  auto mock_service_controller =
      std::make_unique<MockOnDeviceTranslationServiceController>();
  EXPECT_CALL(*mock_service_controller, CanTranslate("en-US", "es", _))
      .WillOnce(
          [](const std::string& source_lang, const std::string& target_lang,
             base::OnceCallback<void(
                 OnDeviceTranslationController::CanTranslateResult)> callback) {
            std::move(callback).Run(
                OnDeviceTranslationController::CanTranslateResult::kReadily);
          });
  EXPECT_CALL(*mock_service_controller, CreateTranslator("en-US", "es", _))
      .WillOnce([&](const std::string& source_lang,
                    const std::string& target_lang,
                    OnDeviceTranslationController::CreateTranslatorCallback
                        callback) {
        mojo::PendingRemote<on_device_translation::mojom::OnDeviceTranslator>
            remote;
        auto receiver = remote.InitWithNewPipeAndPassReceiver();
        fake_translator_ =
            std::make_unique<on_device_translation::FakeTranslator>(
                std::move(receiver));
        std::move(callback).Run(std::move(remote));
      });
  std::unique_ptr<TranslationDispatcherOnDevice> dispatcher =
      CreateTranslationDispatcher(std::move(mock_service_controller));
  TranslateEventCallback on_translated_cb = base::BindOnce(
      &TranslationDispatcherOnDeviceTest::OnTranslated, base::Unretained(this));
  dispatcher->GetTranslation(
      "Hello world", "en-US", "es",
      std::move(on_translated_cb).Then(run_loop.QuitClosure()));
  run_loop.Run();
  EXPECT_EQ(translated_text_, "Hola mundo");
}

TEST_F(TranslationDispatcherOnDeviceTest, GetTranslationFailure) {
  base::HistogramTester histogram_tester;
  base::RunLoop run_loop;
  auto mock_service_controller =
      std::make_unique<MockOnDeviceTranslationServiceController>();
  EXPECT_CALL(*mock_service_controller, CanTranslate("en-US", "es", _))
      .WillOnce(
          [](const std::string& source_lang, const std::string& target_lang,
             base::OnceCallback<void(
                 OnDeviceTranslationController::CanTranslateResult)> callback) {
            std::move(callback).Run(
                OnDeviceTranslationController::CanTranslateResult::kReadily);
          });
  EXPECT_CALL(*mock_service_controller, CreateTranslator("en-US", "es", _))
      .WillOnce(
          [](const std::string& source_lang, const std::string& target_lang,
             OnDeviceTranslationController::CreateTranslatorCallback callback) {
            std::move(callback).Run(base::unexpected(
                OnDeviceTranslationController::CreateTranslatorError::
                    kFailedToInitialize));
          });
  std::unique_ptr<TranslationDispatcherOnDevice> dispatcher =
      CreateTranslationDispatcher(std::move(mock_service_controller));
  TranslateEventCallback on_translated_cb = base::BindOnce(
      &TranslationDispatcherOnDeviceTest::OnTranslated, base::Unretained(this));
  dispatcher->GetTranslation(
      "Hello world", "en-US", "es",
      std::move(on_translated_cb).Then(run_loop.QuitClosure()));
  run_loop.Run();
  EXPECT_TRUE(translated_text_.empty());
  histogram_tester.ExpectUniqueSample(
      "Accessibility.LiveTranslate.OnDeviceTranslation.ErrorReason",
      OnDeviceTranslationErrorReason::kCreateTranslatorFailedToInitialize, 1);
}

TEST_F(TranslationDispatcherOnDeviceTest, GetTranslationFailureOnCanTranslate) {
  base::HistogramTester histogram_tester;
  base::RunLoop run_loop;
  auto mock_service_controller =
      std::make_unique<MockOnDeviceTranslationServiceController>();
  EXPECT_CALL(*mock_service_controller, CanTranslate("en-US", "es", _))
      .WillOnce(
          [](const std::string& source_lang, const std::string& target_lang,
             base::OnceCallback<void(
                 OnDeviceTranslationController::CanTranslateResult)> callback) {
            std::move(callback).Run(OnDeviceTranslationController::
                                        CanTranslateResult::kNoServiceCrashed);
          });
  EXPECT_CALL(*mock_service_controller, CreateTranslator("en-US", "es", _))
      .Times(0);
  std::unique_ptr<TranslationDispatcherOnDevice> dispatcher =
      CreateTranslationDispatcher(std::move(mock_service_controller));
  TranslateEventCallback on_translated_cb = base::BindOnce(
      &TranslationDispatcherOnDeviceTest::OnTranslated, base::Unretained(this));
  dispatcher->GetTranslation(
      "Hello world", "en-US", "es",
      std::move(on_translated_cb).Then(run_loop.QuitClosure()));
  run_loop.Run();
  EXPECT_TRUE(translated_text_.empty());
  histogram_tester.ExpectUniqueSample(
      "Accessibility.LiveTranslate.OnDeviceTranslation.ErrorReason",
      OnDeviceTranslationErrorReason::kCanTranslateServiceCrashed, 1);
}

TEST_F(TranslationDispatcherOnDeviceTest, GetTranslationChineseHantPreserved) {
  base::RunLoop run_loop;
  auto mock_service_controller =
      std::make_unique<MockOnDeviceTranslationServiceController>();
  auto* mock_service_controller_ptr = mock_service_controller.get();

  EXPECT_CALL(*mock_service_controller_ptr, CanTranslate("zh-Hant", "es", _))
      .WillOnce(
          [](const std::string& source_lang, const std::string& target_lang,
             base::OnceCallback<void(
                 OnDeviceTranslationController::CanTranslateResult)> callback) {
            std::move(callback).Run(
                OnDeviceTranslationController::CanTranslateResult::kReadily);
          });
  EXPECT_CALL(*mock_service_controller_ptr,
              CreateTranslator("zh-Hant", "es", _))
      .WillOnce([&](const std::string& source_lang,
                    const std::string& target_lang,
                    OnDeviceTranslationController::CreateTranslatorCallback
                        callback) {
        mojo::PendingRemote<on_device_translation::mojom::OnDeviceTranslator>
            remote;
        auto receiver = remote.InitWithNewPipeAndPassReceiver();
        fake_translator_ =
            std::make_unique<on_device_translation::FakeTranslator>(
                std::move(receiver));
        std::move(callback).Run(std::move(remote));
      });

  std::unique_ptr<TranslationDispatcherOnDevice> dispatcher =
      CreateTranslationDispatcher(std::move(mock_service_controller));

  TranslateEventCallback on_translated_cb = base::BindOnce(
      &TranslationDispatcherOnDeviceTest::OnTranslated, base::Unretained(this));
  dispatcher->GetTranslation(
      "Hello world", "zh-Hant", "es",
      std::move(on_translated_cb).Then(run_loop.QuitClosure()));
  run_loop.Run();
  EXPECT_EQ(translated_text_, "Hola mundo");
}

TEST_F(TranslationDispatcherOnDeviceTest, GetTranslationChineseTwPreserved) {
  base::RunLoop run_loop;
  auto mock_service_controller =
      std::make_unique<MockOnDeviceTranslationServiceController>();
  auto* mock_service_controller_ptr = mock_service_controller.get();

  EXPECT_CALL(*mock_service_controller_ptr, CanTranslate("zh-TW", "es", _))
      .WillOnce(
          [](const std::string& source_lang, const std::string& target_lang,
             base::OnceCallback<void(
                 OnDeviceTranslationController::CanTranslateResult)> callback) {
            std::move(callback).Run(
                OnDeviceTranslationController::CanTranslateResult::kReadily);
          });
  EXPECT_CALL(*mock_service_controller_ptr, CreateTranslator("zh-TW", "es", _))
      .WillOnce([&](const std::string& source_lang,
                    const std::string& target_lang,
                    OnDeviceTranslationController::CreateTranslatorCallback
                        callback) {
        mojo::PendingRemote<on_device_translation::mojom::OnDeviceTranslator>
            remote;
        auto receiver = remote.InitWithNewPipeAndPassReceiver();
        fake_translator_ =
            std::make_unique<on_device_translation::FakeTranslator>(
                std::move(receiver));
        std::move(callback).Run(std::move(remote));
      });

  std::unique_ptr<TranslationDispatcherOnDevice> dispatcher =
      CreateTranslationDispatcher(std::move(mock_service_controller));

  TranslateEventCallback on_translated_cb = base::BindOnce(
      &TranslationDispatcherOnDeviceTest::OnTranslated, base::Unretained(this));
  dispatcher->GetTranslation(
      "Hello world", "zh-TW", "es",
      std::move(on_translated_cb).Then(run_loop.QuitClosure()));
  run_loop.Run();
  EXPECT_EQ(translated_text_, "Hola mundo");
}

TEST_F(TranslationDispatcherOnDeviceTest,
       RecordsDownloadBlockedCanTranslateErrors) {
  using CanTranslateResult = OnDeviceTranslationController::CanTranslateResult;
  const std::pair<CanTranslateResult, OnDeviceTranslationErrorReason> kCases[] =
      {
          {CanTranslateResult::kNoNotEnoughDiskSpace,
           OnDeviceTranslationErrorReason::kCanTranslateNotEnoughDiskSpace},
          {CanTranslateResult::kNoDataSaverEnabled,
           OnDeviceTranslationErrorReason::kCanTranslateDataSaverEnabled},
          {CanTranslateResult::kNoMeteredConnectionBlocked,
           OnDeviceTranslationErrorReason::
               kCanTranslateMeteredConnectionBlocked},
      };

  for (const auto& [result, expected_reason] : kCases) {
    base::HistogramTester histogram_tester;
    base::RunLoop run_loop;
    auto mock_service_controller =
        std::make_unique<MockOnDeviceTranslationServiceController>();
    EXPECT_CALL(*mock_service_controller, CanTranslate("en-US", "es", _))
        .WillOnce(base::test::RunOnceCallback<2>(result));
    EXPECT_CALL(*mock_service_controller, CreateTranslator("en-US", "es", _))
        .Times(0);
    auto dispatcher =
        CreateTranslationDispatcher(std::move(mock_service_controller));
    dispatcher->GetTranslation(
        "Hello world", "en-US", "es",
        base::BindOnce(&TranslationDispatcherOnDeviceTest::OnTranslated,
                       base::Unretained(this))
            .Then(run_loop.QuitClosure()));
    run_loop.Run();
    histogram_tester.ExpectUniqueSample(
        "Accessibility.LiveTranslate.OnDeviceTranslation.ErrorReason",
        expected_reason, 1);
  }
}

// Regression test for crbug.com/573614372. After a translator has been created,
// a request for a different language pair must create a new translator instead
// of being queued behind a creation that has already completed.
TEST_F(TranslationDispatcherOnDeviceTest,
       GetTranslationAfterLanguagePairChange) {
  static constexpr std::pair<const char*, const char*> kLanguagePairs[] = {
      {"de-DE", "en"}, {"fr-FR", "en"}, {"fr-FR", "ru"}, {"en-US", "ru"}};

  auto mock_service_controller =
      std::make_unique<MockOnDeviceTranslationServiceController>();
  for (const auto& [source_language, target_language] : kLanguagePairs) {
    EXPECT_CALL(*mock_service_controller,
                CanTranslate(source_language, target_language, _))
        .WillOnce(base::test::RunOnceCallback<2>(
            OnDeviceTranslationController::CanTranslateResult::kReadily));
    EXPECT_CALL(*mock_service_controller,
                CreateTranslator(source_language, target_language, _))
        .WillOnce([this](const std::string& source_lang,
                         const std::string& target_lang,
                         OnDeviceTranslationController::CreateTranslatorCallback
                             callback) {
          mojo::PendingRemote<on_device_translation::mojom::OnDeviceTranslator>
              remote;
          fake_translator_ =
              std::make_unique<on_device_translation::FakeTranslator>(
                  remote.InitWithNewPipeAndPassReceiver());
          // Reply asynchronously so that requests can queue.
          base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
              FROM_HERE,
              base::BindOnce(std::move(callback), std::move(remote)));
        });
  }
  std::unique_ptr<TranslationDispatcherOnDevice> dispatcher =
      CreateTranslationDispatcher(std::move(mock_service_controller));

  for (const auto& [source_language, target_language] : kLanguagePairs) {
    SCOPED_TRACE(testing::Message()
                 << source_language << " -> " << target_language);
    base::test::TestFuture<TranslateEvent> future;
    base::test::TestFuture<TranslateEvent> queued_future;
    dispatcher->GetTranslation("Hello world", source_language, target_language,
                               future.GetCallback<const TranslateEvent&>());
    dispatcher->GetTranslation(
        "Bye", source_language, target_language,
        queued_future.GetCallback<const TranslateEvent&>());
    ASSERT_TRUE(future.Wait());
    EXPECT_THAT(future.Get(), base::test::ValueIs("Hola mundo"));
    ASSERT_TRUE(queued_future.Wait());
    EXPECT_THAT(queued_future.Get(), base::test::ValueIs("Translated: Bye"));

    // Subsequent requests for the same language pair must reuse the bound
    // translator rather than calling CanTranslate or CreateTranslator again.
    base::test::TestFuture<TranslateEvent> reuse_future;
    dispatcher->GetTranslation(
        "Again", source_language, target_language,
        reuse_future.GetCallback<const TranslateEvent&>());
    ASSERT_TRUE(reuse_future.Wait());
    EXPECT_THAT(reuse_future.Get(), base::test::ValueIs("Translated: Again"));
  }
}

}  // namespace
}  // namespace captions
