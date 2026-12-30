// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/page_content_annotations/content/annotate_page_content_request.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

#include "base/callback_list.h"
#include "base/check.h"
#include "base/check_op.h"
#include "base/files/file_path.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/location.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/raw_ref.h"
#include "base/memory/ref_counted.h"
#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "base/metrics/statistics_recorder.h"
#include "base/run_loop.h"
#include "base/scoped_observation.h"
#include "base/strings/strcat.h"
#include "base/task/sequenced_task_runner.h"
#include "base/task/thread_pool/thread_pool_instance.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "base/time/time.h"
#include "base/types/expected.h"
#include "components/feature_engagement/test/mock_tracker.h"
#include "components/optimization_guide/proto/features/common_quality_data.pb.h"
#include "components/os_crypt/async/browser/test_utils.h"
#include "components/page_content_annotations/content/annotate_page_content_request_metrics.h"
#include "components/page_content_annotations/content/logical_page_handle.h"
#include "components/page_content_annotations/content/page_content_extraction_service.h"
#include "components/page_content_annotations/content/page_context.h"
#include "components/page_content_annotations/content/page_context_fetcher_metrics.h"
#include "components/page_content_annotations/content/scoped_stage_execution_tracker.h"
#include "components/page_content_annotations/core/page_content_annotations_features.h"
#include "components/page_content_annotations/core/page_content_extraction_types.h"
#include "components/tabs/public/mock_tab_interface.h"
#include "components/tabs/public/tab_interface.h"
#include "components/ukm/test_ukm_recorder.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_entry.h"
#include "content/public/browser/page.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_observer.h"
#include "content/public/test/back_forward_cache_util.h"
#include "content/public/test/mock_navigation_handle.h"
#include "content/public/test/navigation_simulator.h"
#include "content/public/test/test_renderer_host.h"
#include "pdf/buildflags.h"
#include "services/metrics/public/cpp/ukm_builders.h"
#include "testing/gtest/include/gtest/gtest-param-test.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/mojom/content_extraction/ai_page_content.mojom.h"
#include "ui/base/page_transition_types.h"
#include "ui/gfx/geometry/size.h"
#include "url/gurl.h"
#include "url/origin.h"

#if BUILDFLAG(ENABLE_PDF)
#include "components/pdf/browser/pdf_document_helper.h"
#include "components/pdf/browser/pdf_document_helper_client.h"
#endif  // BUILDFLAG(ENABLE_PDF)

namespace page_content_annotations {

class TestPageContentExtractionService : public PageContentExtractionService {
 public:
  explicit TestPageContentExtractionService(
      os_crypt_async::OSCryptAsync* os_crypt_async,
      const base::FilePath& profile_path)
      : PageContentExtractionService(os_crypt_async,
                                     profile_path,
                                     &mock_tracker_) {}
  ~TestPageContentExtractionService() override = default;

  void OnPageContentExtracted(
      content::Page& page,
      const ScopedStageExecutionTracker& completed_stage_tracker,
      PageContent page_content,
      const std::vector<uint8_t>& screenshot_data,
      std::optional<int64_t> tab_id,
      base::Time extraction_time) override {
    // Copy before notifying observers, which may destroy `request_` (and thus
    // the `cached_content_` backing `screenshot_data`).
    std::vector<uint8_t> screenshot_copy = screenshot_data;
    PageContentExtractionService::OnPageContentExtracted(
        page, completed_stage_tracker, page_content, screenshot_copy, tab_id,
        extraction_time);
    extraction_count_++;
    if (RefCountedPDFTextPtr pdf_text_ptr =
            GetPDFTextPtrFromPageContent(page_content)) {
      last_extracted_pdf_text_ = pdf_text_ptr->data;
    } else {
      last_extracted_content_ = ExtractedPageContentResult(
          GetAnnotatedPageContentPtrFromPageContent(std::move(page_content)),
          extraction_time, false, std::move(screenshot_copy));
    }

    if (quit_closure_) {
      std::move(quit_closure_).Run();
    }
  }

  int extraction_count() const { return extraction_count_; }
  const std::optional<ExtractedPageContentResult>& last_extracted_content()
      const {
    return last_extracted_content_;
  }
  const std::optional<std::string>& last_extracted_pdf_text() const {
    return last_extracted_pdf_text_;
  }

  void SetQuitClosure(base::OnceClosure quit_closure) {
    quit_closure_ = std::move(quit_closure);
  }

 private:
  int extraction_count_ = 0;
  std::optional<ExtractedPageContentResult> last_extracted_content_;
  std::optional<std::string> last_extracted_pdf_text_;
  feature_engagement::test::MockTracker mock_tracker_;
  base::OnceClosure quit_closure_;
};

// `TestPDFDocumentHelperClient` is used for signaling that the PDF document has
// finished loading.
#if BUILDFLAG(ENABLE_PDF)
class TestPDFDocumentHelperClient : public pdf::PDFDocumentHelperClient {
 public:
  TestPDFDocumentHelperClient() = default;
  ~TestPDFDocumentHelperClient() override = default;
};
#endif  // BUILDFLAG(ENABLE_PDF)

class ExampleObserver : public PageContentExtractionService::Observer {
 public:
  void OnPageContentExtracted(content::Page& page,
                              PageContent page_content) override {}
};

// Records each `OnPageContentReset()` call, and verifies that the reported page
// is the primary page of `web_contents` at the time.
class ResetObserver : public PageContentExtractionService::Observer {
 public:
  ResetObserver(content::WebContents* web_contents,
                PageContentExtractionService& service)
      : web_contents_(web_contents) {
    observation_.Observe(&service);
  }

  void OnPageContentReset(content::Page& current_page,
                          bool is_same_document) override {
    EXPECT_EQ(&current_page, &web_contents_->GetPrimaryPage());
    num_resets_++;
    if (is_same_document) {
      num_is_same_document_resets_++;
    }
  }

  int num_resets() const { return num_resets_; }
  int num_is_same_document_resets() const {
    return num_is_same_document_resets_;
  }

 private:
  raw_ptr<content::WebContents> web_contents_;
  int num_resets_ = 0;
  int num_is_same_document_resets_ = 0;
  base::ScopedObservation<PageContentExtractionService,
                          PageContentExtractionService::Observer>
      observation_{this};
};

// Records the extracted content and cached content/eligibility observed during
// `OnPageContentExtracted()`.
class CacheCheckExtractionObserver
    : public PageContentExtractionService::Observer {
 public:
  struct CallRecord {
    RefCountedAnnotatedPageContentPtr extracted_apc;
    RefCountedPDFTextPtr extracted_pdf;
    std::optional<ExtractedPageContentResult> cached_apc;
    std::optional<bool> cached_upload_eligibility;
  };

  explicit CacheCheckExtractionObserver(PageContentExtractionService& service)
      : service_(&service) {
    observation_.Observe(&service);
  }

  void OnPageContentExtracted(content::Page& page,
                              PageContent page_content) override {
    CallRecord record;
    record.extracted_apc =
        GetAnnotatedPageContentPtrFromPageContent(page_content);
    record.extracted_pdf = GetPDFTextPtrFromPageContent(page_content);
    record.cached_apc =
        service_->GetExtractedPageContentAndEligibilityForPage(page);
    record.cached_upload_eligibility =
        service_->GetServerUploadEligibilityForPage(page);
    calls_.push_back(std::move(record));
  }

  const std::vector<CallRecord>& calls() const { return calls_; }

 private:
  raw_ptr<PageContentExtractionService> service_;
  std::vector<CallRecord> calls_;
  base::ScopedObservation<PageContentExtractionService,
                          PageContentExtractionService::Observer>
      observation_{this};
};

class AnnotatePageContentRequestTest
    : public content::RenderViewHostTestHarness,
      public testing::WithParamInterface<std::tuple<bool, bool>> {
 public:
  static std::string DescribeParams(
      const testing::TestParamInfo<std::tuple<bool, bool>>& info) {
    auto [is_pdf_text_extraction_enabled, is_page_settled_monitor_enabled] =
        info.param;
    return base::StrCat({
        is_pdf_text_extraction_enabled ? "PDFTextExtractionEnabled"
                                       : "PDFTextExtractionDisabled",
        "_",
        is_page_settled_monitor_enabled ? "PageSettledMonitorEnabled"
                                        : "PageSettledMonitorDisabled",
    });
  }

  AnnotatePageContentRequestTest()
      : content::RenderViewHostTestHarness(
            base::test::TaskEnvironment::TimeSource::MOCK_TIME) {
    std::vector<base::test::FeatureRefAndParams> enabled_features;
    std::vector<base::test::FeatureRef> disabled_features;

    if (IsPDFTextExtractionEnabled()) {
      enabled_features.emplace_back(
          features::kAnnotatedPageContentPDFTextExtraction,
          base::FieldTrialParams{{"max_text_byte_size", "100"}});
    } else {
      disabled_features.emplace_back(
          features::kAnnotatedPageContentPDFTextExtraction);
    }

    if (IsPageSettledMonitorEnabled()) {
      enabled_features.emplace_back(
          features::kPageContentExtractionUsingPageSettledMonitor,
          base::FieldTrialParams{});
    } else {
      disabled_features.emplace_back(
          features::kPageContentExtractionUsingPageSettledMonitor);
    }

    feature_list_.InitWithFeaturesAndParameters(enabled_features,
                                                disabled_features);
  }

  void SetUp() override {
    content::RenderViewHostTestHarness::SetUp();

    tabs::TabLookupFromWebContents::CreateForWebContents(web_contents(), &tab_);

    os_crypt_async_ = os_crypt_async::GetTestOSCryptAsyncForTesting();

    extraction_service_.emplace(os_crypt_async_.get(),
                                browser_context()->GetPath());

    RecreateRequest();
  }

  void TearDown() override {
    request_ = nullptr;
    extraction_service_.reset();
    os_crypt_async_.reset();
    content::RenderViewHostTestHarness::TearDown();
  }

  bool IsPDFTextExtractionEnabled() const { return std::get<0>(GetParam()); }

  // Tests exercise `AnnotatedPageContentRequest::StartExtraction` are only
  // supported on platforms that enable `ENABLE_PDF` build flag.
  bool PlatformSupportsPDF() const {
#if BUILDFLAG(ENABLE_PDF)
    return true;
#else
    return false;
#endif  // BUILDFLAG(ENABLE_PDF)
  }

  bool IsPageSettledMonitorEnabled() const { return std::get<1>(GetParam()); }

  void SetTriggeringMode(const std::string& mode,
                         const std::string& capture_delay = "0s") {
    triggering_mode_feature_list_.InitAndEnableFeatureWithParameters(
        features::kAnnotatedPageContentExtraction,
        {{"triggering_mode", mode}, {"capture_delay", capture_delay}});
  }

  void RecreateRequestWithFetchCallback(
      FetchPageContextCallback fetch_callback) {
    request_.reset();
    request_ = std::make_unique<AnnotatedPageContentRequest>(
        tab_, web_contents(), extraction_service_.value(),
        std::move(fetch_callback),
        base::BindRepeating([](content::WebContents* web_contents) {
          return std::make_optional(reinterpret_cast<int64_t>(web_contents));
        }));
  }

  void RecreateRequest() {
    RecreateRequestWithFetchCallback(base::BindRepeating(
        [](AnnotatePageContentRequestTest* test, content::WebContents&,
           const FetchPageContextOptions& options,
           std::unique_ptr<FetchPageProgressListener>,
           FetchPageContextResultCallback callback) {
          test->previous_options_ =
              options.annotated_page_content_options
                  ? options.annotated_page_content_options->Clone()
                  : nullptr;

          auto result = std::make_unique<FetchPageContextResult>();
          if (options.annotated_page_content_options) {
            auto page_content =
                std::make_unique<optimization_guide::AIPageContentResult>();
            if (test->page_title_.has_value()) {
              page_content->proto.mutable_main_frame_data()->set_title(
                  *test->page_title_);
            }
            if (test->customize_page_content_) {
              test->customize_page_content_.Run(page_content->proto);
            }
            if (!test->screenshot_data_.empty()) {
              ScreenshotResult screenshot(gfx::Size(1, 1));
              screenshot.screenshot_data = test->screenshot_data_;
              result->screenshot_result = std::move(screenshot);
            }
            result->annotated_page_content_result =
                PageContentResultWithEndTime(std::move(*page_content));
            std::move(callback).Run(std::move(result));
          } else {
            CHECK(options.pdf_options)
                << "Either `annotated_page_content_options` or "
                   "`pdf_options` should be non-null.";
            CHECK_GT(options.pdf_options->size_limit(), 0u)
                << "`pdf_options` does not allow `size_limit` being 0.";
            PdfResult pdf_result{
                url::Origin::Create(GURL("https://example.com")),
                "Sample PDF text"};
            result->pdf_result = std::move(pdf_result);
            std::move(callback).Run(std::move(result));
          }
        },
        base::Unretained(this)));
  }

  std::unique_ptr<content::MockNavigationHandle> CreateHandle(
      bool committed,
      bool is_same_document,
      bool should_update_history = true) {
    std::unique_ptr<content::MockNavigationHandle> handle =
        std::make_unique<content::MockNavigationHandle>(GURL(), main_rfh());
    handle->set_has_committed(committed);
    handle->set_is_same_document(is_same_document);
    ON_CALL(*handle, ShouldUpdateHistory())
        .WillByDefault(testing::Return(should_update_history));
    return handle;
  }

  void SimulateNavigation(const GURL& url) {
    auto navigation = content::NavigationSimulator::CreateBrowserInitiated(
        url, web_contents());
    navigation->Start();
    navigation->Commit();
  }

  void WaitForPageSettled() {
    if (!IsPageSettledMonitorEnabled()) {
      return;
    }

    base::RunLoop run_loop;
    request_->SetPageSettledCallbackForTesting(run_loop.QuitClosure());
    run_loop.Run();
  }

  void SimulatePageStablization() {
    request_->OnFirstContentfulPaintInPrimaryMainFrame(base::TimeTicks::Now());
    WaitForPageSettled();
  }

  void SimulatePageLoad(const GURL& url = GURL("https://example.com/")) {
    SimulateNavigation(url);
    SimulatePageStablization();
  }

  void SimulatePDFLoad(const GURL& url) {
    auto navigation = content::NavigationSimulator::CreateBrowserInitiated(
        url, web_contents());
    navigation->Start();
    navigation->SetContentsMimeType("application/pdf");
    navigation->Commit();

#if BUILDFLAG(ENABLE_PDF)
    pdf::PDFDocumentHelper::CreateForCurrentDocument(
        main_rfh(), std::make_unique<TestPDFDocumentHelperClient>());
    pdf::PDFDocumentHelper::GetForCurrentDocument(main_rfh())
        ->OnDocumentLoadComplete();
#endif  // BUILDFLAG(ENABLE_PDF)

    WaitForPageSettled();
  }

  // Wait until either APC or PDF text is extracted.
  void WaitForExtraction() {
    base::RunLoop run_loop;
    extraction_service_->SetQuitClosure(run_loop.QuitClosure());
    run_loop.Run();
  }

  void TriggerPrimaryPageChanged(content::Page& page) {
    request_->PrimaryPageChanged(page);
  }

  void TriggerDidStopLoading() { request_->DidStopLoading(); }

  // Corrupts the gzip header in-place while preserving the real `ISIZE`
  // trailer so `compression::GzipUncompress()` does not attempt a multi-GB
  // pre-allocation from bogus trailer bytes on 32-bit platforms.
  void CorruptCompressedCachedContent() {
    ASSERT_TRUE(request_->cached_content_.has_value());
    ASSERT_FALSE(request_->cached_content_->result.page_content);
    ASSERT_TRUE(request_->cached_content_->compressed_page_content.has_value());
    ASSERT_FALSE(request_->cached_content_->compressed_page_content->empty());
    (*request_->cached_content_->compressed_page_content)[0] ^= 0xff;
  }

  void SetCachedServerUploadEligibility(bool is_eligible) {
    ASSERT_TRUE(request_->cached_content_.has_value());
    request_->cached_content_->result.is_eligible_for_server_upload =
        is_eligible;
  }

  std::optional<bool> IsCachedScreenshotEmpty() const {
    if (!request_->cached_content_.has_value()) {
      return std::nullopt;
    }
    return request_->cached_content_->result.screenshot_data.empty();
  }

  void DeliverCompressionResult(
      scoped_refptr<const RefCountedAnnotatedPageContent> page_content,
      std::optional<std::string> compressed) {
    request_->OnPageContentCompressed(std::move(page_content),
                                      std::move(compressed));
  }

  // Runs all currently posted thread-pool tasks (e.g. background cache
  // compression and metrics recording) and drains any replies they posted back
  // to the UI thread.
  void FlushThreadPoolAndReplies() {
    base::ThreadPoolInstance::Get()->FlushForTesting();
    base::RunLoop run_loop;
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, run_loop.QuitClosure());
    run_loop.Run();
  }

