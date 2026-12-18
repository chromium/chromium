// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/translate/content/browser/content_translate_driver.h"

#include <memory>
#include <string>
#include <vector>

#include "base/run_loop.h"
#include "base/scoped_observation.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/bind.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "base/values.h"
#include "build/build_config.h"
#include "components/language/core/browser/language_model.h"
#include "components/language/core/browser/language_prefs.h"
#include "components/sync_preferences/testing_pref_service_syncable.h"
#include "components/translate/content/browser/content_record_page_language.h"
#include "components/translate/core/browser/language_state.h"
#include "components/translate/core/browser/mock_translate_client.h"
#include "components/translate/core/browser/mock_translate_ranker.h"
#include "components/translate/core/browser/translate_download_manager.h"
#include "components/translate/core/browser/translate_manager.h"
#include "components/translate/core/browser/translate_pref_names.h"
#include "components/translate/core/browser/translate_prefs.h"
#include "components/translate/core/common/language_detection_details.h"
#include "components/translate/core/common/translate_constants.h"
#include "components/translate/core/common/translate_features.h"
#include "components/variations/scoped_variations_ids_provider.h"
#include "content/public/browser/back_forward_cache.h"
#include "content/public/browser/global_routing_id.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_entry.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/test/back_forward_cache_util.h"
#include "content/public/test/navigation_simulator.h"
#include "content/public/test/render_frame_host_test_support.h"
#include "content/public/test/test_renderer_host.h"
#include "content/public/test/web_contents_tester.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "net/base/net_errors.h"
#include "pdf/buildflags.h"
#include "services/network/public/cpp/weak_wrapper_shared_url_loader_factory.h"
#include "services/network/test/test_url_loader_factory.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/accessibility/accessibility_features.h"
#include "url/gurl.h"

#if BUILDFLAG(ENABLE_PDF)
#include "components/pdf/browser/pdf_document_helper.h"
#include "components/pdf/browser/pdf_document_helper_client.h"
#include "components/translate/content/browser/pdf_translation_coordinator.h"
#include "pdf/mojom/pdf.mojom.h"
#include "ui/gfx/geometry/point_f.h"
#endif

namespace translate {

using ::base::i18n::LanguageTag;

class MockTranslateAgent : public translate::mojom::TranslateAgent {
 public:
  MockTranslateAgent() = default;
  ~MockTranslateAgent() override = default;

  mojo::PendingRemote<translate::mojom::TranslateAgent> BindToNewPageRemote() {
    receiver_.reset();
    return receiver_.BindNewPipeAndPassRemote();
  }

  void TranslateFrame(const std::string& translate_script,
                      const std::string& source_lang,
                      const std::string& target_lang,
                      TranslateFrameCallback callback) override {
    called_translate_ = true;
    translate_count_++;
    if (hold_translate_callback_) {
      // Mimic a translation that doesn't finish.
      pending_translate_callback_ = std::move(callback);
      return;
    }
    std::move(callback).Run(false, source_lang, target_lang, translate_error_);
  }

  void RevertTranslation() override {
    called_revert_ = true;
  }

#if BUILDFLAG(ENABLE_PDF)
  void PdfPageCaptured(const std::u16string& contents,
                       const std::string& pdf_lang,
                       const GURL& url) override {}
#endif

  void Disconnect() {
    receiver_.reset();
  }

  void FlushForTesting() { receiver_.FlushForTesting(); }

  bool called_translate_ = false;
  bool called_revert_ = false;
  bool hold_translate_callback_ = false;
  TranslateFrameCallback pending_translate_callback_;
  int translate_count_ = 0;
  // The error that translations report.
  translate::TranslateErrors translate_error_ =
      translate::TranslateErrors::NONE;

 private:
  mojo::Receiver<translate::mojom::TranslateAgent> receiver_{this};
};

// A simple test observer that tracks whether it was notified.
class TestTranslationObserver
    : public ContentTranslateDriver::TranslationObserver {
 public:
  TestTranslationObserver() = default;
  ~TestTranslationObserver() override = default;

  void OnIsPageTranslatedChanged(content::WebContents*) override {}
  void OnTranslateEnabledChanged(content::WebContents*) override {}
};

// A test observer that records the errors of the translations it's notified of.
class TranslationResultObserver
    : public ContentTranslateDriver::TranslationObserver {
 public:
  void OnPageTranslated(std::string_view source_lang,
                        std::string_view translated_lang,
                        TranslateErrors error_type) override {
    errors.push_back(error_type);
  }

  std::vector<TranslateErrors> errors;
};

class MockLanguageModel : public language::LanguageModel {
 public:
  std::vector<LanguageDetails> GetLanguages() override {
    languages_called_count_++;
    if (on_get_languages_callback_) {
      std::move(on_get_languages_callback_).Run();
    }
    return {LanguageDetails("en", 1.0)};
  }

  int languages_called_count() const { return languages_called_count_; }
  void reset_called_count() { languages_called_count_ = 0; }
  void set_on_get_languages_callback(base::OnceClosure callback) {
    on_get_languages_callback_ = std::move(callback);
  }

 private:
  int languages_called_count_ = 0;
  base::OnceClosure on_get_languages_callback_;
};

#if BUILDFLAG(ENABLE_PDF)
class DummyPDFDocumentHelperClient : public pdf::PDFDocumentHelperClient {
 public:
  DummyPDFDocumentHelperClient() = default;
  ~DummyPDFDocumentHelperClient() override = default;
};

class FakePdfListener : public pdf::mojom::PdfListener {
 public:
  FakePdfListener() = default;
  ~FakePdfListener() override = default;

  void SetCaretPosition(const gfx::PointF& position) override {}
  void MoveRangeSelectionExtent(const gfx::PointF& extent) override {}
  void SetSelectionBase(const gfx::PointF& base) override {}
  void GetPdfBytes(uint32_t size_limit, GetPdfBytesCallback callback) override {
    std::move(callback).Run(pdf::mojom::PdfListener::GetPdfBytesStatus::kFailed,
                            std::vector<uint8_t>(), 0);
  }
  void GetPageText(int32_t page_index, GetPageTextCallback callback) override {
    std::move(callback).Run(std::u16string());
  }
  void GetMostVisiblePageIndex(
      GetMostVisiblePageIndexCallback callback) override {
    std::move(callback).Run(std::nullopt);
  }
  void HasMeaningfulText(HasMeaningfulTextCallback callback) override {
    std::move(callback).Run(has_meaningful_text_);
  }
  void HasJavaScript(HasJavaScriptCallback callback) override {
    std::move(callback).Run(has_javascript_);
  }
  void IsPasswordProtected(IsPasswordProtectedCallback callback) override {
    std::move(callback).Run(is_password_protected_);
  }
#if BUILDFLAG(ENABLE_PDF_SAVE_TO_DRIVE)
  void GetSaveDataBufferHandlerForDrive(
      pdf::mojom::SaveRequestType request_type,
      GetSaveDataBufferHandlerForDriveCallback callback) override {
    std::move(callback).Run(nullptr);
  }
#endif

  void set_has_meaningful_text(bool has_meaningful_text) {
    has_meaningful_text_ = has_meaningful_text;
  }
  void set_has_javascript(bool has_javascript) {
    has_javascript_ = has_javascript;
  }
  void set_is_password_protected(bool is_password_protected) {
    is_password_protected_ = is_password_protected;
  }

 private:
  bool has_meaningful_text_ = false;
  bool has_javascript_ = false;
  bool is_password_protected_ = false;
};
#endif  // BUILDFLAG(ENABLE_PDF)

class ContentTranslateDriverTest : public content::RenderViewHostTestHarness {
 public:
  ContentTranslateDriverTest() = default;
  explicit ContentTranslateDriverTest(
      base::test::TaskEnvironment::TimeSource time_source)
      : content::RenderViewHostTestHarness(time_source) {}
  ~ContentTranslateDriverTest() override = default;

  void SetUp() override {
    content::RenderViewHostTestHarness::SetUp();

    // Register sync preferences.
    language::LanguagePrefs::RegisterProfilePrefs(pref_service_.registry());
    translate::TranslatePrefs::RegisterProfilePrefs(pref_service_.registry());
    pref_service_.registry()->RegisterBooleanPref(
        prefs::kOfferTranslateEnabled, true);

    driver_ = std::make_unique<ContentTranslateDriver>(
        *web_contents(), /*url_language_histogram=*/nullptr);

    mock_translate_client_ =
        std::make_unique<translate::testing::MockTranslateClient>(
            driver_.get(), &pref_service_);

    ON_CALL(*mock_translate_client_, GetAcceptLanguagesService())
        .WillByDefault(::testing::Return(nullptr));

    translate_manager_ = std::make_unique<TranslateManager>(
        mock_translate_client_.get(), &mock_translate_ranker_,
        &mock_language_model_);

    driver_->set_translate_manager(translate_manager_.get());
  }

  void TearDown() override {
    if (driver_) {
      driver_->set_translate_manager(nullptr);
    }
    translate_manager_.reset();
    mock_translate_client_.reset();
    driver_.reset();
    content::RenderViewHostTestHarness::TearDown();
  }

