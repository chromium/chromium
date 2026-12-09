// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/page_content_annotations/content/page_context_fetcher.h"

#include <stdint.h>

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/containers/span.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/strings/utf_string_conversions.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/protobuf_matchers.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "base/token.h"
#include "base/types/expected.h"
#include "build/buildflag.h"
#include "components/optimization_guide/content/browser/page_content_proto_provider.h"
#include "components/page_content_annotations/content/page_context_fetcher_metrics.h"
#include "components/page_content_annotations/content/page_context_fetcher_options.h"
#include "components/viz/common/frame_sinks/copy_output_result.h"
#include "components/viz/common/surfaces/tracked_element_rects.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_entry.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_widget_host_view.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/navigation_simulator.h"
#include "content/public/test/test_renderer_host.h"
#include "pdf/buildflags.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/features.h"
#include "third_party/blink/public/common/tokens/tokens.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "third_party/skia/include/core/SkColor.h"
#include "ui/gfx/geometry/rect.h"
#include "url/gurl.h"
#include "url/origin.h"

#if BUILDFLAG(ENABLE_PDF)
#include "base/run_loop.h"
#include "components/page_content_annotations/content/pdf_content_fetcher.h"
#include "components/pdf/browser/pdf_document_helper.h"
#include "components/pdf/browser/pdf_document_helper_client.h"
#include "components/pdf/common/constants.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "pdf/mojom/pdf.mojom.h"
#endif  // BUILDFLAG(ENABLE_PDF)

namespace page_content_annotations {

namespace {

#if BUILDFLAG(ENABLE_PDF)
class TestPDFDocumentHelperClient : public pdf::PDFDocumentHelperClient {
 public:
  TestPDFDocumentHelperClient() = default;
  ~TestPDFDocumentHelperClient() override = default;
};

class FakePdfListener : public pdf::mojom::PdfListener {
 public:
  FakePdfListener() = default;
  ~FakePdfListener() override { Disconnect(); }

  mojo::PendingRemote<pdf::mojom::PdfListener> BindNewPipeAndPassRemote() {
    return receiver_.BindNewPipeAndPassRemote();
  }

  void Disconnect() {
    receiver_.reset();
    pending_bytes_callback_.Reset();
    pending_text_callback_.Reset();
  }

  bool HasPendingBytesCallback() const {
    return !pending_bytes_callback_.is_null();
  }

  bool HasPendingTextCallback() const {
    return !pending_text_callback_.is_null();
  }

  void WaitForBytesRequest() {
    if (HasPendingBytesCallback()) {
      return;
    }
    base::RunLoop run_loop;
    quit_on_bytes_request_ = run_loop.QuitClosure();
    run_loop.Run();
  }

  void WaitForTextRequest() {
    if (HasPendingTextCallback()) {
      return;
    }
    base::RunLoop run_loop;
    quit_on_text_request_ = run_loop.QuitClosure();
    run_loop.Run();
  }

  void RunPendingBytesCallback(
      pdf::mojom::PdfListener::GetPdfBytesStatus status,
      const std::vector<uint8_t>& bytes,
      uint32_t page_count) {
    if (pending_bytes_callback_) {
      std::move(pending_bytes_callback_).Run(status, bytes, page_count);
      receiver_.FlushForTesting();
    }
  }

  void RunPendingTextCallback(const std::u16string& text) {
    if (pending_text_callback_) {
      std::move(pending_text_callback_).Run(text);
      receiver_.FlushForTesting();
    }
  }

  // pdf::mojom::PdfListener:
  void SetCaretPosition(const gfx::PointF& position) override {}
  void MoveRangeSelectionExtent(const gfx::PointF& extent) override {}
  void SetSelectionBase(const gfx::PointF& base) override {}
  void GetPdfBytes(uint32_t size_limit, GetPdfBytesCallback callback) override {
    pending_bytes_callback_ = std::move(callback);
    if (quit_on_bytes_request_) {
      std::move(quit_on_bytes_request_).Run();
    }
  }
  void GetPageText(int32_t page_index, GetPageTextCallback callback) override {
    pending_text_callback_ = std::move(callback);
    if (quit_on_text_request_) {
      std::move(quit_on_text_request_).Run();
    }
  }
  void GetMostVisiblePageIndex(
      GetMostVisiblePageIndexCallback callback) override {}
  void HasMeaningfulText(HasMeaningfulTextCallback callback) override {}
  void HasJavaScript(HasJavaScriptCallback callback) override {}
  void IsPasswordProtected(IsPasswordProtectedCallback callback) override {}
#if BUILDFLAG(ENABLE_PDF_SAVE_TO_DRIVE)
  void GetSaveDataBufferHandlerForDrive(
      pdf::mojom::SaveRequestType request_type,
      GetSaveDataBufferHandlerForDriveCallback callback) override {}
#endif  // BUILDFLAG(ENABLE_PDF_SAVE_TO_DRIVE)

 private:
  GetPdfBytesCallback pending_bytes_callback_;
  GetPageTextCallback pending_text_callback_;
  base::OnceClosure quit_on_bytes_request_;
  base::OnceClosure quit_on_text_request_;
  mojo::Receiver<pdf::mojom::PdfListener> receiver_{this};
};

#endif  // BUILDFLAG(ENABLE_PDF)

}  // namespace

TEST(PageContextFetcherTest, RedactScreenshotOnWorkerThread) {
  base::HistogramTester histograms;
  SkBitmap bitmap;
  bitmap.allocN32Pixels(100, 100);
  bitmap.eraseColor(SK_ColorBLUE);

  std::vector<gfx::Rect> redaction_rects;
  redaction_rects.emplace_back(10, 10, 20, 20);

  base::expected<SkBitmap, std::string> redacted =
      PageContextFetcher::RedactScreenshotOnWorkerThread(
          bitmap, redaction_rects, SkColors::kRed);

  ASSERT_TRUE(redacted.has_value());
  ASSERT_EQ(redacted->width(), 100);
  ASSERT_EQ(redacted->height(), 100);

  // Check a pixel that should NOT be redacted (remains blue).
  EXPECT_EQ(redacted->getColor(5, 5), SK_ColorBLUE);
  EXPECT_EQ(redacted->getColor(50, 50), SK_ColorBLUE);

  // Check a pixel that SHOULD be redacted (becomes red).
  EXPECT_EQ(redacted->getColor(15, 15), SK_ColorRED);
  EXPECT_EQ(redacted->getColor(25, 25), SK_ColorRED);

  histograms.ExpectUniqueSample("Glic.PageContextFetcher.ScreenshotRedacted",
                                true, 1);
}

TEST(PageContextFetcherTest, RedactScreenshotOnWorkerThreadNoRedaction) {
  base::HistogramTester histograms;
  SkBitmap bitmap;
  bitmap.allocN32Pixels(100, 100);
  bitmap.eraseColor(SK_ColorBLUE);

  std::vector<gfx::Rect> redaction_rects;

  base::expected<SkBitmap, std::string> redacted =
      PageContextFetcher::RedactScreenshotOnWorkerThread(
          bitmap, redaction_rects, SkColors::kRed);

  ASSERT_TRUE(redacted.has_value());
  // Verify the result is correct.
  EXPECT_EQ(redacted->getColor(50, 50), SK_ColorBLUE);
  // Verify the optimization: the original bitmap should be returned without
  // unnecessary copies when no redaction is performed.
  EXPECT_EQ(bitmap.getPixels(), redacted->getPixels());

  histograms.ExpectUniqueSample("Glic.PageContextFetcher.ScreenshotRedacted",
                                false, 1);
}

class PageContextFetcherIframeInfoTest
    : public content::RenderViewHostTestHarness {};

TEST_F(PageContextFetcherIframeInfoTest, AddIframeInfoSuccess) {
  base::HistogramTester histograms;
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(
      blink::features::kAIPageContentTrackedElementsIframe);

  // Setup frames.
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents(), GURL("https://main-frame.com"));
  content::RenderFrameHost* subframe =
      content::NavigationSimulator::NavigateAndCommitFromDocument(
          GURL("https://main-frame.com/subframe"),
          content::RenderFrameHostTester::For(main_rfh())
              ->AppendChild("subframe"));

  // Create a tracked element rect for the iframe.
  viz::TrackedElementRect iframe_rect(
      base::Token(1, 2), gfx::Rect(10, 20, 150, 250),
      /*should_add_to_compositor_frame_metadata=*/true,
      /*should_exclude_fixed_and_sticky_occlusions=*/false,
      subframe->GetFrameToken(), main_rfh()->GetFrameToken());
  viz::TrackedElementRects tracked_element_rects = {
      {viz::TrackedElementFeature::kIframeTracking, {iframe_rect}}};

  // Collect the tracked iframe element.
  PageContextFetcher fetcher(
      base::NullCallback(), /*progress_listener=*/nullptr,
      /*fetch_pdf_content_callback=*/base::NullCallback());
  fetcher.Observe(web_contents());
  fetcher.CollectTrackedElementRectsForIframes(tracked_element_rects);

  // Check that the intermediate iframe_info_ is populated.
  ASSERT_EQ(fetcher.iframe_info_.size(), 1u);
  EXPECT_EQ(fetcher.iframe_info_[0].url(), "https://main-frame.com/subframe");
  EXPECT_EQ(fetcher.iframe_info_[0].security_origin().value(),
            "https://main-frame.com");
  EXPECT_EQ(fetcher.iframe_info_[0].bounding_box().x(), 10);
  EXPECT_EQ(fetcher.iframe_info_[0].bounding_box().y(), 20);
  EXPECT_EQ(fetcher.iframe_info_[0].bounding_box().width(), 150);
  EXPECT_EQ(fetcher.iframe_info_[0].bounding_box().height(), 250);

  // Setup the remaining state and call MaybeAddIframeInfo.
  fetcher.pending_result_ = std::make_unique<FetchPageContextResult>();
  optimization_guide::AIPageContentResult apc_result;
  fetcher.pending_result_->annotated_page_content_result =
      base::ok(PageContentResultWithEndTime(std::move(apc_result)));
  fetcher.screenshot_capture_done_ = true;
  fetcher.annotated_page_content_done_ = true;
  fetcher.MaybeAddIframeInfo();

  // Verify metrics and result.
  histograms.ExpectUniqueSample("Glic.PageContextFetcher.IframeInfoAddedToAPC",
                                true, 1);
  histograms.ExpectUniqueSample(
      "Glic.PageContextFetcher.IframeInfoHasUrlOrigin", true, 1);
  histograms.ExpectTotalCount(
      "Glic.PageContextFetcher.ScreenshotInfo.IframeInfo.ProtoSize", 1);

