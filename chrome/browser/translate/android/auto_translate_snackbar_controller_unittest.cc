// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/translate/android/auto_translate_snackbar_controller.h"

#include <string>

#include "base/android/jni_android.h"
#include "base/functional/callback.h"
#include "base/location.h"
#include "base/run_loop.h"
#include "base/task/sequenced_task_runner.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/task_environment.h"
#include "components/language/core/browser/language_model.h"
#include "components/language/core/browser/language_prefs.h"
#include "components/language/core/browser/pref_names.h"
#include "components/pref_registry/pref_registry_syncable.h"
#include "components/sync_preferences/testing_pref_service_syncable.h"
#include "components/translate/core/browser/language_state.h"
#include "components/translate/core/browser/mock_translate_client.h"
#include "components/translate/core/browser/mock_translate_driver.h"
#include "components/translate/core/browser/mock_translate_ranker.h"
#include "components/translate/core/browser/translate_client.h"
#include "components/translate/core/browser/translate_download_manager.h"
#include "components/translate/core/browser/translate_manager.h"
#include "components/translate/core/browser/translate_pref_names.h"
#include "components/translate/core/browser/translate_prefs.h"
#include "components/translate/core/common/translate_errors.h"
#include "components/translate/core/common/translate_metrics.h"
#include "components/translate/core/common/translate_util.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

namespace translate {
namespace {

using ::testing::_;
using ::testing::Return;

class TestBridge : public AutoTranslateSnackbarController::Bridge {
 public:
  ~TestBridge() override;

  base::WeakPtr<TestBridge> GetWeakPtr() {
    return weak_ptr_factory_.GetWeakPtr();
  }

  std::string GetTargetLanguage() { return target_language_; }
  int show_count() const { return show_count_; }
  void SetOnShowCallback(base::OnceClosure callback) {
    on_show_callback_ = std::move(callback);
  }

  MOCK_METHOD(bool,
              CreateAutoTranslateSnackbarController,
              (JNIEnv*,
               content::WebContents*,
               AutoTranslateSnackbarController*),
              (override));

  void ShowSnackbar(JNIEnv* env, std::string target_language) override;
  void WasDismissed() override;
  bool IsSnackbarShowing() override;
  MOCK_METHOD(void, DismissSnackbar, (JNIEnv * env), (override));
  MOCK_METHOD(bool, CanShowSnackbar, (), (override));

 private:
  bool is_showing_ = false;
  int show_count_ = 0;
  std::string target_language_;
  base::OnceClosure on_show_callback_;
  base::WeakPtrFactory<TestBridge> weak_ptr_factory_{this};
};

TestBridge::~TestBridge() = default;

void TestBridge::ShowSnackbar(JNIEnv* env, std::string target_language) {
  ++show_count_;
  is_showing_ = true;
  target_language_ = std::move(target_language);
  if (auto callback = std::move(on_show_callback_)) {
    std::move(callback).Run();
  }
}

void TestBridge::WasDismissed() {
  is_showing_ = false;
}

bool TestBridge::IsSnackbarShowing() {
  return is_showing_;
}

class TestLanguageModel : public language::LanguageModel {
  std::vector<LanguageDetails> GetLanguages() override {
    return {LanguageDetails("en", 1.0)};
  }
};

class TestTranslateDriver : public testing::MockTranslateDriver {
 public:
  ~TestTranslateDriver() override;
  MOCK_METHOD(void, RevertTranslation, (int), (override));
  MOCK_METHOD(bool, IsIncognito, (), (const override));
  MOCK_METHOD(bool, HasCurrentPage, (), (const override));
};

TestTranslateDriver::~TestTranslateDriver() = default;

constexpr const char kInfobarEventHistogram[] =
    "Translate.CompactInfobar.Event";

class AutoTranslateSnackbarControllerTest : public ::testing::Test {
 public:
  AutoTranslateSnackbarControllerTest() {
    // Needed so that driver->ShowTranslteStep will work
    ON_CALL(driver_, IsIncognito()).WillByDefault(Return(false));
    ON_CALL(driver_, HasCurrentPage()).WillByDefault(Return(true));
    driver_.SetLastCommittedURL(GURL("http://www.example.com/"));
  }