 protected:
  sync_preferences::TestingPrefServiceSyncable pref_service_;
  std::unique_ptr<ContentTranslateDriver> driver_;
  std::unique_ptr<translate::testing::MockTranslateClient> mock_translate_client_;
  translate::testing::MockTranslateRanker mock_translate_ranker_;
  MockLanguageModel mock_language_model_;
  std::unique_ptr<TranslateManager> translate_manager_;
};

// Test that adding and removing observers works correctly.
TEST_F(ContentTranslateDriverTest, AddRemoveObserver) {
  TestTranslationObserver observer;

  driver_->AddTranslationObserver(&observer);
  driver_->RemoveTranslationObserver(&observer);

  // Should not crash when driver is destroyed.
}

// Regression test for https://crbug.com/474819145
// Verifies that destroying ContentTranslateDriver with observers still
// registered does not crash. This can happen when WebContents is destroyed
// before Java-side cleanup callbacks have a chance to remove observers.
TEST_F(ContentTranslateDriverTest, DestroyWithObserverStillRegistered) {
  TestTranslationObserver observer;

  driver_->AddTranslationObserver(&observer);

  // Intentionally NOT removing the observer before destroying the driver.
  // This simulates the race condition where WebContents destruction happens
  // before the Java-side observer cleanup.
  driver_->set_translate_manager(nullptr);
  translate_manager_.reset();
  mock_translate_client_.reset();
  driver_.reset();

  // If we get here without crashing, the test passes.
  // Previously, this would trigger a DUMP_WILL_BE_CHECK failure in
  // ObserverList's destructor because observers were still registered.
}

// Test with multiple observers not removed.
TEST_F(ContentTranslateDriverTest, DestroyWithMultipleObservers) {
  TestTranslationObserver observer1;
  TestTranslationObserver observer2;
  TestTranslationObserver observer3;

  driver_->AddTranslationObserver(&observer1);
  driver_->AddTranslationObserver(&observer2);
  driver_->AddTranslationObserver(&observer3);

  // Remove only one observer.
  driver_->RemoveTranslationObserver(&observer2);

  // Destroy with observer1 and observer3 still registered.
  driver_->set_translate_manager(nullptr);
  translate_manager_.reset();
  mock_translate_client_.reset();
  driver_.reset();

  // Should not crash.
}

#if !BUILDFLAG(IS_ANDROID)
// Side panel (Reading Mode) translate agents are not used on Android.

// Test page registration with both main page and side panel agents.
TEST_F(ContentTranslateDriverTest, RegisterPageMainAndSidePanel) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {translate::kEnableTranslatePdf, features::kReadAnythingTranslation}, {});

  MockTranslateAgent main_agent;
  MockTranslateAgent side_panel_agent;

  // 1. Register the standard main page first.
  translate::LanguageDetectionDetails main_details;
  main_details.url = GURL("https://example.com");
  main_details.adopted_language = "en";
  main_details.is_model_reliable = true;

  driver_->RegisterPage(main_agent.BindToNewPageRemote(), main_details, true);

  constexpr int kActiveSeqNo = 1;

  // When mimetype is NOT PDF, translating should go to main agent.
  content::WebContentsTester::For(web_contents())->SetMainFrameMimeType("text/html");
  driver_->TranslatePage(kActiveSeqNo, "script", "en", "fr");
  EXPECT_TRUE(
      base::test::RunUntil([&]() { return main_agent.called_translate_; }));
  EXPECT_FALSE(side_panel_agent.called_translate_);

  // Reset flag
  main_agent.called_translate_ = false;

  // 2. Register the side panel page using the Reading Mode host.
  translate::LanguageDetectionDetails side_panel_details;
  side_panel_details.url =
      GURL("chrome-untrusted://read-anything-side-panel.top-chrome/");
  side_panel_details.adopted_language = "en";
  side_panel_details.is_model_reliable = true;

  driver_->RegisterPage(side_panel_agent.BindToNewPageRemote(), side_panel_details,
                        true);

  // When mimetype is NOT PDF and side panel is open, translating goes to
  // main_agent and side_panel_agent.
  EXPECT_CALL(*mock_translate_client_, IsReadingModeOpen())
      .WillRepeatedly(::testing::Return(true));
  content::WebContentsTester::For(web_contents())
      ->SetMainFrameMimeType("text/html");
  driver_->TranslatePage(kActiveSeqNo, "script", "en", "fr");
  EXPECT_TRUE(
      base::test::RunUntil([&]() { return main_agent.called_translate_; }));
  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return side_panel_agent.called_translate_; }));

  // Reset flags
  main_agent.called_translate_ = false;
  side_panel_agent.called_translate_ = false;

  // When mimetype IS PDF, main_agent is excluded and only side_panel_agent
  // receives translation.
  content::WebContentsTester::For(web_contents())->SetMainFrameMimeType("application/pdf");
  driver_->TranslatePage(kActiveSeqNo, "script", "en", "fr");
  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return side_panel_agent.called_translate_; }));
  EXPECT_FALSE(main_agent.called_translate_);
}

// Test that disconnecting the side panel agent does not delete the main page
// agent. Test that disconnecting the side panel agent does not delete the main
// page agent.
TEST_F(ContentTranslateDriverTest, SidePanelDisconnectDoesNotEraseMainAgent) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {translate::kEnableTranslatePdf, features::kReadAnythingTranslation}, {});

  EXPECT_CALL(*mock_translate_client_, IsReadingModeOpen())
      .WillRepeatedly(::testing::Return(true));

  MockTranslateAgent main_agent;
  MockTranslateAgent side_panel_agent;

  // 1. Register main page
  translate::LanguageDetectionDetails main_details;
  main_details.url = GURL("https://example.com");
  main_details.adopted_language = "en";
  main_details.is_model_reliable = true;
  driver_->RegisterPage(main_agent.BindToNewPageRemote(), main_details, true);

  constexpr int kActiveSeqNo = 1;

  // 2. Register side panel agent
  translate::LanguageDetectionDetails side_panel_details;
  side_panel_details.url =
      GURL("chrome-untrusted://read-anything-side-panel.top-chrome/");
  side_panel_details.adopted_language = "en";
  side_panel_details.is_model_reliable = true;
  driver_->RegisterPage(side_panel_agent.BindToNewPageRemote(),
                        side_panel_details, true);

  // Both should be registered and receptive.
  content::WebContentsTester::For(web_contents())
      ->SetMainFrameMimeType("text/html");
  driver_->TranslatePage(kActiveSeqNo, "script", "en", "fr");
  EXPECT_TRUE(
      base::test::RunUntil([&]() { return main_agent.called_translate_; }));
  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return side_panel_agent.called_translate_; }));
  main_agent.called_translate_ = false;
  side_panel_agent.called_translate_ = false;

  // 3. Trigger disconnect on side panel agent
  side_panel_agent.Disconnect();

  // (Optional) In PDF mode, only the side panel agent would translate.
  // Verify it does not receive translation using TestFuture as a FIFO queue
  // flush.
  content::WebContentsTester::For(web_contents())
      ->SetMainFrameMimeType("application/pdf");
  driver_->TranslatePage(kActiveSeqNo, "script", "en", "fr");
  {
    base::test::TestFuture<void> flush_future;
    base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, flush_future.GetCallback());
    EXPECT_TRUE(flush_future.Wait());
    EXPECT_FALSE(side_panel_agent.called_translate_);
  }

  // But the main agent should still receive translation (it was not deleted)!
  // Reading Mode is still open, so this call would reach side_panel_agent too
  // if it were alive.
  content::WebContentsTester::For(web_contents())
      ->SetMainFrameMimeType("text/html");
  driver_->TranslatePage(kActiveSeqNo, "script", "en", "fr");
  EXPECT_TRUE(
      base::test::RunUntil([&]() { return main_agent.called_translate_; }));
  EXPECT_FALSE(side_panel_agent.called_translate_);
  main_agent.called_translate_ = false;

  // 4. Trigger disconnect on main agent
  main_agent.Disconnect();

  // Now both are gone, so translating should not reach main_agent either.
  driver_->TranslatePage(kActiveSeqNo, "script", "en", "fr");
  {
    base::test::TestFuture<void> flush_future;
    base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, flush_future.GetCallback());
    EXPECT_TRUE(flush_future.Wait());
    EXPECT_FALSE(main_agent.called_translate_);
  }
}

// Test that multiple agents translating in parallel only trigger a single
// OnPageTranslated notification t
TEST_F(ContentTranslateDriverTest,
       MultipleAgentsTranslateCoordinatesResponses) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(features::kReadAnythingTranslation);

  EXPECT_CALL(*mock_translate_client_, IsReadingModeOpen())
      .WillRepeatedly(::testing::Return(true));

  MockTranslateAgent main_agent;
  MockTranslateAgent side_panel_agent;

  class CountingTranslationObserver
      : public ContentTranslateDriver::TranslationObserver {
   public:
    void OnPageTranslated(std::string_view source_lang,
                          std::string_view translated_lang,
                          translate::TranslateErrors error_type) override {
      page_translated_count_++;
      last_error_ = error_type;
    }
    int page_translated_count_ = 0;
    translate::TranslateErrors last_error_ = translate::TranslateErrors::NONE;
  } observer;

  driver_->AddTranslationObserver(&observer);

  // 1. Register main page
  translate::LanguageDetectionDetails main_details;
  main_details.url = GURL("https://example.com");
  main_details.adopted_language = "en";
  main_details.is_model_reliable = true;
  driver_->RegisterPage(main_agent.BindToNewPageRemote(), main_details, true);

  constexpr int kActiveSeqNo = 1;

  // 2. Register side panel agent
  translate::LanguageDetectionDetails side_panel_details;
  side_panel_details.url =
      GURL("chrome-untrusted://read-anything-side-panel.top-chrome/");
  side_panel_details.adopted_language = "en";
  driver_->RegisterPage(side_panel_agent.BindToNewPageRemote(),
                        side_panel_details, true);

  // 3. Trigger translation with both agents bound and active.
  content::WebContentsTester::For(web_contents())
      ->SetMainFrameMimeType("text/html");
  driver_->TranslatePage(kActiveSeqNo, "script", "en", "fr");
  EXPECT_TRUE(
      base::test::RunUntil([&]() { return main_agent.called_translate_; }));
  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return side_panel_agent.called_translate_; }));

  // Despite two agents executing, OnPageTranslated should be called only
  // ONCE.
  EXPECT_EQ(observer.page_translated_count_, 1);
  EXPECT_EQ(observer.last_error_, translate::TranslateErrors::NONE);

  driver_->RemoveTranslationObserver(&observer);
}