  TestPageContentExtractionService& extraction_service() {
    return extraction_service_.value();
  }

  const blink::mojom::AIPageContentOptionsPtr& last_options() const {
    return previous_options_;
  }

 protected:
  base::test::ScopedFeatureList feature_list_;
  base::test::ScopedFeatureList triggering_mode_feature_list_;
  std::unique_ptr<os_crypt_async::OSCryptAsync> os_crypt_async_;
  std::optional<TestPageContentExtractionService> extraction_service_;
  tabs::MockTabInterface tab_;
  std::unique_ptr<AnnotatedPageContentRequest> request_;
  blink::mojom::AIPageContentOptionsPtr previous_options_;
  std::optional<std::string> page_title_ = "Sample Page Title";
  std::vector<uint8_t> screenshot_data_;
  base::RepeatingCallback<void(
      optimization_guide::proto::AnnotatedPageContent&)>
      customize_page_content_;
};

TEST_P(AnnotatePageContentRequestTest, OnLoadTrigger) {
  base::HistogramTester histogram_tester;

  SetTriggeringMode("on_load");

  SimulatePageLoad();
  WaitForExtraction();

  EXPECT_EQ(extraction_service().extraction_count(), 1);
  EXPECT_TRUE(extraction_service().last_extracted_content().has_value());

  histogram_tester.ExpectUniqueSample(
      kPageContentExtractionRequestTypeHistogram,
      ExtractionRequestType::kAnnotatedPageContent, 1);

  // Hiding should not trigger another extraction.
  web_contents()->WasHidden();
  EXPECT_EQ(extraction_service().extraction_count(), 1);
}

TEST_P(AnnotatePageContentRequestTest, OnHiddenTrigger) {
  SetTriggeringMode("on_hidden");

  SimulatePageLoad();

  // Should not extract on load.
  EXPECT_EQ(extraction_service().extraction_count(), 0);

  // Hiding should trigger extraction.
  web_contents()->WasHidden();
  WaitForExtraction();
  EXPECT_EQ(extraction_service().extraction_count(), 1);
  EXPECT_TRUE(extraction_service().last_extracted_content().has_value());

  // Showing and hiding again should trigger another extraction.
  web_contents()->WasShown();
  // No extraction expected.
  EXPECT_EQ(extraction_service().extraction_count(), 1);

  web_contents()->WasHidden();
  WaitForExtraction();
  EXPECT_EQ(extraction_service().extraction_count(), 2);
}

TEST_P(AnnotatePageContentRequestTest,
       OnHiddenTrigger_NoDuplicateScheduledExtractions) {
  SetTriggeringMode("on_hidden");

  SimulatePageLoad();

  // Hide the tab. Extraction should be scheduled.
  web_contents()->WasHidden();

  // At this point, no extraction has happened because the posted task is not
  // run yet.
  EXPECT_EQ(extraction_service().extraction_count(), 0);

  web_contents()->WasShown();

  // Hide the tab again. This should be a no-op because it's already kScheduled.
  web_contents()->WasHidden();

  // Now run the posted task to start extraction.
  task_environment()->FastForwardBy(base::TimeDelta());

  // Should only have extracted once despite multiple hide events.
  EXPECT_EQ(extraction_service().extraction_count(), 1);
}

TEST_P(AnnotatePageContentRequestTest, OnLoadAndHiddenTrigger) {
  SetTriggeringMode("on_load_and_hidden");

  SimulatePageLoad();
  WaitForExtraction();

  // Should extract on load.
  EXPECT_EQ(extraction_service().extraction_count(), 1);
  EXPECT_TRUE(extraction_service().last_extracted_content().has_value());

  // Hiding should trigger another extraction.
  web_contents()->WasHidden();
  WaitForExtraction();
  EXPECT_EQ(extraction_service().extraction_count(), 2);

  // Showing and hiding again should trigger another extraction.
  web_contents()->WasShown();
  // No extraction expected.
  EXPECT_EQ(extraction_service().extraction_count(), 2);

  web_contents()->WasHidden();
  WaitForExtraction();
  EXPECT_EQ(extraction_service().extraction_count(), 3);
}

TEST_P(AnnotatePageContentRequestTest, OnLoadAndHiddenTrigger_LoadWhileHidden) {
  SetTriggeringMode("on_load_and_hidden");

  // Start with the tab hidden.
  web_contents()->WasHidden();

  SimulatePageLoad();
  WaitForExtraction();

  // Should extract on load, even if hidden.
  EXPECT_EQ(extraction_service().extraction_count(), 1);
  EXPECT_TRUE(extraction_service().last_extracted_content().has_value());

  // Showing should not trigger extraction.
  web_contents()->WasShown();
  EXPECT_EQ(extraction_service().extraction_count(), 1);

  // Hiding again should trigger another extraction.
  web_contents()->WasHidden();
  WaitForExtraction();
  EXPECT_EQ(extraction_service().extraction_count(), 2);
}

TEST_P(AnnotatePageContentRequestTest, ResetOnNewNavigation) {
  SetTriggeringMode("on_load");

  SimulatePageLoad();
  WaitForExtraction();

  EXPECT_EQ(extraction_service().extraction_count(), 1);

  // New navigation.
  SimulatePageLoad(GURL("https://example.com/2"));
  WaitForExtraction();

  EXPECT_EQ(extraction_service().extraction_count(), 2);
}

TEST_P(AnnotatePageContentRequestTest, SameDocumentNavigation) {
  SetTriggeringMode("on_load");

  SimulatePageLoad();
  WaitForExtraction();

  EXPECT_EQ(extraction_service().extraction_count(), 1);

  // Simulate a same-document navigation by navigating to a fragment.
  SimulateNavigation(GURL("https://example.com/#fragment"));

  // Same-document navigations don't wait for load or FCP.
  WaitForExtraction();

  EXPECT_EQ(extraction_service().extraction_count(), 2);
}

// Every cross-document navigation resets, reporting the new primary page.
TEST_P(AnnotatePageContentRequestTest, ResetObserver_CrossDocumentNavigation) {
  ResetObserver observer(web_contents(), extraction_service());

  SimulateNavigation(GURL("https://example.com/"));
  EXPECT_EQ(observer.num_resets(), 1);
  EXPECT_EQ(observer.num_is_same_document_resets(), 0);

  SimulateNavigation(GURL("https://example.com/2"));
  EXPECT_EQ(observer.num_resets(), 2);
  EXPECT_EQ(observer.num_is_same_document_resets(), 0);
}

// Navigations that PCES does not extract for (e.g. about:blank) still
// reset when cross-document, since the previous document is gone.
TEST_P(AnnotatePageContentRequestTest, ResetObserver_AboutBlank) {
  SimulateNavigation(GURL("https://example.com/"));

  ResetObserver observer(web_contents(), extraction_service());

  SimulateNavigation(GURL("about:blank"));
  EXPECT_EQ(observer.num_resets(), 1);
  EXPECT_EQ(observer.num_is_same_document_resets(), 0);
}

// A same-document navigation that updates history resets.
TEST_P(AnnotatePageContentRequestTest, ResetObserver_SameDocumentNavigation) {
  SimulateNavigation(GURL("https://example.com/"));

  ResetObserver observer(web_contents(), extraction_service());

  auto same_doc_nav = content::NavigationSimulator::CreateRendererInitiated(
      GURL("https://example.com/#test"), web_contents()->GetPrimaryMainFrame());
  same_doc_nav->SetTransition(ui::PAGE_TRANSITION_LINK);
  same_doc_nav->CommitSameDocument();

  EXPECT_EQ(observer.num_resets(), 1);
  EXPECT_EQ(observer.num_is_same_document_resets(), 1);
}

// A same-document navigation to the same URL without a user gesture (e.g.
// `history.replaceState(state, '')`) does not update history, so PCES does not
// re-extract and must not reset.
TEST_P(AnnotatePageContentRequestTest,
       ResetObserver_SameUrlSameDocumentNavigationWithoutGesture) {
  const GURL url("https://example.com/");
  SimulateNavigation(url);

  ResetObserver observer(web_contents(), extraction_service());

  auto same_doc_nav = content::NavigationSimulator::CreateRendererInitiated(
      url, web_contents()->GetPrimaryMainFrame());
  same_doc_nav->SetHasUserGesture(false);
  same_doc_nav->CommitSameDocument();

  EXPECT_EQ(observer.num_resets(), 0);
  EXPECT_EQ(observer.num_is_same_document_resets(), 0);
}

// Subframe navigations never reset.
TEST_P(AnnotatePageContentRequestTest, ResetObserver_Subframe) {
  SimulateNavigation(GURL("https://example.com/"));

  ResetObserver observer(web_contents(), extraction_service());

  content::RenderFrameHost* subframe =
      content::RenderFrameHostTester::For(main_rfh())->AppendChild("subframe");
  content::NavigationSimulator::NavigateAndCommitFromDocument(
      GURL("https://example.com/subframe"), subframe);

  EXPECT_EQ(observer.num_resets(), 0);
  EXPECT_EQ(observer.num_is_same_document_resets(), 0);
}

// Verifies that during `OnPageContentExtracted()` the cache is already
// populated with the newly extracted content and eligibility, for both
// initial extraction and subsequent refresh.
TEST_P(AnnotatePageContentRequestTest,
       ExtractionObserver_CachePopulatedBeforeNotification) {
  SetTriggeringMode("on_load");

  CacheCheckExtractionObserver observer(extraction_service());

  SimulatePageLoad();
  WaitForExtraction();

  ASSERT_EQ(observer.calls().size(), 1u);
  {
    const auto& call1 = observer.calls()[0];
    ASSERT_NE(call1.extracted_apc, nullptr);
    ASSERT_TRUE(call1.cached_apc.has_value());
    EXPECT_EQ(call1.cached_apc->page_content, call1.extracted_apc);
    EXPECT_EQ(call1.cached_upload_eligibility,
              call1.cached_apc->is_eligible_for_server_upload);
  }

  base::test::TestFuture<std::optional<ExtractedPageContentResult>>
      refresh_future;
  request_->RefreshExtractedPageContentAndEligibilityForPage(
      refresh_future.GetCallback());
  EXPECT_TRUE(refresh_future.Get().has_value());

  ASSERT_EQ(observer.calls().size(), 2u);
  {
    const auto& call2 = observer.calls()[1];
    ASSERT_NE(call2.extracted_apc, nullptr);
    ASSERT_TRUE(call2.cached_apc.has_value());
    EXPECT_EQ(call2.cached_apc->page_content, call2.extracted_apc);
    EXPECT_NE(call2.cached_apc->page_content,
              observer.calls()[0].extracted_apc);
    EXPECT_EQ(call2.cached_upload_eligibility,
              call2.cached_apc->is_eligible_for_server_upload);
  }
}

// For PDF extractions, PDF text is not cached during
// `OnPageContentExtracted()`.
TEST_P(AnnotatePageContentRequestTest,
       ExtractionObserver_PDFNotCachedDuringNotification) {
  if (!IsPDFTextExtractionEnabled() || !PlatformSupportsPDF()) {
    GTEST_SKIP() << "PDF text extraction is disabled or unsupported.";
  }

  SetTriggeringMode("on_load");

  CacheCheckExtractionObserver observer(extraction_service());

  SimulatePDFLoad(GURL("https://example.com/file.pdf"));
  WaitForExtraction();

  ASSERT_EQ(observer.calls().size(), 1u);
  const auto& call = observer.calls()[0];
  EXPECT_NE(call.extracted_pdf, nullptr);
  EXPECT_EQ(call.cached_apc, std::nullopt);
  EXPECT_EQ(call.cached_upload_eligibility, std::nullopt);
}

TEST_P(AnnotatePageContentRequestTest, ExcludeAdRelatedFlag_FeatureDisabled) {
  SetTriggeringMode("on_load");

  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(
      features::kAnnotatedPageContentNonSalientFiltering);
  RecreateRequest();

  SimulatePageLoad();
  WaitForExtraction();

  ASSERT_TRUE(last_options());
  EXPECT_FALSE(last_options()->non_salient_content_config);
}

TEST_P(AnnotatePageContentRequestTest,
       ExcludeAdRelatedFlag_FeatureParamDisabled) {
  SetTriggeringMode("on_load");

  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeatureWithParameters(
      features::kAnnotatedPageContentNonSalientFiltering,
      {{"exclude_ad_related", "false"}});
  RecreateRequest();

  SimulatePageLoad();
  WaitForExtraction();

  ASSERT_TRUE(last_options());
  EXPECT_FALSE(last_options()->non_salient_content_config);
}

TEST_P(AnnotatePageContentRequestTest, ExcludeAdRelatedFlag_Enabled) {
  SetTriggeringMode("on_load");

  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeatureWithParameters(
      features::kAnnotatedPageContentNonSalientFiltering,
      {{"exclude_ad_related", "true"}});
  RecreateRequest();

  SimulatePageLoad();
  WaitForExtraction();

  ASSERT_TRUE(last_options());
  ASSERT_TRUE(last_options()->non_salient_content_config);
  EXPECT_TRUE(last_options()->non_salient_content_config->exclude_ad_related);
}

TEST_P(AnnotatePageContentRequestTest, OnLoadTrigger_ExtractsEvenWhileHidden) {
  SetTriggeringMode("on_load");

  // Tab starts completely hidden.
  web_contents()->WasHidden();

  SimulatePageLoad();
  WaitForExtraction();

  // Extraction should succeed immediately on load despite being in the
  // background.
  EXPECT_EQ(extraction_service().extraction_count(), 1);
}