  const auto& screenshot_info =
      fetcher.pending_result_->annotated_page_content_result->proto
          .gemini_in_chrome_page_metadata()
          .screenshot_info();
  ASSERT_EQ(screenshot_info.iframe_info_size(), 1);
  EXPECT_EQ(screenshot_info.iframe_info(0).url(),
            "https://main-frame.com/subframe");
  EXPECT_EQ(screenshot_info.iframe_info(0).security_origin().value(),
            "https://main-frame.com");
  EXPECT_EQ(screenshot_info.iframe_info(0).bounding_box().x(), 10);
  EXPECT_EQ(screenshot_info.iframe_info(0).bounding_box().y(), 20);
  EXPECT_EQ(screenshot_info.iframe_info(0).bounding_box().width(), 150);
  EXPECT_EQ(screenshot_info.iframe_info(0).bounding_box().height(), 250);

  ASSERT_TRUE(fetcher.pending_result_->screenshot_info.has_value());
  EXPECT_THAT(fetcher.pending_result_->screenshot_info.value(),
              base::test::EqualsProto(
                  fetcher.pending_result_->annotated_page_content_result->proto
                      .gemini_in_chrome_page_metadata()
                      .screenshot_info()));
}

TEST_F(PageContextFetcherIframeInfoTest, AddIframeInfoNoUrlOrigin) {
  base::HistogramTester histograms;
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(
      blink::features::kAIPageContentTrackedElementsIframe);

  // Create a tracked element rect for a stale iframe (not in the current tree).
  blink::LocalFrameToken fake_iframe_token;
  blink::LocalFrameToken fake_parent_token;
  viz::TrackedElementRect iframe_rect(
      base::Token(3, 4), gfx::Rect(30, 40, 350, 450),
      /*should_add_to_compositor_frame_metadata=*/true,
      /*should_exclude_fixed_and_sticky_occlusions=*/false, fake_iframe_token,
      fake_parent_token);
  viz::TrackedElementRects tracked_element_rects = {
      {viz::TrackedElementFeature::kIframeTracking, {iframe_rect}}};

  // Collect the tracked iframe element.
  PageContextFetcher fetcher(
      base::NullCallback(), /*progress_listener=*/nullptr,
      /*fetch_pdf_content_callback=*/base::NullCallback());
  fetcher.Observe(web_contents());
  fetcher.CollectTrackedElementRectsForIframes(tracked_element_rects);

  // Check that the intermediate iframe_info_ is populated.
  ASSERT_EQ(fetcher.iframe_info_.size(), 1u);
  EXPECT_FALSE(fetcher.iframe_info_[0].has_url());
  EXPECT_FALSE(fetcher.iframe_info_[0].has_security_origin());
  EXPECT_EQ(fetcher.iframe_info_[0].bounding_box().x(), 30);
  EXPECT_EQ(fetcher.iframe_info_[0].bounding_box().y(), 40);
  EXPECT_EQ(fetcher.iframe_info_[0].bounding_box().width(), 350);
  EXPECT_EQ(fetcher.iframe_info_[0].bounding_box().height(), 450);

  // Setup the remaining state and call MaybeAddIframeInfo.
  fetcher.pending_result_ = std::make_unique<FetchPageContextResult>();
  optimization_guide::AIPageContentResult apc_result;
  fetcher.pending_result_->annotated_page_content_result =
      base::ok(PageContentResultWithEndTime(std::move(apc_result)));
  fetcher.screenshot_capture_done_ = true;
  fetcher.annotated_page_content_done_ = true;
  fetcher.MaybeAddIframeInfo();

  // Verify metrics and result.
  histograms.ExpectUniqueSample("Glic.PageContextFetcher.IframeInfoAddedToAPC",
                                true, 1);
  histograms.ExpectUniqueSample(
      "Glic.PageContextFetcher.IframeInfoHasUrlOrigin", false, 1);
  histograms.ExpectTotalCount(
      "Glic.PageContextFetcher.ScreenshotInfo.IframeInfo.ProtoSize", 1);

  const auto& screenshot_info =
      fetcher.pending_result_->annotated_page_content_result->proto
          .gemini_in_chrome_page_metadata()
          .screenshot_info();
  ASSERT_EQ(screenshot_info.iframe_info_size(), 1);
  EXPECT_FALSE(screenshot_info.iframe_info(0).has_url());
  EXPECT_FALSE(screenshot_info.iframe_info(0).has_security_origin());
  EXPECT_EQ(screenshot_info.iframe_info(0).bounding_box().x(), 30);
  EXPECT_EQ(screenshot_info.iframe_info(0).bounding_box().y(), 40);
  EXPECT_EQ(screenshot_info.iframe_info(0).bounding_box().width(), 350);
  EXPECT_EQ(screenshot_info.iframe_info(0).bounding_box().height(), 450);

  ASSERT_TRUE(fetcher.pending_result_->screenshot_info.has_value());
  EXPECT_THAT(fetcher.pending_result_->screenshot_info.value(),
              base::test::EqualsProto(
                  fetcher.pending_result_->annotated_page_content_result->proto
                      .gemini_in_chrome_page_metadata()
                      .screenshot_info()));
}

TEST_F(PageContextFetcherIframeInfoTest, NoIframeInfoWhenFeatureDisabled) {
  base::HistogramTester histograms;
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      blink::features::kAIPageContentTrackedElementsIframe);

  // Setup frames.
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents(), GURL("https://main-frame.com"));
  content::RenderFrameHost* subframe =
      content::NavigationSimulator::NavigateAndCommitFromDocument(
          GURL("https://main-frame.com/subframe"),
          content::RenderFrameHostTester::For(main_rfh())
              ->AppendChild("subframe"));

  // Create a tracked element rect for the iframe.
  viz::TrackedElementRect iframe_rect(
      base::Token(1, 2), gfx::Rect(10, 20, 150, 250),
      /*should_add_to_compositor_frame_metadata=*/true,
      /*should_exclude_fixed_and_sticky_occlusions=*/false,
      subframe->GetFrameToken(), main_rfh()->GetFrameToken());
  viz::TrackedElementRects tracked_element_rects = {
      {viz::TrackedElementFeature::kIframeTracking, {iframe_rect}}};

  // When the feature is disabled, CollectTrackedElementRectsForIframes should
  // do nothing.
  PageContextFetcher fetcher(
      base::NullCallback(), /*progress_listener=*/nullptr,
      /*fetch_pdf_content_callback=*/base::NullCallback());
  fetcher.Observe(web_contents());
  fetcher.CollectTrackedElementRectsForIframes(tracked_element_rects);

  EXPECT_TRUE(fetcher.iframe_info_.empty());

  // Setup the remaining state and call MaybeAddIframeInfo.
  fetcher.pending_result_ = std::make_unique<FetchPageContextResult>();
  optimization_guide::AIPageContentResult apc_result;
  fetcher.pending_result_->annotated_page_content_result =
      base::ok(PageContentResultWithEndTime(std::move(apc_result)));
  fetcher.screenshot_capture_done_ = true;
  fetcher.annotated_page_content_done_ = true;
  fetcher.MaybeAddIframeInfo();

  // Verify metrics and that nothing was added to the result.
  histograms.ExpectTotalCount("Glic.PageContextFetcher.IframeInfoHasUrlOrigin",
                              0);
  histograms.ExpectTotalCount("Glic.PageContextFetcher.IframeInfoAddedToAPC",
                              0);

  EXPECT_FALSE(fetcher.pending_result_->screenshot_info.has_value());

  const auto& screenshot_info =
      fetcher.pending_result_->annotated_page_content_result->proto
          .gemini_in_chrome_page_metadata()
          .screenshot_info();
  EXPECT_EQ(screenshot_info.iframe_info_size(), 0);
}

#if BUILDFLAG(ENABLE_PDF)
class PageContextFetcherPdfTest : public content::RenderViewHostTestHarness {
 public:
  PageContextFetcherPdfTest() = default;
  ~PageContextFetcherPdfTest() override = default;

  base::test::TestFuture<FetchPageContextResultCallbackArg>& GetFuture() {
    return future_;
  }

  PageContextFetcher& GetFetcher() { return *fetcher_; }

 protected:
  void TearDown() override {
    fetcher_.reset();
    content::RenderViewHostTestHarness::TearDown();
  }

  void SetUp() override {
    content::RenderViewHostTestHarness::SetUp();
    content::NavigationSimulator::NavigateAndCommitFromBrowser(
        web_contents(), GURL("https://example.com"));
    fetcher_ = std::make_unique<PageContextFetcher>(
        base::NullCallback(), /*progress_listener=*/nullptr,
        /*fetch_pdf_content_callback=*/base::NullCallback());
    fetcher_->Observe(web_contents());
    fetcher_->pending_result_ = std::make_unique<FetchPageContextResult>();
    fetcher_->callback_ = future_.GetCallback();
    fetcher_->initialization_done_ = true;
    fetcher_->screenshot_done_ = true;
    fetcher_->inner_text_done_ = true;
    fetcher_->annotated_page_content_done_ = true;
  }

 private:
  std::unique_ptr<PageContextFetcher> fetcher_;
  base::test::TestFuture<FetchPageContextResultCallbackArg> future_;
};

// PDF bytes extraction supports top-level PDF and embedded PDF.
class PageContextFetcherPdfBytesExtractionTest
    : public PageContextFetcherPdfTest,
      public testing::WithParamInterface<bool> {
 public:
  PageContextFetcherPdfBytesExtractionTest() = default;
  ~PageContextFetcherPdfBytesExtractionTest() override = default;

  bool IsTopLevelPDF() const { return GetParam(); }

  void ReceivedPdfBytes(uint32_t pdf_size_limit,
                        pdf::mojom::PdfListener::GetPdfBytesStatus status,
                        const std::vector<uint8_t>& pdf_bytes) {
    ConvertPdfBytesToResultForTesting(
        url::Origin::Create(GURL("https://example.com")), IsTopLevelPDF(),
        pdf_size_limit, status, pdf_bytes, /*page_count=*/1,
        base::BindOnce(&PageContextFetcher::ReceivedPdfResult,
                       base::Unretained(&GetFetcher())));
  }
};