// Test that reloading a page preserves the side panel agent and updates its
// sequence number mapping cleanly.
TEST_F(ContentTranslateDriverTest, PageReloadPreservesSidePanelAgent) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(translate::kEnableTranslatePdf);

  MockTranslateAgent main_agent1;
  MockTranslateAgent side_panel_agent;

  // 1. Register main page first.
  translate::LanguageDetectionDetails main_details1;
  main_details1.url = GURL("https://example.com");
  main_details1.adopted_language = "en";
  main_details1.is_model_reliable = true;
  driver_->RegisterPage(main_agent1.BindToNewPageRemote(), main_details1, true);

  // Active page sequence number is now 1.
  constexpr int kSeqNo1 = 1;

  // 2. Register side panel agent.
  translate::LanguageDetectionDetails side_panel_details;
  side_panel_details.url =
      GURL("chrome-untrusted://read-anything-side-panel.top-chrome/");
  side_panel_details.adopted_language = "en";
  side_panel_details.is_model_reliable = true;
  driver_->RegisterPage(side_panel_agent.BindToNewPageRemote(), side_panel_details,
                        true);

  // Both agents are registered under sequence number 1.
  content::WebContentsTester::For(web_contents())->SetMainFrameMimeType("application/pdf");
  driver_->TranslatePage(kSeqNo1, "script", "en", "fr");
  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return side_panel_agent.called_translate_; }));
  side_panel_agent.called_translate_ = false;

  // 3. Navigate/Reload to same or new URL. This changes the MainFrame PageUkmSourceId.
  NavigateAndCommit(GURL("https://example.com/reloaded"));

  // Navigating to a new page should immediately revert any active translation
  // in the preserved side panel agent.
  EXPECT_TRUE(
      base::test::RunUntil([&]() { return side_panel_agent.called_revert_; }));
  side_panel_agent.called_revert_ = false;

  // 4. Register the new page. The side panel agent should not be reverted a
  // second time when migrated to the new sequence number.
  MockTranslateAgent main_agent2;
  translate::LanguageDetectionDetails main_details2;
  main_details2.url = GURL("https://example.com/reloaded");
  main_details2.adopted_language = "en";
  main_details2.is_model_reliable = true;
  driver_->RegisterPage(main_agent2.BindToNewPageRemote(), main_details2, true);
  side_panel_agent.FlushForTesting();
  EXPECT_FALSE(side_panel_agent.called_revert_);

  // The active page sequence number is updated to 2 (kSeqNo2).
  constexpr int kSeqNo2 = 2;

  // 5. Translating with the new sequence number kSeqNo2 under PDF should
  // correctly invoke the moved/preserved side panel agent.
  content::WebContentsTester::For(web_contents())->SetMainFrameMimeType("application/pdf");
  driver_->TranslatePage(kSeqNo2, "script", "en", "fr");
  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return side_panel_agent.called_translate_; }));
}

// With kReadAnythingTranslation disabled, an open Reading Mode side
// panel should not receive translations for non-PDF pages, but should still
// receive them for PDFs.
TEST_F(ContentTranslateDriverTest,
       SidePanelNotTranslatedForNonPdfWhenTranslationDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures({translate::kEnableTranslatePdf},
                                {features::kReadAnythingTranslation});

  EXPECT_CALL(*mock_translate_client_, IsReadingModeOpen())
      .WillRepeatedly(::testing::Return(true));

  MockTranslateAgent main_agent;
  MockTranslateAgent side_panel_agent;

  translate::LanguageDetectionDetails main_details;
  main_details.url = GURL("https://example.com");
  main_details.adopted_language = "en";
  main_details.is_model_reliable = true;
  driver_->RegisterPage(main_agent.BindToNewPageRemote(), main_details, true);

  translate::LanguageDetectionDetails side_panel_details;
  side_panel_details.url =
      GURL("chrome-untrusted://read-anything-side-panel.top-chrome/");
  side_panel_details.adopted_language = "en";
  side_panel_details.is_model_reliable = true;
  driver_->RegisterPage(side_panel_agent.BindToNewPageRemote(),
                        side_panel_details, true);

  constexpr int kActiveSeqNo = 1;

  // Non-PDF: only the main agent should be translated.
  content::WebContentsTester::For(web_contents())
      ->SetMainFrameMimeType("text/html");
  driver_->TranslatePage(kActiveSeqNo, "script", "en", "fr");
  EXPECT_TRUE(
      base::test::RunUntil([&]() { return main_agent.called_translate_; }));
  // Flush any remaining pending tasks so a side panel call would have landed.
  base::RunLoop().RunUntilIdle();
  EXPECT_FALSE(side_panel_agent.called_translate_);

  main_agent.called_translate_ = false;

  // PDF: the side panel agent is still used regardless of the feature.
  content::WebContentsTester::For(web_contents())
      ->SetMainFrameMimeType("application/pdf");
  driver_->TranslatePage(kActiveSeqNo, "script", "en", "fr");
  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return side_panel_agent.called_translate_; }));
  EXPECT_FALSE(main_agent.called_translate_);
}

// RevertTranslation must only revert agents that actually received a
// TranslateFrame call; otherwise an untranslated agent hits NOTREACHED()
// because the translate library was never injected into its isolated world.
TEST_F(ContentTranslateDriverTest,
       RevertTranslationOnlyRevertsTranslatedAgents) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures({translate::kEnableTranslatePdf},
                                {features::kReadAnythingTranslation});

  EXPECT_CALL(*mock_translate_client_, IsReadingModeOpen())
      .WillRepeatedly(::testing::Return(true));

  MockTranslateAgent main_agent;
  MockTranslateAgent side_panel_agent;

  translate::LanguageDetectionDetails main_details;
  main_details.url = GURL("https://example.com");
  main_details.adopted_language = "en";
  main_details.is_model_reliable = true;
  driver_->RegisterPage(main_agent.BindToNewPageRemote(), main_details, true);

  translate::LanguageDetectionDetails side_panel_details;
  side_panel_details.url =
      GURL("chrome-untrusted://read-anything-side-panel.top-chrome/");
  side_panel_details.adopted_language = "en";
  side_panel_details.is_model_reliable = true;
  driver_->RegisterPage(side_panel_agent.BindToNewPageRemote(),
                        side_panel_details, true);

  constexpr int kActiveSeqNo = 1;
  auto flush_tasks = []() {
    base::test::TestFuture<void> flush_future;
    base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, flush_future.GetCallback());
    EXPECT_TRUE(flush_future.Wait());
  };

  // Non-PDF with kReadAnythingTranslation disabled: only main_agent is
  // translated, so RevertTranslation must only revert main_agent.
  content::WebContentsTester::For(web_contents())
      ->SetMainFrameMimeType("text/html");
  driver_->TranslatePage(kActiveSeqNo, "script", "en", "fr");
  EXPECT_TRUE(
      base::test::RunUntil([&]() { return main_agent.called_translate_; }));
  flush_tasks();
  EXPECT_FALSE(side_panel_agent.called_translate_);

  driver_->RevertTranslation(kActiveSeqNo);
  EXPECT_TRUE(
      base::test::RunUntil([&]() { return main_agent.called_revert_; }));
  flush_tasks();
  EXPECT_FALSE(side_panel_agent.called_revert_);

  main_agent.called_translate_ = false;
  main_agent.called_revert_ = false;

  // PDF: only side_panel_agent is translated, so RevertTranslation must only
  // revert side_panel_agent.
  content::WebContentsTester::For(web_contents())
      ->SetMainFrameMimeType("application/pdf");
  driver_->TranslatePage(kActiveSeqNo, "script", "en", "fr");
  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return side_panel_agent.called_translate_; }));
  flush_tasks();
  EXPECT_FALSE(main_agent.called_translate_);

  driver_->RevertTranslation(kActiveSeqNo);
  EXPECT_TRUE(
      base::test::RunUntil([&]() { return side_panel_agent.called_revert_; }));
  flush_tasks();
  EXPECT_FALSE(main_agent.called_revert_);

  // Re-registering side_panel_agent after translation clears its translated
  // state, so RevertTranslation does not revert the new untranslated pipe.
  side_panel_agent.called_translate_ = false;
  side_panel_agent.called_revert_ = false;
  driver_->TranslatePage(kActiveSeqNo, "script", "en", "fr");
  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return side_panel_agent.called_translate_; }));
  driver_->RegisterPage(side_panel_agent.BindToNewPageRemote(),
                        side_panel_details, true);
  driver_->RevertTranslation(kActiveSeqNo);
  flush_tasks();
  EXPECT_FALSE(side_panel_agent.called_revert_);
}

// Navigating to a new document while Reading Mode is open and translated must
// revert the persistent side panel agent so translating and reverting the new
// page work cleanly.
TEST_F(ContentTranslateDriverTest,
       CrossDocumentNavigationRevertsTranslatedSidePanelAgent) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(features::kReadAnythingTranslation);

  EXPECT_CALL(*mock_translate_client_, IsReadingModeOpen())
      .WillRepeatedly(::testing::Return(true));
  content::WebContentsTester::For(web_contents())
      ->SetMainFrameMimeType("text/html");

  MockTranslateAgent main_agent1;
  MockTranslateAgent side_panel_agent;

  NavigateAndCommit(GURL("https://example.com/page1"));

  translate::LanguageDetectionDetails main_details1;
  main_details1.url = GURL("https://example.com/page1");
  main_details1.adopted_language = "en";
  main_details1.is_model_reliable = true;
  driver_->RegisterPage(main_agent1.BindToNewPageRemote(), main_details1, true);

  translate::LanguageDetectionDetails side_panel_details;
  side_panel_details.url =
      GURL("chrome-untrusted://read-anything-side-panel.top-chrome/");
  side_panel_details.adopted_language = "en";
  side_panel_details.is_model_reliable = true;
  driver_->RegisterPage(side_panel_agent.BindToNewPageRemote(),
                        side_panel_details, true);

  constexpr int kSeqNo1 = 1;
  driver_->TranslatePage(kSeqNo1, "script", "en", "fr");
  EXPECT_TRUE(
      base::test::RunUntil([&]() { return main_agent1.called_translate_; }));
  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return side_panel_agent.called_translate_; }));
  EXPECT_TRUE(translate_manager_->GetLanguageState()->IsPageTranslated());
  side_panel_agent.called_translate_ = false;

  // Cross-document navigation reverts the persistent side panel agent before
  // the new page even registers.
  NavigateAndCommit(GURL("https://example.com/page2"));
  EXPECT_TRUE(
      base::test::RunUntil([&]() { return side_panel_agent.called_revert_; }));
  side_panel_agent.called_revert_ = false;

  // Register the new page; side_panel_agent should not be reverted again.
  MockTranslateAgent main_agent2;
  translate::LanguageDetectionDetails main_details2;
  main_details2.url = GURL("https://example.com/page2");
  main_details2.adopted_language = "en";
  main_details2.is_model_reliable = true;
  driver_->RegisterPage(main_agent2.BindToNewPageRemote(), main_details2, true);
  side_panel_agent.FlushForTesting();
  EXPECT_FALSE(side_panel_agent.called_revert_);

  // Translating and reverting the new page should work on both agents.
  constexpr int kSeqNo2 = 2;
  driver_->TranslatePage(kSeqNo2, "script", "en", "fr");
  EXPECT_TRUE(
      base::test::RunUntil([&]() { return main_agent2.called_translate_; }));
  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return side_panel_agent.called_translate_; }));
  EXPECT_TRUE(translate_manager_->GetLanguageState()->IsPageTranslated());

  driver_->RevertTranslation(kSeqNo2);
  EXPECT_TRUE(
      base::test::RunUntil([&]() { return main_agent2.called_revert_; }));
  EXPECT_TRUE(
      base::test::RunUntil([&]() { return side_panel_agent.called_revert_; }));
}