TEST_P(AnnotatePageContentRequestTest, OnHiddenTrigger_NoExtractionOnLoad) {
  SetTriggeringMode("on_hidden");

  // Load the page while entirely visible.
  SimulatePageLoad();

  // Ensure no extraction fired upon load completion, because we aren't using an
  // OnLoad mode.
  EXPECT_EQ(extraction_service().extraction_count(), 0);
}

TEST_P(AnnotatePageContentRequestTest,
       ShouldScheduleExtraction_WaitingForLifecycle) {
  SetTriggeringMode("on_hidden");

  // Not finished loading, but triggered a hide event!
  web_contents()->WasHidden();

  // Should definitively not have scheduled or fired an extraction.
  // Wait using FastForward in case there's an erroneous 0s delay task.
  task_environment()->FastForwardBy(base::Seconds(1));
  EXPECT_EQ(extraction_service().extraction_count(), 0);

  // After this, trigger load and then see that it is triggered.
  SimulatePageLoad();
  WaitForExtraction();
  EXPECT_EQ(extraction_service().extraction_count(), 1);
}

TEST_P(AnnotatePageContentRequestTest,
       OnHiddenTrigger_AsyncVisibilityRaceCondition) {
  SetTriggeringMode("on_hidden");

  // We need to simulate an asynchronous callback that we control manually.
  auto async_callback = base::MakeRefCounted<
      base::RefCountedData<FetchPageContextResultCallback>>();

  auto manual_callback = base::BindRepeating(
      [](scoped_refptr<base::RefCountedData<FetchPageContextResultCallback>>
             saved_callback,
         content::WebContents&, const FetchPageContextOptions&,
         std::unique_ptr<FetchPageProgressListener>,
         FetchPageContextResultCallback callback) {
        saved_callback->data = std::move(callback);
      },
      async_callback);

  // Overwrite the synchronous request with our manual mock.
  request_.reset();
  request_ = std::make_unique<AnnotatedPageContentRequest>(
      tab_, web_contents(), extraction_service(), manual_callback,
      base::BindRepeating([](content::WebContents* web_contents) {
        return std::make_optional(reinterpret_cast<int64_t>(web_contents));
      }));

  SimulatePageLoad();

  // 1. Hide the tab -> Extraction is scheduled and begins.
  web_contents()->WasHidden();

  // Fast forward past any immediate capture delays to post the request
  // callback.
  task_environment()->FastForwardBy(base::Seconds(1));

  // The callback should now be captured (async call is "in flight").
  ASSERT_TRUE(async_callback->data);
  EXPECT_EQ(extraction_service().extraction_count(), 0);

  // 2. Tab becomes visible before the async call returns.
  // Under the old bug, this repeatedly toggled the state.
  web_contents()->WasShown();

  // 3. The async call finally returns.
  auto page_content =
      std::make_unique<optimization_guide::AIPageContentResult>();
  auto result = std::make_unique<FetchPageContextResult>();
  result->annotated_page_content_result =
      PageContentResultWithEndTime(std::move(*page_content));
  std::move(async_callback->data).Run(std::move(result));

  // Explicitly call FastForward to ensure any post-completion tasks run.
  task_environment()->FastForwardBy(base::Seconds(1));
  EXPECT_EQ(extraction_service().extraction_count(), 1);

  // clear the callback pointer.
  async_callback->data = FetchPageContextResultCallback();

  // 4. Hide the tab again.
  // With the bug fixed, it should correctly identify it as a new hide
  // transition and extract again.
  web_contents()->WasHidden();

  task_environment()->FastForwardBy(base::Seconds(1));

  ASSERT_TRUE(async_callback->data);

  auto page_content2 =
      std::make_unique<optimization_guide::AIPageContentResult>();
  auto result2 = std::make_unique<FetchPageContextResult>();
  result2->annotated_page_content_result =
      PageContentResultWithEndTime(std::move(*page_content2));
  std::move(async_callback->data).Run(std::move(result2));

  task_environment()->FastForwardBy(base::Seconds(1));

  EXPECT_EQ(extraction_service().extraction_count(), 2);
}

TEST_P(AnnotatePageContentRequestTest, RefreshAPC) {
  SetTriggeringMode("on_load");

  SimulatePageLoad();
  WaitForExtraction();

  EXPECT_EQ(extraction_service().extraction_count(), 1);

  base::test::TestFuture<std::optional<ExtractedPageContentResult>>
      refresh_future;
  request_->RefreshExtractedPageContentAndEligibilityForPage(
      refresh_future.GetCallback());

  std::optional<ExtractedPageContentResult> result = refresh_future.Get();
  EXPECT_TRUE(result.has_value());
  EXPECT_EQ(extraction_service().extraction_count(), 2);
}

TEST_P(AnnotatePageContentRequestTest, RefreshAPC_Batching) {
  SetTriggeringMode("on_load");

  // Override the request with an async fetcher to test batching.
  FetchPageContextResultCallback saved_callback;
  base::RunLoop run_loop;
  request_.reset();
  request_ = std::make_unique<AnnotatedPageContentRequest>(
      tab_, web_contents(), extraction_service(),
      base::BindRepeating(
          [](FetchPageContextResultCallback* saved,
             base::RepeatingClosure quit_closure, content::WebContents&,
             const FetchPageContextOptions&,
             std::unique_ptr<FetchPageProgressListener>,
             FetchPageContextResultCallback callback) {
            *saved = std::move(callback);
            quit_closure.Run();
          },
          &saved_callback, run_loop.QuitClosure()),
      base::BindRepeating([](content::WebContents* web_contents) {
        return std::make_optional(reinterpret_cast<int64_t>(web_contents));
      }));

  SimulatePageLoad();
  run_loop.Run();

  base::test::TestFuture<std::optional<ExtractedPageContentResult>> future1;
  base::test::TestFuture<std::optional<ExtractedPageContentResult>> future2;

  request_->RefreshExtractedPageContentAndEligibilityForPage(
      future1.GetCallback());
  request_->RefreshExtractedPageContentAndEligibilityForPage(
      future2.GetCallback());

  // The request is now running, but has not completed.
  EXPECT_TRUE(saved_callback);
  EXPECT_EQ(extraction_service().extraction_count(), 0);

  // Complete the async call.
  auto page_content =
      std::make_unique<optimization_guide::AIPageContentResult>();
  auto result = std::make_unique<FetchPageContextResult>();
  result->annotated_page_content_result =
      PageContentResultWithEndTime(std::move(*page_content));
  std::move(saved_callback).Run(std::move(result));

  EXPECT_TRUE(future1.Get().has_value());
  EXPECT_TRUE(future2.Get().has_value());
  EXPECT_EQ(extraction_service().extraction_count(), 1);
}

// Page content getter methods do not support PDF pages.
// TODO(b/487632737): Support on-demand PDF text extraction.
TEST_P(AnnotatePageContentRequestTest, RefreshAPCPdfShortCircuit) {
  base::HistogramTester histogram_tester;

  SetTriggeringMode("on_load");
  SimulatePDFLoad(GURL("https://example.com/file.pdf"));

  base::test::TestFuture<std::optional<ExtractedPageContentResult>>
      refresh_future;
  request_->RefreshExtractedPageContentAndEligibilityForPage(
      refresh_future.GetCallback());

  EXPECT_FALSE(refresh_future.Get().has_value());

  histogram_tester.ExpectTotalCount(kPageContentExtractionRequestTypeHistogram,
                                    0);
  histogram_tester.ExpectTotalCount(kPdfTextExtractionStatusHistogram, 0);
  histogram_tester.ExpectTotalCount(kPdfTextTopLevelLatencyHistogram, 0);
  histogram_tester.ExpectTotalCount(kPdfTextTopLevelSizeHistogram, 0);
  histogram_tester.ExpectTotalCount(kPdfTextTopLevelSizeLimitExceededHistogram,
                                    0);
}

TEST_P(AnnotatePageContentRequestTest,
       RefreshAPC_WhileInitialExtractionPending) {
  SetTriggeringMode("on_load");

  SimulatePageLoad();

  base::test::TestFuture<std::optional<ExtractedPageContentResult>>
      refresh_future;
  request_->RefreshExtractedPageContentAndEligibilityForPage(
      refresh_future.GetCallback());

  EXPECT_EQ(extraction_service().extraction_count(), 0);

  WaitForExtraction();

  EXPECT_TRUE(refresh_future.Get().has_value());
  EXPECT_EQ(extraction_service().extraction_count(), 1);
}

TEST_P(AnnotatePageContentRequestTest, RefreshAPC_ExtractionFailure) {
  // Ensures extraction is enabled for this class.
  SetTriggeringMode("on_load");

  // Override the request with a failing fetcher.
  request_.reset();
  request_ = std::make_unique<AnnotatedPageContentRequest>(
      tab_, web_contents(), extraction_service(),
      base::BindRepeating([](content::WebContents&,
                             const FetchPageContextOptions&,
                             std::unique_ptr<FetchPageProgressListener>,
                             FetchPageContextResultCallback callback) {
        FetchPageContextErrorDetails error;
        error.error_code = FetchPageContextError::kUnknown;
        std::move(callback).Run(base::unexpected(error));
      }),
      base::BindRepeating([](content::WebContents* web_contents) {
        return std::make_optional(reinterpret_cast<int64_t>(web_contents));
      }));

  SimulatePageLoad();

  base::test::TestFuture<std::optional<ExtractedPageContentResult>>
      refresh_future;
  request_->RefreshExtractedPageContentAndEligibilityForPage(
      refresh_future.GetCallback());
  EXPECT_FALSE(refresh_future.Get().has_value());
}

TEST_P(AnnotatePageContentRequestTest, RefreshAPC_NavigationWhileRunning) {
  // Ensures extraction is enabled for this class.
  SetTriggeringMode("on_load");

  // Override the request with an async fetcher.
  FetchPageContextResultCallback saved_callback;
  base::RunLoop run_loop;
  request_.reset();
  request_ = std::make_unique<AnnotatedPageContentRequest>(
      tab_, web_contents(), extraction_service(),
      base::BindRepeating(
          [](FetchPageContextResultCallback* saved,
             base::RepeatingClosure quit_closure, content::WebContents&,
             const FetchPageContextOptions&,
             std::unique_ptr<FetchPageProgressListener>,
             FetchPageContextResultCallback callback) {
            *saved = std::move(callback);
            quit_closure.Run();
          },
          &saved_callback, run_loop.QuitClosure()),
      base::BindRepeating([](content::WebContents* web_contents) {
        return std::make_optional(reinterpret_cast<int64_t>(web_contents));
      }));

  SimulatePageLoad();
  run_loop.Run();

  base::test::TestFuture<std::optional<ExtractedPageContentResult>>
      refresh_future;
  request_->RefreshExtractedPageContentAndEligibilityForPage(
      refresh_future.GetCallback());

  // Extraction should be scheduled now.
  EXPECT_TRUE(saved_callback);
  EXPECT_EQ(extraction_service().extraction_count(), 0);

  // Simulate another navigation.
  SimulateNavigation(GURL("https://example_new.com/"));

  // The callback should error out due to the navigation.
  EXPECT_FALSE(refresh_future.Get().has_value());
}

TEST_P(AnnotatePageContentRequestTest, GetAsync_AlreadyExtracted) {
  SetTriggeringMode("on_load");

  SimulatePageLoad();
  WaitForExtraction();

  EXPECT_EQ(extraction_service().extraction_count(), 1);

  base::test::TestFuture<std::optional<ExtractedPageContentResult>>
      content_future;
  request_->GetCachedContentAndEligibilityAsync(content_future.GetCallback());

  base::test::TestFuture<std::optional<bool>> eligibility_future;
  request_->GetServerUploadEligibilityAsync(eligibility_future.GetCallback());

  EXPECT_TRUE(content_future.Get().has_value());
  EXPECT_TRUE(eligibility_future.Get().has_value());

  EXPECT_EQ(extraction_service().extraction_count(), 1);
}

TEST_P(AnnotatePageContentRequestTest, GetAsync_BeforeExtraction) {
  SetTriggeringMode("on_load");

  SimulatePageLoad();

  base::test::TestFuture<std::optional<ExtractedPageContentResult>>
      content_future;
  request_->GetCachedContentAndEligibilityAsync(content_future.GetCallback());

  base::test::TestFuture<std::optional<bool>> eligibility_future;
  request_->GetServerUploadEligibilityAsync(eligibility_future.GetCallback());

  EXPECT_FALSE(content_future.IsReady());
  EXPECT_FALSE(eligibility_future.IsReady());

  // Extraction count should be 0 before extraction.
  EXPECT_EQ(extraction_service().extraction_count(), 0);

  WaitForExtraction();

  EXPECT_TRUE(content_future.Get().has_value());
  EXPECT_TRUE(eligibility_future.Get().has_value());
  EXPECT_EQ(extraction_service().extraction_count(), 1);
}

TEST_P(AnnotatePageContentRequestTest, GetAsync_InvalidateOnNavigation) {
  SetTriggeringMode("on_load");

  SimulatePageLoad();

  base::test::TestFuture<std::optional<ExtractedPageContentResult>>
      content_future;
  request_->GetCachedContentAndEligibilityAsync(content_future.GetCallback());

  base::test::TestFuture<std::optional<bool>> eligibility_future;
  request_->GetServerUploadEligibilityAsync(eligibility_future.GetCallback());

  EXPECT_FALSE(content_future.IsReady());
  EXPECT_FALSE(eligibility_future.IsReady());

  // Navigate to a new URL before extraction finishes.
  SimulateNavigation(GURL("https://example.com/2"));

  ASSERT_TRUE(content_future.Wait());
  EXPECT_FALSE(content_future.Get().has_value());

  ASSERT_TRUE(eligibility_future.Wait());
  EXPECT_FALSE(eligibility_future.Get().has_value());
}

TEST_P(AnnotatePageContentRequestTest,
       GetAsync_ReturnNulloptWhenVisibleInOnHiddenMode) {
  SetTriggeringMode("on_hidden");

  SimulatePageLoad();

  base::test::TestFuture<std::optional<ExtractedPageContentResult>>
      content_future;
  request_->GetCachedContentAndEligibilityAsync(content_future.GetCallback());

  base::test::TestFuture<std::optional<bool>> eligibility_future;
  request_->GetServerUploadEligibilityAsync(eligibility_future.GetCallback());

  // Return nullopt as no extraction is scheduled (so the wait is indefinite)
  EXPECT_TRUE(content_future.IsReady());
  EXPECT_FALSE(content_future.Get().has_value());

  EXPECT_TRUE(eligibility_future.IsReady());
  EXPECT_FALSE(eligibility_future.Get().has_value());
}