 protected:
  void SetUp() override {
    ::testing::Test::SetUp();

    // Setup Mock Translate Manager
    pref_service_ =
        std::make_unique<sync_preferences::TestingPrefServiceSyncable>();
    language::LanguagePrefs::RegisterProfilePrefs(pref_service_->registry());
    TranslatePrefs::RegisterProfilePrefs(pref_service_->registry());

    ranker_ = std::make_unique<testing::MockTranslateRanker>();
    client_ = std::make_unique<testing::MockTranslateClient>(
        &driver_, pref_service_.get());
    // Make Translate Manager
    manager_ = std::make_unique<TranslateManager>(client_.get(), ranker_.get(),
                                                  language_model_.get());
    manager_->GetLanguageState()->set_translation_declined(false);
    TranslateDownloadManager::GetInstance()->ResetForTesting();
    TranslateDownloadManager::GetInstance()->set_application_locale("en");

    auto bridge = std::make_unique<TestBridge>();
    bridge_ = bridge->GetWeakPtr();

    auto_snackbar_controller_ =
        std::make_unique<AutoTranslateSnackbarController>(
            /* web_contents= */ nullptr, manager_->GetWeakPtr(),
            std::move(bridge));
  }

  void TearDown() override {
    TranslateDownloadManager::GetInstance()->ResetForTesting();
    ::testing::Test::TearDown();
  }

  void FlushUiTasks() {
    base::RunLoop run_loop;
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, run_loop.QuitClosure());
    run_loop.Run();
  }

  base::test::SingleThreadTaskEnvironment task_environment_;
  TestTranslateDriver driver_;
  std::unique_ptr<sync_preferences::TestingPrefServiceSyncable> pref_service_;
  std::unique_ptr<testing::MockTranslateClient> client_;
  std::unique_ptr<testing::MockTranslateRanker> ranker_;
  std::unique_ptr<TestLanguageModel> language_model_;
  std::unique_ptr<TranslateManager> manager_;