// Navigating away when the side panel agent was never translated must not send
// RevertTranslation(), because the translate script was never injected.
TEST_F(ContentTranslateDriverTest,
       NavigationDoesNotRevertUntranslatedSidePanelAgent) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(features::kReadAnythingTranslation);

  EXPECT_CALL(*mock_translate_client_, IsReadingModeOpen())
      .WillRepeatedly(::testing::Return(true));
  content::WebContentsTester::For(web_contents())
      ->SetMainFrameMimeType("text/html");

  MockTranslateAgent main_agent1;
  MockTranslateAgent side_panel_agent;

  NavigateAndCommit(GURL("https://example.com/page1"));

  translate::LanguageDetectionDetails main_details1;
  main_details1.url = GURL("https://example.com/page1");
  main_details1.adopted_language = "en";
  main_details1.is_model_reliable = true;
  driver_->RegisterPage(main_agent1.BindToNewPageRemote(), main_details1, true);

  translate::LanguageDetectionDetails side_panel_details;
  side_panel_details.url =
      GURL("chrome-untrusted://read-anything-side-panel.top-chrome/");
  side_panel_details.adopted_language = "en";
  side_panel_details.is_model_reliable = true;
  driver_->RegisterPage(side_panel_agent.BindToNewPageRemote(),
                        side_panel_details, true);

  NavigateAndCommit(GURL("https://example.com/page2"));

  MockTranslateAgent main_agent2;
  translate::LanguageDetectionDetails main_details2;
  main_details2.url = GURL("https://example.com/page2");
  main_details2.adopted_language = "en";
  main_details2.is_model_reliable = true;
  driver_->RegisterPage(main_agent2.BindToNewPageRemote(), main_details2, true);

  side_panel_agent.FlushForTesting();
  EXPECT_FALSE(side_panel_agent.called_revert_);
}

// Same-document navigations (e.g. fragment links) preserve the page's
// translated state, so the side panel agent must not be reverted.
TEST_F(ContentTranslateDriverTest,
       SameDocumentNavigationDoesNotRevertSidePanelAgent) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(features::kReadAnythingTranslation);

  EXPECT_CALL(*mock_translate_client_, IsReadingModeOpen())
      .WillRepeatedly(::testing::Return(true));
  content::WebContentsTester::For(web_contents())
      ->SetMainFrameMimeType("text/html");

  MockTranslateAgent main_agent;
  MockTranslateAgent side_panel_agent;

  NavigateAndCommit(GURL("https://example.com/page1"));

  translate::LanguageDetectionDetails main_details;
  main_details.url = GURL("https://example.com/page1");
  main_details.adopted_language = "en";
  main_details.is_model_reliable = true;
  driver_->RegisterPage(main_agent.BindToNewPageRemote(), main_details, true);

  translate::LanguageDetectionDetails side_panel_details;
  side_panel_details.url =
      GURL("chrome-untrusted://read-anything-side-panel.top-chrome/");
  side_panel_details.adopted_language = "en";
  side_panel_details.is_model_reliable = true;
  driver_->RegisterPage(side_panel_agent.BindToNewPageRemote(),
                        side_panel_details, true);

  constexpr int kSeqNo1 = 1;
  driver_->TranslatePage(kSeqNo1, "script", "en", "fr");
  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return side_panel_agent.called_translate_; }));

  auto simulator = content::NavigationSimulator::CreateRendererInitiated(
      GURL("https://example.com/page1#section"), main_rfh());
  simulator->CommitSameDocument();

  side_panel_agent.FlushForTesting();
  EXPECT_FALSE(side_panel_agent.called_revert_);
}
#endif  // !BUILDFLAG(IS_ANDROID)

// Verifies that RegisterPage returns early and safely when web_contents() is null.
TEST_F(ContentTranslateDriverTest, RegisterPageWithNullWebContents) {
  MockTranslateAgent agent;
  translate::LanguageDetectionDetails details;
  details.url = GURL("https://example.com");
  details.adopted_language = "fr";
  details.is_model_reliable = true;

  DeleteContents();
  ASSERT_EQ(driver_->web_contents(), nullptr);

  // RegisterPage should return early when web_contents() is null without crashing.
  driver_->RegisterPage(agent.BindToNewPageRemote(), details, true);

  // Translation should not have been initiated.
  EXPECT_EQ(mock_language_model_.languages_called_count(), 0);
}

// Verifies that when PDF translation feature is disabled, RegisterPage on a PDF
// does not trigger the PDF translatability check via PDFTranslationCoordinator,
// but directly initiates translation.
TEST_F(ContentTranslateDriverTest, RegisterPdfPageWhenPdfTranslationDisabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(translate::kEnableTranslatePdf);

  content::WebContentsTester::For(web_contents())
      ->SetMainFrameMimeType("application/pdf");

  MockTranslateAgent agent;
  translate::LanguageDetectionDetails details;
  details.url = GURL("https://example.com/test.pdf");
  details.adopted_language = "fr";
  details.is_model_reliable = true;

  driver_->RegisterPage(agent.BindToNewPageRemote(), details, true);

  // When kEnableTranslatePdf is disabled, IsPdfTranslation() is false, so
  // InitiateTranslation is called synchronously during RegisterPage.
  EXPECT_EQ(mock_language_model_.languages_called_count(), 1);
#if BUILDFLAG(ENABLE_PDF)
  EXPECT_EQ(PDFTranslationCoordinator::GetForCurrentDocument(
                web_contents()->GetPrimaryMainFrame()),
            nullptr);
#endif
}

// Verifies that when a non-PDF page is registered with the PDF translation
// feature enabled, IsPdfTranslation() is false and translation is initiated
// directly without using PDFTranslationCoordinator.
TEST_F(ContentTranslateDriverTest, RegisterNonPdfPageWhenPdfTranslationEnabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(translate::kEnableTranslatePdf);

  content::WebContentsTester::For(web_contents())
      ->SetMainFrameMimeType("text/html");

  MockTranslateAgent agent;
  translate::LanguageDetectionDetails details;
  details.url = GURL("https://example.com/page.html");
  details.adopted_language = "fr";
  details.is_model_reliable = true;

  driver_->RegisterPage(agent.BindToNewPageRemote(), details, true);

  // For non-PDF pages, IsPdfTranslation() is false, so InitiateTranslation
  // is called synchronously during RegisterPage.
  EXPECT_EQ(mock_language_model_.languages_called_count(), 1);
#if BUILDFLAG(ENABLE_PDF)
  EXPECT_EQ(PDFTranslationCoordinator::GetForCurrentDocument(
                web_contents()->GetPrimaryMainFrame()),
            nullptr);
#endif
}

#if BUILDFLAG(ENABLE_PDF)
// Tests for PDF translation eligibility coordination in ContentTranslateDriver.
class ContentTranslateDriverPdfTest : public ContentTranslateDriverTest {
 public:
  ContentTranslateDriverPdfTest() {
    scoped_feature_list_.InitAndEnableFeature(translate::kEnableTranslatePdf);
  }

  void SetUp() override {
    ContentTranslateDriverTest::SetUp();
    NavigateAndCommit(GURL("https://example.com/test.pdf"));
    content::WebContentsTester::For(web_contents())
        ->SetMainFrameMimeType("application/pdf");

    pdf::PDFDocumentHelper::CreateForCurrentDocument(
        main_rfh(), std::make_unique<DummyPDFDocumentHelperClient>());
    pdf_helper_ = pdf::PDFDocumentHelper::GetForCurrentDocument(main_rfh());
  }

  void TearDown() override {
    pdf_helper_ = nullptr;
    ContentTranslateDriverTest::TearDown();
  }

 protected:
  base::test::ScopedFeatureList scoped_feature_list_;
  raw_ptr<pdf::PDFDocumentHelper> pdf_helper_ = nullptr;
};

// Verifies that for an eligible translatable PDF, RegisterPage defers translation
// initiation until the translatability check passes.
TEST_F(ContentTranslateDriverPdfTest, RegisterPdfPageTranslatable) {
  FakePdfListener listener;
  listener.set_has_meaningful_text(true);
  listener.set_has_javascript(false);
  mojo::Receiver<pdf::mojom::PdfListener> receiver(&listener);
  pdf_helper_->SetListener(receiver.BindNewPipeAndPassRemote());

  MockTranslateAgent agent;
  translate::LanguageDetectionDetails details;
  details.url = GURL("https://example.com/test.pdf");
  details.adopted_language = "fr";
  details.is_model_reliable = true;

  driver_->RegisterPage(agent.BindToNewPageRemote(), details, true);

  auto* coordinator =
      PDFTranslationCoordinator::GetForCurrentDocument(main_rfh());
  ASSERT_NE(coordinator, nullptr);
  EXPECT_EQ(coordinator->status(),
            PDFTranslationCoordinator::TranslatabilityStatus::kNotChecked);
  // Translation should NOT be initiated yet before translatability check completes.
  EXPECT_EQ(mock_language_model_.languages_called_count(), 0);

  // Complete document loading and wait for translation initiation to be called.
  base::RunLoop run_loop;
  mock_language_model_.set_on_get_languages_callback(run_loop.QuitClosure());
  pdf_helper_->OnDocumentLoadComplete();
  run_loop.Run();

  EXPECT_EQ(coordinator->status(),
            PDFTranslationCoordinator::TranslatabilityStatus::kTranslatable);
  // Translation should now have been initiated.
  EXPECT_EQ(mock_language_model_.languages_called_count(), 1);
  EXPECT_EQ(translate_manager_->GetLanguageState()->pdf_translatability_status(),
            translate::LanguageState::PdfTranslatabilityStatus::kTranslatable);
}