TEST_P(AnnotatePageContentRequestTest, GetContent_OnHiddenMode) {
  SetTriggeringMode("on_hidden");

  int fetch_count = 0;
  // Override request to count successful fetches.
  request_.reset();
  request_ = std::make_unique<AnnotatedPageContentRequest>(
      tab_, web_contents(), extraction_service(),
      base::BindRepeating(
          [](int* count, content::WebContents&,
             const FetchPageContextOptions& options,
             std::unique_ptr<FetchPageProgressListener>,
             FetchPageContextResultCallback callback) {
            (*count)++;
            auto result = std::make_unique<FetchPageContextResult>();
            auto page_content =
                std::make_unique<optimization_guide::AIPageContentResult>();
            result->annotated_page_content_result =
                PageContentResultWithEndTime(std::move(*page_content));
            std::move(callback).Run(std::move(result));
          },
          &fetch_count),
      base::BindRepeating([](content::WebContents* web_contents) {
        return std::make_optional(reinterpret_cast<int64_t>(web_contents));
      }));

  SimulatePageLoad();

  // No extraction should have happened yet (visible in on_hidden mode).
  EXPECT_EQ(fetch_count, 0);

  base::test::TestFuture<std::optional<ExtractedPageContentResult>>
      content_future;
  // Call GetContentAndEligibilityAsync. It should trigger extraction.
  request_->GetContentAndEligibilityAsync(content_future.GetCallback());

  // It should wait and then resolve with success.
  EXPECT_TRUE(content_future.Get().has_value());
  EXPECT_EQ(fetch_count, 1);

  // Now it is cached. Call again, should be ready immediately and not fetch
  // again.
  base::test::TestFuture<std::optional<ExtractedPageContentResult>>
      content_future2;
  request_->GetContentAndEligibilityAsync(content_future2.GetCallback());

  EXPECT_TRUE(content_future2.IsReady());
  EXPECT_TRUE(content_future2.Get().has_value());
  EXPECT_EQ(fetch_count, 1);
}

TEST_P(AnnotatePageContentRequestTest, GetContent_NoRetryOnFailure) {
  // Ensures extraction is enabled.
  SetTriggeringMode("on_load");

  int fetch_count = 0;
  // Override the request with a failing fetcher that counts calls.
  request_.reset();
  request_ = std::make_unique<AnnotatedPageContentRequest>(
      tab_, web_contents(), extraction_service(),
      base::BindRepeating(
          [](int* count, content::WebContents&, const FetchPageContextOptions&,
             std::unique_ptr<FetchPageProgressListener>,
             FetchPageContextResultCallback callback) {
            (*count)++;
            FetchPageContextErrorDetails error;
            error.error_code = FetchPageContextError::kUnknown;
            std::move(callback).Run(base::unexpected(error));
          },
          &fetch_count),
      base::BindRepeating([](content::WebContents* web_contents) {
        return std::make_optional(reinterpret_cast<int64_t>(web_contents));
      }));

  SimulatePageLoad();

  // First call: extraction is pending (scheduled).
  base::test::TestFuture<std::optional<ExtractedPageContentResult>>
      content_future;
  request_->GetContentAndEligibilityAsync(content_future.GetCallback());

  // It should wait and then resolve with nullopt.
  EXPECT_FALSE(content_future.Get().has_value());
  EXPECT_EQ(fetch_count, 1);

  // Second call: it failed before. It should not retry.
  base::test::TestFuture<std::optional<ExtractedPageContentResult>>
      content_future2;
  request_->GetContentAndEligibilityAsync(content_future2.GetCallback());

  // It should resolve immediately.
  EXPECT_TRUE(content_future2.IsReady());
  EXPECT_FALSE(content_future2.Get().has_value());
  EXPECT_EQ(fetch_count, 1);
}

TEST_P(AnnotatePageContentRequestTest, GetContent_BeforeExtraction) {
  SetTriggeringMode("on_load");

  SimulateNavigation(GURL("https://example.com/"));

  base::test::TestFuture<std::optional<ExtractedPageContentResult>>
      content_future;
  request_->GetContentAndEligibilityAsync(content_future.GetCallback());

  EXPECT_FALSE(content_future.IsReady());

  SimulatePageStablization();
  WaitForExtraction();

  EXPECT_TRUE(content_future.Get().has_value());
  EXPECT_EQ(extraction_service().extraction_count(), 1);
}

TEST_P(AnnotatePageContentRequestTest, GetContent_AlreadyExtracted) {
  SetTriggeringMode("on_load");

  // Load the page and let the automatic run finish extraction.
  SimulatePageLoad();
  WaitForExtraction();

  base::test::TestFuture<std::optional<ExtractedPageContentResult>>
      content_future;
  request_->GetContentAndEligibilityAsync(content_future.GetCallback());

  // Since it's already extracted, it should resolve immediately.
  EXPECT_TRUE(content_future.IsReady());
  EXPECT_TRUE(content_future.Get().has_value());
}

TEST_P(AnnotatePageContentRequestTest,
       GetContent_WaitsForOnDemandEvenWhenAutomaticExtractionDisabled) {
  // Explicitly disable the automatic extraction feature flag, and ensure there
  // are zero observers.
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(
      features::kAnnotatedPageContentExtraction);

  SimulateNavigation(GURL("https://example.com/"));

  base::test::TestFuture<std::optional<ExtractedPageContentResult>>
      content_future;
  request_->GetContentAndEligibilityAsync(content_future.GetCallback());
  EXPECT_FALSE(content_future.IsReady());

  // The pending call ensures an extraction is run after the page settles.
  SimulatePageStablization();
  WaitForExtraction();

  // Verify that the request completed successfully.
  EXPECT_TRUE(content_future.Get().has_value());
  EXPECT_EQ(extraction_service().extraction_count(), 1);
}

// Async page content getter methods do not support PDF pages.
// TODO(b/487632737): Support on-demand PDF text extraction.
TEST_P(AnnotatePageContentRequestTest, GetAsyncOnPdfPages) {
  base::HistogramTester histogram_tester;

  SetTriggeringMode("on_load");
  SimulatePDFLoad(GURL("https://example.com/file.pdf"));

  base::test::TestFuture<std::optional<ExtractedPageContentResult>>
      content_future;
  request_->GetCachedContentAndEligibilityAsync(content_future.GetCallback());

  base::test::TestFuture<std::optional<bool>> eligibility_future;
  request_->GetServerUploadEligibilityAsync(eligibility_future.GetCallback());

  EXPECT_TRUE(content_future.IsReady());
  EXPECT_FALSE(content_future.Get().has_value());

  EXPECT_TRUE(eligibility_future.IsReady());
  EXPECT_FALSE(eligibility_future.Get().has_value());

  histogram_tester.ExpectTotalCount(kPageContentExtractionRequestTypeHistogram,
                                    0);
  histogram_tester.ExpectTotalCount(kPdfTextExtractionStatusHistogram, 0);
  histogram_tester.ExpectTotalCount(kPdfTextTopLevelLatencyHistogram, 0);
  histogram_tester.ExpectTotalCount(kPdfTextTopLevelSizeHistogram, 0);
  histogram_tester.ExpectTotalCount(kPdfTextTopLevelSizeLimitExceededHistogram,
                                    0);
}

TEST_P(AnnotatePageContentRequestTest,
       GetAsync_WaitsForOnDemandEvenWhenAutomaticExtractionDisabled) {
  // Do not enable automatic extraction.

  // Override the request with an async fetcher to control completion.
  FetchPageContextResultCallback saved_callback;
  base::RunLoop run_loop;
  request_.reset();
  request_ = std::make_unique<AnnotatedPageContentRequest>(
      tab_, web_contents(), extraction_service(),
      base::BindRepeating(
          [](FetchPageContextResultCallback* saved,
             base::RepeatingClosure quit_closure, content::WebContents&,
             const FetchPageContextOptions&,
             std::unique_ptr<FetchPageProgressListener>,
             FetchPageContextResultCallback callback) {
            *saved = std::move(callback);
            quit_closure.Run();
          },
          &saved_callback, run_loop.QuitClosure()),
      base::BindRepeating([](content::WebContents* web_contents) {
        return std::make_optional(reinterpret_cast<int64_t>(web_contents));
      }));

  SimulatePageLoad();

  // 1. Trigger on-demand extraction.
  base::test::TestFuture<std::optional<ExtractedPageContentResult>>
      on_demand_future;
  request_->RefreshExtractedPageContentAndEligibilityForPage(
      on_demand_future.GetCallback());

  // Wait for the fetcher to be called and saved.
  run_loop.Run();
  ASSERT_TRUE(saved_callback);

  // 2. Now call GetCachedContentAndEligibilityAsync. It should wait because
  // there is an active on-demand extraction bypassing observers.
  base::test::TestFuture<std::optional<ExtractedPageContentResult>>
      async_future;
  request_->GetCachedContentAndEligibilityAsync(async_future.GetCallback());

  EXPECT_FALSE(async_future.IsReady());
  EXPECT_FALSE(on_demand_future.IsReady());

  // 3. Complete the extraction.
  auto page_content =
      std::make_unique<optimization_guide::AIPageContentResult>();
  auto result = std::make_unique<FetchPageContextResult>();
  result->annotated_page_content_result =
      PageContentResultWithEndTime(std::move(*page_content));
  std::move(saved_callback).Run(std::move(result));

  // 4. Both should resolve successfully.
  EXPECT_TRUE(on_demand_future.Get().has_value());
  EXPECT_TRUE(async_future.Get().has_value());
  EXPECT_EQ(extraction_service().extraction_count(), 1);
}

TEST_P(AnnotatePageContentRequestTest, Metrics_OnLoadTrigger) {
  base::HistogramTester histogram_tester;
  SetTriggeringMode("on_load");

  SimulatePageLoad();
  WaitForExtraction();

  histogram_tester.ExpectTotalCount(
      "OptimizationGuide.PageContentExtraction.AutomaticOnLoad."
      "ExtractionLatency",
      1);
  histogram_tester.ExpectTotalCount(
      "OptimizationGuide.PageContentExtraction.AutomaticOnLoad."
      "StabilityLatency",
      1);
  histogram_tester.ExpectTotalCount(
      "OptimizationGuide.PageContentExtraction.AutomaticOnLoad.OverallLatency",
      1);
  histogram_tester.ExpectUniqueSample(
      "OptimizationGuide.PageContentExtraction.TriggerSource",
      AnnotatedPageContentRequest::TriggerSource::kOnLoad, 1);

  base::ThreadPoolInstance::Get()->FlushForTesting();

  histogram_tester.ExpectTotalCount(
      "OptimizationGuide.PageContentExtraction.AnnotatedPageContent.ProtoSize",
      1);
  histogram_tester.ExpectTotalCount(
      "OptimizationGuide.PageContentExtraction.AnnotatedPageContent.NodeCount",
      1);
  histogram_tester.ExpectTotalCount(
      "OptimizationGuide.PageContentExtraction.AnnotatedPageContent.WordCount",
      1);
}

TEST_P(AnnotatePageContentRequestTest, Metrics_OnHiddenTrigger) {
  base::HistogramTester histogram_tester;
  SetTriggeringMode("on_hidden");

  SimulatePageLoad();

  // Hide the page to trigger extraction.
  web_contents()->WasHidden();
  WaitForExtraction();

  histogram_tester.ExpectUniqueSample(
      "OptimizationGuide.PageContentExtraction.TriggerSource",
      AnnotatedPageContentRequest::TriggerSource::kOnHidden, 1);

  // AutomaticOnLoad latency metrics should not be logged for OnHidden.
  histogram_tester.ExpectTotalCount(
      "OptimizationGuide.PageContentExtraction.AutomaticOnLoad."
      "ExtractionLatency",
      0);
  histogram_tester.ExpectTotalCount(
      "OptimizationGuide.PageContentExtraction.AutomaticOnLoad."
      "StabilityLatency",
      0);
  histogram_tester.ExpectTotalCount(
      "OptimizationGuide.PageContentExtraction.AutomaticOnLoad.OverallLatency",
      0);

  base::ThreadPoolInstance::Get()->FlushForTesting();

  histogram_tester.ExpectTotalCount(
      "OptimizationGuide.PageContentExtraction.AnnotatedPageContent.ProtoSize",
      1);
  histogram_tester.ExpectTotalCount(
      "OptimizationGuide.PageContentExtraction.AnnotatedPageContent.NodeCount",
      1);
  histogram_tester.ExpectTotalCount(
      "OptimizationGuide.PageContentExtraction.AnnotatedPageContent.WordCount",
      1);
}

TEST_P(AnnotatePageContentRequestTest, Metrics_OnDemandTrigger) {
  SetTriggeringMode("on_load");

  SimulatePageLoad();
  WaitForExtraction();

  // Ensures `histogram_tester` starts clean.
  base::ThreadPoolInstance::Get()->FlushForTesting();

  base::HistogramTester histogram_tester;

  base::test::TestFuture<std::optional<ExtractedPageContentResult>> future;
  request_->RefreshExtractedPageContentAndEligibilityForPage(
      future.GetCallback());

  EXPECT_TRUE(future.Get().has_value());

  histogram_tester.ExpectUniqueSample(
      "OptimizationGuide.PageContentExtraction.TriggerSource",
      AnnotatedPageContentRequest::TriggerSource::kOnDemand, 1);

  histogram_tester.ExpectTotalCount(
      "OptimizationGuide.PageContentExtraction.OnDemand.Latency", 1);
  histogram_tester.ExpectUniqueSample(
      "OptimizationGuide.PageContentExtraction.OnDemand.Success", true, 1);
  histogram_tester.ExpectUniqueSample(
      "OptimizationGuide.PageContentExtraction.OnDemand.IsPDF", false, 1);
  histogram_tester.ExpectUniqueSample(
      "OptimizationGuide.PageContentExtraction.OnDemand.StateAtRequest2", 4,
      1);  // 4 corresponds to Lifecycle::kExtracted

  base::ThreadPoolInstance::Get()->FlushForTesting();

  histogram_tester.ExpectTotalCount(
      "OptimizationGuide.PageContentExtraction.AnnotatedPageContent.ProtoSize",
      1);
  histogram_tester.ExpectTotalCount(
      "OptimizationGuide.PageContentExtraction.AnnotatedPageContent.NodeCount",
      1);
  histogram_tester.ExpectTotalCount(
      "OptimizationGuide.PageContentExtraction.AnnotatedPageContent.WordCount",
      1);
}

TEST_P(AnnotatePageContentRequestTest,
       OnDemandTrigger_WithoutObserversOrFeature) {
  SimulatePageLoad();

  base::HistogramTester histogram_tester;

  base::test::TestFuture<std::optional<ExtractedPageContentResult>> future;
  request_->RefreshExtractedPageContentAndEligibilityForPage(
      future.GetCallback());

  EXPECT_TRUE(future.Get().has_value());

  histogram_tester.ExpectUniqueSample(
      "OptimizationGuide.PageContentExtraction.TriggerSource",
      AnnotatedPageContentRequest::TriggerSource::kOnDemand, 1);
  histogram_tester.ExpectUniqueSample(
      "OptimizationGuide.PageContentExtraction.OnDemand.EnabledReason",
      PageContentExtractionEnablementReason::kBypassedObservers, 1);
  histogram_tester.ExpectTotalCount(
      "OptimizationGuide.PageContentExtraction.OnDemand.Latency", 1);
  histogram_tester.ExpectUniqueSample(
      "OptimizationGuide.PageContentExtraction.OnDemand.Success", true, 1);
}