  base::WeakPtr<TestBridge> bridge_;
  std::unique_ptr<AutoTranslateSnackbarController> auto_snackbar_controller_;
};

TEST_F(AutoTranslateSnackbarControllerTest, CreateAndDismissSnackbarNoAction) {
  JNIEnv* env = base::android::AttachCurrentThread();
  EXPECT_CALL(*bridge_, DismissSnackbar(env));
  EXPECT_CALL(*bridge_, CanShowSnackbar()).WillRepeatedly(Return(true));

  // Show snackbar
  EXPECT_FALSE(bridge_->IsSnackbarShowing());
  auto_snackbar_controller_->ShowSnackbar("tl");
  EXPECT_FALSE(bridge_->IsSnackbarShowing());
  EXPECT_TRUE(auto_snackbar_controller_->IsShowing());
  FlushUiTasks();
  EXPECT_TRUE(bridge_->IsSnackbarShowing());
  EXPECT_EQ("tl", bridge_->GetTargetLanguage());

  // Dismiss snackbar from Java
  auto_snackbar_controller_->OnDismissNoAction();
  EXPECT_FALSE(bridge_->IsSnackbarShowing());
  EXPECT_FALSE(auto_snackbar_controller_->IsShowing());
}

TEST_F(AutoTranslateSnackbarControllerTest,
       CreateAndDismissSnackbarWithAction) {
  base::HistogramTester histogram_tester;

  JNIEnv* env = base::android::AttachCurrentThread();
  EXPECT_CALL(*bridge_, DismissSnackbar(env));
  EXPECT_CALL(driver_, RevertTranslation(_));
  EXPECT_CALL(*bridge_, CanShowSnackbar()).WillRepeatedly(Return(true));

  // Show snackbar and fake translation
  EXPECT_FALSE(bridge_->IsSnackbarShowing());
  manager_->PageTranslated("en", "tl", TranslateErrors::NONE);
  auto_snackbar_controller_->ShowSnackbar("tl");
  FlushUiTasks();
  EXPECT_TRUE(bridge_->IsSnackbarShowing());
  EXPECT_EQ("tl", bridge_->GetTargetLanguage());

  // Click on Undo translation from Java
  auto_snackbar_controller_->OnUndoActionPressed("tl");
  EXPECT_FALSE(bridge_->IsSnackbarShowing());

  // Check that the INFOBAR_REVERT histogram was recorded
  histogram_tester.ExpectUniqueSample(kInfobarEventHistogram,
                                      InfobarEvent::INFOBAR_REVERT, 1);
}

TEST_F(AutoTranslateSnackbarControllerTest, DismissFromNative) {
  JNIEnv* env = base::android::AttachCurrentThread();
  EXPECT_CALL(*bridge_, DismissSnackbar(env)).Times(2);
  EXPECT_CALL(*bridge_, CanShowSnackbar()).WillRepeatedly(Return(true));

  // Show snackbar
  EXPECT_FALSE(bridge_->IsSnackbarShowing());
  auto_snackbar_controller_->ShowSnackbar("tl");
  FlushUiTasks();
  EXPECT_TRUE(bridge_->IsSnackbarShowing());
  EXPECT_EQ("tl", bridge_->GetTargetLanguage());

  auto_snackbar_controller_->NativeDismissSnackbar();
}

TEST_F(AutoTranslateSnackbarControllerTest,
       CreateAuotTranslateSnackbarFailsThenSucceeds) {
  JNIEnv* env = base::android::AttachCurrentThread();

  // The first call to CreateAutoTranslateSnakbarController fails.
  EXPECT_CALL(*bridge_, CanShowSnackbar()).WillRepeatedly(Return(false));
  EXPECT_CALL(*bridge_, CreateAutoTranslateSnackbarController(env, _, _))
      .WillOnce(Return(false));
  EXPECT_CALL(*bridge_, DismissSnackbar(env));

  auto_snackbar_controller_->ShowSnackbar("tl");
  FlushUiTasks();

  // The Snackbar should not be showing if the controller was not created.
  EXPECT_FALSE(auto_snackbar_controller_->IsShowing());

  // The second call to CreateAutoTranslateSnakbarController succeeds.
  EXPECT_CALL(*bridge_, CreateAutoTranslateSnackbarController(env, _, _))
      .WillOnce(Return(true));

  auto_snackbar_controller_->ShowSnackbar("tl");
  FlushUiTasks();

  // The Snackbar should now be showing since the controller was succefully
  // created.
  EXPECT_TRUE(auto_snackbar_controller_->IsShowing());
}

TEST_F(AutoTranslateSnackbarControllerTest,
       ShowSnackbarWhileShowingDismissesPrevious) {
  JNIEnv* env = base::android::AttachCurrentThread();
  EXPECT_CALL(*bridge_, CanShowSnackbar())
      .WillOnce(Return(true))
      .WillOnce(Return(false));
  EXPECT_CALL(*bridge_, DismissSnackbar(env))
      .WillOnce([&](JNIEnv*) { bridge_->WasDismissed(); })
      .WillOnce(Return());
  EXPECT_CALL(*bridge_, CreateAutoTranslateSnackbarController(env, _, _))
      .WillOnce(Return(true));

  auto_snackbar_controller_->ShowSnackbar("tl");
  FlushUiTasks();
  EXPECT_TRUE(bridge_->IsSnackbarShowing());
  EXPECT_EQ("tl", bridge_->GetTargetLanguage());

  auto_snackbar_controller_->ShowSnackbar("es");
  FlushUiTasks();
  EXPECT_TRUE(bridge_->IsSnackbarShowing());
  EXPECT_EQ("es", bridge_->GetTargetLanguage());
}

TEST_F(AutoTranslateSnackbarControllerTest, NativeDismissCancelsPendingShow) {
  JNIEnv* env = base::android::AttachCurrentThread();
  // Once from NativeDismissSnackbar() and once from the destructor in TearDown.
  EXPECT_CALL(*bridge_, DismissSnackbar(env)).Times(2);

  auto_snackbar_controller_->ShowSnackbar("tl");
  EXPECT_TRUE(auto_snackbar_controller_->IsShowing());
  EXPECT_FALSE(bridge_->IsSnackbarShowing());

  auto_snackbar_controller_->NativeDismissSnackbar();
  EXPECT_FALSE(auto_snackbar_controller_->IsShowing());

  FlushUiTasks();
  EXPECT_FALSE(bridge_->IsSnackbarShowing());
  EXPECT_EQ(0, bridge_->show_count());
}

TEST_F(AutoTranslateSnackbarControllerTest, DestroyCancelsPendingShow) {
  JNIEnv* env = base::android::AttachCurrentThread();
  bool show_called = false;
  bridge_->SetOnShowCallback(
      base::BindLambdaForTesting([&]() { show_called = true; }));
  EXPECT_CALL(*bridge_, DismissSnackbar(env));

  auto_snackbar_controller_->ShowSnackbar("tl");
  auto_snackbar_controller_.reset();

  FlushUiTasks();
  EXPECT_FALSE(show_called);
}

TEST_F(AutoTranslateSnackbarControllerTest, SecondShowReplacesPendingShow) {
  JNIEnv* env = base::android::AttachCurrentThread();
  EXPECT_CALL(*bridge_, DismissSnackbar(env));
  EXPECT_CALL(*bridge_, CanShowSnackbar()).WillRepeatedly(Return(true));

  auto_snackbar_controller_->ShowSnackbar("tl");
  auto_snackbar_controller_->ShowSnackbar("es");

  FlushUiTasks();
  EXPECT_TRUE(bridge_->IsSnackbarShowing());
  EXPECT_EQ(1, bridge_->show_count());
  EXPECT_EQ("es", bridge_->GetTargetLanguage());
}

TEST_F(AutoTranslateSnackbarControllerTest,
       OnUndoActionPressedCancelsPendingShow) {
  JNIEnv* env = base::android::AttachCurrentThread();
  EXPECT_CALL(*bridge_, DismissSnackbar(env));
  EXPECT_CALL(driver_, RevertTranslation(_));
  EXPECT_CALL(*bridge_, CanShowSnackbar()).WillRepeatedly(Return(true));

  manager_->PageTranslated("en", "tl", TranslateErrors::NONE);
  auto_snackbar_controller_->ShowSnackbar("tl");
  FlushUiTasks();
  EXPECT_TRUE(bridge_->IsSnackbarShowing());
  EXPECT_EQ(1, bridge_->show_count());

  // Queue a second snackbar, then press Undo before the posted task runs.
  auto_snackbar_controller_->ShowSnackbar("es");
  auto_snackbar_controller_->OnUndoActionPressed("tl");
  EXPECT_FALSE(auto_snackbar_controller_->IsShowing());

  FlushUiTasks();
  EXPECT_FALSE(bridge_->IsSnackbarShowing());
  EXPECT_EQ(1, bridge_->show_count());
}

TEST_F(AutoTranslateSnackbarControllerTest,
       OnUndoActionPressedWithDestroyedManager) {
  JNIEnv* env = base::android::AttachCurrentThread();
  EXPECT_CALL(*bridge_, DismissSnackbar(env));
  EXPECT_CALL(*bridge_, CanShowSnackbar()).WillRepeatedly(Return(true));

  auto_snackbar_controller_->ShowSnackbar("tl");
  FlushUiTasks();
  EXPECT_TRUE(bridge_->IsSnackbarShowing());

  manager_.reset();
  auto_snackbar_controller_->OnUndoActionPressed("tl");
  EXPECT_FALSE(bridge_->IsSnackbarShowing());
  EXPECT_FALSE(auto_snackbar_controller_->IsShowing());
}

TEST_F(AutoTranslateSnackbarControllerTest,
       SynchronousDestructionDuringShowSnackbar) {
  JNIEnv* env = base::android::AttachCurrentThread();
  EXPECT_CALL(*bridge_, DismissSnackbar(env));
  EXPECT_CALL(*bridge_, CanShowSnackbar()).WillRepeatedly(Return(true));
  bridge_->SetOnShowCallback(base::BindLambdaForTesting([&]() {
    auto_snackbar_controller_.reset();
    manager_.reset();
  }));

  // ShowSnackbar() posts asynchronously, so the controller and manager remain
  // alive when ShowSnackbar() returns.
  auto_snackbar_controller_->ShowSnackbar("tl");
  EXPECT_NE(auto_snackbar_controller_, nullptr);
  EXPECT_NE(manager_, nullptr);

  // When the posted task runs, destroying the controller and manager during
  // Bridge::ShowSnackbar() completes safely.
  FlushUiTasks();
  EXPECT_EQ(auto_snackbar_controller_, nullptr);
  EXPECT_EQ(manager_, nullptr);
}

}  // namespace
}  // namespace translate