// Verifies that for an untranslatable PDF, RegisterPage does NOT initiate translation,
// sets the PDF translatability status to untranslatable, and updates page-level
// translation criteria.
TEST_F(ContentTranslateDriverPdfTest, RegisterPdfPageUntranslatable) {
  FakePdfListener listener;
  listener.set_has_meaningful_text(false);
  listener.set_has_javascript(false);
  mojo::Receiver<pdf::mojom::PdfListener> receiver(&listener);
  pdf_helper_->SetListener(receiver.BindNewPipeAndPassRemote());

  MockTranslateAgent agent;
  translate::LanguageDetectionDetails details;
  details.url = GURL("https://example.com/test.pdf");
  details.adopted_language = "fr";
  details.is_model_reliable = true;

  driver_->RegisterPage(agent.BindToNewPageRemote(), details, true);

  auto* coordinator =
      PDFTranslationCoordinator::GetForCurrentDocument(main_rfh());
  ASSERT_NE(coordinator, nullptr);
  EXPECT_EQ(coordinator->status(),
            PDFTranslationCoordinator::TranslatabilityStatus::kNotChecked);
  EXPECT_EQ(mock_language_model_.languages_called_count(), 0);

  // Complete document loading and flush Mojo IPC to ensure translatability
  // checks and coordinator updates complete.
  pdf_helper_->OnDocumentLoadComplete();
  receiver.FlushForTesting();
  receiver.FlushForTesting();

  EXPECT_EQ(coordinator->status(),
            PDFTranslationCoordinator::TranslatabilityStatus::kUntranslatable);
  // Untranslatable PDF must not initiate translation.
  EXPECT_EQ(mock_language_model_.languages_called_count(), 0);
  EXPECT_EQ(translate_manager_->GetLanguageState()->pdf_translatability_status(),
            translate::LanguageState::PdfTranslatabilityStatus::kUntranslatable);
  EXPECT_FALSE(
      translate_manager_->GetLanguageState()->page_level_translation_criteria_met());
}

#if !BUILDFLAG(IS_ANDROID)
TEST_F(ContentTranslateDriverTest, MaybeTriggerPendingPdfTranslationTest) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(translate::kEnableTranslatePdf);

  // Mark the page as PDF
  content::WebContentsTester::For(web_contents())
      ->SetMainFrameMimeType("application/pdf");

  // Create mock agents
  MockTranslateAgent main_agent;
  MockTranslateAgent side_panel_agent;

  // 1. Register main page
  translate::LanguageDetectionDetails main_details;
  main_details.url = GURL("https://example.com");
  main_details.adopted_language = "en";
  main_details.is_model_reliable = true;
  driver_->RegisterPage(main_agent.BindToNewPageRemote(), main_details, true);

  // 2. Set pending translation languages on LanguageState
  std::optional<LanguageTag> source_lang =
      base::i18n::GetKnownLanguageTag("fr");
  std::optional<LanguageTag> target_lang =
      base::i18n::GetKnownLanguageTag("en");
  translate_manager_->GetLanguageState()->SetPendingTranslationLanguages(
      *source_lang, *target_lang);

  // 3. Register the side panel page using the Reading Mode host.
  translate::LanguageDetectionDetails side_panel_details;
  side_panel_details.url =
      GURL("chrome-untrusted://read-anything-side-panel.top-chrome/");
  side_panel_details.adopted_language = "en";
  side_panel_details.is_model_reliable = true;
  driver_->RegisterPage(side_panel_agent.BindToNewPageRemote(),
                        side_panel_details, true);

  // Verify that translation is NOT triggered automatically upon side panel
  // registration.
  EXPECT_FALSE(side_panel_agent.called_translate_);
  EXPECT_FALSE(main_agent.called_translate_);
  EXPECT_TRUE(translate_manager_->GetLanguageState()
                  ->pending_source_language()
                  .has_value());
  EXPECT_TRUE(translate_manager_->GetLanguageState()
                  ->pending_target_language()
                  .has_value());

  // 4. Explicitly trigger pending PDF translation.
  driver_->MaybeTriggerPendingPdfTranslation();

  // Re-run loop to let Mojo and translation triggers complete.
  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return side_panel_agent.called_translate_; }));

  // Verify that translation is triggered on the side panel agent.
  EXPECT_TRUE(side_panel_agent.called_translate_);
  EXPECT_FALSE(main_agent.called_translate_);

  // Verify that pending translation languages are cleared after triggering.
  EXPECT_FALSE(translate_manager_->GetLanguageState()
                   ->pending_source_language()
                   .has_value());
  EXPECT_FALSE(translate_manager_->GetLanguageState()
                   ->pending_target_language()
                   .has_value());
}

class ContentTranslateDriverPdfRetranslationTest
    : public ContentTranslateDriverTest {
 public:
  ContentTranslateDriverPdfRetranslationTest()
      : ContentTranslateDriverTest(
            base::test::TaskEnvironment::TimeSource::MOCK_TIME) {
    scoped_feature_list_.InitAndEnableFeature(translate::kEnableTranslatePdf);
  }

  void SetUp() override {
    ContentTranslateDriverTest::SetUp();
    content::WebContentsTester::For(web_contents())
        ->SetMainFrameMimeType("application/pdf");
    // The timeout only runs while the contents are visible.
    web_contents()->WasShown();
    ON_CALL(*mock_translate_client_, IsTranslatableURL(::testing::_))
        .WillByDefault(::testing::Return(true));
    ON_CALL(*mock_translate_client_, IsReadingModeOpen())
        .WillByDefault(::testing::Return(true));
    TranslateDownloadManager::GetInstance()->set_url_loader_factory(
        base::MakeRefCounted<network::WeakWrapperSharedURLLoaderFactory>(
            &test_url_loader_factory_));
    test_url_loader_factory_.SetInterceptor(base::BindLambdaForTesting(
        [&](const network::ResourceRequest& request) {
          test_url_loader_factory_.AddResponse(request.url.spec(),
                                               "dummy_script_content");
        }));
    translate::LanguageDetectionDetails details;
    details.url =
        GURL("chrome-untrusted://read-anything-side-panel.top-chrome/");
    driver_->RegisterPage(side_panel_agent_.BindToNewPageRemote(), details,
                          /*page_level_translation_criteria_met=*/true);
    driver_->AddTranslationObserver(&observer_);
  }

  void TearDown() override {
    driver_->RemoveTranslationObserver(&observer_);
    TranslateDownloadManager::GetInstance()->ResetForTesting();
    ContentTranslateDriverTest::TearDown();
  }

 protected:
  LanguageState* language_state() {
    return translate_manager_->GetLanguageState();
  }

  // Translates the PDF from French to English so that Reading Mode's agent is
  // marked translated, then clears the test observers.
  void MarkTranslated() {
    language_state()->LanguageDetermined(
        "fr", /*page_level_translation_criteria_met=*/true);
    driver_->TranslatePage(/*page_seq_no=*/1, "script", "fr", "en");
    task_environment()->RunUntilIdle();
    ASSERT_TRUE(language_state()->IsPageTranslated());
    side_panel_agent_.called_translate_ = false;
    side_panel_agent_.called_revert_ = false;
    side_panel_agent_.translate_count_ = 0;
    observer_.errors.clear();
  }

  base::test::ScopedFeatureList scoped_feature_list_;
  // Fetching the translate script adds the variations header, which needs a
  // VariationsIdsProvider.
  variations::test::ScopedVariationsIdsProvider scoped_variations_ids_provider_{
      variations::VariationsIdsProvider::Mode::kUseSignedInState};
  network::TestURLLoaderFactory test_url_loader_factory_;
  MockTranslateAgent side_panel_agent_;
  TranslationResultObserver observer_;
};

// Verifies that the content of a translated PDF is translated again in Reading
// Mode through TranslateManager::TranslatePage().
TEST_F(ContentTranslateDriverPdfRetranslationTest,
       TranslatedPdfIsRetranslated) {
  MarkTranslated();

  driver_->MaybeRetranslatePdf();
  task_environment()->RunUntilIdle();

  // The translate script is reverted first, so that it translates the redrawn
  // content.
  EXPECT_TRUE(side_panel_agent_.called_revert_);
  EXPECT_EQ(1, side_panel_agent_.translate_count_);
  EXPECT_THAT(observer_.errors, ::testing::ElementsAre(TranslateErrors::NONE));
  EXPECT_TRUE(language_state()->IsPageTranslated());
}

TEST_F(ContentTranslateDriverPdfRetranslationTest,
       UntranslatedPdfIsNotRetranslated) {
  driver_->MaybeRetranslatePdf();
  task_environment()->RunUntilIdle();

  EXPECT_FALSE(side_panel_agent_.called_translate_);
  EXPECT_TRUE(observer_.errors.empty());
}

// Verifies that a PDF whose translation hasn't started yet isn't translated
// again, since the pending translation translates the drawn content.
TEST_F(ContentTranslateDriverPdfRetranslationTest,
       PendingTranslationIsNotRetranslated) {
  MarkTranslated();
  language_state()->set_translation_pending(true);
  language_state()->SetPendingTranslationLanguages(
      base::i18n::GetKnownLanguageTag("fr"),
      base::i18n::GetKnownLanguageTag("de"));

  driver_->MaybeRetranslatePdf();
  driver_->OnPageTranslated(/*cancelled=*/false, "fr", "de",
                            TranslateErrors::NONE);
  task_environment()->RunUntilIdle();

  EXPECT_FALSE(side_panel_agent_.called_translate_);
}

// Verifies that content drawn while a translation is running is translated
// again once it finishes.
TEST_F(ContentTranslateDriverPdfRetranslationTest,
       RetranslatedAfterRunningTranslationFinishes) {
  MarkTranslated();
  language_state()->set_translation_pending(true);

  driver_->MaybeRetranslatePdf();
  task_environment()->RunUntilIdle();
  EXPECT_FALSE(side_panel_agent_.called_translate_);

  driver_->OnPageTranslated(/*cancelled=*/false, "fr", "en",
                            TranslateErrors::NONE);
  task_environment()->RunUntilIdle();
  EXPECT_EQ(1, side_panel_agent_.translate_count_);
}