TEST_P(PageContextFetcherPdfBytesExtractionTest, ReceivedPdfBytes) {
  base::HistogramTester histograms;
  std::vector<uint8_t> pdf_bytes(1024, 1);
  ReceivedPdfBytes(/*pdf_size_limit=*/1024,
                   pdf::mojom::PdfListener::GetPdfBytesStatus::kSuccess,
                   pdf_bytes);

  histograms.ExpectTotalCount(IsTopLevelPDF()
                                  ? kPdfBytesTopLevelLatencyHistogram
                                  : kPdfBytesEmbeddedLatencyHistogram,
                              1);
  // The bytes size is recorded as 1KB in the UMA.
  histograms.ExpectUniqueSample(IsTopLevelPDF()
                                    ? kPdfBytesTopLevelSizeHistogram
                                    : kPdfBytesEmbeddedSizeHistogram,
                                1, 1);
  histograms.ExpectUniqueSample(
      IsTopLevelPDF() ? kPdfBytesTopLevelSizeLimitExceededHistogram
                      : kPdfBytesEmbeddedSizeLimitExceededHistogram,
      false, 1);

  auto result = GetFuture().Take();
  ASSERT_TRUE(result.has_value());
  ASSERT_TRUE((*result)->pdf_result.has_value());
  EXPECT_FALSE((*result)->pdf_result->size_exceeded);
  const auto* bytes =
      std::get_if<std::vector<uint8_t>>(&(*result)->pdf_result->data);
  ASSERT_TRUE(bytes);
  EXPECT_EQ(*bytes, pdf_bytes);
}

// When the original PDF bytes exceed the limit, `ReceivedPdfBytes` will receive
// an empty vector as the extraction result.
TEST_P(PageContextFetcherPdfBytesExtractionTest,
       OriginalPDFBytesSizeLimitExceeded) {
  base::HistogramTester histograms;
  std::vector<uint8_t> empty_bytes;
  ReceivedPdfBytes(
      /*pdf_size_limit=*/1024,
      pdf::mojom::PdfListener::GetPdfBytesStatus::kSizeLimitExceeded,
      empty_bytes);

  histograms.ExpectTotalCount(IsTopLevelPDF()
                                  ? kPdfBytesTopLevelLatencyHistogram
                                  : kPdfBytesEmbeddedLatencyHistogram,
                              1);
  // When the extraction status is not successful, no size sample is recorded.
  histograms.ExpectTotalCount(IsTopLevelPDF() ? kPdfBytesTopLevelSizeHistogram
                                              : kPdfBytesEmbeddedSizeHistogram,
                              0);
  histograms.ExpectUniqueSample(
      IsTopLevelPDF() ? kPdfBytesTopLevelSizeLimitExceededHistogram
                      : kPdfBytesEmbeddedSizeLimitExceededHistogram,
      true, 1);

  auto result = GetFuture().Take();
  ASSERT_TRUE(result.has_value());
  ASSERT_TRUE((*result)->pdf_result.has_value());
  EXPECT_TRUE((*result)->pdf_result->size_exceeded);
  const auto* bytes =
      std::get_if<std::vector<uint8_t>>(&(*result)->pdf_result->data);
  ASSERT_TRUE(bytes);
  EXPECT_TRUE(bytes->empty());
}

// Even though the original PDF bytes do not exceed the limit, it is possible
// that `ReceivedPdfBytes` receives bytes that exceed the limit. See comments in
// `PageContextFetcher::ReceivedPdfBytes`.
TEST_P(PageContextFetcherPdfBytesExtractionTest,
       ReceivedPdfBytesSizeLimitExceeded) {
  base::HistogramTester histograms;
  std::vector<uint8_t> pdf_bytes(4096, 1);
  ReceivedPdfBytes(/*pdf_size_limit=*/1024,
                   pdf::mojom::PdfListener::GetPdfBytesStatus::kSuccess,
                   pdf_bytes);

  histograms.ExpectTotalCount(IsTopLevelPDF()
                                  ? kPdfBytesTopLevelLatencyHistogram
                                  : kPdfBytesEmbeddedLatencyHistogram,
                              1);
  histograms.ExpectUniqueSample(IsTopLevelPDF()
                                    ? kPdfBytesTopLevelSizeHistogram
                                    : kPdfBytesEmbeddedSizeHistogram,
                                4, 1);
  histograms.ExpectUniqueSample(
      IsTopLevelPDF() ? kPdfBytesTopLevelSizeLimitExceededHistogram
                      : kPdfBytesEmbeddedSizeLimitExceededHistogram,
      true, 1);

  auto result = GetFuture().Take();
  ASSERT_TRUE(result.has_value());
  ASSERT_TRUE((*result)->pdf_result.has_value());
  EXPECT_TRUE((*result)->pdf_result->size_exceeded);
  const auto* bytes =
      std::get_if<std::vector<uint8_t>>(&(*result)->pdf_result->data);
  ASSERT_TRUE(bytes);
  EXPECT_TRUE(bytes->empty());
}

// Verify the PDF extraction failure status is handled properly.
TEST_P(PageContextFetcherPdfBytesExtractionTest, ReceivedPdfBytesFailed) {
  base::HistogramTester histograms;
  ReceivedPdfBytes(/*pdf_size_limit=*/1024,
                   pdf::mojom::PdfListener::GetPdfBytesStatus::kFailed,
                   /*pdf_bytes=*/{1, 2, 3});

  auto result = GetFuture().Take();
  ASSERT_TRUE(result.has_value());
  EXPECT_FALSE((*result)->pdf_result.has_value());

  // None of these metrics are recorded because the extraction is incomplete.
  histograms.ExpectTotalCount(IsTopLevelPDF()
                                  ? kPdfBytesTopLevelLatencyHistogram
                                  : kPdfBytesEmbeddedLatencyHistogram,
                              0);
  histograms.ExpectTotalCount(IsTopLevelPDF() ? kPdfBytesTopLevelSizeHistogram
                                              : kPdfBytesEmbeddedSizeHistogram,
                              0);
  histograms.ExpectTotalCount(IsTopLevelPDF()
                                  ? kPdfBytesTopLevelSizeLimitExceededHistogram
                                  : kPdfBytesEmbeddedSizeLimitExceededHistogram,
                              0);
}

INSTANTIATE_TEST_SUITE_P(All,
                         PageContextFetcherPdfBytesExtractionTest,
                         testing::Bool(),
                         [](const testing::TestParamInfo<bool>& info) {
                           return info.param ? "TopLevel" : "Embedded";
                         });

// PDF text extraction supports only top-level PDF.
class PageContextFetcherPdfTextExtractionTest
    : public PageContextFetcherPdfTest {
 public:
  PageContextFetcherPdfTextExtractionTest() = default;
  ~PageContextFetcherPdfTextExtractionTest() override = default;

  void ReceivedPdfText(url::Origin pdf_origin,
                       uint32_t text_byte_limit,
                       const std::u16string& text) {
    ConvertPdfTextToResultForTesting(
        std::move(pdf_origin), text_byte_limit, text,
        base::BindOnce(&PageContextFetcher::ReceivedPdfResult,
                       base::Unretained(&GetFetcher())));
  }
};

TEST_F(PageContextFetcherPdfTextExtractionTest, ReceivedPdfText) {
  base::HistogramTester histograms;
  const std::u16string text(2048, 'a');
  ReceivedPdfText(url::Origin::Create(GURL("https://example.com")),
                  /*text_byte_limit=*/1024 * 1024, text);

  histograms.ExpectUniqueSample(kPdfTextExtractionStatusHistogram,
                                PdfTextExtractionStatus::kSuccess, 1);
  histograms.ExpectTotalCount(kPdfTextTopLevelLatencyHistogram, 1);
  histograms.ExpectUniqueSample(kPdfTextTopLevelSizeHistogram,
                                base::span(text).size_bytes() / 1024, 1);
  histograms.ExpectUniqueSample(kPdfTextTopLevelSizeLimitExceededHistogram,
                                false, 1);

  auto result = GetFuture().Take();
  ASSERT_TRUE(result.has_value());
  ASSERT_TRUE((*result)->pdf_result.has_value());
  EXPECT_FALSE((*result)->pdf_result->size_exceeded);
  const auto* str = std::get_if<std::string>(&(*result)->pdf_result->data);
  ASSERT_TRUE(str);
  EXPECT_EQ(*str, base::UTF16ToUTF8(text));
}

TEST_F(PageContextFetcherPdfTextExtractionTest,
       ReceivedPdfTextSizeLimitExceeded) {
  base::HistogramTester histograms;
  const std::u16string text(2048, 'a');
  ReceivedPdfText(url::Origin::Create(GURL("https://example.com")),
                  /*text_byte_limit=*/5, text);

  histograms.ExpectUniqueSample(kPdfTextExtractionStatusHistogram,
                                PdfTextExtractionStatus::kSuccess, 1);
  histograms.ExpectTotalCount(kPdfTextTopLevelLatencyHistogram, 1);
  // The recorded size should be the size of the text returned from PDFium,
  // which is the `text` passed to `ReceivedPdfText` without any processing.
  // So even if the `text` size exceeds the `text_byte_limit`, the recorded size
  // is the size before any truncation by `ReceivedPdfText`.
  histograms.ExpectUniqueSample(kPdfTextTopLevelSizeHistogram,
                                base::span(text).size_bytes() / 1024, 1);
  histograms.ExpectUniqueSample(kPdfTextTopLevelSizeLimitExceededHistogram,
                                true, 1);

  auto result = GetFuture().Take();
  ASSERT_TRUE(result.has_value());
  ASSERT_TRUE((*result)->pdf_result.has_value());
  EXPECT_TRUE((*result)->pdf_result->size_exceeded);
  const auto* str = std::get_if<std::string>(&(*result)->pdf_result->data);
  ASSERT_TRUE(str);
  // The final result is truncated according to `text_byte_limit`.
  EXPECT_EQ(*str, "aaaaa");
}

TEST_F(PageContextFetcherPdfTextExtractionTest, ReceivedPdfTextEmpty) {
  base::HistogramTester histograms;
  ReceivedPdfText(url::Origin::Create(GURL("https://example.com")),
                  /*text_byte_limit=*/1024, u"");

  histograms.ExpectUniqueSample(kPdfTextExtractionStatusHistogram,
                                PdfTextExtractionStatus::kEmptyText, 1);
  histograms.ExpectTotalCount(kPdfTextTopLevelLatencyHistogram, 1);
  histograms.ExpectUniqueSample(kPdfTextTopLevelSizeHistogram, 0, 1);
  histograms.ExpectUniqueSample(kPdfTextTopLevelSizeLimitExceededHistogram,
                                false, 1);

  auto result = GetFuture().Take();
  ASSERT_TRUE(result.has_value());
  ASSERT_TRUE((*result)->pdf_result.has_value());
  EXPECT_FALSE((*result)->pdf_result->size_exceeded);
  const auto* str = std::get_if<std::string>(&(*result)->pdf_result->data);
  ASSERT_TRUE(str);
  EXPECT_TRUE(str->empty());
}