TEST_P(AnnotatePageContentRequestTest,
       OnDemandTrigger_WithoutObserversOrFeature_KillSwitchDisabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(
      features::kPageContentExtractionAllowOnDemandWithoutObservers);

  SimulatePageLoad();

  base::HistogramTester histogram_tester;

  base::test::TestFuture<std::optional<ExtractedPageContentResult>> future;
  request_->RefreshExtractedPageContentAndEligibilityForPage(
      future.GetCallback());

  EXPECT_FALSE(future.Get().has_value());

  histogram_tester.ExpectUniqueSample(
      "OptimizationGuide.PageContentExtraction.OnDemand.EnabledReason",
      PageContentExtractionEnablementReason::kDisabled, 1);
  histogram_tester.ExpectTotalCount(
      "OptimizationGuide.PageContentExtraction.TriggerSource", 0);
  histogram_tester.ExpectTotalCount(
      "OptimizationGuide.PageContentExtraction.OnDemand.Latency", 0);
}

TEST_P(AnnotatePageContentRequestTest, Metrics_CacheHit) {
  SetTriggeringMode("on_load");

  SimulatePageLoad();

  base::HistogramTester histogram_tester;

  // Miss case: before extraction completes.
  std::optional<ExtractedPageContentResult> result =
      request_->GetCachedContentAndEligibility();
  EXPECT_FALSE(result.has_value());
  histogram_tester.ExpectUniqueSample(
      "OptimizationGuide.PageContentExtraction.IsCacheHit", false, 1);

  WaitForExtraction();

  // Hit case: after extraction.
  result = request_->GetCachedContentAndEligibility();
  EXPECT_TRUE(result.has_value());
  histogram_tester.ExpectBucketCount(
      "OptimizationGuide.PageContentExtraction.IsCacheHit", true, 1);
  histogram_tester.ExpectTotalCount(
      "OptimizationGuide.PageContentExtraction.IsCacheHit", 2);
}

TEST_P(AnnotatePageContentRequestTest, Metrics_CacheHit_Async) {
  SetTriggeringMode("on_load");

  SimulatePageLoad();

  base::HistogramTester histogram_tester;

  // Miss case: before extraction completes.
  base::test::TestFuture<std::optional<ExtractedPageContentResult>> future;
  request_->GetCachedContentAndEligibilityAsync(future.GetCallback());

  histogram_tester.ExpectBucketCount(
      "OptimizationGuide.PageContentExtraction.IsCacheHit", false, 1);

  WaitForExtraction();

  EXPECT_TRUE(future.Get().has_value());

  // Hit case: after extraction, requesting again should hit immediately.
  base::test::TestFuture<std::optional<ExtractedPageContentResult>> future2;
  request_->GetCachedContentAndEligibilityAsync(future2.GetCallback());

  EXPECT_TRUE(future2.Get().has_value());
  histogram_tester.ExpectBucketCount(
      "OptimizationGuide.PageContentExtraction.IsCacheHit", true, 1);
  histogram_tester.ExpectTotalCount(
      "OptimizationGuide.PageContentExtraction.IsCacheHit", 2);
}

TEST_P(AnnotatePageContentRequestTest,
       Metrics_OnLoadAndHiddenTrigger_LoadWhileHidden) {
  base::HistogramTester histogram_tester;
  SetTriggeringMode("on_load_and_hidden");

  // Tab starts completely hidden.
  web_contents()->WasHidden();

  SimulatePageLoad();
  WaitForExtraction();

  histogram_tester.ExpectUniqueSample(
      "OptimizationGuide.PageContentExtraction.TriggerSource",
      AnnotatedPageContentRequest::TriggerSource::kOnHidden, 1);

  base::ThreadPoolInstance::Get()->FlushForTesting();

  histogram_tester.ExpectTotalCount(
      "OptimizationGuide.PageContentExtraction.AnnotatedPageContent.ProtoSize",
      1);
  histogram_tester.ExpectTotalCount(
      "OptimizationGuide.PageContentExtraction.AnnotatedPageContent.NodeCount",
      1);
  histogram_tester.ExpectTotalCount(
      "OptimizationGuide.PageContentExtraction.AnnotatedPageContent.WordCount",
      1);
}

TEST_P(AnnotatePageContentRequestTest,
       Metrics_OnLoadAndHiddenTrigger_HideBeforeFCP) {
  base::HistogramTester histogram_tester;
  SetTriggeringMode("on_load_and_hidden");

  auto navigation = content::NavigationSimulator::CreateBrowserInitiated(
      GURL("https://example.com/"), web_contents());
  navigation->Start();
  navigation->Commit();

  // Hide the tab before page stabilized.
  TriggerDidStopLoading();
  web_contents()->WasHidden();
  SimulatePageStablization();

  WaitForExtraction();

  histogram_tester.ExpectUniqueSample(
      "OptimizationGuide.PageContentExtraction.TriggerSource",
      AnnotatedPageContentRequest::TriggerSource::kOnHidden, 1);

  base::ThreadPoolInstance::Get()->FlushForTesting();

  histogram_tester.ExpectTotalCount(
      "OptimizationGuide.PageContentExtraction.AnnotatedPageContent.ProtoSize",
      1);
  histogram_tester.ExpectTotalCount(
      "OptimizationGuide.PageContentExtraction.AnnotatedPageContent.NodeCount",
      1);
  histogram_tester.ExpectTotalCount(
      "OptimizationGuide.PageContentExtraction.AnnotatedPageContent.WordCount",
      1);
}

TEST_P(AnnotatePageContentRequestTest,
       Metrics_OnLoadTrigger_SameDocumentNavigation) {
  base::HistogramTester histogram_tester;
  SetTriggeringMode("on_load");

  SimulatePageLoad();
  WaitForExtraction();

  EXPECT_EQ(extraction_service().extraction_count(), 1);

  // Latency metrics should've been recorded.
  histogram_tester.ExpectBucketCount(
      "OptimizationGuide.PageContentExtraction.TriggerSource",
      AnnotatedPageContentRequest::TriggerSource::kOnLoad, 1);

  histogram_tester.ExpectTotalCount(
      "OptimizationGuide.PageContentExtraction.AutomaticOnLoad."
      "StabilityLatency",
      1);
  histogram_tester.ExpectTotalCount(
      "OptimizationGuide.PageContentExtraction.AutomaticOnLoad."
      "ExtractionLatency",
      1);
  histogram_tester.ExpectTotalCount(
      "OptimizationGuide.PageContentExtraction.AutomaticOnLoad.OverallLatency",
      1);

  // Simulate a same-document navigation.
  auto same_doc_nav = content::NavigationSimulator::CreateRendererInitiated(
      GURL("https://example.com/#test"), web_contents()->GetPrimaryMainFrame());

  // Forces ShouldUpdateHistory() to be true.
  same_doc_nav->SetTransition(ui::PAGE_TRANSITION_LINK);
  same_doc_nav->CommitSameDocument();
  WaitForExtraction();

  EXPECT_EQ(extraction_service().extraction_count(), 2);

  histogram_tester.ExpectBucketCount(
      "OptimizationGuide.PageContentExtraction.TriggerSource",
      AnnotatedPageContentRequest::TriggerSource::kOnLoad, 2);

  // We do not expect new latency metrics to be recorded as the navigation was
  // same-document.
  histogram_tester.ExpectTotalCount(
      "OptimizationGuide.PageContentExtraction.AutomaticOnLoad."
      "StabilityLatency",
      1);
  histogram_tester.ExpectTotalCount(
      "OptimizationGuide.PageContentExtraction.AutomaticOnLoad."
      "ExtractionLatency",
      1);
  histogram_tester.ExpectTotalCount(
      "OptimizationGuide.PageContentExtraction.AutomaticOnLoad.OverallLatency",
      1);

  base::ThreadPoolInstance::Get()->FlushForTesting();

  histogram_tester.ExpectTotalCount(
      "OptimizationGuide.PageContentExtraction.AnnotatedPageContent.ProtoSize",
      2);
  histogram_tester.ExpectTotalCount(
      "OptimizationGuide.PageContentExtraction.AnnotatedPageContent.NodeCount",
      2);
  histogram_tester.ExpectTotalCount(
      "OptimizationGuide.PageContentExtraction.AnnotatedPageContent.WordCount",
      2);
}

TEST_P(AnnotatePageContentRequestTest, OnLoadTriggerPDFExtraction) {
  base::HistogramTester histogram_tester;

  SetTriggeringMode("on_load");
  SimulatePDFLoad(GURL("https://example.com/file.pdf"));

  if (IsPDFTextExtractionEnabled() && PlatformSupportsPDF()) {
    WaitForExtraction();
    EXPECT_EQ(extraction_service().extraction_count(), 1);
    EXPECT_EQ(extraction_service().last_extracted_pdf_text(),
              "Sample PDF text");

    histogram_tester.ExpectUniqueSample(
        kPageContentExtractionRequestTypeHistogram,
        ExtractionRequestType::kPDFText, 1);
  } else {
    // When feature is disabled:
    // - If platform enables PDF build flag, the count of PDF page is requested
    // and logged to UKM metrics. No extraction takes place.
    // - If platform disables PDF build flag, no operation is performed for PDF.
    task_environment()->FastForwardBy(base::Seconds(1));
    EXPECT_EQ(extraction_service().extraction_count(), 0);
    EXPECT_FALSE(extraction_service().last_extracted_pdf_text().has_value());

    histogram_tester.ExpectUniqueSample(
        kPageContentExtractionRequestTypeHistogram,
        ExtractionRequestType::kPDFPageCount, PlatformSupportsPDF() ? 1 : 0);
  }

  histogram_tester.ExpectUniqueSample(
      kPageContentExtractionPDFDocumentStatusHistogram,
      PDFDocumentStatus::kLoadComplete, PlatformSupportsPDF() ? 1 : 0);
}

// For PDF documents, on-hidden trigger is not allowed. This is because PDF
// content is almost always static. Repeatedly extracting text does not add much
// value.
TEST_P(AnnotatePageContentRequestTest, OnHiddenTriggerNoPDFExtraction) {
  base::HistogramTester histogram_tester;

  SetTriggeringMode("on_hidden");
  SimulatePDFLoad(GURL("https://example.com/file.pdf"));

  // No extraction triggered upon load completion.
  EXPECT_EQ(extraction_service().extraction_count(), 0);

  // Hide the tab.
  web_contents()->WasHidden();

  // PDF document does not trigger extraction on hidden.
  task_environment()->FastForwardBy(base::Seconds(1));
  EXPECT_EQ(extraction_service().extraction_count(), 0);
  EXPECT_FALSE(extraction_service().last_extracted_pdf_text().has_value());

  histogram_tester.ExpectTotalCount(kPageContentExtractionRequestTypeHistogram,
                                    0);
}

TEST_P(AnnotatePageContentRequestTest,
       OnLoadAndHiddenTriggerPDFTextExtraction) {
  base::HistogramTester histogram_tester;

  SetTriggeringMode("on_load_and_hidden");
  SimulatePDFLoad(GURL("https://example.com/file.pdf"));

  if (IsPDFTextExtractionEnabled() && PlatformSupportsPDF()) {
    // Extraction should happen when load completes.
    WaitForExtraction();
    EXPECT_EQ(extraction_service().extraction_count(), 1);
    EXPECT_EQ(extraction_service().last_extracted_pdf_text(),
              "Sample PDF text");

    histogram_tester.ExpectUniqueSample(
        kPageContentExtractionRequestTypeHistogram,
        ExtractionRequestType::kPDFText, 1);

    // Hide the tab.
    web_contents()->WasHidden();

    // PDF document does not trigger extraction on hidden.
    task_environment()->FastForwardBy(base::Seconds(1));
    EXPECT_EQ(extraction_service().extraction_count(), 1);

    histogram_tester.ExpectUniqueSample(
        kPageContentExtractionRequestTypeHistogram,
        ExtractionRequestType::kPDFText, 1);
  } else {
    // When feature is disabled:
    // - If platform enables PDF build flag, the count of PDF page is requested
    // and logged to UKM metrics. No extraction takes place.
    // - If platform disables PDF build flag, no operation is performed for PDF.
    task_environment()->FastForwardBy(base::Seconds(1));
    EXPECT_EQ(extraction_service().extraction_count(), 0);
    EXPECT_FALSE(extraction_service().last_extracted_pdf_text().has_value());

    histogram_tester.ExpectUniqueSample(
        kPageContentExtractionRequestTypeHistogram,
        ExtractionRequestType::kPDFPageCount, PlatformSupportsPDF() ? 1 : 0);

    // Hide the tab.
    web_contents()->WasHidden();

    // PDF document does not trigger extraction on hidden.
    task_environment()->FastForwardBy(base::Seconds(1));
    EXPECT_EQ(extraction_service().extraction_count(), 0);

    histogram_tester.ExpectUniqueSample(
        kPageContentExtractionRequestTypeHistogram,
        ExtractionRequestType::kPDFPageCount, PlatformSupportsPDF() ? 1 : 0);
  }
}

TEST_P(AnnotatePageContentRequestTest, InterleavedNavigations) {
  SetTriggeringMode("on_load");

  auto nav_1 = content::NavigationSimulator::CreateBrowserInitiated(
      GURL("https://example.com/"), web_contents());
  nav_1->Start();
  nav_1->ReadyToCommit();

  // The second navigation fails before the first one commits.
  auto nav_2 = content::NavigationSimulator::CreateBrowserInitiated(
      GURL("https://example.com/$"), web_contents());
  nav_2->Start();
  nav_2->Fail(net::ERR_TIMED_OUT);
  nav_2->AbortCommit();

  // The first navigation commits and triggers the extraction.
  nav_1->Commit();
  SimulatePageStablization();

  WaitForExtraction();

  EXPECT_EQ(extraction_service().extraction_count(), 1);
  EXPECT_TRUE(extraction_service().last_extracted_content().has_value());
}

TEST_P(AnnotatePageContentRequestTest, NavigationToReadyLatency) {
  base::HistogramTester histogram_tester;
  ukm::TestAutoSetUkmRecorder ukm_recorder;
  SetTriggeringMode("on_load");

  SimulatePageLoad();

  histogram_tester.ExpectTotalCount(
      "OptimizationGuide.PageContentExtraction.NavigationToReadyLatency."
      "CrossDocument",
      1);

  auto entries = ukm_recorder.GetEntriesByName(
      ukm::builders::OptimizationGuide_PageContentExtraction::kEntryName);
  ASSERT_EQ(entries.size(), 1u);
  ukm_recorder.ExpectEntryMetric(
      entries[0],
      ukm::builders::OptimizationGuide_PageContentExtraction::
          kIsSameDocumentName,
      0);
  EXPECT_TRUE(ukm_recorder.GetEntryMetric(
      entries[0], ukm::builders::OptimizationGuide_PageContentExtraction::
                      kNavigationToReadyLatencyMsName));
}

TEST_P(AnnotatePageContentRequestTest, NavigationToReadyLatency_OnHidden) {
  base::HistogramTester histogram_tester;
  ukm::TestAutoSetUkmRecorder ukm_recorder;
  SetTriggeringMode("on_hidden");

  SimulatePageLoad();

  // Metric should be recorded even if extraction is not yet scheduled.
  histogram_tester.ExpectTotalCount(
      "OptimizationGuide.PageContentExtraction.NavigationToReadyLatency."
      "CrossDocument",
      1);

  // Hiding should trigger extraction, but not record the metric again.
  web_contents()->WasHidden();

  histogram_tester.ExpectTotalCount(
      "OptimizationGuide.PageContentExtraction.NavigationToReadyLatency."
      "CrossDocument",
      1);

  auto entries = ukm_recorder.GetEntriesByName(
      ukm::builders::OptimizationGuide_PageContentExtraction::kEntryName);
  ASSERT_EQ(entries.size(), 1u);
  ukm_recorder.ExpectEntryMetric(
      entries[0],
      ukm::builders::OptimizationGuide_PageContentExtraction::
          kIsSameDocumentName,
      0);
  EXPECT_TRUE(ukm_recorder.GetEntryMetric(
      entries[0], ukm::builders::OptimizationGuide_PageContentExtraction::
                      kNavigationToReadyLatencyMsName));
}