// Verifies that if translating the content again fails, the error is reported
// like for any failed translation.
TEST_F(ContentTranslateDriverPdfRetranslationTest,
       FailedRetranslationReportsError) {
  MarkTranslated();
  side_panel_agent_.translate_error_ = TranslateErrors::TRANSLATION_ERROR;
  EXPECT_CALL(*mock_translate_client_,
              ShowTranslateUI(TRANSLATE_STEP_TRANSLATING, "fr", "en",
                              TranslateErrors::NONE, ::testing::_));
  EXPECT_CALL(*mock_translate_client_,
              ShowTranslateUI(TRANSLATE_STEP_AFTER_TRANSLATE, "fr", "en",
                              TranslateErrors::TRANSLATION_ERROR,
                              ::testing::_));

  driver_->MaybeRetranslatePdf();
  task_environment()->RunUntilIdle();

  EXPECT_THAT(observer_.errors,
              ::testing::ElementsAre(TranslateErrors::TRANSLATION_ERROR));
}

// Verifies that translating the content again times out like any PDF
// translation, and that the PDF's translation is reverted.
TEST_F(ContentTranslateDriverPdfRetranslationTest, RetranslationTimesOut) {
  MarkTranslated();
  side_panel_agent_.hold_translate_callback_ = true;

  driver_->MaybeRetranslatePdf();
  task_environment()->FastForwardBy(
      ContentTranslateDriver::kPdfTranslationTimeout - base::Milliseconds(1));
  EXPECT_TRUE(language_state()->IsPageTranslated());
  EXPECT_TRUE(observer_.errors.empty());

  side_panel_agent_.called_revert_ = false;
  EXPECT_CALL(*mock_translate_client_, RevertPdfTranslation());
  EXPECT_CALL(*mock_translate_client_,
              ShowTranslateUI(::testing::_, "fr", "en",
                              TranslateErrors::TRANSLATION_TIMEOUT,
                              ::testing::_));
  task_environment()->FastForwardBy(base::Milliseconds(1));
  task_environment()->RunUntilIdle();
  EXPECT_TRUE(side_panel_agent_.called_revert_);
  EXPECT_FALSE(language_state()->IsPageTranslated());
  EXPECT_THAT(observer_.errors,
              ::testing::ElementsAre(TranslateErrors::TRANSLATION_TIMEOUT));
}

// Verifies that when translating the content again times out, the failure is
// reported before the page is marked untranslated, so that observers such as
// Reading Mode can tell a failed translation from one the user reverted.
TEST_F(ContentTranslateDriverPdfRetranslationTest,
       RetranslationTimeout_ReportsFailureBeforeMarkingUntranslated) {
  class PageStateOnFailureObserver
      : public ContentTranslateDriver::TranslationObserver {
   public:
    explicit PageStateOnFailureObserver(LanguageState* language_state)
        : language_state_(language_state) {}
    void OnPageTranslated(std::string_view source_lang,
                          std::string_view translated_lang,
                          TranslateErrors error_type) override {
      page_translated_on_failure = language_state_->IsPageTranslated();
    }
    std::optional<bool> page_translated_on_failure;

   private:
    raw_ptr<LanguageState> language_state_;
  };

  MarkTranslated();
  side_panel_agent_.hold_translate_callback_ = true;
  PageStateOnFailureObserver page_state_observer(language_state());
  driver_->AddTranslationObserver(&page_state_observer);

  driver_->MaybeRetranslatePdf();
  task_environment()->FastForwardBy(
      ContentTranslateDriver::kPdfTranslationTimeout);
  task_environment()->RunUntilIdle();

  EXPECT_EQ(page_state_observer.page_translated_on_failure, true);
  EXPECT_FALSE(language_state()->IsPageTranslated());
  driver_->RemoveTranslationObserver(&page_state_observer);
}

TEST_F(ContentTranslateDriverPdfRetranslationTest,
       FinishedRetranslationDoesNotTimeOut) {
  MarkTranslated();
  EXPECT_CALL(*mock_translate_client_, RevertPdfTranslation()).Times(0);

  driver_->MaybeRetranslatePdf();
  task_environment()->FastForwardBy(
      ContentTranslateDriver::kPdfTranslationTimeout);

  EXPECT_TRUE(language_state()->IsPageTranslated());
  EXPECT_THAT(observer_.errors, ::testing::ElementsAre(TranslateErrors::NONE));
}

// Verifies that if TranslateEnabled is disabled by policy mid-session,
// redistilling a translated PDF reverts it instead of sending a new
// translation request.
TEST_F(ContentTranslateDriverPdfRetranslationTest,
       PolicyDisabledRevertsInsteadOfRetranslating) {
  MarkTranslated();
  pref_service_.SetManagedPref(prefs::kOfferTranslateEnabled,
                               base::Value(false));
  EXPECT_CALL(*mock_translate_client_, RevertPdfTranslation());

  driver_->MaybeRetranslatePdf();
  task_environment()->RunUntilIdle();

  EXPECT_FALSE(side_panel_agent_.called_translate_);
  EXPECT_TRUE(side_panel_agent_.called_revert_);
  EXPECT_FALSE(language_state()->IsPageTranslated());
}
#endif  // !BUILDFLAG(IS_ANDROID)

#if !BUILDFLAG(IS_ANDROID)
class ContentTranslateDriverPdfTimeoutTest : public ContentTranslateDriverTest {
 public:
  ContentTranslateDriverPdfTimeoutTest()
      : ContentTranslateDriverTest(
            base::test::TaskEnvironment::TimeSource::MOCK_TIME) {
    scoped_feature_list_.InitAndEnableFeature(translate::kEnableTranslatePdf);
  }

  void SetUp() override {
    ContentTranslateDriverTest::SetUp();
    content::WebContentsTester::For(web_contents())
        ->SetMainFrameMimeType("application/pdf");
    // The timeout only runs while the contents are visible.
    web_contents()->WasShown();
    driver_->AddTranslationObserver(&observer_);
  }

  void TearDown() override {
    driver_->RemoveTranslationObserver(&observer_);
    ContentTranslateDriverTest::TearDown();
  }

 protected:
  // Starts a PDF translation the way TranslateManager does, without
  // dispatching it.
  void StartPdfTranslation() {
    driver_->PrepareToTranslatePage(/*page_seq_no=*/0, "fr", "en",
                                    /*triggered_from_menu=*/false);
    translate_manager_->GetLanguageState()->set_translation_pending(true);
  }

  LanguageState* language_state() {
    return translate_manager_->GetLanguageState();
  }

  base::test::ScopedFeatureList scoped_feature_list_;
  TranslationResultObserver observer_;
};

// Verifies that a PDF translation that never starts, e.g. because Reading Mode
// never shows the PDF's content, times out and is reported as failed.
TEST_F(ContentTranslateDriverPdfTimeoutTest, PendingTranslationTimesOut) {
  StartPdfTranslation();
  language_state()->SetPendingTranslationLanguages(
      base::i18n::GetKnownLanguageTag("fr"),
      base::i18n::GetKnownLanguageTag("en"));

  task_environment()->FastForwardBy(
      ContentTranslateDriver::kPdfTranslationTimeout - base::Milliseconds(1));
  EXPECT_TRUE(language_state()->translation_pending());
  EXPECT_TRUE(observer_.errors.empty());

  // The translation is reverted, which closes Reading Mode if it was opened
  // for the translation, and the error is shown.
  EXPECT_CALL(*mock_translate_client_, RevertPdfTranslation());
  EXPECT_CALL(*mock_translate_client_,
              ShowTranslateUI(::testing::_, "fr", "en",
                              TranslateErrors::TRANSLATION_TIMEOUT,
                              ::testing::_));
  task_environment()->FastForwardBy(base::Milliseconds(1));
  EXPECT_FALSE(language_state()->translation_pending());
  EXPECT_TRUE(language_state()->translation_error());
  // The translation won't start later.
  EXPECT_FALSE(language_state()->pending_source_language().has_value());
  EXPECT_THAT(observer_.errors,
              ::testing::ElementsAre(TranslateErrors::TRANSLATION_TIMEOUT));
}

// Verifies that a PDF translation that's in progress in Reading Mode but never
// finishes times out, and is reverted.
TEST_F(ContentTranslateDriverPdfTimeoutTest, InProgressTranslationTimesOut) {
  MockTranslateAgent side_panel_agent;
  side_panel_agent.hold_translate_callback_ = true;
  translate::LanguageDetectionDetails details;
  details.url = GURL("chrome-untrusted://read-anything-side-panel.top-chrome/");
  driver_->RegisterPage(side_panel_agent.BindToNewPageRemote(), details,
                        /*page_level_translation_criteria_met=*/true);
  translate_manager_->set_current_seq_no(1);

  StartPdfTranslation();
  driver_->TranslatePage(/*page_seq_no=*/1, "script", "fr", "en");
  task_environment()->RunUntilIdle();
  ASSERT_TRUE(side_panel_agent.called_translate_);

  // The translation is reverted, which closes Reading Mode if it was opened
  // for the translation, and the error is shown.
  EXPECT_CALL(*mock_translate_client_, RevertPdfTranslation());
  EXPECT_CALL(*mock_translate_client_,
              ShowTranslateUI(::testing::_, "fr", "en",
                              TranslateErrors::TRANSLATION_TIMEOUT,
                              ::testing::_));
  task_environment()->FastForwardBy(
      ContentTranslateDriver::kPdfTranslationTimeout);
  task_environment()->RunUntilIdle();
  EXPECT_TRUE(side_panel_agent.called_revert_);
  EXPECT_FALSE(language_state()->translation_pending());
  EXPECT_THAT(observer_.errors,
              ::testing::ElementsAre(TranslateErrors::TRANSLATION_TIMEOUT));

  // Reverting cancels the translation in the renderer, which reports it as
  // cancelled. That isn't reported as another result.
  std::move(side_panel_agent.pending_translate_callback_)
      .Run(/*cancelled=*/true, "fr", "en", TranslateErrors::NONE);
  task_environment()->RunUntilIdle();
  EXPECT_THAT(observer_.errors,
              ::testing::ElementsAre(TranslateErrors::TRANSLATION_TIMEOUT));
}