class PageContextFetcherHangingPdfTest
    : public content::RenderViewHostTestHarness {
 public:
  PageContextFetcherHangingPdfTest()
      : content::RenderViewHostTestHarness(
            base::test::TaskEnvironment::TimeSource::MOCK_TIME) {}
  ~PageContextFetcherHangingPdfTest() override = default;

  void AttachPdfDocumentHelper(content::RenderFrameHost* rfh,
                               FakePdfListener& listener) {
    pdf::PDFDocumentHelper::CreateForCurrentDocument(
        rfh, std::make_unique<TestPDFDocumentHelperClient>());
    auto* helper = pdf::PDFDocumentHelper::GetForCurrentDocument(rfh);
    helper->SetListener(listener.BindNewPipeAndPassRemote());
    helper->OnDocumentLoadComplete();
  }

  void NavigateTopLevelPdf(content::WebContents* contents, const GURL& url) {
    auto simulator =
        content::NavigationSimulator::CreateBrowserInitiated(url, contents);
    simulator->SetContentsMimeType(pdf::kPDFMimeType);
    simulator->Commit();
  }

  bool IsPdfDone(const PageContextFetcher& fetcher) const {
    return fetcher.pdf_done_;
  }
};

TEST_F(PageContextFetcherHangingPdfTest, TopLevelPdfBytesExtractionTimeout) {
  base::HistogramTester histograms;
  NavigateTopLevelPdf(web_contents(), GURL("https://example.com/test.pdf"));
  FakePdfListener fake_listener;
  AttachPdfDocumentHelper(main_rfh(), fake_listener);

  PageContextFetcher fetcher(
      base::NullCallback(), /*progress_listener=*/nullptr,
      base::BindRepeating(&FetchPdfContentForWebContents));
  base::test::TestFuture<FetchPageContextResultCallbackArg> future;
  FetchPageContextOptions options;
  options.pdf_options.emplace(PdfOptions::Format::kBytes, /*size_limit=*/1024);

  fetcher.FetchStart(*web_contents(), options, future.GetCallback());
  fake_listener.WaitForBytesRequest();

  EXPECT_TRUE(fake_listener.HasPendingBytesCallback());
  EXPECT_FALSE(IsPdfDone(fetcher));
  EXPECT_FALSE(future.IsReady());

  // Advance clock to reach timeout.
  task_environment()->FastForwardBy(kPdfExtractionTimeout.Get());

  ASSERT_TRUE(future.Wait());
  EXPECT_TRUE(IsPdfDone(fetcher));

  // Time out, PDF result should be null.
  auto result = future.Take();
  ASSERT_TRUE(result.has_value());
  EXPECT_FALSE((*result)->pdf_result.has_value());

  // Late extraction result arriving after timeout should be ignored.
  fake_listener.RunPendingBytesCallback(
      pdf::mojom::PdfListener::GetPdfBytesStatus::kSuccess, {1, 2, 3}, 1);

  histograms.ExpectTotalCount(kPdfBytesTopLevelLatencyHistogram, 0);
  histograms.ExpectTotalCount(kPdfBytesTopLevelSizeHistogram, 0);
  histograms.ExpectTotalCount(kPdfBytesTopLevelSizeLimitExceededHistogram, 0);
  histograms.ExpectTotalCount("Glic.PageContextFetcher.Total", 1);
}

TEST_F(PageContextFetcherHangingPdfTest, TopLevelPdfTextExtractionTimeout) {
  base::HistogramTester histograms;
  NavigateTopLevelPdf(web_contents(), GURL("https://example.com/test.pdf"));
  FakePdfListener fake_listener;
  AttachPdfDocumentHelper(main_rfh(), fake_listener);

  PageContextFetcher fetcher(
      base::NullCallback(), /*progress_listener=*/nullptr,
      base::BindRepeating(&FetchPdfContentForWebContents));
  base::test::TestFuture<FetchPageContextResultCallbackArg> future;
  FetchPageContextOptions options;
  options.pdf_options.emplace(PdfOptions::Format::kText, /*size_limit=*/1024);

  fetcher.FetchStart(*web_contents(), options, future.GetCallback());
  fake_listener.WaitForTextRequest();

  EXPECT_TRUE(fake_listener.HasPendingTextCallback());
  EXPECT_FALSE(IsPdfDone(fetcher));
  EXPECT_FALSE(future.IsReady());

  // Advance clock to reach timeout.
  task_environment()->FastForwardBy(kPdfExtractionTimeout.Get());

  ASSERT_TRUE(future.Wait());
  EXPECT_TRUE(IsPdfDone(fetcher));

  // Time out, PDF result should be null.
  auto result = future.Take();
  ASSERT_TRUE(result.has_value());
  EXPECT_FALSE((*result)->pdf_result.has_value());

  // Late extraction result arriving after timeout should be ignored.
  fake_listener.RunPendingTextCallback(u"late page text");

  histograms.ExpectTotalCount(kPdfTextTopLevelLatencyHistogram, 0);
  histograms.ExpectTotalCount(kPdfTextExtractionStatusHistogram, 0);
  histograms.ExpectTotalCount(kPdfTextTopLevelSizeHistogram, 0);
  histograms.ExpectTotalCount(kPdfTextTopLevelSizeLimitExceededHistogram, 0);
  histograms.ExpectTotalCount("Glic.PageContextFetcher.Total", 1);
}

TEST_F(PageContextFetcherHangingPdfTest, EmbeddedPdfBytesExtractionTimeout) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(kGlicEmbeddedPdfBytesExtraction);

  base::HistogramTester histograms;
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents(), GURL("https://example.com/main.html"));
  content::RenderFrameHost* pdf_frame =
      content::NavigationSimulator::NavigateAndCommitFromDocument(
          GURL("https://example.com/embedded.pdf"),
          content::RenderFrameHostTester::For(main_rfh())
              ->AppendChild("pdf_iframe"));

  FakePdfListener fake_listener;
  AttachPdfDocumentHelper(pdf_frame, fake_listener);

  PageContextFetcher fetcher(
      base::NullCallback(), /*progress_listener=*/nullptr,
      base::BindRepeating(&FetchPdfContentForWebContents));
  base::test::TestFuture<FetchPageContextResultCallbackArg> future;
  FetchPageContextOptions options;
  options.pdf_options.emplace(PdfOptions::Format::kBytes, /*size_limit=*/1024);

  fetcher.FetchStart(*web_contents(), options, future.GetCallback());
  fake_listener.WaitForBytesRequest();

  EXPECT_TRUE(fake_listener.HasPendingBytesCallback());
  EXPECT_FALSE(IsPdfDone(fetcher));
  EXPECT_FALSE(future.IsReady());

  // Advance clock to reach timeout.
  task_environment()->FastForwardBy(kPdfExtractionTimeout.Get());

  ASSERT_TRUE(future.Wait());
  EXPECT_TRUE(IsPdfDone(fetcher));

  // Time out, PDF result should be null.
  auto result = future.Take();
  ASSERT_TRUE(result.has_value());
  EXPECT_FALSE((*result)->pdf_result.has_value());

  // Late extraction result arriving after timeout should be ignored.
  fake_listener.RunPendingBytesCallback(
      pdf::mojom::PdfListener::GetPdfBytesStatus::kSuccess, {1, 2, 3}, 1);

  histograms.ExpectTotalCount(kPdfBytesEmbeddedLatencyHistogram, 0);
  histograms.ExpectTotalCount(kPdfBytesEmbeddedSizeHistogram, 0);
  histograms.ExpectTotalCount(kPdfBytesEmbeddedSizeLimitExceededHistogram, 0);
  histograms.ExpectTotalCount("Glic.PageContextFetcher.Total", 1);
}

TEST_F(PageContextFetcherHangingPdfTest, TopLevelPdfBytesExtractionDisconnect) {
  NavigateTopLevelPdf(web_contents(), GURL("https://example.com/test.pdf"));
  FakePdfListener fake_listener;
  AttachPdfDocumentHelper(main_rfh(), fake_listener);

  PageContextFetcher fetcher(
      base::NullCallback(), /*progress_listener=*/nullptr,
      base::BindRepeating(&FetchPdfContentForWebContents));
  base::test::TestFuture<FetchPageContextResultCallbackArg> future;
  FetchPageContextOptions options;
  options.pdf_options.emplace(PdfOptions::Format::kBytes, /*size_limit=*/1024);

  fetcher.FetchStart(*web_contents(), options, future.GetCallback());
  fake_listener.WaitForBytesRequest();

  EXPECT_TRUE(fake_listener.HasPendingBytesCallback());
  EXPECT_FALSE(IsPdfDone(fetcher));
  EXPECT_FALSE(future.IsReady());

  // Simulate PDFium IPC pipe disconnection (e.g. PDFium process crash).
  fake_listener.Disconnect();

  // The page context extraction is done. The PDF result should be null.
  ASSERT_TRUE(future.Wait());
  EXPECT_TRUE(IsPdfDone(fetcher));
  auto result = future.Take();
  ASSERT_TRUE(result.has_value());
  EXPECT_FALSE((*result)->pdf_result.has_value());
}

TEST_F(PageContextFetcherHangingPdfTest, TopLevelPdfTextExtractionDisconnect) {
  NavigateTopLevelPdf(web_contents(), GURL("https://example.com/test.pdf"));
  FakePdfListener fake_listener;
  AttachPdfDocumentHelper(main_rfh(), fake_listener);

  PageContextFetcher fetcher(
      base::NullCallback(), /*progress_listener=*/nullptr,
      base::BindRepeating(&FetchPdfContentForWebContents));
  base::test::TestFuture<FetchPageContextResultCallbackArg> future;
  FetchPageContextOptions options;
  options.pdf_options.emplace(PdfOptions::Format::kText, /*size_limit=*/1024);

  fetcher.FetchStart(*web_contents(), options, future.GetCallback());
  fake_listener.WaitForTextRequest();

  EXPECT_TRUE(fake_listener.HasPendingTextCallback());
  EXPECT_FALSE(IsPdfDone(fetcher));
  EXPECT_FALSE(future.IsReady());

  // Simulate PDFium IPC pipe disconnection (e.g. PDFium process crash).
  fake_listener.Disconnect();

  // The page context extraction is done. The PDF result should be null.
  ASSERT_TRUE(future.Wait());
  EXPECT_TRUE(IsPdfDone(fetcher));
  auto result = future.Take();
  ASSERT_TRUE(result.has_value());
  EXPECT_FALSE((*result)->pdf_result.has_value());
}