TEST_P(AnnotatePageContentRequestTest, NavigationToReadyLatency_SameDocument) {
  base::HistogramTester histogram_tester;
  ukm::TestAutoSetUkmRecorder ukm_recorder;
  SetTriggeringMode("on_load");

  SimulatePageLoad();
  histogram_tester.ExpectTotalCount(
      "OptimizationGuide.PageContentExtraction.NavigationToReadyLatency."
      "CrossDocument",
      1);

  // Perform same-document navigation.
  auto navigation = content::NavigationSimulator::CreateRendererInitiated(
      GURL("https://example.com/#ref"), main_rfh());
  navigation->CommitSameDocument();
  SimulatePageStablization();

  histogram_tester.ExpectTotalCount(
      "OptimizationGuide.PageContentExtraction.NavigationToReadyLatency."
      "SameDocument",
      1);

  auto entries = ukm_recorder.GetEntriesByName(
      ukm::builders::OptimizationGuide_PageContentExtraction::kEntryName);
  ASSERT_EQ(entries.size(), 2u);
  ukm_recorder.ExpectEntryMetric(
      entries[0],
      ukm::builders::OptimizationGuide_PageContentExtraction::
          kIsSameDocumentName,
      0);
  ukm_recorder.ExpectEntryMetric(
      entries[1],
      ukm::builders::OptimizationGuide_PageContentExtraction::
          kIsSameDocumentName,
      1);
  EXPECT_TRUE(ukm_recorder.GetEntryMetric(
      entries[0], ukm::builders::OptimizationGuide_PageContentExtraction::
                      kNavigationToReadyLatencyMsName));
  EXPECT_TRUE(ukm_recorder.GetEntryMetric(
      entries[1], ukm::builders::OptimizationGuide_PageContentExtraction::
                      kNavigationToReadyLatencyMsName));
}

TEST_P(AnnotatePageContentRequestTest, AboutBlankNavigation_NoExtraction) {
  SetTriggeringMode("on_load");

  SimulateNavigation(GURL("about:blank"));

  // Wait long enough to ensure no extraction is triggered.
  task_environment()->FastForwardBy(base::Seconds(30));

  // Extraction should not be triggered for about:blank in either case.
  EXPECT_EQ(extraction_service().extraction_count(), 0);
}

TEST_P(AnnotatePageContentRequestTest, OnHideFix_FeatureEnabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(
      features::kAnnotatedPageContentExtractionOnHideFix);

  // 1. Simulate page load while service is disabled (no feature flag, no
  // observers).
  SimulatePageLoad();
  EXPECT_EQ(extraction_service().extraction_count(), 0);

  // 2. Dynamically add an observer after load completes. Service is now
  // enabled.
  ExampleObserver example_observer;
  extraction_service().AddObserver(&example_observer);

  // 3. Hide the tab. With the fix enabled, the on_hide event is ignored.
  web_contents()->WasHidden();
  task_environment()->FastForwardBy(
      features::GetAnnotatedPageContentCaptureDelay());
  EXPECT_EQ(extraction_service().extraction_count(), 0);

  extraction_service().RemoveObserver(&example_observer);
}

TEST_P(AnnotatePageContentRequestTest, OnHideFix_FeatureDisabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(
      features::kAnnotatedPageContentExtractionOnHideFix);

  // 1. Simulate page load while service is disabled (no feature flag, no
  // observers).
  SimulatePageLoad();
  EXPECT_EQ(extraction_service().extraction_count(), 0);

  // 2. Dynamically add an observer after load completes. Service is now
  // enabled.
  ExampleObserver example_observer;
  extraction_service().AddObserver(&example_observer);

  // 3. Hide the tab. When fix is disabled, it falls through to on_load block.
  // The kill switch prevents a CHECK crash, and instead schedules an
  // extraction.
  web_contents()->WasHidden();
  WaitForExtraction();
  EXPECT_EQ(extraction_service().extraction_count(), 1);

  extraction_service().RemoveObserver(&example_observer);
}

// If `PDFDocumentHelper` is never created for the PDF, the extraction does not
// take place.
TEST_P(AnnotatePageContentRequestTest,
       NoPDFTextExtractionIfPDFDocumentHelperUnavailable) {
  base::HistogramTester histogram_tester;
  base::StatisticsRecorder::HistogramWaiter histogram_waiter(
      kPageContentExtractionPDFDocumentStatusHistogram);

  SetTriggeringMode("on_load");

  // Simulate a PDF load without creating the `PDFDocumentHelper`.
  auto navigation = content::NavigationSimulator::CreateBrowserInitiated(
      GURL("https://example.com/file.pdf"), web_contents());
  navigation->Start();
  navigation->SetContentsMimeType("application/pdf");
  navigation->Commit();

  TriggerDidStopLoading();
  WaitForPageSettled();

  task_environment()->FastForwardBy(base::Seconds(1));

  EXPECT_EQ(extraction_service().extraction_count(), 0);
  EXPECT_FALSE(extraction_service().last_extracted_pdf_text().has_value());

  // The PDF request has never been registered because `PDFDocumentHelper` is
  // unavailable.
  histogram_tester.ExpectTotalCount(kPageContentExtractionRequestTypeHistogram,
                                    0);
  if (PlatformSupportsPDF()) {
    histogram_waiter.Wait();
    histogram_tester.ExpectUniqueSample(
        kPageContentExtractionPDFDocumentStatusHistogram,
        PDFDocumentStatus::kPDFDocumentHelperUnavailable, 1);
  } else {
    histogram_tester.ExpectTotalCount(
        kPageContentExtractionPDFDocumentStatusHistogram, 0);
  }
}

// If the PDF document load never completes, the extraction does not take place.
TEST_P(AnnotatePageContentRequestTest,
       NoPDFTextExtractionIfPDFDocumentLoadNotComplete) {
  base::HistogramTester histogram_tester;
  base::StatisticsRecorder::HistogramWaiter histogram_waiter(
      kPageContentExtractionPDFDocumentStatusHistogram);

  SetTriggeringMode("on_load");

  // Simulate a PDF load which never completes.
  auto navigation = content::NavigationSimulator::CreateBrowserInitiated(
      GURL("https://example.com/file.pdf"), web_contents());
  navigation->Start();
  navigation->SetContentsMimeType("application/pdf");
  navigation->Commit();

#if BUILDFLAG(ENABLE_PDF)
  // Create the document helper, but never signal document load complete.
  pdf::PDFDocumentHelper::CreateForCurrentDocument(
      main_rfh(), std::make_unique<TestPDFDocumentHelperClient>());
#endif  // BUILDFLAG(ENABLE_PDF)

  TriggerDidStopLoading();
  WaitForPageSettled();

  task_environment()->FastForwardBy(base::Seconds(1));

  // Simulate PDF goes away by destroying the request and the web contents.
  request_.reset();
  DeleteContents();

  EXPECT_EQ(extraction_service().extraction_count(), 0);
  EXPECT_FALSE(extraction_service().last_extracted_pdf_text().has_value());

  // The PDF request has been registered, but never gets invoked. When the
  // callback is destroyed, the status of PDF document should be recorded.
  histogram_tester.ExpectTotalCount(kPageContentExtractionRequestTypeHistogram,
                                    0);
  if (PlatformSupportsPDF()) {
    histogram_waiter.Wait();
    histogram_tester.ExpectUniqueSample(
        kPageContentExtractionPDFDocumentStatusHistogram,
        PDFDocumentStatus::kLoadNotComplete, 1);
  } else {
    histogram_tester.ExpectTotalCount(
        kPageContentExtractionPDFDocumentStatusHistogram, 0);
  }
}

namespace {

// Registers an invalidation callback on `handle` that records whether
// `service` still holds cached extraction content for `web_contents`'s primary
// page when invalidation runs.
base::CallbackListSubscription RegisterCacheCheckOnInvalidation(
    LogicalPageHandle& handle,
    PageContentExtractionService& service,
    content::WebContents& web_contents,
    std::optional<bool>& out_has_cache) {
  return handle.RegisterInvalidatedCallback(base::BindOnce(
      [](PageContentExtractionService* service, content::WebContents* contents,
         std::optional<bool>* out_has_cache) {
        *out_has_cache = service
                             ->GetExtractedPageContentAndEligibilityForPage(
                                 contents->GetPrimaryPage())
                             .has_value();
      },
      &service, &web_contents, &out_has_cache));
}

}  // namespace

TEST_P(AnnotatePageContentRequestTest,
       LogicalPageHandlePreservedOnNonHistorySameDocumentNavigation) {
  SimulateNavigation(GURL("https://example.com/page1"));

  base::WeakPtr<LogicalPageHandle> handle =
      PageContext::GetOrCreateLogicalPageHandle(
          web_contents()->GetPrimaryPage())
          .GetWeakPtr();
  ASSERT_TRUE(handle);

  // Renderer-initiated same-document navigation to the same URL without a user
  // gesture does not update history and preserves the logical page handle.
  auto nav = content::NavigationSimulator::CreateRendererInitiated(
      GURL("https://example.com/page1"), main_rfh());
  nav->SetHasUserGesture(false);
  nav->CommitSameDocument();

  EXPECT_TRUE(handle);
}

TEST_P(AnnotatePageContentRequestTest,
       LogicalPageHandleInvalidatedOnHistorySameDocumentNavigation) {
  SimulateNavigation(GURL("https://example.com/page1"));

  base::WeakPtr<LogicalPageHandle> handle1 =
      PageContext::GetOrCreateLogicalPageHandle(
          web_contents()->GetPrimaryPage())
          .GetWeakPtr();
  ASSERT_TRUE(handle1);

  auto same_doc_nav = content::NavigationSimulator::CreateRendererInitiated(
      GURL("https://example.com/page1#section2"), main_rfh());
  same_doc_nav->CommitSameDocument();

  EXPECT_FALSE(handle1);
  base::WeakPtr<LogicalPageHandle> handle2 =
      PageContext::GetOrCreateLogicalPageHandle(
          web_contents()->GetPrimaryPage())
          .GetWeakPtr();
  ASSERT_TRUE(handle2);
}

TEST_P(
    AnnotatePageContentRequestTest,
    LogicalPageHandleInvalidatedBeforePrimaryPageChangedAndPreservesNewHandle) {
  class PrimaryPageChangedHandleObserver : public content::WebContentsObserver {
   public:
    PrimaryPageChangedHandleObserver(
        content::WebContents* web_contents,
        const bool* outgoing_invalidated_flag,
        bool* observed_outgoing_invalidated,
        base::WeakPtr<LogicalPageHandle>* new_page_handle)
        : content::WebContentsObserver(web_contents),
          outgoing_invalidated_flag_(outgoing_invalidated_flag),
          observed_outgoing_invalidated_(observed_outgoing_invalidated),
          new_page_handle_(new_page_handle) {}

    void PrimaryPageChanged(content::Page& page) override {
      *observed_outgoing_invalidated_ = *outgoing_invalidated_flag_;
      *new_page_handle_ =
          PageContext::GetOrCreateLogicalPageHandle(page).GetWeakPtr();
    }

   private:
    raw_ptr<const bool> outgoing_invalidated_flag_;
    raw_ptr<bool> observed_outgoing_invalidated_;
    raw_ptr<base::WeakPtr<LogicalPageHandle>> new_page_handle_;
  };

  SimulateNavigation(GURL("https://example.com/page1"));

  // Register `pre_observer` before `RecreateRequest()` and `post_observer`
  // after so handles created on the incoming page on either side of
  // `AnnotatedPageContentRequest::PrimaryPageChanged()` are preserved, and
  // both observe the outgoing handle already invalidated in
  // `PrimaryPageWillBeDeactivated()`.
  bool outgoing_invalidated = false;
  bool pre_observed_outgoing_invalidated = false;
  bool post_observed_outgoing_invalidated = false;
  base::WeakPtr<LogicalPageHandle> pre_request_handle;
  base::WeakPtr<LogicalPageHandle> post_request_handle;

  PrimaryPageChangedHandleObserver pre_observer(
      web_contents(), &outgoing_invalidated, &pre_observed_outgoing_invalidated,
      &pre_request_handle);
  RecreateRequest();

  base::WeakPtr<LogicalPageHandle> outgoing_handle =
      PageContext::GetOrCreateLogicalPageHandle(
          web_contents()->GetPrimaryPage())
          .GetWeakPtr();
  ASSERT_TRUE(outgoing_handle);
  base::CallbackListSubscription outgoing_sub =
      outgoing_handle->RegisterInvalidatedCallback(base::BindOnce(
          [](bool* flag) { *flag = true; }, &outgoing_invalidated));

  PrimaryPageChangedHandleObserver post_observer(
      web_contents(), &outgoing_invalidated,
      &post_observed_outgoing_invalidated, &post_request_handle);
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents(), GURL("https://other.com/page2"));

  EXPECT_TRUE(pre_observed_outgoing_invalidated);
  EXPECT_TRUE(post_observed_outgoing_invalidated);
  EXPECT_FALSE(outgoing_handle);
  ASSERT_TRUE(pre_request_handle);
  ASSERT_TRUE(post_request_handle);
  EXPECT_EQ(pre_request_handle.get(), post_request_handle.get());
}

class AnnotatePageContentRequestBackForwardCacheTest
    : public AnnotatePageContentRequestTest {
 public:
  AnnotatePageContentRequestBackForwardCacheTest() {
    bfcache_feature_list_.InitWithFeaturesAndParameters(
        content::GetDefaultEnabledBackForwardCacheFeaturesForTesting(),
        content::GetDefaultDisabledBackForwardCacheFeaturesForTesting());
  }

 private:
  base::test::ScopedFeatureList bfcache_feature_list_;
};

TEST_P(AnnotatePageContentRequestBackForwardCacheTest,
       LogicalPageHandleInvalidatedOnBackNavigationAndRecreatedOnRestore) {
  SimulateNavigation(GURL("https://example.com/page1"));
  base::WeakPtr<content::Page> page1_weak =
      web_contents()->GetPrimaryPage().GetWeakPtr();
  base::WeakPtr<LogicalPageHandle> page1_handle =
      PageContext::GetOrCreateLogicalPageHandle(
          web_contents()->GetPrimaryPage())
          .GetWeakPtr();
  ASSERT_TRUE(page1_handle);

  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents(), GURL("https://other.com/page2"));
  ASSERT_TRUE(page1_weak);
  ASSERT_FALSE(page1_weak->IsPrimary());
  EXPECT_FALSE(page1_handle);
  base::WeakPtr<LogicalPageHandle> page2_handle =
      PageContext::GetOrCreateLogicalPageHandle(
          web_contents()->GetPrimaryPage())
          .GetWeakPtr();
  ASSERT_TRUE(page2_handle);

  content::NavigationSimulator::GoBack(web_contents());
  EXPECT_FALSE(page2_handle);
  EXPECT_FALSE(page1_handle);
  base::WeakPtr<LogicalPageHandle> restored_handle =
      PageContext::GetOrCreateLogicalPageHandle(
          web_contents()->GetPrimaryPage())
          .GetWeakPtr();
  ASSERT_TRUE(restored_handle);
  ASSERT_TRUE(page1_weak);
  EXPECT_EQ(page1_weak.get(), &restored_handle->page());
}