// Verifies that a PDF translation that finishes in time doesn't time out.
TEST_F(ContentTranslateDriverPdfTimeoutTest,
       FinishedTranslationDoesNotTimeOut) {
  EXPECT_CALL(*mock_translate_client_, RevertPdfTranslation()).Times(0);
  StartPdfTranslation();
  driver_->OnPageTranslated(/*cancelled=*/false, "fr", "en",
                            TranslateErrors::NONE);

  task_environment()->FastForwardBy(
      ContentTranslateDriver::kPdfTranslationTimeout);
  EXPECT_THAT(observer_.errors, ::testing::ElementsAre(TranslateErrors::NONE));
}

// Verifies that a cancelled PDF translation, e.g. because Reading Mode closed,
// doesn't time out.
TEST_F(ContentTranslateDriverPdfTimeoutTest,
       CancelledTranslationDoesNotTimeOut) {
  EXPECT_CALL(*mock_translate_client_, RevertPdfTranslation()).Times(0);
  StartPdfTranslation();
  translate_manager_->CancelPendingTranslation();

  task_environment()->FastForwardBy(
      ContentTranslateDriver::kPdfTranslationTimeout);
  EXPECT_TRUE(observer_.errors.empty());
}

// Verifies that only PDF translations time out.
TEST_F(ContentTranslateDriverPdfTimeoutTest, NonPdfTranslationDoesNotTimeOut) {
  EXPECT_CALL(*mock_translate_client_, RevertPdfTranslation()).Times(0);
  content::WebContentsTester::For(web_contents())
      ->SetMainFrameMimeType("text/html");
  StartPdfTranslation();

  task_environment()->FastForwardBy(
      ContentTranslateDriver::kPdfTranslationTimeout);
  EXPECT_TRUE(language_state()->translation_pending());
  EXPECT_TRUE(observer_.errors.empty());
}

// Verifies that a PDF translation doesn't time out while its tab is in the
// background, since Reading Mode doesn't distill the PDF then, and that the
// full timeout restarts once the tab is shown again.
TEST_F(ContentTranslateDriverPdfTimeoutTest, TimeoutPausedWhileHidden) {
  StartPdfTranslation();
  task_environment()->FastForwardBy(
      ContentTranslateDriver::kPdfTranslationTimeout / 2);

  web_contents()->WasHidden();
  task_environment()->FastForwardBy(
      ContentTranslateDriver::kPdfTranslationTimeout * 2);
  EXPECT_TRUE(language_state()->translation_pending());
  EXPECT_TRUE(observer_.errors.empty());

  web_contents()->WasShown();
  task_environment()->FastForwardBy(
      ContentTranslateDriver::kPdfTranslationTimeout - base::Milliseconds(1));
  EXPECT_TRUE(language_state()->translation_pending());

  EXPECT_CALL(*mock_translate_client_, RevertPdfTranslation());
  task_environment()->FastForwardBy(base::Milliseconds(1));
  EXPECT_FALSE(language_state()->translation_pending());
  EXPECT_THAT(observer_.errors,
              ::testing::ElementsAre(TranslateErrors::TRANSLATION_TIMEOUT));
}

// Verifies that a PDF translation that finishes while its tab is in the
// background doesn't time out once the tab is shown again.
TEST_F(ContentTranslateDriverPdfTimeoutTest,
       TranslationFinishedWhileHiddenDoesNotTimeOut) {
  EXPECT_CALL(*mock_translate_client_, RevertPdfTranslation()).Times(0);
  StartPdfTranslation();
  web_contents()->WasHidden();
  driver_->OnPageTranslated(/*cancelled=*/false, "fr", "en",
                            TranslateErrors::NONE);

  web_contents()->WasShown();
  task_environment()->FastForwardBy(
      ContentTranslateDriver::kPdfTranslationTimeout);
  EXPECT_THAT(observer_.errors, ::testing::ElementsAre(TranslateErrors::NONE));
}

// Verifies that if TranslateEnabled is disabled by policy while a PDF
// translation is waiting for Reading Mode to distill, the pending translation
// is cancelled instead of dispatched.
TEST_F(ContentTranslateDriverPdfTimeoutTest,
       PendingPdfTranslationCancelledWhenDisabledByPolicy) {
  MockTranslateAgent side_panel_agent;
  translate::LanguageDetectionDetails details;
  details.url = GURL("chrome-untrusted://read-anything-side-panel.top-chrome/");
  driver_->RegisterPage(side_panel_agent.BindToNewPageRemote(), details,
                        /*page_level_translation_criteria_met=*/true);
  translate_manager_->set_current_seq_no(1);

  StartPdfTranslation();
  language_state()->SetPendingTranslationLanguages(
      base::i18n::GetKnownLanguageTag("fr"),
      base::i18n::GetKnownLanguageTag("en"));

  pref_service_.SetManagedPref(prefs::kOfferTranslateEnabled,
                               base::Value(false));
  EXPECT_CALL(*mock_translate_client_, RevertPdfTranslation());

  driver_->MaybeTriggerPendingPdfTranslation();
  task_environment()->RunUntilIdle();

  EXPECT_FALSE(side_panel_agent.called_translate_);
  EXPECT_FALSE(language_state()->translation_pending());
  EXPECT_FALSE(language_state()->pending_source_language().has_value());

  // The cancelled translation must not time out later.
  EXPECT_CALL(*mock_translate_client_, RevertPdfTranslation()).Times(0);
  task_environment()->FastForwardBy(
      ContentTranslateDriver::kPdfTranslationTimeout);
  EXPECT_TRUE(observer_.errors.empty());
}
#endif  // !BUILDFLAG(IS_ANDROID)
#endif  // BUILDFLAG(ENABLE_PDF)

// Verifies that RegisterPage sent over Mojo from inactive (pending-deletion),
// subframe, or detached RenderFrameHosts is ignored and does not overwrite the
// active page's LanguageState, NavigationEntry language, or TranslateAgent.
TEST_F(ContentTranslateDriverTest,
       RegisterPageFromInactiveOrNonPrimaryFramesIgnored) {
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents(), GURL("https://a.example/page.html"));
  content::WebContentsTester::For(web_contents())
      ->SetMainFrameMimeType("text/html");

  content::RenderFrameHost* const old_rfh = main_rfh();
  const content::GlobalRenderFrameHostId old_rfh_id = old_rfh->GetGlobalId();
  mojo::Remote<translate::mojom::ContentTranslateDriver> stale_driver_remote;
  driver_->AddReceiver(stale_driver_remote.BindNewPipeAndPassReceiver(),
                       old_rfh);

  content::DisableBackForwardCacheForTesting(
      web_contents(), content::BackForwardCache::DisableForTestingReason::
                          TEST_REQUIRES_NO_CACHING);
  content::LeaveInPendingDeletionState(old_rfh);

  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents(), GURL("https://b.example/page.html"));
  content::WebContentsTester::For(web_contents())
      ->SetMainFrameMimeType("text/html");

  content::RenderFrameHost* const pending_delete_rfh =
      content::RenderFrameHost::FromID(old_rfh_id);
  ASSERT_NE(pending_delete_rfh, nullptr);
  ASSERT_NE(pending_delete_rfh, main_rfh());
  ASSERT_FALSE(pending_delete_rfh->IsActive());
  ASSERT_EQ(pending_delete_rfh->GetLifecycleState(),
            content::RenderFrameHost::LifecycleState::kPendingDeletion);

  // 1. Active primary main frame registration over Mojo succeeds normally.
  mojo::Remote<translate::mojom::ContentTranslateDriver> active_driver_remote;
  driver_->AddReceiver(active_driver_remote.BindNewPipeAndPassReceiver(),
                       main_rfh());

  MockTranslateAgent active_agent;
  translate::LanguageDetectionDetails active_details;
  active_details.url = GURL("https://b.example/page.html");
  active_details.adopted_language = "de";
  active_details.is_model_reliable = true;
  active_driver_remote->RegisterPage(
      active_agent.BindToNewPageRemote(), active_details,
      /*translation_critiera_met=*/true);
  active_driver_remote.FlushForTesting();

  content::NavigationEntry* const committed_entry =
      web_contents()->GetController().GetLastCommittedEntry();
  ASSERT_NE(committed_entry, nullptr);
  EXPECT_EQ(translate_manager_->GetLanguageState()->source_language(), "de");
  EXPECT_EQ(GetPageLanguageFromNavigation(committed_entry), "de");
  EXPECT_EQ(mock_language_model_.languages_called_count(), 1);

  // 2. Late RegisterPage calls from the pending-deletion frame are ignored even
  // if `details.url` reports the active page's URL.
  MockTranslateAgent stale_agent;
  translate::LanguageDetectionDetails stale_details;
  stale_details.url = GURL("https://b.example/page.html");
  stale_details.adopted_language = "fr";
  stale_details.is_model_reliable = true;
  stale_driver_remote->RegisterPage(
      stale_agent.BindToNewPageRemote(), stale_details,
      /*translation_critiera_met=*/true);
  stale_driver_remote.FlushForTesting();

  EXPECT_EQ(translate_manager_->GetLanguageState()->source_language(), "de");
  EXPECT_EQ(GetPageLanguageFromNavigation(committed_entry), "de");
  EXPECT_EQ(mock_language_model_.languages_called_count(), 1);

  // 3. Subframe and detached frame receivers are also ignored.
  content::RenderFrameHost* subframe =
      content::RenderFrameHostTester::For(main_rfh())->AppendChild("subframe");
  subframe = content::NavigationSimulator::NavigateAndCommitFromDocument(
      GURL("https://sub.example/frame.html"), subframe);
  ASSERT_NE(subframe, nullptr);
  const content::GlobalRenderFrameHostId subframe_id = subframe->GetGlobalId();

  mojo::Remote<translate::mojom::ContentTranslateDriver> subframe_driver_remote;
  driver_->AddReceiver(subframe_driver_remote.BindNewPipeAndPassReceiver(),
                       subframe);

  MockTranslateAgent subframe_agent;
  translate::LanguageDetectionDetails subframe_details;
  subframe_details.url = GURL("https://sub.example/frame.html");
  subframe_details.adopted_language = "es";
  subframe_details.is_model_reliable = true;
  subframe_driver_remote->RegisterPage(
      subframe_agent.BindToNewPageRemote(), subframe_details,
      /*translation_critiera_met=*/true);
  subframe_driver_remote.FlushForTesting();

  content::RenderFrameHostTester::For(subframe)->Detach();
  ASSERT_EQ(content::RenderFrameHost::FromID(subframe_id), nullptr);

  MockTranslateAgent detached_agent;
  subframe_driver_remote->RegisterPage(
      detached_agent.BindToNewPageRemote(), subframe_details,
      /*translation_critiera_met=*/true);
  subframe_driver_remote.FlushForTesting();

  EXPECT_EQ(translate_manager_->GetLanguageState()->source_language(), "de");
  EXPECT_EQ(GetPageLanguageFromNavigation(committed_entry), "de");
  EXPECT_EQ(mock_language_model_.languages_called_count(), 1);

  driver_->TranslatePage(/*page_seq_no=*/1, "script", "de", "en");
  EXPECT_TRUE(
      base::test::RunUntil([&]() { return active_agent.called_translate_; }));
  EXPECT_FALSE(stale_agent.called_translate_);
  EXPECT_FALSE(subframe_agent.called_translate_);
  EXPECT_FALSE(detached_agent.called_translate_);
}