TEST_F(PageContextFetcherHangingPdfTest,
       EmbeddedPdfBytesExtractionIframeNavigates) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(kGlicEmbeddedPdfBytesExtraction);

  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents(), GURL("https://example.com/main.html"));
  content::RenderFrameHost* pdf_frame =
      content::NavigationSimulator::NavigateAndCommitFromDocument(
          GURL("https://example.com/embedded.pdf"),
          content::RenderFrameHostTester::For(main_rfh())
              ->AppendChild("pdf_iframe"));

  FakePdfListener fake_listener;
  AttachPdfDocumentHelper(pdf_frame, fake_listener);

  PageContextFetcher fetcher(
      base::NullCallback(), /*progress_listener=*/nullptr,
      base::BindRepeating(&FetchPdfContentForWebContents));
  base::test::TestFuture<FetchPageContextResultCallbackArg> future;
  FetchPageContextOptions options;
  options.pdf_options.emplace(PdfOptions::Format::kBytes, /*size_limit=*/1024);

  fetcher.FetchStart(*web_contents(), options, future.GetCallback());
  fake_listener.WaitForBytesRequest();

  EXPECT_TRUE(fake_listener.HasPendingBytesCallback());
  EXPECT_FALSE(IsPdfDone(fetcher));
  EXPECT_FALSE(future.IsReady());

  // Navigate the iframe away while the extraction is still in progress.
  // This destroys the old document's PDFDocumentHelper and disconnects the IPC
  // pipe.
  content::NavigationSimulator::NavigateAndCommitFromDocument(
      GURL("https://example.com/other.html"), pdf_frame);

  // The page context extraction is done. The PDF result should be null.
  ASSERT_TRUE(future.Wait());
  EXPECT_TRUE(IsPdfDone(fetcher));
  auto result = future.Take();
  ASSERT_TRUE(result.has_value());
  EXPECT_FALSE((*result)->pdf_result.has_value());
}

TEST_F(PageContextFetcherHangingPdfTest,
       WebContentsDestroyedDuringHangingPdfExtraction) {
  std::unique_ptr<content::WebContents> test_contents = CreateTestWebContents();
  NavigateTopLevelPdf(test_contents.get(),
                      GURL("https://example.com/test.pdf"));
  FakePdfListener fake_listener;
  AttachPdfDocumentHelper(test_contents->GetPrimaryMainFrame(), fake_listener);

  PageContextFetcher fetcher(
      base::NullCallback(), /*progress_listener=*/nullptr,
      base::BindRepeating(&FetchPdfContentForWebContents));
  base::test::TestFuture<FetchPageContextResultCallbackArg> future;
  FetchPageContextOptions options;
  options.pdf_options.emplace(PdfOptions::Format::kBytes, /*size_limit=*/1024);

  fetcher.FetchStart(*test_contents, options, future.GetCallback());
  fake_listener.WaitForBytesRequest();

  EXPECT_TRUE(fake_listener.HasPendingBytesCallback());
  EXPECT_FALSE(IsPdfDone(fetcher));
  EXPECT_FALSE(future.IsReady());

  // Destroying `test_contents` tears down the FrameTree and PDFDocumentHelper
  // inside `~WebContentsImpl()`, which drops the PDF extraction Mojo callback.
  // The drop handler posts a task to abort the PDF extraction. By the time the
  // posted task runs, the WebContents has been destroyed, and
  // `PageContextFetcher` must return `kWebContentsWentAway` instead of a valid
  // `FetchPageContextResult`.
  test_contents.reset();

  ASSERT_TRUE(future.Wait());
  auto result = future.Take();
  ASSERT_FALSE(result.has_value());
  EXPECT_EQ(result.error().error_code,
            FetchPageContextError::kWebContentsWentAway);
}

#endif  // BUILDFLAG(ENABLE_PDF)

// Tests `PageContextFetcher` with a fake `FetchPdfContentCallback`. Not guarded
// by `ENABLE_PDF`, since the callback can be implemented without the PDF
// viewer.
class PageContextFetcherPdfCallbackTest
    : public content::RenderViewHostTestHarness {
 public:
  PageContextFetcherPdfCallbackTest()
      : content::RenderViewHostTestHarness(
            base::test::TaskEnvironment::TimeSource::MOCK_TIME) {}
  ~PageContextFetcherPdfCallbackTest() override = default;

 protected:
  void SetUp() override {
    content::RenderViewHostTestHarness::SetUp();
    content::NavigationSimulator::NavigateAndCommitFromBrowser(
        web_contents(), GURL("https://example.com/doc.pdf"));
    options_.pdf_options.emplace(PdfOptions::Format::kBytes,
                                 /*size_limit=*/4096u);
  }

  FetchPageContextOptions options_;
};

TEST_F(PageContextFetcherPdfCallbackTest, FetchPdfContentCallbackSuccess) {
  std::vector<uint8_t> expected_bytes = {'%', 'P', 'D', 'F',
                                         '-', '1', '.', '7'};
  url::Origin expected_origin =
      url::Origin::Create(GURL("https://example.com"));

  FetchPdfContentCallback pdf_callback = base::BindRepeating(
      [](url::Origin origin, std::vector<uint8_t> bytes,
         content::WebContents& web_contents, const PdfOptions& options,
         FetchPdfContentResultCallback callback) {
        EXPECT_EQ(options.format(), PdfOptions::Format::kBytes);
        EXPECT_EQ(options.size_limit(), 4096u);
        std::move(callback).Run(PdfResult(std::move(origin), std::move(bytes)));
      },
      expected_origin, expected_bytes);

  PageContextFetcher fetcher(
      /*get_screenshot_service_callback=*/base::NullCallback(),
      /*progress_listener=*/nullptr, std::move(pdf_callback));

  base::test::TestFuture<FetchPageContextResultCallbackArg> future;
  fetcher.FetchStart(*web_contents(), options_, future.GetCallback());

  FetchPageContextResultCallbackArg result_arg = future.Take();
  ASSERT_TRUE(result_arg.has_value());
  ASSERT_TRUE(result_arg.value()->pdf_result.has_value());
  EXPECT_EQ(result_arg.value()->pdf_result->origin, expected_origin);
  EXPECT_FALSE(result_arg.value()->pdf_result->size_exceeded);
  const auto* bytes =
      std::get_if<std::vector<uint8_t>>(&result_arg.value()->pdf_result->data);
  ASSERT_TRUE(bytes);
  EXPECT_EQ(*bytes, expected_bytes);
}

TEST_F(PageContextFetcherPdfCallbackTest, FetchPdfContentNullCallback) {
  PageContextFetcher fetcher(
      /*get_screenshot_service_callback=*/base::NullCallback(),
      /*progress_listener=*/nullptr,
      /*fetch_pdf_content_callback=*/base::NullCallback());

  base::test::TestFuture<FetchPageContextResultCallbackArg> future;
  fetcher.FetchStart(*web_contents(), options_, future.GetCallback());

  FetchPageContextResultCallbackArg result_arg = future.Take();
  ASSERT_TRUE(result_arg.has_value());
  EXPECT_FALSE(result_arg.value()->pdf_result.has_value());
}

// A synchronous null result completes the fetch without waiting for the PDF
// extraction timeout.
TEST_F(PageContextFetcherPdfCallbackTest, FetchPdfContentCallbackSyncNull) {
  PageContextFetcher fetcher(
      /*get_screenshot_service_callback=*/base::NullCallback(),
      /*progress_listener=*/nullptr,
      base::BindRepeating([](content::WebContents& web_contents,
                             const PdfOptions& options,
                             FetchPdfContentResultCallback callback) {
        std::move(callback).Run(std::nullopt);
      }));

  base::test::TestFuture<FetchPageContextResultCallbackArg> future;
  fetcher.FetchStart(*web_contents(), options_, future.GetCallback());

  ASSERT_TRUE(future.IsReady());
  FetchPageContextResultCallbackArg result_arg = future.Take();
  ASSERT_TRUE(result_arg.has_value());
  EXPECT_FALSE(result_arg.value()->pdf_result.has_value());
}

// If the callback never replies, the fetch completes without a PDF result after
// the timeout, and the result callback is cancelled so a late result is
// ignored.
TEST_F(PageContextFetcherPdfCallbackTest, FetchPdfContentCallbackTimeout) {
  FetchPdfContentResultCallback pending_callback;
  PageContextFetcher fetcher(
      /*get_screenshot_service_callback=*/base::NullCallback(),
      /*progress_listener=*/nullptr,
      base::BindLambdaForTesting([&](content::WebContents& web_contents,
                                     const PdfOptions& options,
                                     FetchPdfContentResultCallback callback) {
        pending_callback = std::move(callback);
      }));

  base::test::TestFuture<FetchPageContextResultCallbackArg> future;
  fetcher.FetchStart(*web_contents(), options_, future.GetCallback());
  ASSERT_TRUE(pending_callback);
  EXPECT_FALSE(pending_callback.IsCancelled());
  EXPECT_FALSE(future.IsReady());

  // Advance clock to reach timeout.
  task_environment()->FastForwardBy(kPdfExtractionTimeout.Get());

  ASSERT_TRUE(future.IsReady());
  FetchPageContextResultCallbackArg result_arg = future.Take();
  ASSERT_TRUE(result_arg.has_value());
  EXPECT_FALSE(result_arg.value()->pdf_result.has_value());

  // Late result arriving after timeout should be ignored.
  EXPECT_TRUE(pending_callback.IsCancelled());
  std::move(pending_callback)
      .Run(PdfResult(url::Origin::Create(GURL("https://example.com"))));
}