TEST_P(AnnotatePageContentRequestTest,
       LogicalPageHandleInvalidatedOnRequestDestruction) {
  SimulateNavigation(GURL("https://example.com/page1"));
  base::WeakPtr<LogicalPageHandle> handle =
      PageContext::GetOrCreateLogicalPageHandle(
          web_contents()->GetPrimaryPage())
          .GetWeakPtr();
  ASSERT_TRUE(handle);

  request_.reset();
  EXPECT_FALSE(handle);
}

TEST_P(AnnotatePageContentRequestTest,
       LogicalPageHandleInvalidatedOnWebContentsDestruction) {
  SimulateNavigation(GURL("https://example.com/page1"));
  request_.reset();
  base::WeakPtr<LogicalPageHandle> handle =
      PageContext::GetOrCreateLogicalPageHandle(
          web_contents()->GetPrimaryPage())
          .GetWeakPtr();
  ASSERT_TRUE(handle);

  DeleteContents();
  EXPECT_FALSE(handle);
}

TEST_P(AnnotatePageContentRequestTest,
       InvalidationCallbackObservesClearedExtractionCacheOnSameDocumentNav) {
  SetTriggeringMode("on_load");
  SimulatePageLoad(GURL("https://example.com/page1"));
  TriggerDidStopLoading();
  WaitForExtraction();
  ASSERT_TRUE(extraction_service()
                  .GetExtractedPageContentAndEligibilityForPage(
                      web_contents()->GetPrimaryPage())
                  .has_value());

  LogicalPageHandle& handle = PageContext::GetOrCreateLogicalPageHandle(
      web_contents()->GetPrimaryPage());
  std::optional<bool> cache_populated_during_invalidation;
  base::CallbackListSubscription sub = RegisterCacheCheckOnInvalidation(
      handle, extraction_service(), *web_contents(),
      cache_populated_during_invalidation);

  auto same_doc_nav = content::NavigationSimulator::CreateRendererInitiated(
      GURL("https://example.com/page1#section2"), main_rfh());
  same_doc_nav->CommitSameDocument();

  EXPECT_EQ(false, cache_populated_during_invalidation);
}

TEST_P(AnnotatePageContentRequestTest,
       InvalidationCallbackObservesClearedExtractionCacheOnCrossDocumentNav) {
  SetTriggeringMode("on_load");
  SimulatePageLoad(GURL("https://example.com/page1"));
  TriggerDidStopLoading();
  WaitForExtraction();
  ASSERT_TRUE(extraction_service()
                  .GetExtractedPageContentAndEligibilityForPage(
                      web_contents()->GetPrimaryPage())
                  .has_value());

  LogicalPageHandle& handle = PageContext::GetOrCreateLogicalPageHandle(
      web_contents()->GetPrimaryPage());
  std::optional<bool> cache_populated_during_invalidation;
  base::CallbackListSubscription sub = RegisterCacheCheckOnInvalidation(
      handle, extraction_service(), *web_contents(),
      cache_populated_during_invalidation);

  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents(), GURL("https://other.com/page2"));

  EXPECT_EQ(false, cache_populated_during_invalidation);
}

TEST_P(AnnotatePageContentRequestTest,
       InvalidationCallbackObservesClearedExtractionCacheOnReload) {
  SetTriggeringMode("on_load");
  SimulatePageLoad(GURL("https://example.com/page1"));
  TriggerDidStopLoading();
  WaitForExtraction();
  ASSERT_TRUE(extraction_service()
                  .GetExtractedPageContentAndEligibilityForPage(
                      web_contents()->GetPrimaryPage())
                  .has_value());

  LogicalPageHandle& handle = PageContext::GetOrCreateLogicalPageHandle(
      web_contents()->GetPrimaryPage());
  std::optional<bool> cache_populated_during_invalidation;
  base::CallbackListSubscription sub = RegisterCacheCheckOnInvalidation(
      handle, extraction_service(), *web_contents(),
      cache_populated_during_invalidation);

  // Under default RenderDocument, a cross-document reload swaps frames and
  // synchronously destroys the outgoing `content::Page` at commit before
  // `PrimaryPageChanged()` runs; `PrimaryPageWillBeDeactivated()` must clear
  // cached state before invalidation callbacks execute.
  content::NavigationSimulator::Reload(web_contents());

  EXPECT_EQ(false, cache_populated_during_invalidation);
}

// The cached content survives the serialize-and-compress round trip: what a
// reader gets back after the thread-pool task ran equals what observers saw.
TEST_P(AnnotatePageContentRequestTest, CachedContentRoundTrip) {
  base::HistogramTester histogram_tester;
  SetTriggeringMode("on_load");
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(
      features::kPageContentExtractionCompressCache);
  screenshot_data_ = {0x89, 0x50, 0x4e, 0x47};

  SimulatePageLoad();
  WaitForExtraction();

  // Right after extraction the parsed proto is still cached.
  std::optional<ExtractedPageContentResult> before =
      request_->GetCachedContentAndEligibility(/*log_metrics=*/false);
  ASSERT_TRUE(before.has_value());
  EXPECT_EQ(before->page_content->data.main_frame_data().title(),
            "Sample Page Title");
  EXPECT_EQ(before->screenshot_data, screenshot_data_);

  // Let the thread pool serialize and compress it, then read it back.
  FlushThreadPoolAndReplies();
  histogram_tester.ExpectUniqueSample(
      "OptimizationGuide.PageContentExtraction.CachedContent."
      "CompressionResult",
      AnnotatedPageContentRequest::CachedContentCompressionResult::kSuccess, 1);
  histogram_tester.ExpectTotalCount(
      "OptimizationGuide.PageContentExtraction.CachedContent.CompressedSize",
      1);
  histogram_tester.ExpectTotalCount(
      "OptimizationGuide.PageContentExtraction.CachedContent."
      "CompressionLatency",
      1);
  histogram_tester.ExpectTotalCount(
      "OptimizationGuide.PageContentExtraction.CachedContent.CompressionRatio",
      1);

  // Reading the extraction timestamp or server upload eligibility must not
  // inflate the compressed cache.
  EXPECT_FALSE(request_->GetCachedExtractionTimestamp().is_null());
  EXPECT_EQ(request_->GetCachedExtractionTimestamp(),
            before->extraction_timestamp);
  EXPECT_EQ(request_->GetServerUploadEligibility(),
            before->is_eligible_for_server_upload);
  histogram_tester.ExpectTotalCount(
      "OptimizationGuide.PageContentExtraction.CachedContent."
      "DecompressionResult",
      0);
  histogram_tester.ExpectTotalCount(
      "OptimizationGuide.PageContentExtraction.CachedContent."
      "DecompressionLatency",
      0);

  std::optional<ExtractedPageContentResult> after =
      request_->GetCachedContentAndEligibility(/*log_metrics=*/true);
  ASSERT_TRUE(after.has_value());
  EXPECT_NE(before->page_content.get(), after->page_content.get());
  EXPECT_EQ(before->page_content->data.SerializeAsString(),
            after->page_content->data.SerializeAsString());
  EXPECT_EQ(before->extraction_timestamp, after->extraction_timestamp);
  EXPECT_EQ(before->is_eligible_for_server_upload,
            after->is_eligible_for_server_upload);
  EXPECT_EQ(before->screenshot_data, after->screenshot_data);

  // Repeated reads continue inflating fresh objects from the compressed cache.
  std::optional<ExtractedPageContentResult> second_read =
      request_->GetCachedContentAndEligibility(/*log_metrics=*/true);
  ASSERT_TRUE(second_read.has_value());
  EXPECT_NE(after->page_content.get(), second_read->page_content.get());
  EXPECT_EQ(before->page_content->data.SerializeAsString(),
            second_read->page_content->data.SerializeAsString());

  histogram_tester.ExpectUniqueSample(
      "OptimizationGuide.PageContentExtraction.CachedContent."
      "DecompressionResult",
      AnnotatedPageContentRequest::CachedContentDecompressionResult::kSuccess,
      2);
  histogram_tester.ExpectTotalCount(
      "OptimizationGuide.PageContentExtraction.CachedContent."
      "DecompressionLatency",
      2);
  histogram_tester.ExpectUniqueSample(
      "OptimizationGuide.PageContentExtraction.IsCacheHit", true, 2);
  histogram_tester.ExpectTotalCount(
      "OptimizationGuide.PageContentExtraction.AnnotatedPageContent.ProtoSize",
      1);
}

// A truly empty serialized proto ("") round-trips cleanly through gzip.
TEST_P(AnnotatePageContentRequestTest, CachedContentEmptyProtoRoundTrip) {
  base::HistogramTester histogram_tester;
  SetTriggeringMode("on_load");
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(
      features::kPageContentExtractionCompressCache);
  page_title_ = std::nullopt;

  SimulatePageLoad();
  WaitForExtraction();

  std::optional<ExtractedPageContentResult> before =
      request_->GetCachedContentAndEligibility(/*log_metrics=*/false);
  ASSERT_TRUE(before.has_value());
  EXPECT_TRUE(before->page_content->data.SerializeAsString().empty());

  FlushThreadPoolAndReplies();
  histogram_tester.ExpectUniqueSample(
      "OptimizationGuide.PageContentExtraction.CachedContent."
      "CompressionResult",
      AnnotatedPageContentRequest::CachedContentCompressionResult::kSuccess, 1);
  histogram_tester.ExpectTotalCount(
      "OptimizationGuide.PageContentExtraction.CachedContent.CompressionRatio",
      0);

  std::optional<ExtractedPageContentResult> after =
      request_->GetCachedContentAndEligibility(/*log_metrics=*/false);
  ASSERT_TRUE(after.has_value());
  EXPECT_NE(before->page_content.get(), after->page_content.get());
  EXPECT_TRUE(after->page_content->data.SerializeAsString().empty());
  histogram_tester.ExpectUniqueSample(
      "OptimizationGuide.PageContentExtraction.CachedContent."
      "DecompressionResult",
      AnnotatedPageContentRequest::CachedContentDecompressionResult::kSuccess,
      1);
}

// Protos that serialize cleanly but fail strict parsing on inflate (e.g. lone
// UTF-16 surrogates from Blink or trees deeper than protobuf's recursion limit)
// return nullopt instead of crashing and log a cache miss.
TEST_P(AnnotatePageContentRequestTest,
       CachedContentUnparseableInvalidUtf8ReturnsNullopt) {
  base::HistogramTester histogram_tester;
  SetTriggeringMode("on_load");
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(
      features::kPageContentExtractionCompressCache);
  // UTF-8 encoding of unpaired UTF-16 high surrogate U+D800.
  page_title_ = std::string("\xED\xA0\x80", 3);
  screenshot_data_ = {0x89, 0x50, 0x4e, 0x47};

  SimulatePageLoad();
  WaitForExtraction();
  FlushThreadPoolAndReplies();
  SetCachedServerUploadEligibility(false);
  EXPECT_FALSE(request_->GetCachedExtractionTimestamp().is_null());

  std::optional<ExtractedPageContentResult> after =
      request_->GetCachedContentAndEligibility(/*log_metrics=*/true);
  EXPECT_FALSE(after.has_value());
  // Failure evicts the unusable content, screenshot, and timestamp while
  // preserving server upload eligibility (so callers using `.value_or(true)`
  // do not treat a denylisted page as eligible).
  EXPECT_TRUE(request_->GetCachedExtractionTimestamp().is_null());
  EXPECT_EQ(request_->GetServerUploadEligibility(), false);
  EXPECT_EQ(IsCachedScreenshotEmpty(), true);

  // Repeated reads short-circuit to nullopt without re-decompressing or
  // double-counting `DecompressionResult`.
  EXPECT_FALSE(request_->GetCachedContentAndEligibility(/*log_metrics=*/true)
                   .has_value());
  histogram_tester.ExpectUniqueSample(
      "OptimizationGuide.PageContentExtraction.CachedContent."
      "CompressionResult",
      AnnotatedPageContentRequest::CachedContentCompressionResult::kSuccess, 1);
  histogram_tester.ExpectUniqueSample(
      "OptimizationGuide.PageContentExtraction.CachedContent."
      "DecompressionResult",
      AnnotatedPageContentRequest::CachedContentDecompressionResult::
          kParseFailed,
      1);
  histogram_tester.ExpectTotalCount(
      "OptimizationGuide.PageContentExtraction.CachedContent."
      "DecompressionLatency",
      0);
  histogram_tester.ExpectUniqueSample(
      "OptimizationGuide.PageContentExtraction.IsCacheHit", false, 2);
}

TEST_P(AnnotatePageContentRequestTest,
       CachedContentUnparseableDeepTreeReturnsNullopt) {
  base::HistogramTester histogram_tester;
  SetTriggeringMode("on_load");
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(
      features::kPageContentExtractionCompressCache);
  customize_page_content_ = base::BindRepeating(
      [](optimization_guide::proto::AnnotatedPageContent& proto) {
        auto* node = proto.mutable_root_node();
        for (int i = 0; i < 105; ++i) {
          node = node->add_children_nodes();
        }
      });

  SimulatePageLoad();
  WaitForExtraction();
  FlushThreadPoolAndReplies();

  std::optional<ExtractedPageContentResult> after =
      request_->GetCachedContentAndEligibility(/*log_metrics=*/true);
  EXPECT_FALSE(after.has_value());
  histogram_tester.ExpectUniqueSample(
      "OptimizationGuide.PageContentExtraction.CachedContent."
      "CompressionResult",
      AnnotatedPageContentRequest::CachedContentCompressionResult::kSuccess, 1);
  histogram_tester.ExpectUniqueSample(
      "OptimizationGuide.PageContentExtraction.CachedContent."
      "DecompressionResult",
      AnnotatedPageContentRequest::CachedContentDecompressionResult::
          kParseFailed,
      1);
  histogram_tester.ExpectTotalCount(
      "OptimizationGuide.PageContentExtraction.CachedContent."
      "DecompressionLatency",
      0);
  histogram_tester.ExpectUniqueSample(
      "OptimizationGuide.PageContentExtraction.IsCacheHit", false, 1);
}