#if !BUILDFLAG(IS_ANDROID)
// Verifies that Mojo RegisterPage enforces disjoint Reading Mode origin and URL
// consistency across WebContents while rejecting spoofed URLs and error pages.
TEST_F(ContentTranslateDriverTest,
       RegisterPageValidatesReadingModeOriginAndUrl) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {translate::kEnableTranslatePdf, features::kReadAnythingTranslation}, {});
  EXPECT_CALL(*mock_translate_client_, IsReadingModeOpen())
      .WillRepeatedly(::testing::Return(true));

  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents(), GURL("https://example.com/article.html"));
  content::WebContentsTester::For(web_contents())
      ->SetMainFrameMimeType("text/html");

  struct TestLanguageDetectionObserver
      : public TranslateDriver::LanguageDetectionObserver {
    void OnLanguageDetermined(
        const LanguageDetectionDetails& details) override {
      observed_urls.push_back(details.url);
    }
    std::vector<GURL> observed_urls;
  } language_observer;
  base::ScopedObservation<TranslateDriver,
                          TranslateDriver::LanguageDetectionObserver>
      observation(&language_observer);
  observation.Observe(driver_.get());

  const GURL kReadingModeUrl(
      "chrome-untrusted://read-anything-side-panel.top-chrome/");
  std::unique_ptr<content::WebContents> side_panel_contents =
      CreateTestWebContents();
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      side_panel_contents.get(), kReadingModeUrl);

  mojo::Remote<translate::mojom::ContentTranslateDriver> main_driver_remote;
  driver_->AddReceiver(main_driver_remote.BindNewPipeAndPassReceiver(),
                       main_rfh());

  mojo::Remote<translate::mojom::ContentTranslateDriver>
      side_panel_driver_remote;
  driver_->AddReceiver(side_panel_driver_remote.BindNewPipeAndPassReceiver(),
                       side_panel_contents->GetPrimaryMainFrame());

  // 1. First bind valid main-frame and Reading Mode agents so any unrejected
  // negative registration below would overwrite one of the live bindings.
  MockTranslateAgent valid_main_agent;
  translate::LanguageDetectionDetails valid_main_details;
  valid_main_details.url = GURL("https://example.com/article.html");
  valid_main_details.adopted_language = "de";
  valid_main_details.is_model_reliable = true;
  main_driver_remote->RegisterPage(
      valid_main_agent.BindToNewPageRemote(), valid_main_details,
      /*translation_critiera_met=*/true);
  main_driver_remote.FlushForTesting();

  MockTranslateAgent valid_side_panel_agent;
  translate::LanguageDetectionDetails side_panel_details;
  side_panel_details.url = kReadingModeUrl;
  side_panel_details.adopted_language = "it";
  side_panel_details.is_model_reliable = true;
  side_panel_driver_remote->RegisterPage(
      valid_side_panel_agent.BindToNewPageRemote(), side_panel_details,
      /*translation_critiera_met=*/true);
  side_panel_driver_remote.FlushForTesting();

  content::NavigationEntry* const committed_entry =
      web_contents()->GetController().GetLastCommittedEntry();
  ASSERT_NE(committed_entry, nullptr);
  EXPECT_EQ(translate_manager_->GetLanguageState()->source_language(), "de");
  EXPECT_EQ(GetPageLanguageFromNavigation(committed_entry), "de");
  EXPECT_EQ(mock_language_model_.languages_called_count(), 1);
  ASSERT_EQ(language_observer.observed_urls.size(), 1u);
  EXPECT_EQ(language_observer.observed_urls[0],
            GURL("https://example.com/article.html"));

  // 2. Side panel receiver reporting a regular web URL must be rejected without
  // overwriting `valid_main_agent` or `LanguageState`.
  MockTranslateAgent mismatched_main_agent;
  translate::LanguageDetectionDetails mismatched_main_details;
  mismatched_main_details.url = GURL("https://example.com/article.html");
  mismatched_main_details.adopted_language = "fr";
  mismatched_main_details.is_model_reliable = true;
  side_panel_driver_remote->RegisterPage(
      mismatched_main_agent.BindToNewPageRemote(), mismatched_main_details,
      /*translation_critiera_met=*/true);
  side_panel_driver_remote.FlushForTesting();

  // 3. Main-frame receiver reporting the Reading Mode URL must be rejected
  // without overwriting `valid_side_panel_agent` or notifying observers.
  MockTranslateAgent mismatched_side_panel_agent;
  main_driver_remote->RegisterPage(
      mismatched_side_panel_agent.BindToNewPageRemote(), side_panel_details,
      /*translation_critiera_met=*/true);
  main_driver_remote.FlushForTesting();

  // 4. A foreign WebContents committed to an error document at the Reading Mode
  // URL (where GetLastCommittedURL() matches kReadingModeUrl but the committed
  // origin is opaque) must be rejected without overwriting
  // `valid_side_panel_agent`.
  std::unique_ptr<content::WebContents> error_contents =
      CreateTestWebContents();
  std::unique_ptr<content::NavigationSimulator> error_nav =
      content::NavigationSimulator::CreateBrowserInitiated(
          kReadingModeUrl, error_contents.get());
  error_nav->Fail(net::ERR_FAILED);
  error_nav->CommitErrorPage();
  content::RenderFrameHost* const error_rfh =
      error_contents->GetPrimaryMainFrame();
  ASSERT_TRUE(error_rfh->IsErrorDocument());
  ASSERT_EQ(error_rfh->GetLastCommittedURL(), kReadingModeUrl);

  mojo::Remote<translate::mojom::ContentTranslateDriver> error_driver_remote;
  driver_->AddReceiver(error_driver_remote.BindNewPipeAndPassReceiver(),
                       error_rfh);
  MockTranslateAgent error_agent;
  error_driver_remote->RegisterPage(
      error_agent.BindToNewPageRemote(), side_panel_details,
      /*translation_critiera_met=*/true);
  error_driver_remote.FlushForTesting();

  // 5. A foreign WebContents committed to a non-Reading-Mode web origin must
  // also be rejected.
  std::unique_ptr<content::WebContents> other_contents =
      CreateTestWebContents();
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      other_contents.get(), GURL("https://other.example/"));
  mojo::Remote<translate::mojom::ContentTranslateDriver> other_driver_remote;
  driver_->AddReceiver(other_driver_remote.BindNewPipeAndPassReceiver(),
                       other_contents->GetPrimaryMainFrame());
  MockTranslateAgent other_agent;
  translate::LanguageDetectionDetails other_details;
  other_details.url = GURL("https://other.example/");
  other_details.adopted_language = "es";
  other_details.is_model_reliable = true;
  other_driver_remote->RegisterPage(
      other_agent.BindToNewPageRemote(), other_details,
      /*translation_critiera_met=*/true);
  other_driver_remote.FlushForTesting();

  // 6. Destroying Reading Mode's WebContents leaves no dangling pointer when a
  // late message arrives on its former receiver, and does not overwrite
  // `valid_side_panel_agent`.
  side_panel_contents.reset();
  MockTranslateAgent post_close_agent;
  side_panel_driver_remote->RegisterPage(
      post_close_agent.BindToNewPageRemote(), side_panel_details,
      /*translation_critiera_met=*/true);
  side_panel_driver_remote.FlushForTesting();

  EXPECT_EQ(translate_manager_->GetLanguageState()->source_language(), "de");
  EXPECT_EQ(GetPageLanguageFromNavigation(committed_entry), "de");
  EXPECT_EQ(mock_language_model_.languages_called_count(), 1);
  EXPECT_EQ(language_observer.observed_urls.size(), 1u);

  driver_->TranslatePage(/*page_seq_no=*/1, "script", "de", "en");
  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return valid_main_agent.called_translate_; }));
  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return valid_side_panel_agent.called_translate_; }));
  EXPECT_FALSE(mismatched_main_agent.called_translate_);
  EXPECT_FALSE(mismatched_side_panel_agent.called_translate_);
  EXPECT_FALSE(error_agent.called_translate_);
  EXPECT_FALSE(other_agent.called_translate_);
  EXPECT_FALSE(post_close_agent.called_translate_);
}
#endif  // !BUILDFLAG(IS_ANDROID)

TEST_F(ContentTranslateDriverTest,
       RegisterPageKillSwitchRestoresLegacyBehavior) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(kTranslateValidateRegisterPageFrame);

  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents(), GURL("https://example.com/page.html"));

  mojo::Remote<translate::mojom::ContentTranslateDriver> unattributed_remote;
  driver_->AddReceiver(unattributed_remote.BindNewPipeAndPassReceiver(),
                       /*render_frame_host=*/nullptr);

  MockTranslateAgent agent;
  translate::LanguageDetectionDetails details;
  details.url = GURL("https://example.com/page.html");
  details.adopted_language = "fr";
  details.is_model_reliable = true;
  unattributed_remote->RegisterPage(
      agent.BindToNewPageRemote(), details,
      /*translation_critiera_met=*/true);
  unattributed_remote.FlushForTesting();

  EXPECT_EQ(translate_manager_->GetLanguageState()->source_language(), "fr");
}

}  // namespace translate