TEST_F(PageContextFetcherPdfCallbackTest, FailOnSameDocumentUrlChange) {
  auto commit_same_document = [&](std::string_view url) {
    content::NavigationSimulator::CreateRendererInitiated(GURL(url), main_rfh())
        ->CommitSameDocument();
  };
  auto run_case =
      [&](std::optional<bool> fail_on_change,
          base::OnceCallback<void(
              const base::test::TestFuture<FetchPageContextResultCallbackArg>&)>
              nav_actions,
          bool expect_ready_before_callback) {
        EXPECT_FALSE(options_.fail_on_same_document_url_change);
        if (fail_on_change.has_value()) {
          options_.fail_on_same_document_url_change = *fail_on_change;
        }
        FetchPdfContentResultCallback pdf_callback;
        PageContextFetcher fetcher(
            base::NullCallback(), /*progress_listener=*/nullptr,
            base::BindLambdaForTesting(
                [&](content::WebContents& web_contents,
                    const PdfOptions& options,
                    FetchPdfContentResultCallback callback) {
                  pdf_callback = std::move(callback);
                }));
        base::test::TestFuture<FetchPageContextResultCallbackArg> future;
        fetcher.FetchStart(*web_contents(), options_, future.GetCallback());
        EXPECT_FALSE(future.IsReady());

        std::move(nav_actions).Run(future);
        EXPECT_EQ(future.IsReady(), expect_ready_before_callback);

        std::move(pdf_callback)
            .Run(PdfResult(url::Origin::Create(GURL("https://example.com"))));
        options_.fail_on_same_document_url_change = false;
        return future.Take();
      };

  // Disabled by default: mid-fetch same-document URL change succeeds.
  EXPECT_TRUE(
      run_case(
          /*fail_on_change=*/std::nullopt,
          base::BindLambdaForTesting([&](const base::test::TestFuture<
                                         FetchPageContextResultCallbackArg>&) {
            commit_same_document("https://example.com/other.pdf");
          }),
          /*expect_ready_before_callback=*/false)
          .has_value());

  // Reset URL back to initial and enable: fragment-only change succeeds.
  commit_same_document("https://example.com/doc.pdf");
  EXPECT_TRUE(
      run_case(
          /*fail_on_change=*/true,
          base::BindLambdaForTesting([&](const base::test::TestFuture<
                                         FetchPageContextResultCallbackArg>&) {
            commit_same_document("https://example.com/doc.pdf#page=2");
          }),
          /*expect_ready_before_callback=*/false)
          .has_value());

  // Initial URL with fragment: changing fragment (#page=1 -> #page=2) and
  // removing the fragment both succeed.
  commit_same_document("https://example.com/doc.pdf#page=1");
  EXPECT_TRUE(
      run_case(
          /*fail_on_change=*/true,
          base::BindLambdaForTesting([&](const base::test::TestFuture<
                                         FetchPageContextResultCallbackArg>&) {
            commit_same_document("https://example.com/doc.pdf#page=2");
          }),
          /*expect_ready_before_callback=*/false)
          .has_value());
  EXPECT_TRUE(
      run_case(
          /*fail_on_change=*/true,
          base::BindLambdaForTesting([&](const base::test::TestFuture<
                                         FetchPageContextResultCallbackArg>&) {
            commit_same_document("https://example.com/doc.pdf");
          }),
          /*expect_ready_before_callback=*/false)
          .has_value());

  // Same-document navigation in a subframe does not abort the fetch.
  content::RenderFrameHost* subframe =
      content::NavigationSimulator::NavigateAndCommitFromDocument(
          GURL("https://example.com/subframe"),
          content::RenderFrameHostTester::For(main_rfh())
              ->AppendChild("subframe"));
  ASSERT_TRUE(subframe);
  EXPECT_TRUE(
      run_case(
          /*fail_on_change=*/true,
          base::BindLambdaForTesting([&](const base::test::TestFuture<
                                         FetchPageContextResultCallbackArg>&) {
            content::NavigationSimulator::CreateRendererInitiated(
                GURL("https://example.com/subframe?changed=1"), subframe)
                ->CommitSameDocument();
          }),
          /*expect_ready_before_callback=*/false)
          .has_value());

  // Query-only change aborts fast with `kWebContentsChanged`.
  commit_same_document("https://example.com/doc.pdf");
  FetchPageContextResultCallbackArg query_result = run_case(
      /*fail_on_change=*/true,
      base::BindLambdaForTesting([&](const base::test::TestFuture<
                                     FetchPageContextResultCallbackArg>&) {
        commit_same_document("https://example.com/doc.pdf?view=blocked");
      }),
      /*expect_ready_before_callback=*/true);
  ASSERT_FALSE(query_result.has_value());
  EXPECT_EQ(query_result.error().error_code,
            FetchPageContextError::kWebContentsChanged);
  EXPECT_EQ(query_result.error().message, "same-document URL changed");

  // Enabled + path change (including A -> B -> A return): fails fast on B.
  commit_same_document("https://example.com/doc.pdf");
  FetchPageContextResultCallbackArg aba_result = run_case(
      /*fail_on_change=*/true,
      base::BindLambdaForTesting(
          [&](const base::test::TestFuture<FetchPageContextResultCallbackArg>&
                  future) {
            commit_same_document("https://example.com/blocked.pdf");
            EXPECT_TRUE(future.IsReady());
            commit_same_document("https://example.com/doc.pdf");
          }),
      /*expect_ready_before_callback=*/true);
  ASSERT_FALSE(aba_result.has_value());
  EXPECT_EQ(aba_result.error().error_code,
            FetchPageContextError::kWebContentsChanged);
  EXPECT_EQ(aba_result.error().message, "same-document URL changed");
}

TEST_F(PageContextFetcherPdfCallbackTest,
       FailOnSameDocumentUrlChangeComparesNonVirtualUrls) {
  auto run_fetch = [&](content::NavigationEntry& entry,
                       std::string_view nav_url,
                       bool expect_ready_before_callback) {
    entry.SetVirtualURL(GURL("view-source:https://example.com/doc.pdf"));
    EXPECT_NE(web_contents()->GetLastCommittedURL(),
              main_rfh()->GetLastCommittedURL());

    options_.fail_on_same_document_url_change = true;
    FetchPdfContentResultCallback pdf_callback;
    PageContextFetcher fetcher(
        base::NullCallback(), /*progress_listener=*/nullptr,
        base::BindLambdaForTesting([&](content::WebContents& web_contents,
                                       const PdfOptions& options,
                                       FetchPdfContentResultCallback callback) {
          pdf_callback = std::move(callback);
        }));
    base::test::TestFuture<FetchPageContextResultCallbackArg> future;
    fetcher.FetchStart(*web_contents(), options_, future.GetCallback());
    EXPECT_FALSE(future.IsReady());

    content::NavigationSimulator::CreateRendererInitiated(GURL(nav_url),
                                                          main_rfh())
        ->CommitSameDocument();
    EXPECT_EQ(future.IsReady(), expect_ready_before_callback);

    std::move(pdf_callback)
        .Run(PdfResult(url::Origin::Create(GURL("https://example.com"))));
    return future.Take();
  };

  // Fragment-only navigation on a page whose virtual URL differs from its
  // committed URL must compare non-virtual URLs and succeed.
  content::NavigationEntry* entry =
      web_contents()->GetController().GetLastCommittedEntry();
  ASSERT_TRUE(entry);
  EXPECT_TRUE(run_fetch(*entry, "https://example.com/doc.pdf#page=2",
                        /*expect_ready_before_callback=*/false)
                  .has_value());

  // Reset to base URL with a differing virtual URL: a non-fragment change
  // must still fail fast with `kWebContentsChanged`.
  content::NavigationSimulator::CreateRendererInitiated(
      GURL("https://example.com/doc.pdf"), main_rfh())
      ->CommitSameDocument();
  entry = web_contents()->GetController().GetLastCommittedEntry();
  ASSERT_TRUE(entry);
  FetchPageContextResultCallbackArg changed_result =
      run_fetch(*entry, "https://example.com/other.pdf",
                /*expect_ready_before_callback=*/true);
  ASSERT_FALSE(changed_result.has_value());
  EXPECT_EQ(changed_result.error().error_code,
            FetchPageContextError::kWebContentsChanged);
  EXPECT_EQ(changed_result.error().message, "same-document URL changed");
}

class PageContextFetcherScreenshotMetricsTest
    : public content::RenderViewHostTestHarness {
 public:
  PageContextFetcherScreenshotMetricsTest() = default;
  ~PageContextFetcherScreenshotMetricsTest() override = default;

 protected:
  void SetUp() override {
    content::RenderViewHostTestHarness::SetUp();
    content::NavigationSimulator::NavigateAndCommitFromBrowser(
        web_contents(), GURL("https://example.com"));
    fetcher_ = std::make_unique<PageContextFetcher>(
        base::NullCallback(), /*progress_listener=*/nullptr,
        /*fetch_pdf_content_callback=*/base::NullCallback());
    fetcher_->Observe(web_contents());
    fetcher_->pending_result_ = std::make_unique<FetchPageContextResult>();
    fetcher_->callback_ = future_.GetCallback();
    fetcher_->initialization_done_ = true;
    fetcher_->inner_text_done_ = true;
    fetcher_->pdf_done_ = true;
    fetcher_->annotated_page_content_done_ = true;
    fetcher_->screenshot_options_ = ScreenshotOptions::ViewportOnly(
        /*paint_preview_options=*/std::nullopt,
        /*screenshot_collection_options=*/std::nullopt);
  }

  void TearDown() override {
    fetcher_.reset();
    content::RenderViewHostTestHarness::TearDown();
  }

  void CallGetTabScreenshot(const ScreenshotOptions& options) {
    fetcher_->screenshot_options_ = options;
    fetcher_->GetTabScreenshot(*web_contents());
  }

  void CallReceivedViewportBitmap(
      const content::CopyFromSurfaceResult& result) {
    fetcher_->ReceivedViewportBitmap(result);
  }

  void CallReceivedViewportBitmapOrError(
      base::expected<const SkBitmap*, std::string> bitmap_result,
      const viz::TrackedElementRects& tracked_element_rects = {}) {
    fetcher_->ReceivedViewportBitmapOrError(tracked_element_rects,
                                            std::move(bitmap_result));
  }

  void CallOnScreenshotTimeout() { fetcher_->OnScreenshotTimeout(); }

  std::unique_ptr<PageContextFetcher> fetcher_;
  base::test::TestFuture<FetchPageContextResultCallbackArg> future_;
};

TEST_F(PageContextFetcherScreenshotMetricsTest, NoViewOrSurface) {
  base::HistogramTester histograms;
  // In RenderViewHostTestHarness, IsSurfaceAvailableForCopy() is false by
  // default.
  CallGetTabScreenshot(ScreenshotOptions::ViewportOnly(
      /*paint_preview_options=*/std::nullopt,
      /*screenshot_collection_options=*/std::nullopt));

  ASSERT_TRUE(future_.IsReady());
  FetchPageContextResultCallbackArg result = future_.Take();
  ASSERT_TRUE(result.has_value());
  ASSERT_FALSE(result.value()->screenshot_result.has_value());
  EXPECT_EQ(result.value()->screenshot_result.error().status,
            ScreenshotCaptureStatus::kNoViewOrSurface);
  histograms.ExpectUniqueSample(kScreenshotCaptureStatusHistogram,
                                ScreenshotCaptureStatus::kNoViewOrSurface, 1);
}