TEST_P(AnnotatePageContentRequestTest,
       CachedContentCorruptCompressedBytesReturnsNullopt) {
  base::HistogramTester histogram_tester;
  SetTriggeringMode("on_load");
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(
      features::kPageContentExtractionCompressCache);

  screenshot_data_ = {0x89, 0x50, 0x4e, 0x47};

  SimulatePageLoad();
  WaitForExtraction();
  FlushThreadPoolAndReplies();

  histogram_tester.ExpectUniqueSample(
      "OptimizationGuide.PageContentExtraction.CachedContent."
      "CompressionResult",
      AnnotatedPageContentRequest::CachedContentCompressionResult::kSuccess, 1);

  SetCachedServerUploadEligibility(false);
  CorruptCompressedCachedContent();
  EXPECT_FALSE(request_->GetCachedExtractionTimestamp().is_null());

  std::optional<ExtractedPageContentResult> after =
      request_->GetCachedContentAndEligibility(/*log_metrics=*/true);
  EXPECT_FALSE(after.has_value());
  EXPECT_TRUE(request_->GetCachedExtractionTimestamp().is_null());
  EXPECT_EQ(request_->GetServerUploadEligibility(), false);
  EXPECT_EQ(IsCachedScreenshotEmpty(), true);

  // Repeated reads short-circuit to nullopt without re-decompressing or
  // double-counting `DecompressionResult`.
  EXPECT_FALSE(request_->GetCachedContentAndEligibility(/*log_metrics=*/true)
                   .has_value());
  histogram_tester.ExpectUniqueSample(
      "OptimizationGuide.PageContentExtraction.CachedContent."
      "DecompressionResult",
      AnnotatedPageContentRequest::CachedContentDecompressionResult::
          kDecompressionFailed,
      1);
  histogram_tester.ExpectTotalCount(
      "OptimizationGuide.PageContentExtraction.CachedContent."
      "DecompressionLatency",
      0);
  histogram_tester.ExpectUniqueSample(
      "OptimizationGuide.PageContentExtraction.IsCacheHit", false, 2);
}

TEST_P(AnnotatePageContentRequestTest,
       CachedContentNotCompressedWhenCompressCacheDisabled) {
  base::HistogramTester histogram_tester;
  SetTriggeringMode("on_load");
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(
      features::kPageContentExtractionCompressCache);

  SimulatePageLoad();
  WaitForExtraction();

  std::optional<ExtractedPageContentResult> before =
      request_->GetCachedContentAndEligibility(/*log_metrics=*/false);
  ASSERT_TRUE(before.has_value());

  FlushThreadPoolAndReplies();
  std::optional<ExtractedPageContentResult> after =
      request_->GetCachedContentAndEligibility(/*log_metrics=*/false);
  ASSERT_TRUE(after.has_value());
  EXPECT_EQ(before->page_content.get(), after->page_content.get());
  histogram_tester.ExpectTotalCount(
      "OptimizationGuide.PageContentExtraction.AnnotatedPageContent.ProtoSize",
      1);
  histogram_tester.ExpectTotalCount(
      "OptimizationGuide.PageContentExtraction.CachedContent."
      "CompressionResult",
      0);
  histogram_tester.ExpectTotalCount(
      "OptimizationGuide.PageContentExtraction.CachedContent.CompressedSize",
      0);
  histogram_tester.ExpectTotalCount(
      "OptimizationGuide.PageContentExtraction.CachedContent."
      "CompressionLatency",
      0);
  histogram_tester.ExpectTotalCount(
      "OptimizationGuide.PageContentExtraction.CachedContent.CompressionRatio",
      0);
  histogram_tester.ExpectTotalCount(
      "OptimizationGuide.PageContentExtraction.CachedContent."
      "DecompressionResult",
      0);
  histogram_tester.ExpectTotalCount(
      "OptimizationGuide.PageContentExtraction.CachedContent."
      "DecompressionLatency",
      0);
}

// A compression result for content that was replaced by a newer extraction in
// the meantime is dropped.
TEST_P(AnnotatePageContentRequestTest, CachedContentOfSecondExtractionWins) {
  SetTriggeringMode("on_load");
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(
      features::kPageContentExtractionCompressCache);

  SimulatePageLoad();
  WaitForExtraction();
  std::optional<ExtractedPageContentResult> first =
      request_->GetCachedContentAndEligibility(/*log_metrics=*/false);
  ASSERT_TRUE(first.has_value());
  EXPECT_EQ(first->page_content->data.main_frame_data().title(),
            "Sample Page Title");

  // Trigger a second extraction on the same page (without navigating or
  // invalidating `weak_factory_`) before the first compression task's reply has
  // been delivered on the UI thread.
  task_environment()->AdvanceClock(base::Seconds(1));
  page_title_ = "Updated Page Title";
  base::test::TestFuture<std::optional<ExtractedPageContentResult>>
      refresh_future;
  request_->RefreshExtractedPageContentAndEligibilityForPage(
      refresh_future.GetCallback());
  ASSERT_TRUE(refresh_future.IsReady());
  std::optional<ExtractedPageContentResult> second =
      request_->GetCachedContentAndEligibility(/*log_metrics=*/false);
  ASSERT_TRUE(second.has_value());
  ASSERT_NE(first->extraction_timestamp, second->extraction_timestamp);
  EXPECT_EQ(second->page_content->data.main_frame_data().title(),
            "Updated Page Title");

  FlushThreadPoolAndReplies();
  std::optional<ExtractedPageContentResult> after =
      request_->GetCachedContentAndEligibility(/*log_metrics=*/false);
  ASSERT_TRUE(after.has_value());
  EXPECT_NE(second->page_content.get(), after->page_content.get());
  EXPECT_EQ(after->page_content->data.main_frame_data().title(),
            "Updated Page Title");
  EXPECT_EQ(second->extraction_timestamp, after->extraction_timestamp);
}

// Navigating away before the thread-pool compression task finishes drops the
// stale compression reply and keeps the cache empty.
TEST_P(AnnotatePageContentRequestTest,
       CachedContentNavigationCancelsPendingCompression) {
  SetTriggeringMode("on_load");
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(
      features::kPageContentExtractionCompressCache);

  SimulatePageLoad();
  WaitForExtraction();
  ASSERT_TRUE(request_->GetCachedContentAndEligibility(/*log_metrics=*/false)
                  .has_value());

  SimulateNavigation(GURL("about:blank"));
  FlushThreadPoolAndReplies();

  EXPECT_FALSE(request_->GetCachedContentAndEligibility(/*log_metrics=*/false)
                   .has_value());
}

// Destroying `request_` synchronously inside a completion callback must not
// cause a use-after-free before posting the compression task.
TEST_P(AnnotatePageContentRequestTest, CachedContentCallbackDestroysRequest) {
  SetTriggeringMode("on_load");
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(
      features::kPageContentExtractionCompressCache);

  SimulatePageLoad();
  WaitForExtraction();
  bool callback_ran = false;
  request_->RefreshExtractedPageContentAndEligibilityForPage(base::BindOnce(
      [](std::unique_ptr<AnnotatedPageContentRequest>* request,
         bool* callback_ran, std::optional<ExtractedPageContentResult> result) {
        *callback_ran = true;
        EXPECT_TRUE(result.has_value());
        request->reset();
      },
      base::Unretained(&request_), &callback_ran));

  EXPECT_TRUE(callback_ran);
  EXPECT_EQ(request_, nullptr);
  FlushThreadPoolAndReplies();
}

// Destroying `request_` synchronously inside an `OnPageContentExtracted()`
// observer must not cause a use-after-free before recording metrics, resolving
// callbacks, or posting the compression task.
TEST_P(AnnotatePageContentRequestTest, CachedContentObserverDestroysRequest) {
  class DestroyingObserver : public PageContentExtractionService::Observer {
   public:
    DestroyingObserver(PageContentExtractionService& service,
                       std::unique_ptr<AnnotatedPageContentRequest>& request)
        : request_(request) {
      observation_.Observe(&service);
    }

    void OnPageContentExtracted(content::Page&, PageContent) override {
      called_ = true;
      request_->reset();
    }

    bool called() const { return called_; }

   private:
    const raw_ref<std::unique_ptr<AnnotatedPageContentRequest>> request_;
    bool called_ = false;
    base::ScopedObservation<PageContentExtractionService,
                            PageContentExtractionService::Observer>
        observation_{this};
  };

  base::HistogramTester histogram_tester;
  SetTriggeringMode("on_load");
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(
      features::kPageContentExtractionCompressCache);

  DestroyingObserver observer(extraction_service(), request_);
  SimulatePageLoad();
  WaitForExtraction();

  EXPECT_TRUE(observer.called());
  EXPECT_EQ(request_, nullptr);
  FlushThreadPoolAndReplies();
  histogram_tester.ExpectTotalCount(
      "OptimizationGuide.PageContentExtraction.CachedContent."
      "CompressionResult",
      0);
}

// A failed or empty background compression reply leaves the parsed proto intact
// in the cache.
TEST_P(AnnotatePageContentRequestTest,
       CachedContentCompressionFailureKeepsParsedProto) {
  base::HistogramTester histogram_tester;
  SetTriggeringMode("on_load");
  // Disable automatic compression so we can deliver a synthetic failure reply.
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(
      features::kPageContentExtractionCompressCache);

  SimulatePageLoad();
  WaitForExtraction();

  std::optional<ExtractedPageContentResult> before =
      request_->GetCachedContentAndEligibility(/*log_metrics=*/false);
  ASSERT_TRUE(before.has_value());

  DeliverCompressionResult(before->page_content, std::nullopt);
  DeliverCompressionResult(before->page_content, std::string());

  std::optional<ExtractedPageContentResult> after =
      request_->GetCachedContentAndEligibility(/*log_metrics=*/true);
  ASSERT_TRUE(after.has_value());
  EXPECT_EQ(before->page_content.get(), after->page_content.get());
  histogram_tester.ExpectTotalCount(
      "OptimizationGuide.PageContentExtraction.CachedContent."
      "DecompressionResult",
      0);
  histogram_tester.ExpectUniqueSample(
      "OptimizationGuide.PageContentExtraction.IsCacheHit", true, 1);
}

TEST_P(AnnotatePageContentRequestTest,
       StageExecutionTelemetryRecordsSucceededAndLatency) {
  SetTriggeringMode("on_load");
  base::HistogramTester histogram_tester;

  SimulatePageLoad();
  WaitForExtraction();
  EXPECT_EQ(extraction_service().extraction_count(), 1);

  histogram_tester.ExpectUniqueSample(
      "OptimizationGuide.PageContentMediator.PageContentExtraction.Status",
      ScopedStageExecutionTracker::Status::kSucceeded, 1);
  histogram_tester.ExpectTotalCount(
      "OptimizationGuide.PageContentMediator.PageContentExtraction.Latency", 1);
  histogram_tester.ExpectTotalCount(
      "OptimizationGuide.PageContentMediator.PageContentExtraction."
      "TotalLatency",
      1);
}

TEST_P(AnnotatePageContentRequestTest,
       StageExecutionTelemetryRecordsPageNavigatedOrClosedOnNavigation) {
  SetTriggeringMode("on_load");
  base::HistogramTester histogram_tester;
  base::test::TestFuture<FetchPageContextResultCallback> callback_future;
  RecreateRequestWithFetchCallback(base::BindRepeating(
      [](base::test::TestFuture<FetchPageContextResultCallback>* out_future,
         content::WebContents&, const FetchPageContextOptions&,
         std::unique_ptr<FetchPageProgressListener>,
         FetchPageContextResultCallback callback) {
        out_future->SetValue(std::move(callback));
      },
      &callback_future));

  SimulatePageLoad();
  FetchPageContextResultCallback held_callback = callback_future.Take();
  ASSERT_FALSE(held_callback.is_null());

  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents(), GURL("https://example.com/aborted"));

  histogram_tester.ExpectUniqueSample(
      "OptimizationGuide.PageContentMediator.PageContentExtraction.Status",
      ScopedStageExecutionTracker::Status::kPageNavigatedOrClosed, 1);
  histogram_tester.ExpectTotalCount(
      "OptimizationGuide.PageContentMediator.PageContentExtraction.Latency", 0);

  // Releasing the cancelled callback afterwards must not double-record.
  held_callback.Reset();
  histogram_tester.ExpectUniqueSample(
      "OptimizationGuide.PageContentMediator.PageContentExtraction.Status",
      ScopedStageExecutionTracker::Status::kPageNavigatedOrClosed, 1);
}

TEST_P(
    AnnotatePageContentRequestTest,
    StageExecutionTelemetryRecordsPageNavigatedOrClosedOnRequestDestruction) {
  SetTriggeringMode("on_load");
  base::HistogramTester histogram_tester;
  base::test::TestFuture<FetchPageContextResultCallback> callback_future;
  RecreateRequestWithFetchCallback(base::BindRepeating(
      [](base::test::TestFuture<FetchPageContextResultCallback>* out_future,
         content::WebContents&, const FetchPageContextOptions&,
         std::unique_ptr<FetchPageProgressListener>,
         FetchPageContextResultCallback callback) {
        out_future->SetValue(std::move(callback));
      },
      &callback_future));

  SimulatePageLoad();
  FetchPageContextResultCallback held_callback = callback_future.Take();
  ASSERT_FALSE(held_callback.is_null());

  // Destroy `request_` while `web_contents()` and its primary `Page` remain
  // alive.
  request_.reset();

  histogram_tester.ExpectUniqueSample(
      "OptimizationGuide.PageContentMediator.PageContentExtraction.Status",
      ScopedStageExecutionTracker::Status::kPageNavigatedOrClosed, 1);
  histogram_tester.ExpectTotalCount(
      "OptimizationGuide.PageContentMediator.PageContentExtraction.Latency", 0);

  // Releasing the cancelled callback afterwards must not double-record.
  held_callback.Reset();
  histogram_tester.ExpectUniqueSample(
      "OptimizationGuide.PageContentMediator.PageContentExtraction.Status",
      ScopedStageExecutionTracker::Status::kPageNavigatedOrClosed, 1);
}

TEST_P(AnnotatePageContentRequestTest,
       StageExecutionTelemetryRecordsFailedWithoutLatency) {
  SetTriggeringMode("on_load");
  base::HistogramTester histogram_tester;
  base::test::TestFuture<void> fetch_future;
  RecreateRequestWithFetchCallback(base::BindRepeating(
      [](base::test::TestFuture<void>* out_future, content::WebContents&,
         const FetchPageContextOptions&,
         std::unique_ptr<FetchPageProgressListener>,
         FetchPageContextResultCallback callback) {
        std::move(callback).Run(base::unexpected(FetchPageContextErrorDetails{
            FetchPageContextError::kUnknown, "extraction failed"}));
        out_future->SetValue();
      },
      &fetch_future));

  SimulatePageLoad();
  ASSERT_TRUE(fetch_future.Wait());

  histogram_tester.ExpectUniqueSample(
      "OptimizationGuide.PageContentMediator.PageContentExtraction.Status",
      ScopedStageExecutionTracker::Status::kFailed, 1);
  histogram_tester.ExpectTotalCount(
      "OptimizationGuide.PageContentMediator.PageContentExtraction.Latency", 0);
}

INSTANTIATE_TEST_SUITE_P(All,
                         AnnotatePageContentRequestTest,
                         ::testing::Combine(::testing::Bool(),
                                            ::testing::Bool()),
                         &AnnotatePageContentRequestTest::DescribeParams);

INSTANTIATE_TEST_SUITE_P(All,
                         AnnotatePageContentRequestBackForwardCacheTest,
                         ::testing::Combine(::testing::Bool(),
                                            ::testing::Bool()),
                         &AnnotatePageContentRequestTest::DescribeParams);

}  // namespace page_content_annotations