TEST_F(PageContextFetcherScreenshotMetricsTest, CopyFromSurfaceError) {
  base::HistogramTester histograms;
  CallReceivedViewportBitmap(
      base::unexpected(content::CopyFromSurfaceError::kUnknown));

  ASSERT_TRUE(future_.IsReady());
  FetchPageContextResultCallbackArg result = future_.Take();
  ASSERT_TRUE(result.has_value());
  ASSERT_FALSE(result.value()->screenshot_result.has_value());
  EXPECT_EQ(result.value()->screenshot_result.error().status,
            ScreenshotCaptureStatus::kCopyFromSurfaceError);
  histograms.ExpectUniqueSample(kScreenshotCaptureStatusHistogram,
                                ScreenshotCaptureStatus::kCopyFromSurfaceError,
                                1);
  histograms.ExpectUniqueSample("Glic.PageContextFetcher.GetScreenshotError",
                                content::CopyFromSurfaceError::kUnknown, 1);
}

TEST_F(PageContextFetcherScreenshotMetricsTest, CopyFromSurfaceTimeout) {
  base::HistogramTester histograms;
  CallReceivedViewportBitmap(
      base::unexpected(content::CopyFromSurfaceError::kTimeout));

  ASSERT_TRUE(future_.IsReady());
  FetchPageContextResultCallbackArg result = future_.Take();
  ASSERT_TRUE(result.has_value());
  ASSERT_FALSE(result.value()->screenshot_result.has_value());
  EXPECT_EQ(result.value()->screenshot_result.error().status,
            ScreenshotCaptureStatus::kTimeout);
  histograms.ExpectUniqueSample(kScreenshotCaptureStatusHistogram,
                                ScreenshotCaptureStatus::kTimeout, 1);
  histograms.ExpectUniqueSample("Glic.PageContextFetcher.GetScreenshotError",
                                content::CopyFromSurfaceError::kTimeout, 1);
}

TEST_F(PageContextFetcherScreenshotMetricsTest, PaintPreviewError) {
  base::HistogramTester histograms;
  CallReceivedViewportBitmapOrError(base::unexpected("paint preview failed"));

  ASSERT_TRUE(future_.IsReady());
  FetchPageContextResultCallbackArg result = future_.Take();
  ASSERT_TRUE(result.has_value());
  ASSERT_FALSE(result.value()->screenshot_result.has_value());
  EXPECT_EQ(result.value()->screenshot_result.error().status,
            ScreenshotCaptureStatus::kPaintPreviewError);
  histograms.ExpectUniqueSample(kScreenshotCaptureStatusHistogram,
                                ScreenshotCaptureStatus::kPaintPreviewError, 1);
}

TEST_F(PageContextFetcherScreenshotMetricsTest, Timeout) {
  base::HistogramTester histograms;
  CallOnScreenshotTimeout();

  ASSERT_TRUE(future_.IsReady());
  FetchPageContextResultCallbackArg result = future_.Take();
  ASSERT_TRUE(result.has_value());
  ASSERT_FALSE(result.value()->screenshot_result.has_value());
  EXPECT_EQ(result.value()->screenshot_result.error().status,
            ScreenshotCaptureStatus::kTimeout);
  histograms.ExpectUniqueSample(kScreenshotCaptureStatusHistogram,
                                ScreenshotCaptureStatus::kTimeout, 1);
}

TEST_F(PageContextFetcherScreenshotMetricsTest, Success) {
  base::HistogramTester histograms;

  SkBitmap bitmap;
  bitmap.allocN32Pixels(10, 10);
  bitmap.eraseColor(SK_ColorBLUE);

  CallReceivedViewportBitmapOrError(base::ok(&bitmap));
  ASSERT_TRUE(future_.Wait());
  FetchPageContextResultCallbackArg result = future_.Take();
  ASSERT_TRUE(result.has_value());
  EXPECT_TRUE(result.value()->screenshot_result.has_value());

  histograms.ExpectUniqueSample(kScreenshotCaptureStatusHistogram,
                                ScreenshotCaptureStatus::kSuccess, 1);
}

TEST_F(PageContextFetcherScreenshotMetricsTest, RedactionError) {
  base::test::ScopedFeatureList feature_list(
      blink::features::kAIPageContentTrackedElementsPassword);
  base::HistogramTester histograms;

  // A bitmap with valid dimensions/info but unallocated pixels fails during
  // pixel copy when redaction is requested.
  SkBitmap unallocated_bitmap;
  unallocated_bitmap.setInfo(SkImageInfo::MakeN32Premul(10, 10));

  viz::TrackedElementRects tracked_rects;
  tracked_rects[viz::TrackedElementFeature::kPasswordTracking].emplace_back(
      viz::TrackedElementId::CreateRandom(), gfx::Rect(0, 0, 5, 5));

  CallReceivedViewportBitmapOrError(base::ok(&unallocated_bitmap),
                                    tracked_rects);
  ASSERT_TRUE(future_.Wait());
  FetchPageContextResultCallbackArg result = future_.Take();
  ASSERT_TRUE(result.has_value());
  ASSERT_FALSE(result.value()->screenshot_result.has_value());
  EXPECT_EQ(result.value()->screenshot_result.error().status,
            ScreenshotCaptureStatus::kRedactionError);

  histograms.ExpectUniqueSample(kScreenshotCaptureStatusHistogram,
                                ScreenshotCaptureStatus::kRedactionError, 1);
}

TEST_F(PageContextFetcherScreenshotMetricsTest, EncodingError) {
  base::HistogramTester histograms;

  // An empty SkBitmap cannot be encoded by JPEGCodec.
  SkBitmap empty_bitmap;
  CallReceivedViewportBitmapOrError(base::ok(&empty_bitmap));
  ASSERT_TRUE(future_.Wait());
  FetchPageContextResultCallbackArg result = future_.Take();
  ASSERT_TRUE(result.has_value());
  ASSERT_FALSE(result.value()->screenshot_result.has_value());
  EXPECT_EQ(result.value()->screenshot_result.error().status,
            ScreenshotCaptureStatus::kEncodingError);

  histograms.ExpectUniqueSample(kScreenshotCaptureStatusHistogram,
                                ScreenshotCaptureStatus::kEncodingError, 1);
}

class PageContextFetcherScreenshotPolicyTest
    : public content::RenderViewHostTestHarness {
 public:
  struct ListenerState {
    bool begin_screenshot_called = false;
    bool screenshot_captured_called = false;
    bool screenshot_redacted_called = false;
    bool end_screenshot_called = false;
    std::optional<std::string> end_screenshot_error;
  };

  class RecordingProgressListener : public FetchPageProgressListener {
   public:
    explicit RecordingProgressListener(ListenerState* state) : state_(state) {}
    ~RecordingProgressListener() override = default;

    void BeginScreenshot() override { state_->begin_screenshot_called = true; }
    void ScreenshotCaptured(const SkBitmap& bitmap) override {
      state_->screenshot_captured_called = true;
    }
    void ScreenshotRedacted(const SkBitmap& bitmap) override {
      state_->screenshot_redacted_called = true;
    }
    void EndScreenshot(std::optional<std::string> error) override {
      state_->end_screenshot_called = true;
      state_->end_screenshot_error = std::move(error);
    }
    void BeginAPC() override {}
    void EndAPC(std::optional<std::string> error) override {}

   private:
    raw_ptr<ListenerState> state_;
  };

  PageContextFetcherScreenshotPolicyTest() = default;
  ~PageContextFetcherScreenshotPolicyTest() override = default;

 protected:
  void SetUp() override {
    content::RenderViewHostTestHarness::SetUp();
    feature_list_.InitAndEnableFeature(
        blink::features::kAIPageContentTrackedElementsIframe);
    content::NavigationSimulator::NavigateAndCommitFromBrowser(
        web_contents(), GURL("https://example.com"));
    subframe_ = content::NavigationSimulator::NavigateAndCommitFromDocument(
        GURL("https://example.com/subframe"),
        content::RenderFrameHostTester::For(main_rfh())
            ->AppendChild("subframe"));

    fetcher_ = std::make_unique<PageContextFetcher>(
        base::NullCallback(),
        std::make_unique<RecordingProgressListener>(&listener_state_),
        /*fetch_pdf_content_callback=*/base::NullCallback());
    fetcher_->Observe(web_contents());
    fetcher_->pending_result_ = std::make_unique<FetchPageContextResult>();
    optimization_guide::AIPageContentResult apc_result;
    fetcher_->pending_result_->annotated_page_content_result =
        base::ok(PageContentResultWithEndTime(std::move(apc_result)));
    fetcher_->callback_ = future_.GetCallback();
    fetcher_->initialization_done_ = true;
    fetcher_->inner_text_done_ = true;
    fetcher_->pdf_done_ = true;
    fetcher_->annotated_page_content_done_ = true;
    fetcher_->screenshot_options_ = CreateScreenshotOptions();
  }

  void TearDown() override {
    subframe_ = nullptr;
    fetcher_.reset();
    content::RenderViewHostTestHarness::TearDown();
  }

  viz::TrackedElementRects CreateIframeTrackedRects() {
    viz::TrackedElementRect iframe_rect(
        base::Token(1, 2), gfx::Rect(10, 20, 50, 60),
        /*should_add_to_compositor_frame_metadata=*/true,
        /*should_exclude_fixed_and_sticky_occlusions=*/false,
        subframe_->GetFrameToken(), main_rfh()->GetFrameToken());
    return {{viz::TrackedElementFeature::kIframeTracking, {iframe_rect}}};
  }

  static SkBitmap CreateTestBitmap() {
    SkBitmap bitmap;
    bitmap.allocN32Pixels(10, 10);
    bitmap.eraseColor(SK_ColorBLUE);
    return bitmap;
  }

  // Returns viewport screenshot options whose policy callback reports
  // `screenshot_allowed_`.
  ScreenshotOptions CreateScreenshotOptions() {
    ScreenshotOptions options = ScreenshotOptions::ViewportOnly(
        /*paint_preview_options=*/std::nullopt,
        /*screenshot_collection_options=*/std::nullopt);
    options.set_is_screenshot_allowed_callback(
        base::BindLambdaForTesting([this](content::WebContents* contents) {
          return screenshot_allowed_;
        }));
    return options;
  }

  void CallGetTabScreenshot() { fetcher_->GetTabScreenshot(*web_contents()); }

  void CallReceivedViewportBitmapOrError(
      base::expected<const SkBitmap*, std::string> bitmap_result,
      const viz::TrackedElementRects& tracked_element_rects) {
    fetcher_->ReceivedViewportBitmapOrError(tracked_element_rects,
                                            std::move(bitmap_result));
  }

  void CallReceivedEncodedScreenshot(ScreenshotError error) {
    fetcher_->ReceivedEncodedScreenshot(base::unexpected(std::move(error)));
  }

  // Makes the screenshot wait for APC-provided redaction boxes before it is
  // redacted and encoded, as if APC extraction were still in flight.
  void SetApcPendingWithRedaction() {
    fetcher_->annotated_page_content_done_ = false;
    fetcher_->screenshot_needs_redaction_using_apc_ = true;
  }

  void CompleteApcWithRedactionBox() {
    optimization_guide::AIPageContentResult apc_result;
    apc_result.visible_bounding_boxes_for_redaction.push_back(
        gfx::Rect(1, 1, 2, 2));
    fetcher_->ReceivedAnnotatedPageContent(std::move(apc_result));
  }

  void SetPdfPending(bool pending) { fetcher_->pdf_done_ = !pending; }

  void CompletePdf() { fetcher_->ReceivedPdfResult(std::nullopt); }

  base::test::ScopedFeatureList feature_list_;
  raw_ptr<content::RenderFrameHost> subframe_ = nullptr;
  bool screenshot_allowed_ = true;
  ListenerState listener_state_;
  std::unique_ptr<PageContextFetcher> fetcher_;
  base::test::TestFuture<FetchPageContextResultCallbackArg> future_;
};

TEST_F(PageContextFetcherScreenshotPolicyTest, BlockedBeforeCaptureStarts) {
  base::HistogramTester histograms;
  screenshot_allowed_ = false;

  CallGetTabScreenshot();

  ASSERT_TRUE(future_.IsReady());
  FetchPageContextResultCallbackArg result = future_.Take();
  ASSERT_TRUE(result.has_value());
  ASSERT_FALSE(result.value()->screenshot_result.has_value());
  EXPECT_EQ(result.value()->screenshot_result.error().status,
            ScreenshotCaptureStatus::kBlockedByEnterprisePolicy);
  EXPECT_FALSE(listener_state_.begin_screenshot_called);
  EXPECT_FALSE(listener_state_.screenshot_captured_called);
  EXPECT_FALSE(listener_state_.screenshot_redacted_called);
  EXPECT_FALSE(listener_state_.end_screenshot_called);
  histograms.ExpectTotalCount(kScreenshotCaptureStatusHistogram, 0);
}

TEST_F(PageContextFetcherScreenshotPolicyTest, BlockedBeforeBitmapReceived) {
  base::HistogramTester histograms;
  screenshot_allowed_ = false;

  SkBitmap bitmap = CreateTestBitmap();
  CallReceivedViewportBitmapOrError(base::ok(&bitmap),
                                    CreateIframeTrackedRects());

  ASSERT_TRUE(future_.IsReady());
  FetchPageContextResultCallbackArg result = future_.Take();
  ASSERT_TRUE(result.has_value());
  ASSERT_FALSE(result.value()->screenshot_result.has_value());
  EXPECT_EQ(result.value()->screenshot_result.error().status,
            ScreenshotCaptureStatus::kBlockedByEnterprisePolicy);
  EXPECT_FALSE(result.value()->screenshot_info.has_value());
  EXPECT_FALSE(result.value()
                   ->annotated_page_content_result->proto
                   .gemini_in_chrome_page_metadata()
                   .has_screenshot_info());
  EXPECT_FALSE(listener_state_.screenshot_captured_called);
  EXPECT_FALSE(listener_state_.screenshot_redacted_called);
  EXPECT_TRUE(listener_state_.end_screenshot_called);
  EXPECT_TRUE(listener_state_.end_screenshot_error.has_value());
  histograms.ExpectUniqueSample(
      kScreenshotCaptureStatusHistogram,
      ScreenshotCaptureStatus::kBlockedByEnterprisePolicy, 1);
}

TEST_F(PageContextFetcherScreenshotPolicyTest,
       BlockedBeforeEncodedScreenshotReceived) {
  base::HistogramTester histograms;
  screenshot_allowed_ = true;

  SkBitmap bitmap = CreateTestBitmap();
  CallReceivedViewportBitmapOrError(base::ok(&bitmap),
                                    CreateIframeTrackedRects());
  EXPECT_TRUE(listener_state_.screenshot_captured_called);

  // Flip policy to blocked while encoding runs on the worker thread.
  screenshot_allowed_ = false;

  ASSERT_TRUE(future_.Wait());
  FetchPageContextResultCallbackArg result = future_.Take();
  ASSERT_TRUE(result.has_value());
  ASSERT_FALSE(result.value()->screenshot_result.has_value());
  EXPECT_EQ(result.value()->screenshot_result.error().status,
            ScreenshotCaptureStatus::kBlockedByEnterprisePolicy);
  EXPECT_FALSE(result.value()->screenshot_info.has_value());
  EXPECT_FALSE(result.value()
                   ->annotated_page_content_result->proto
                   .gemini_in_chrome_page_metadata()
                   .has_screenshot_info());
  EXPECT_FALSE(listener_state_.screenshot_redacted_called);
  EXPECT_TRUE(listener_state_.end_screenshot_called);
  EXPECT_TRUE(listener_state_.end_screenshot_error.has_value());
  histograms.ExpectUniqueSample(
      kScreenshotCaptureStatusHistogram,
      ScreenshotCaptureStatus::kBlockedByEnterprisePolicy, 1);
}

TEST_F(PageContextFetcherScreenshotPolicyTest,
       BlockedWhileRedactionWaitsForApc) {
  base::HistogramTester histograms;
  screenshot_allowed_ = true;
  SetApcPendingWithRedaction();

  SkBitmap bitmap = CreateTestBitmap();
  CallReceivedViewportBitmapOrError(base::ok(&bitmap),
                                    CreateIframeTrackedRects());
  EXPECT_TRUE(listener_state_.screenshot_captured_called);
  // Redaction and encoding wait for APC, so nothing has completed yet.
  EXPECT_FALSE(listener_state_.end_screenshot_called);
  EXPECT_FALSE(future_.IsReady());

  // Flip policy to blocked while the screenshot waits for APC-provided
  // redaction boxes, then let APC complete.
  screenshot_allowed_ = false;
  CompleteApcWithRedactionBox();

  ASSERT_TRUE(future_.Wait());
  FetchPageContextResultCallbackArg result = future_.Take();
  ASSERT_TRUE(result.has_value());
  ASSERT_FALSE(result.value()->screenshot_result.has_value());
  EXPECT_EQ(result.value()->screenshot_result.error().status,
            ScreenshotCaptureStatus::kBlockedByEnterprisePolicy);
  EXPECT_FALSE(result.value()->screenshot_info.has_value());
  EXPECT_FALSE(result.value()
                   ->annotated_page_content_result->proto
                   .gemini_in_chrome_page_metadata()
                   .has_screenshot_info());
  EXPECT_FALSE(listener_state_.screenshot_redacted_called);
  EXPECT_TRUE(listener_state_.end_screenshot_called);
  EXPECT_TRUE(listener_state_.end_screenshot_error.has_value());
  histograms.ExpectUniqueSample(
      kScreenshotCaptureStatusHistogram,
      ScreenshotCaptureStatus::kBlockedByEnterprisePolicy, 1);
}

TEST_F(PageContextFetcherScreenshotPolicyTest,
       EncodingErrorDoesNotAddScreenshotInfo) {
  base::HistogramTester histograms;
  screenshot_allowed_ = true;

  SkBitmap bitmap = CreateTestBitmap();
  CallReceivedViewportBitmapOrError(base::ok(&bitmap),
                                    CreateIframeTrackedRects());
  EXPECT_TRUE(listener_state_.screenshot_captured_called);

  // Fail encoding before the worker replies; the later worker reply is
  // ignored because the screenshot is already done.
  CallReceivedEncodedScreenshot(ScreenshotError{
      ScreenshotCaptureStatus::kEncodingError, "JPEGCodec failed to encode"});

  ASSERT_TRUE(future_.IsReady());
  FetchPageContextResultCallbackArg result = future_.Take();
  ASSERT_TRUE(result.has_value());
  ASSERT_FALSE(result.value()->screenshot_result.has_value());
  EXPECT_EQ(result.value()->screenshot_result.error().status,
            ScreenshotCaptureStatus::kEncodingError);
  // Iframe metadata is only meaningful alongside a screenshot.
  EXPECT_FALSE(result.value()->screenshot_info.has_value());
  EXPECT_FALSE(result.value()
                   ->annotated_page_content_result->proto
                   .gemini_in_chrome_page_metadata()
                   .has_screenshot_info());
  EXPECT_FALSE(listener_state_.screenshot_redacted_called);
  histograms.ExpectUniqueSample(kScreenshotCaptureStatusHistogram,
                                ScreenshotCaptureStatus::kEncodingError, 1);
}

TEST_F(PageContextFetcherScreenshotPolicyTest,
       BlockedAfterEncodedScreenshotWhileWaitingForOtherTasks) {
  base::HistogramTester histograms;
  screenshot_allowed_ = true;
  SetPdfPending(true);

  SkBitmap bitmap = CreateTestBitmap();
  CallReceivedViewportBitmapOrError(base::ok(&bitmap),
                                    CreateIframeTrackedRects());
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return listener_state_.end_screenshot_called; }));
  EXPECT_FALSE(future_.IsReady());
  EXPECT_TRUE(listener_state_.screenshot_redacted_called);

  // Flip policy to blocked after encoding finished, while PDF extraction is
  // still pending.
  screenshot_allowed_ = false;
  CompletePdf();

  ASSERT_TRUE(future_.IsReady());
  FetchPageContextResultCallbackArg result = future_.Take();
  ASSERT_TRUE(result.has_value());
  ASSERT_FALSE(result.value()->screenshot_result.has_value());
  EXPECT_EQ(result.value()->screenshot_result.error().status,
            ScreenshotCaptureStatus::kBlockedByEnterprisePolicy);
  EXPECT_FALSE(result.value()->screenshot_info.has_value());
  EXPECT_FALSE(result.value()
                   ->annotated_page_content_result->proto
                   .gemini_in_chrome_page_metadata()
                   .has_screenshot_info());
  histograms.ExpectUniqueSample(kScreenshotCaptureStatusHistogram,
                                ScreenshotCaptureStatus::kSuccess, 1);
}

}  // namespace page_content_annotations
