// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/page_content_annotations/multi_source_page_context_fetcher.h"

#include <optional>
#include <tuple>
#include <variant>
#include <vector>

#include "base/command_line.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/path_service.h"
#include "base/strings/strcat.h"
#include "base/test/gmock_expected_support.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/protobuf_matchers.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "base/test/with_feature_override.h"
#include "build/build_config.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/common/chrome_paths.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chrome/test/base/ui_test_utils.h"
#include "components/autofill/content/browser/content_autofill_driver.h"
#include "components/autofill/core/browser/foundations/test_autofill_manager_waiter.h"
#include "components/autofill/core/common/autofill_test_util.h"
#include "components/optimization_guide/content/browser/no_response_ai_page_content_agent.h"
#include "components/optimization_guide/content/browser/page_content_proto_provider.h"
#include "components/optimization_guide/content/browser/page_content_proto_util.h"
#include "components/optimization_guide/core/optimization_guide_features.h"
#include "components/page_content_annotations/content/page_context_fetcher.h"
#include "components/page_content_annotations/content/page_context_fetcher_metrics.h"
#include "components/page_content_annotations/core/page_content_annotations_common.h"
#include "content/public/browser/global_routing_id.h"
#include "content/public/browser/render_widget_host_view.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "net/dns/mock_host_resolver.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "pdf/buildflags.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/features.h"
#include "third_party/blink/public/mojom/content_extraction/ai_page_content.mojom.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "third_party/skia/include/core/SkColor.h"
#include "ui/display/display_switches.h"
#include "ui/gfx/codec/jpeg_codec.h"
#include "ui/gfx/codec/png_codec.h"
#include "url/gurl.h"
#include "url/origin.h"

#if BUILDFLAG(ENABLE_PDF)
#include "chrome/browser/pdf/pdf_extension_test_util.h"
#include "components/page_content_annotations/content/pdf_content_fetcher.h"
#include "components/pdf/browser/pdf_document_helper.h"
#endif

namespace page_content_annotations {

using testing::_;
using testing::AllOf;
using testing::Conditional;
using testing::DistanceFrom;
using testing::Le;
using testing::ResultOf;

constexpr std::string_view kHostA = "a.test";
constexpr std::string_view kHostASubdomain = "foo.a.test";
constexpr std::string_view kHostB = "b.test";

int64_t Red(SkColor color) {
  return SkColorGetR(color);
}
int64_t Green(SkColor color) {
  return SkColorGetG(color);
}
int64_t Blue(SkColor color) {
  return SkColorGetB(color);
}

// Matches a Skia color, within a given tolerance.
MATCHER_P2(IsColorWithinTolerance, expected_color, tolerance, "") {
  return testing::ExplainMatchResult(
      AllOf(ResultOf("red component", &Red,
                     DistanceFrom(Red(expected_color), Le(tolerance))),
            ResultOf("green component", &Green,
                     DistanceFrom(Green(expected_color), Le(tolerance))),
            ResultOf("blue component", &Blue,
                     DistanceFrom(Blue(expected_color), Le(tolerance)))),
      arg, result_listener);
}

class MultiSourcePageContextFetcherBrowserTest : public InProcessBrowserTest {
 public:
  MultiSourcePageContextFetcherBrowserTest() = default;

  ~MultiSourcePageContextFetcherBrowserTest() override = default;

  void SetUpOnMainThread() override {
    InProcessBrowserTest::SetUpOnMainThread();

    host_resolver()->AddRule("*", "127.0.0.1");
    base::FilePath test_data_dir;
    base::PathService::Get(chrome::DIR_TEST_DATA, &test_data_dir);
    embedded_https_test_server().ServeFilesFromDirectory(test_data_dir);
    embedded_https_test_server().SetSSLConfig(
        net::EmbeddedTestServer::CERT_TEST_NAMES);
    ASSERT_TRUE(embedded_https_test_server().Start());
  }

  content::WebContents* web_contents() const {
    return browser()->tab_strip_model()->GetActiveWebContents();
  }

  GURL GetURL(std::string_view host, std::string_view path = "/") const {
    return embedded_https_test_server().GetURL(host, path);
  }

  content::RenderFrameHost* GetPrimaryMainFrame() const {
    return browser()
        ->tab_strip_model()
        ->GetActiveWebContents()
        ->GetPrimaryMainFrame();
  }

  content::RenderFrameHost* GetSubframe() const {
    auto* frame = ChildFrameAt(GetPrimaryMainFrame(), 0);
    CHECK(frame);
    return frame;
  }

  void SetBackground(content::RenderFrameHost* frame, std::string_view color) {
    ASSERT_TRUE(content::ExecJs(
        frame, base::StrCat({
                   R"(document.body.setAttribute("style", "background-color:)",
                   color,
                   R"(");)",
               })));
  }

  void NavigateToURLAndWaitForCopyableView(const GURL& url) {
    ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url));
    content::WaitForCopyableViewInWebContents(web_contents());
  }

  void NavigateToURLAndWaitForAutofillForms(const GURL& url) {
    ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url));
    // Payment and OTP redaction rely on
    // `AutofillManager::FindCachedFormById()`, which is populated
    // asynchronously after form parsing completes.
    auto* autofill_driver =
        autofill::ContentAutofillDriver::GetForRenderFrameHost(
            web_contents()->GetPrimaryMainFrame());
    ASSERT_NE(autofill_driver, nullptr);
    ASSERT_NE(autofill::WaitForMatchingForm(
                  &autofill_driver->GetAutofillManager(),
                  base::BindRepeating(
                      [](const autofill::FormStructure&) { return true; })),
              nullptr);
    content::WaitForCopyableViewInWebContents(web_contents());
  }

 private:
  autofill::test::AutofillBrowserTestEnvironment autofill_test_environment_;
};

class ScreenshotBackendMultiSourcePageContextFetcherBrowserTest
    : public MultiSourcePageContextFetcherBrowserTest,
      public testing::WithParamInterface<std::optional<bool>> {
 public:
  ScreenshotBackendMultiSourcePageContextFetcherBrowserTest() {
    std::vector<base::test::FeatureRefAndParams> enabled_features{
        {kGlicTabScreenshotExperiment,
         {
             {"screenshot_timeout_ms", "10s"},
         }},
    };
    std::vector<base::test::FeatureRef> disabled_features;

    features_.InitWithFeaturesAndParameters(enabled_features,
                                            disabled_features);
  }

  bool use_paint_preview_backend() const { return GetParam().has_value(); }

  // Only use if `use_paint_preview_backend()` is true.
  bool capture_full_page_screenshot() const { return GetParam().value(); }

 private:
  base::test::ScopedFeatureList features_;
};

INSTANTIATE_TEST_SUITE_P(
    ,
    ScreenshotBackendMultiSourcePageContextFetcherBrowserTest,
    ::testing::Values(
        // Use Paint Preview and take a full-page screenshot.
        std::optional(true),
        // Use Paint Preview and take a visible-rect screenshot.
        std::optional(false),
        // Don't use Paint Preview (use CopyFromSurface instead).
        std::nullopt));

IN_PROC_BROWSER_TEST_P(
    ScreenshotBackendMultiSourcePageContextFetcherBrowserTest,
    TakesScreenshot) {
  base::HistogramTester histograms;
  GURL url = embedded_https_test_server().GetURL("/empty.html");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url));

  SetBackground(web_contents()->GetPrimaryMainFrame(), "red");

  base::test::TestFuture<FetchPageContextResultCallbackArg> future;

  FetchPageContextOptions options;
  if (use_paint_preview_backend()) {
    options.screenshot_options =
        capture_full_page_screenshot()
            ? ScreenshotOptions::FullPage(PaintPreviewOptions(), std::nullopt)
            : ScreenshotOptions::ViewportOnly(
                  PaintPreviewOptions(),
                  /*screenshot_collection_options=*/std::nullopt);
  } else {
    options.screenshot_options = ScreenshotOptions::ViewportOnly(
        /*paint_preview_options=*/std::nullopt,
        /*screenshot_collection_options=*/std::nullopt);
  }
  FetchPageContext(*web_contents(), options, nullptr, future.GetCallback());

  ASSERT_OK_AND_ASSIGN(std::unique_ptr<FetchPageContextResult> result,
                       future.Take());

  ASSERT_TRUE(result);
  ASSERT_TRUE(result->screenshot_result.has_value());

  ScreenshotResult& screenshot = result->screenshot_result.value();

  // TODO(crbug.com/443783984): Add test coverage for the dimensions of the
  // screenshot.
  EXPECT_FALSE(screenshot.dimensions.IsZero());
  ASSERT_GT(screenshot.screenshot_data.size(), 0u);
  ASSERT_EQ(screenshot.mime_type, "image/jpeg");

  SkBitmap bitmap = gfx::JPEGCodec::Decode(screenshot.screenshot_data);

  EXPECT_FALSE(bitmap.isNull());
  EXPECT_FALSE(bitmap.empty());

  // Sampling a pixel from the screenshot should give us red, within some error
  // bounds (due to lossy jpeg encoding/decoding).
  EXPECT_THAT(bitmap.getColor(10, 10),
              Conditional(use_paint_preview_backend(),
                          IsColorWithinTolerance(SK_ColorRED, 0x20),
                          // TODO(b/438825957): add test coverage for the output
                          // of the CopyFromSurface screenshot.
                          _));
  histograms.ExpectUniqueSample("Glic.PageContextFetcher.ScreenshotRedacted",
                                false, 1);
}

class ScreenshotTimeoutMultiSourcePageContextFetcherBrowserTest
    : public MultiSourcePageContextFetcherBrowserTest {
 public:
  ScreenshotTimeoutMultiSourcePageContextFetcherBrowserTest() {
    std::vector<base::test::FeatureRefAndParams> enabled_features{
        {kGlicTabScreenshotExperiment,
         {
             {"screenshot_timeout_ms", "1us"},
             {"screenshot_timeout_allowance_ms", "10s"},
         }},
    };
    std::vector<base::test::FeatureRef> disabled_features;

    features_.InitWithFeaturesAndParameters(enabled_features,
                                            disabled_features);
  }

 private:
  base::test::ScopedFeatureList features_;
};

#if BUILDFLAG(IS_WIN)
// TODO(crbug.com/526023956): Re-enable this test on Windows.
#define MAYBE_TakesScreenshot DISABLED_TakesScreenshot
#else
#define MAYBE_TakesScreenshot TakesScreenshot
#endif
IN_PROC_BROWSER_TEST_F(
    ScreenshotTimeoutMultiSourcePageContextFetcherBrowserTest,
    MAYBE_TakesScreenshot) {
  GURL url = embedded_https_test_server().GetURL("/empty.html");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url));

  SetBackground(web_contents()->GetPrimaryMainFrame(), "red");

  while (true) {
    base::HistogramTester histograms;
    base::test::TestFuture<FetchPageContextResultCallbackArg> future;

    FetchPageContextOptions options;
    options.screenshot_options = ScreenshotOptions::ViewportOnly(
        /*paint_preview_options=*/std::nullopt,
        /*screenshot_collection_options=*/std::nullopt);
    FetchPageContext(*web_contents(), options, nullptr, future.GetCallback());

    ASSERT_OK_AND_ASSIGN(std::unique_ptr<FetchPageContextResult> result,
                         future.Take());

    ASSERT_TRUE(result);
    if (result->screenshot_result.has_value()) {
      continue;
    }
    if (histograms.GetBucketCount("Glic.PageContextFetcher.GetScreenshotError",
                                  content::CopyFromSurfaceError::kTimeout) ==
        0) {
      continue;
    }
    histograms.ExpectUniqueSample("Glic.PageContextFetcher.GetScreenshotError",
                                  content::CopyFromSurfaceError::kTimeout, 1);
    break;
  }
}

class RedactingMultiSourcePageContextFetcherBrowserTest
    : public MultiSourcePageContextFetcherBrowserTest {
 public:
  RedactingMultiSourcePageContextFetcherBrowserTest() {
    std::vector<base::test::FeatureRefAndParams> enabled_features{
        {kGlicTabScreenshotExperiment,
         {
             {"screenshot_timeout_ms", "10s"},
         }},
    };
    features_.InitWithFeaturesAndParameters(enabled_features,
                                            /*disabled_features=*/{});
  }

  ~RedactingMultiSourcePageContextFetcherBrowserTest() override = default;

  ScreenshotOptions GetScreenshotOptionsWithCrossSiteIframeRedaction() const {
    PaintPreviewOptions paint_preview_options;
    paint_preview_options.iframe_redaction_scope =
        page_content_annotations::ScreenshotIframeRedactionScope::kCrossSite;
    ScreenshotOptions options = ScreenshotOptions::ViewportOnly(
        paint_preview_options, /*screenshot_collection_options=*/std::nullopt);
    return options;
  }

 private:
  base::test::ScopedFeatureList features_;
};

IN_PROC_BROWSER_TEST_F(RedactingMultiSourcePageContextFetcherBrowserTest,
                       TakesScreenshot_SameOriginIframeNoRedaction) {
  base::HistogramTester histograms;
  ASSERT_TRUE(
      ui_test_utils::NavigateToURL(browser(), GetURL(kHostA, "/iframe.html")));

  ASSERT_TRUE(
      content::NavigateIframeToURL(web_contents(), "test", GetURL(kHostA)));
  SetBackground(web_contents()->GetPrimaryMainFrame(), "white");
  // Remove the 8px margin applied by the user agent's stylesheet.
  EXPECT_TRUE(
      content::ExecJs(web_contents(), "document.body.style.margin = '0px';"));
  SetBackground(GetSubframe(), "red");

  base::test::TestFuture<FetchPageContextResultCallbackArg> future;
  FetchPageContextOptions options;
  options.screenshot_options =
      GetScreenshotOptionsWithCrossSiteIframeRedaction();

  FetchPageContext(*web_contents(), options, nullptr, future.GetCallback());

  ASSERT_OK_AND_ASSIGN(std::unique_ptr<FetchPageContextResult> result,
                       future.Take());

  ASSERT_TRUE(result);
  ASSERT_TRUE(result->screenshot_result.has_value());

  ScreenshotResult& screenshot = result->screenshot_result.value();

  EXPECT_FALSE(screenshot.dimensions.IsZero());
  ASSERT_GT(screenshot.screenshot_data.size(), 0u);
  ASSERT_EQ(screenshot.mime_type, "image/jpeg");

  SkBitmap bitmap = gfx::JPEGCodec::Decode(screenshot.screenshot_data);

  EXPECT_FALSE(bitmap.isNull());
  EXPECT_FALSE(bitmap.empty());
  EXPECT_THAT(bitmap.getColor(10, 10),
              IsColorWithinTolerance(SK_ColorRED, 0x20));
  histograms.ExpectUniqueSample("Glic.PageContextFetcher.ScreenshotRedacted",
                                false, 1);
}

IN_PROC_BROWSER_TEST_F(RedactingMultiSourcePageContextFetcherBrowserTest,
                       TakesScreenshot_CrossOriginSameSiteIframeNoRedaction) {
  base::HistogramTester histograms;
  ASSERT_TRUE(
      ui_test_utils::NavigateToURL(browser(), GetURL(kHostA, "/iframe.html")));

  ASSERT_TRUE(content::NavigateIframeToURL(web_contents(), "test",
                                           GetURL(kHostASubdomain)));
  SetBackground(web_contents()->GetPrimaryMainFrame(), "white");
  // Remove the 8px margin applied by the user agent's stylesheet.
  EXPECT_TRUE(
      content::ExecJs(web_contents(), "document.body.style.margin = '0px';"));
  SetBackground(GetSubframe(), "red");

  base::test::TestFuture<FetchPageContextResultCallbackArg> future;
  FetchPageContextOptions options;
  options.screenshot_options =
      GetScreenshotOptionsWithCrossSiteIframeRedaction();

  FetchPageContext(*web_contents(), options, nullptr, future.GetCallback());

  ASSERT_OK_AND_ASSIGN(std::unique_ptr<FetchPageContextResult> result,
                       future.Take());

  ASSERT_TRUE(result);
  ASSERT_TRUE(result->screenshot_result.has_value());

  ScreenshotResult& screenshot = result->screenshot_result.value();

  EXPECT_FALSE(screenshot.dimensions.IsZero());
  ASSERT_GT(screenshot.screenshot_data.size(), 0u);
  ASSERT_EQ(screenshot.mime_type, "image/jpeg");

  SkBitmap bitmap = gfx::JPEGCodec::Decode(screenshot.screenshot_data);

  EXPECT_FALSE(bitmap.isNull());
  EXPECT_FALSE(bitmap.empty());
  EXPECT_THAT(bitmap.getColor(10, 10),
              IsColorWithinTolerance(SK_ColorRED, 0x20));
  histograms.ExpectUniqueSample("Glic.PageContextFetcher.ScreenshotRedacted",
                                false, 1);
}

IN_PROC_BROWSER_TEST_F(RedactingMultiSourcePageContextFetcherBrowserTest,
                       TakesScreenshot_CrossSiteIframeRedacted) {
  base::HistogramTester histograms;
  ASSERT_TRUE(
      ui_test_utils::NavigateToURL(browser(), GetURL(kHostA, "/iframe.html")));

  ASSERT_TRUE(
      content::NavigateIframeToURL(web_contents(), "test", GetURL(kHostB)));
  SetBackground(web_contents()->GetPrimaryMainFrame(), "white");
  // Remove the 8px margin applied by the user agent's stylesheet.
  EXPECT_TRUE(
      content::ExecJs(web_contents(), "document.body.style.margin = '0px';"));
  SetBackground(GetSubframe(), "red");

  base::test::TestFuture<FetchPageContextResultCallbackArg> future;
  FetchPageContextOptions options;
  options.screenshot_options =
      GetScreenshotOptionsWithCrossSiteIframeRedaction();

  FetchPageContext(*web_contents(), options, nullptr, future.GetCallback());

  ASSERT_OK_AND_ASSIGN(std::unique_ptr<FetchPageContextResult> result,
                       future.Take());

  ASSERT_TRUE(result);
  ASSERT_TRUE(result->screenshot_result.has_value());

  ScreenshotResult& screenshot = result->screenshot_result.value();

  EXPECT_FALSE(screenshot.dimensions.IsZero());
  ASSERT_GT(screenshot.screenshot_data.size(), 0u);
  ASSERT_EQ(screenshot.mime_type, "image/jpeg");

  SkBitmap bitmap = gfx::JPEGCodec::Decode(screenshot.screenshot_data);

  EXPECT_FALSE(bitmap.isNull());
  EXPECT_FALSE(bitmap.empty());
  EXPECT_THAT(bitmap.getColor(10, 10),
              IsColorWithinTolerance(SK_ColorBLACK, 0x20));
  histograms.ExpectUniqueSample("Glic.PageContextFetcher.ScreenshotRedacted",
                                false, 1);
}

// Test class that sets png params and validates pngs are returned.
class PngMultiSourcePageContextFetcherBrowserTest
    : public MultiSourcePageContextFetcherBrowserTest {
 public:
  PngMultiSourcePageContextFetcherBrowserTest() {
    std::vector<base::test::FeatureRefAndParams> enabled_features{
        {kGlicTabScreenshotExperiment,
         {
             {"screenshot_timeout_ms", "10s"},
             {"screenshot_image_type", "png"},
         }},
    };
    features_.InitWithFeaturesAndParameters(enabled_features,
                                            /*disabled_features=*/{});
  }
  ~PngMultiSourcePageContextFetcherBrowserTest() override = default;

 private:
  base::test::ScopedFeatureList features_;
};

// Tests that the mimetype returned is png and image decodes correctly.
IN_PROC_BROWSER_TEST_F(PngMultiSourcePageContextFetcherBrowserTest,
                       TakesScreenshot_Png) {
  base::HistogramTester histograms;
  GURL url = embedded_https_test_server().GetURL("/empty.html");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url));

  SetBackground(web_contents()->GetPrimaryMainFrame(), "red");

  base::test::TestFuture<FetchPageContextResultCallbackArg> future;

  FetchPageContextOptions options;

  options.screenshot_options = ScreenshotOptions::ViewportOnly(
      /*paint_preview_options=*/std::nullopt,
      /*screenshot_collection_options=*/std::nullopt);
  FetchPageContext(*web_contents(), options, nullptr, future.GetCallback());

  ASSERT_OK_AND_ASSIGN(std::unique_ptr<FetchPageContextResult> result,
                       future.Take());

  ASSERT_TRUE(result);
  ASSERT_TRUE(result->screenshot_result.has_value());

  ScreenshotResult& screenshot = result->screenshot_result.value();

  EXPECT_FALSE(screenshot.dimensions.IsZero());
  ASSERT_GT(screenshot.screenshot_data.size(), 0u);
  ASSERT_EQ(screenshot.mime_type, "image/png");

  SkBitmap bitmap = gfx::PNGCodec::Decode(screenshot.screenshot_data);

  EXPECT_FALSE(bitmap.isNull());
  EXPECT_FALSE(bitmap.empty());
  histograms.ExpectUniqueSample("Glic.PageContextFetcher.ScreenshotRedacted",
                                false, 1);
}

// Test class that sets webp params and validates webps are returned.
class WebpMultiSourcePageContextFetcherBrowserTest
    : public MultiSourcePageContextFetcherBrowserTest {
 public:
  WebpMultiSourcePageContextFetcherBrowserTest() {
    std::vector<base::test::FeatureRefAndParams> enabled_features{
        {kGlicTabScreenshotExperiment,
         {
             {"screenshot_timeout_ms", "10s"},
             {"screenshot_image_type", "webp"},
         }},
    };
    features_.InitWithFeaturesAndParameters(enabled_features,
                                            /*disabled_features=*/{});
  }
  ~WebpMultiSourcePageContextFetcherBrowserTest() override = default;

 private:
  base::test::ScopedFeatureList features_;
};

// Tests that the mimetype returned is webp and image decodes correctly.
IN_PROC_BROWSER_TEST_F(WebpMultiSourcePageContextFetcherBrowserTest,
                       TakesScreenshot_Webp) {
  base::HistogramTester histograms;
  GURL url = embedded_https_test_server().GetURL("/empty.html");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url));

  SetBackground(web_contents()->GetPrimaryMainFrame(), "red");

  base::test::TestFuture<FetchPageContextResultCallbackArg> future;

  FetchPageContextOptions options;

  options.screenshot_options = ScreenshotOptions::ViewportOnly(
      /*paint_preview_options=*/std::nullopt,
      /*screenshot_collection_options=*/std::nullopt);
  FetchPageContext(*web_contents(), options, nullptr, future.GetCallback());

  ASSERT_OK_AND_ASSIGN(std::unique_ptr<FetchPageContextResult> result,
                       future.Take());

  ASSERT_TRUE(result);
  ASSERT_TRUE(result->screenshot_result.has_value());

  ScreenshotResult& screenshot = result->screenshot_result.value();

  EXPECT_FALSE(screenshot.dimensions.IsZero());
  ASSERT_GT(screenshot.screenshot_data.size(), 0u);
  ASSERT_EQ(screenshot.mime_type, "image/webp");
  histograms.ExpectUniqueSample("Glic.PageContextFetcher.ScreenshotRedacted",
                                false, 1);
}

class PasswordRedactionMultiSourcePageContextFetcherBrowserTest
    : public MultiSourcePageContextFetcherBrowserTest,
      public testing::WithParamInterface<bool> {
 public:
  PasswordRedactionMultiSourcePageContextFetcherBrowserTest() {
    std::vector<base::test::FeatureRefAndParams> enabled_features{
        {kGlicScreenshotPasswordRedaction, {}},
        // Effectively disables timeouts.
        {kGlicTabScreenshotExperiment,
         {
             {"screenshot_timeout_ms", "30s"},
         }},
        {optimization_guide::features::kGetAIPageContentMainFrameTimeoutEnabled,
         {{"timeout", "30s"}}}};
    std::vector<base::test::FeatureRef> disabled_features;

    if (use_tracked_elements()) {
      enabled_features.push_back(
          {blink::features::kAIPageContentTrackedElementsPassword, {}});
    } else {
      disabled_features.push_back(
          blink::features::kAIPageContentTrackedElementsPassword);
    }

    features_.InitWithFeaturesAndParameters(enabled_features,
                                            disabled_features);
  }

  ~PasswordRedactionMultiSourcePageContextFetcherBrowserTest() override =
      default;

  void SetUp() override {
    EnablePixelOutput();
    MultiSourcePageContextFetcherBrowserTest::SetUp();
  }

  bool use_tracked_elements() const { return GetParam(); }

 private:
  base::test::ScopedFeatureList features_;
};

INSTANTIATE_TEST_SUITE_P(
    ,
    PasswordRedactionMultiSourcePageContextFetcherBrowserTest,
    testing::Bool(),
    [](const testing::TestParamInfo<bool>& info) {
      return info.param ? "PasswordTrackedElementsEnabled"
                        : "PasswordTrackedElementsDisabled";
    });

IN_PROC_BROWSER_TEST_P(
    PasswordRedactionMultiSourcePageContextFetcherBrowserTest,
    BasicRedaction) {
  base::HistogramTester histograms;
  ASSERT_NO_FATAL_FAILURE(
      NavigateToURLAndWaitForCopyableView(GetURL(kHostA, "/password.html")));

  base::test::TestFuture<FetchPageContextResultCallbackArg> future;

  FetchPageContextOptions options;
  options.annotated_page_content_options =
      optimization_guide::DefaultAIPageContentOptions(true);
  options.screenshot_options = ScreenshotOptions::ViewportOnly(
      /*paint_preview_options=*/std::nullopt,
      /*screenshot_collection_options=*/std::nullopt);
  options.screenshot_options->set_redaction_color_for_testing(SkColors::kRed);
  FetchPageContext(*web_contents(), options, nullptr, future.GetCallback());

  ASSERT_OK_AND_ASSIGN(std::unique_ptr<FetchPageContextResult> result,
                       future.Take());

  ASSERT_TRUE(result);
  ASSERT_TRUE(result->screenshot_result.has_value());

  ScreenshotResult& screenshot = result->screenshot_result.value();
  EXPECT_FALSE(screenshot.dimensions.IsZero());
  ASSERT_GT(screenshot.screenshot_data.size(), 0u);
  ASSERT_EQ(screenshot.mime_type, "image/jpeg");

  SkBitmap bitmap = gfx::JPEGCodec::Decode(screenshot.screenshot_data);

  EXPECT_FALSE(bitmap.isNull());
  EXPECT_FALSE(bitmap.empty());
  EXPECT_THAT(bitmap.getColor(10, 10),
              IsColorWithinTolerance(SK_ColorRED, 0x20));
  histograms.ExpectUniqueSample("Glic.PageContextFetcher.ScreenshotRedacted",
                                true, 1);
}

IN_PROC_BROWSER_TEST_P(
    PasswordRedactionMultiSourcePageContextFetcherBrowserTest,
    DownscaledScreenshotRedaction) {
  base::HistogramTester histograms;
  ASSERT_NO_FATAL_FAILURE(
      NavigateToURLAndWaitForCopyableView(GetURL(kHostA, "/password.html")));

  base::test::TestFuture<FetchPageContextResultCallbackArg> future;

  ScreenshotOptions::ScreenshotCollectionOptions collection_options;
  collection_options.max_width = 150;
  collection_options.max_height = 150;

  FetchPageContextOptions options;
  options.annotated_page_content_options =
      optimization_guide::DefaultAIPageContentOptions(true);
  options.screenshot_options = ScreenshotOptions::ViewportOnly(
      /*paint_preview_options=*/std::nullopt,
      /*screenshot_collection_options=*/collection_options);
  options.screenshot_options->set_redaction_color_for_testing(SkColors::kRed);
  FetchPageContext(*web_contents(), options, nullptr, future.GetCallback());

  ASSERT_OK_AND_ASSIGN(std::unique_ptr<FetchPageContextResult> result,
                       future.Take());

  ASSERT_TRUE(result);
  ASSERT_TRUE(result->screenshot_result.has_value());

  ScreenshotResult& screenshot = result->screenshot_result.value();
  EXPECT_FALSE(screenshot.dimensions.IsZero());
  ASSERT_GT(screenshot.screenshot_data.size(), 0u);
  ASSERT_EQ(screenshot.mime_type, "image/jpeg");

  SkBitmap bitmap = gfx::JPEGCodec::Decode(screenshot.screenshot_data);

  EXPECT_FALSE(bitmap.isNull());
  EXPECT_FALSE(bitmap.empty());
  EXPECT_LE(bitmap.width(), 150);
  EXPECT_LE(bitmap.height(), 150);
  EXPECT_THAT(bitmap.getColor(5, 5), IsColorWithinTolerance(SK_ColorRED, 0x20));
  EXPECT_THAT(bitmap.getColor(50, 50),
              testing::Not(IsColorWithinTolerance(SK_ColorRED, 0x20)));
  histograms.ExpectUniqueSample("Glic.PageContextFetcher.ScreenshotRedacted",
                                true, 1);
}

IN_PROC_BROWSER_TEST_P(
    PasswordRedactionMultiSourcePageContextFetcherBrowserTest,
    DISABLED_BasicRedactionInIframe) {
  base::HistogramTester histograms;
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(),
      GetURL(kHostA, "/password_in_iframe.html?domain=/cross-site/b.test/")));

  // Wait for main frame layout/render.
  {
    base::test::TestFuture<bool> future;
    web_contents()
        ->GetPrimaryMainFrame()
        ->GetRenderWidgetHost()
        ->InsertVisualStateCallback(future.GetCallback());
    ASSERT_TRUE(future.Wait()) << "Timeout waiting for syncing with renderer";
  }

  // Wait for cross-site subframe layout/render.
  {
    base::test::TestFuture<bool> sub_future;
    GetSubframe()->GetRenderWidgetHost()->InsertVisualStateCallback(
        sub_future.GetCallback());
    ASSERT_TRUE(sub_future.Wait());
  }

  base::test::TestFuture<FetchPageContextResultCallbackArg> future;

  FetchPageContextOptions options;
  options.annotated_page_content_options =
      optimization_guide::DefaultAIPageContentOptions(true);
  options.screenshot_options = ScreenshotOptions::ViewportOnly(
      /*paint_preview_options=*/std::nullopt,
      /*screenshot_collection_options=*/std::nullopt);
  options.screenshot_options->set_redaction_color_for_testing(SkColors::kRed);
  FetchPageContext(*web_contents(), options, nullptr, future.GetCallback());

  ASSERT_OK_AND_ASSIGN(std::unique_ptr<FetchPageContextResult> result,
                       future.Take());

  ASSERT_TRUE(result);
  ASSERT_TRUE(result->screenshot_result.has_value());

  ScreenshotResult& screenshot = result->screenshot_result.value();
  EXPECT_FALSE(screenshot.dimensions.IsZero());
  ASSERT_GT(screenshot.screenshot_data.size(), 0u);
  ASSERT_EQ(screenshot.mime_type, "image/jpeg");

  SkBitmap bitmap = gfx::JPEGCodec::Decode(screenshot.screenshot_data);

  EXPECT_FALSE(bitmap.isNull());
  EXPECT_FALSE(bitmap.empty());
  EXPECT_THAT(bitmap.getColor(120, 120),
              IsColorWithinTolerance(SK_ColorRED, 0x20));
  histograms.ExpectUniqueSample("Glic.PageContextFetcher.ScreenshotRedacted",
                                true, 1);
}

IN_PROC_BROWSER_TEST_P(
    PasswordRedactionMultiSourcePageContextFetcherBrowserTest,
    RedactionWhenScreenshotReceivedFirst) {
  base::HistogramTester histograms;
  ASSERT_NO_FATAL_FAILURE(
      NavigateToURLAndWaitForCopyableView(GetURL(kHostA, "/password.html")));

  optimization_guide::NoResponseAIPageContentAgent interceptor(
      web_contents()->GetPrimaryMainFrame());

  base::test::TestFuture<FetchPageContextResultCallbackArg> future;
  FetchPageContextOptions options;
  options.annotated_page_content_options =
      optimization_guide::DefaultAIPageContentOptions(true);
  options.screenshot_options = ScreenshotOptions::ViewportOnly(
      /*paint_preview_options=*/std::nullopt,
      /*screenshot_collection_options=*/std::nullopt);
  options.screenshot_options->set_redaction_color_for_testing(SkColors::kRed);
  FetchPageContext(*web_contents(), options, nullptr, future.GetCallback());

  // Wait until the screenshot is received.
  ASSERT_TRUE(base::test::RunUntil([&] {
    return histograms.GetTotalSum("Glic.PageContextFetcher.GetScreenshot") > 0;
  }));

  EXPECT_FALSE(future.IsReady());

  interceptor.Respond();

  ASSERT_OK_AND_ASSIGN(std::unique_ptr<FetchPageContextResult> result,
                       future.Take());

  ASSERT_TRUE(result);
  ASSERT_TRUE(result->screenshot_result.has_value());

  ScreenshotResult& screenshot = result->screenshot_result.value();
  EXPECT_FALSE(screenshot.dimensions.IsZero());
  ASSERT_GT(screenshot.screenshot_data.size(), 0u);
  ASSERT_EQ(screenshot.mime_type, "image/jpeg");

  SkBitmap bitmap = gfx::JPEGCodec::Decode(screenshot.screenshot_data);

  EXPECT_FALSE(bitmap.isNull());
  EXPECT_FALSE(bitmap.empty());
  EXPECT_THAT(bitmap.getColor(10, 10),
              IsColorWithinTolerance(SK_ColorRED, 0x20));
  histograms.ExpectUniqueSample("Glic.PageContextFetcher.ScreenshotRedacted",
                                true, 1);
}

class SensitivePaymentRedactionMultiSourcePageContextFetcherBrowserTest
    : public MultiSourcePageContextFetcherBrowserTest,
      public testing::WithParamInterface<bool> {
 public:
  SensitivePaymentRedactionMultiSourcePageContextFetcherBrowserTest() {
    std::vector<base::test::FeatureRefAndParams> enabled_features{
        {kGlicScreenshotSensitivePaymentRedaction, {}},
        {optimization_guide::features::
             kAnnotatedPageContentAutofillCreditCardRedactions,
         {}},
        // Effectively disables timeouts.
        {kGlicTabScreenshotExperiment,
         {
             {"screenshot_timeout_ms", "30s"},
         }},
        {optimization_guide::features::kGetAIPageContentMainFrameTimeoutEnabled,
         {{"timeout", "30s"}}}};
    std::vector<base::test::FeatureRef> disabled_features;

    if (use_tracked_elements()) {
      enabled_features.push_back(
          {blink::features::kAIPageContentTrackedElementsPassword, {}});
    } else {
      disabled_features.push_back(
          blink::features::kAIPageContentTrackedElementsPassword);
    }

    features_.InitWithFeaturesAndParameters(enabled_features,
                                            disabled_features);
  }

  ~SensitivePaymentRedactionMultiSourcePageContextFetcherBrowserTest()
      override = default;

  void SetUp() override {
    EnablePixelOutput();
    MultiSourcePageContextFetcherBrowserTest::SetUp();
  }

  bool use_tracked_elements() const { return GetParam(); }

 private:
  base::test::ScopedFeatureList features_;
};

INSTANTIATE_TEST_SUITE_P(
    ,
    SensitivePaymentRedactionMultiSourcePageContextFetcherBrowserTest,
    testing::Bool(),
    [](const testing::TestParamInfo<bool>& info) {
      return info.param ? "PasswordTrackedElementsEnabled"
                        : "PasswordTrackedElementsDisabled";
    });

IN_PROC_BROWSER_TEST_P(
    SensitivePaymentRedactionMultiSourcePageContextFetcherBrowserTest,
    BasicRedaction) {
  base::HistogramTester histograms;
  ASSERT_NO_FATAL_FAILURE(NavigateToURLAndWaitForAutofillForms(
      GetURL(kHostA, "/optimization_guide/credit_card.html")));

  base::test::TestFuture<FetchPageContextResultCallbackArg> future;

  FetchPageContextOptions options;
  options.annotated_page_content_options =
      optimization_guide::DefaultAIPageContentOptions(true);
  options.screenshot_options = ScreenshotOptions::ViewportOnly(
      /*paint_preview_options=*/std::nullopt,
      /*screenshot_collection_options=*/std::nullopt);
  options.screenshot_options->set_redaction_color_for_testing(SkColors::kRed);
  FetchPageContext(*web_contents(), options, nullptr, future.GetCallback());

  ASSERT_OK_AND_ASSIGN(std::unique_ptr<FetchPageContextResult> result,
                       future.Take());

  ASSERT_TRUE(result);
  ASSERT_TRUE(result->screenshot_result.has_value());

  ScreenshotResult& screenshot = result->screenshot_result.value();
  EXPECT_FALSE(screenshot.dimensions.IsZero());
  ASSERT_GT(screenshot.screenshot_data.size(), 0u);
  ASSERT_EQ(screenshot.mime_type, "image/jpeg");

  SkBitmap bitmap = gfx::JPEGCodec::Decode(screenshot.screenshot_data);

  EXPECT_FALSE(bitmap.isNull());
  EXPECT_FALSE(bitmap.empty());
  // cc-number at (0, 0) size 100x100.
  EXPECT_THAT(bitmap.getColor(10, 10),
              IsColorWithinTolerance(SK_ColorRED, 0x20));
  // cc-exp at (0, 110) size 100x100.
  EXPECT_THAT(bitmap.getColor(10, 120),
              IsColorWithinTolerance(SK_ColorRED, 0x20));
  histograms.ExpectUniqueSample("Glic.PageContextFetcher.ScreenshotRedacted",
                                true, 1);
}

IN_PROC_BROWSER_TEST_P(
    SensitivePaymentRedactionMultiSourcePageContextFetcherBrowserTest,
    DownscaledScreenshotRedaction) {
  base::HistogramTester histograms;
  ASSERT_NO_FATAL_FAILURE(NavigateToURLAndWaitForAutofillForms(
      GetURL(kHostA, "/optimization_guide/credit_card.html")));

  base::test::TestFuture<FetchPageContextResultCallbackArg> future;

  ScreenshotOptions::ScreenshotCollectionOptions collection_options;
  collection_options.max_width = 150;
  collection_options.max_height = 150;

  FetchPageContextOptions options;
  options.annotated_page_content_options =
      optimization_guide::DefaultAIPageContentOptions(true);
  options.screenshot_options = ScreenshotOptions::ViewportOnly(
      /*paint_preview_options=*/std::nullopt,
      /*screenshot_collection_options=*/collection_options);
  options.screenshot_options->set_redaction_color_for_testing(SkColors::kRed);
  FetchPageContext(*web_contents(), options, nullptr, future.GetCallback());

  ASSERT_OK_AND_ASSIGN(std::unique_ptr<FetchPageContextResult> result,
                       future.Take());

  ASSERT_TRUE(result);
  ASSERT_TRUE(result->screenshot_result.has_value());

  ScreenshotResult& screenshot = result->screenshot_result.value();
  EXPECT_FALSE(screenshot.dimensions.IsZero());
  ASSERT_GT(screenshot.screenshot_data.size(), 0u);
  ASSERT_EQ(screenshot.mime_type, "image/jpeg");

  SkBitmap bitmap = gfx::JPEGCodec::Decode(screenshot.screenshot_data);

  EXPECT_FALSE(bitmap.isNull());
  EXPECT_FALSE(bitmap.empty());
  EXPECT_LE(bitmap.width(), 150);
  EXPECT_LE(bitmap.height(), 150);
  // cc-number at (0, 0) size 100x100 scaled down.
  EXPECT_THAT(bitmap.getColor(5, 5), IsColorWithinTolerance(SK_ColorRED, 0x20));
  EXPECT_THAT(bitmap.getColor(50, 50),
              testing::Not(IsColorWithinTolerance(SK_ColorRED, 0x20)));
  histograms.ExpectUniqueSample("Glic.PageContextFetcher.ScreenshotRedacted",
                                true, 1);
}

// TODO(crbug.com/486721643): Flaky on multiple platforms
IN_PROC_BROWSER_TEST_P(
    SensitivePaymentRedactionMultiSourcePageContextFetcherBrowserTest,
    DISABLED_BasicRedactionInIframe) {
  base::HistogramTester histograms;
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(),
      GetURL(kHostA,
             "/optimization_guide/credit_card_in_iframe.html?domain=/"
             "cross-site/b.test/")));

  // Wait for main frame layout/render.
  {
    base::test::TestFuture<bool> future;
    web_contents()
        ->GetPrimaryMainFrame()
        ->GetRenderWidgetHost()
        ->InsertVisualStateCallback(future.GetCallback());
    ASSERT_TRUE(future.Wait()) << "Timeout waiting for syncing with renderer";
  }

  // Wait for cross-site subframe layout/render.
  {
    base::test::TestFuture<bool> sub_future;
    GetSubframe()->GetRenderWidgetHost()->InsertVisualStateCallback(
        sub_future.GetCallback());
    ASSERT_TRUE(sub_future.Wait());
  }

  base::test::TestFuture<FetchPageContextResultCallbackArg> future;

  FetchPageContextOptions options;
  options.annotated_page_content_options =
      optimization_guide::DefaultAIPageContentOptions(true);
  options.screenshot_options = ScreenshotOptions::ViewportOnly(
      /*paint_preview_options=*/std::nullopt,
      /*screenshot_collection_options=*/std::nullopt);
  options.screenshot_options->set_redaction_color_for_testing(SkColors::kRed);
  FetchPageContext(*web_contents(), options, nullptr, future.GetCallback());

  ASSERT_OK_AND_ASSIGN(std::unique_ptr<FetchPageContextResult> result,
                       future.Take());

  ASSERT_TRUE(result);
  ASSERT_TRUE(result->screenshot_result.has_value());

  ScreenshotResult& screenshot = result->screenshot_result.value();
  EXPECT_FALSE(screenshot.dimensions.IsZero());
  ASSERT_GT(screenshot.screenshot_data.size(), 0u);
  ASSERT_EQ(screenshot.mime_type, "image/jpeg");

  SkBitmap bitmap = gfx::JPEGCodec::Decode(screenshot.screenshot_data);

  EXPECT_FALSE(bitmap.isNull());
  EXPECT_FALSE(bitmap.empty());
  // cc-number
  EXPECT_THAT(bitmap.getColor(120, 120),
              IsColorWithinTolerance(SK_ColorRED, 0x20));
  // cc-exp
  EXPECT_THAT(bitmap.getColor(120, 240),
              IsColorWithinTolerance(SK_ColorRED, 0x20));
  histograms.ExpectUniqueSample("Glic.PageContextFetcher.ScreenshotRedacted",
                                true, 1);
}

IN_PROC_BROWSER_TEST_P(
    SensitivePaymentRedactionMultiSourcePageContextFetcherBrowserTest,
    RedactionWhenScreenshotReceivedFirst) {
  base::HistogramTester histograms;
  ASSERT_NO_FATAL_FAILURE(NavigateToURLAndWaitForAutofillForms(
      GetURL(kHostA, "/optimization_guide/credit_card.html")));

  optimization_guide::NoResponseAIPageContentAgent interceptor(
      web_contents()->GetPrimaryMainFrame());

  base::test::TestFuture<FetchPageContextResultCallbackArg> future;
  FetchPageContextOptions options;
  options.annotated_page_content_options =
      optimization_guide::DefaultAIPageContentOptions(true);
  options.screenshot_options = ScreenshotOptions::ViewportOnly(
      /*paint_preview_options=*/std::nullopt,
      /*screenshot_collection_options=*/std::nullopt);
  options.screenshot_options->set_redaction_color_for_testing(SkColors::kRed);
  FetchPageContext(*web_contents(), options, nullptr, future.GetCallback());

  // Wait until the screenshot is received.
  ASSERT_TRUE(base::test::RunUntil([&] {
    return histograms.GetTotalSum("Glic.PageContextFetcher.GetScreenshot") > 0;
  }));

  EXPECT_FALSE(future.IsReady());

  interceptor.Respond();

  ASSERT_OK_AND_ASSIGN(std::unique_ptr<FetchPageContextResult> result,
                       future.Take());

  ASSERT_TRUE(result);
  ASSERT_TRUE(result->screenshot_result.has_value());

  ScreenshotResult& screenshot = result->screenshot_result.value();
  EXPECT_FALSE(screenshot.dimensions.IsZero());
  ASSERT_GT(screenshot.screenshot_data.size(), 0u);
  ASSERT_EQ(screenshot.mime_type, "image/jpeg");

  SkBitmap bitmap = gfx::JPEGCodec::Decode(screenshot.screenshot_data);

  EXPECT_FALSE(bitmap.isNull());
  EXPECT_FALSE(bitmap.empty());
  // cc-number at (0, 0) size 100x100.
  EXPECT_THAT(bitmap.getColor(10, 10),
              IsColorWithinTolerance(SK_ColorRED, 0x20));
  // cc-exp at (0, 110) size 100x100.
  EXPECT_THAT(bitmap.getColor(10, 120),
              IsColorWithinTolerance(SK_ColorRED, 0x20));
  histograms.ExpectUniqueSample("Glic.PageContextFetcher.ScreenshotRedacted",
                                true, 1);
}

IN_PROC_BROWSER_TEST_F(MultiSourcePageContextFetcherBrowserTest,
                       TakesScreenshot_PngWithDimensions) {
  base::HistogramTester histograms;
  GURL url = embedded_https_test_server().GetURL("/empty.html");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url));

  SetBackground(web_contents()->GetPrimaryMainFrame(), "red");

  base::test::TestFuture<FetchPageContextResultCallbackArg> future;

  FetchPageContextOptions options;
  ScreenshotOptions::ScreenshotCollectionOptions collection_options;
  collection_options.screenshot_image_format =
      ScreenshotOptions::ScreenshotImageFormat::kPng;
  collection_options.max_width = 500;
  collection_options.max_height = 500;

  options.screenshot_options = ScreenshotOptions::ViewportOnly(
      /*paint_preview_options=*/std::nullopt, collection_options);
  FetchPageContext(*web_contents(), options, nullptr, future.GetCallback());

  ASSERT_OK_AND_ASSIGN(std::unique_ptr<FetchPageContextResult> result,
                       future.Take());

  ASSERT_TRUE(result);
  ASSERT_TRUE(result->screenshot_result.has_value());

  ScreenshotResult& screenshot = result->screenshot_result.value();

  EXPECT_FALSE(screenshot.dimensions.IsZero());
  EXPECT_LE(screenshot.dimensions.width(), 500);
  EXPECT_LE(screenshot.dimensions.height(), 500);
  ASSERT_GT(screenshot.screenshot_data.size(), 0u);
  ASSERT_EQ(screenshot.mime_type, "image/png");

  SkBitmap bitmap = gfx::PNGCodec::Decode(screenshot.screenshot_data);
  EXPECT_FALSE(bitmap.isNull());
  EXPECT_FALSE(bitmap.empty());
  histograms.ExpectUniqueSample("Glic.PageContextFetcher.ScreenshotRedacted",
                                false, 1);
}

class ElementCSSRedactionMultiSourcePageContextFetcherBrowserTest
    : public MultiSourcePageContextFetcherBrowserTest,
      public testing::WithParamInterface<bool> {
 public:
  ElementCSSRedactionMultiSourcePageContextFetcherBrowserTest() {
    std::vector<base::test::FeatureRefAndParams> enabled_features{
        {kGlicScreenshotPasswordRedaction, {}},
        // Effectively disables timeouts.
        {kGlicTabScreenshotExperiment,
         {
             {"screenshot_timeout_ms", "30s"},
         }},
        {optimization_guide::features::kGetAIPageContentMainFrameTimeoutEnabled,
         {{"timeout", "30s"}}},
        {blink::features::kAIPageContentElementCSSRedaction, {}}};
    std::vector<base::test::FeatureRef> disabled_features;

    if (use_tracked_elements()) {
      enabled_features.push_back(
          {blink::features::kAIPageContentTrackedElementsPassword, {}});
    } else {
      disabled_features.push_back(
          blink::features::kAIPageContentTrackedElementsPassword);
    }

    features_.InitWithFeaturesAndParameters(enabled_features,
                                            disabled_features);
  }

  ~ElementCSSRedactionMultiSourcePageContextFetcherBrowserTest() override =
      default;

  void SetUp() override {
    EnablePixelOutput();
    MultiSourcePageContextFetcherBrowserTest::SetUp();
  }

  bool use_tracked_elements() const { return GetParam(); }

 private:
  base::test::ScopedFeatureList features_;
};

INSTANTIATE_TEST_SUITE_P(
    ,
    ElementCSSRedactionMultiSourcePageContextFetcherBrowserTest,
    testing::Bool(),
    [](const testing::TestParamInfo<bool>& info) {
      return info.param ? "PasswordTrackedElementsEnabled"
                        : "PasswordTrackedElementsDisabled";
    });

IN_PROC_BROWSER_TEST_P(
    ElementCSSRedactionMultiSourcePageContextFetcherBrowserTest,
    BasicRedaction) {
  base::HistogramTester histograms;
  ASSERT_NO_FATAL_FAILURE(NavigateToURLAndWaitForCopyableView(GetURL(
      kHostA, "/optimization_guide/div_with_webkit_text_security.html")));

  base::test::TestFuture<FetchPageContextResultCallbackArg> future;

  FetchPageContextOptions options;
  options.annotated_page_content_options =
      optimization_guide::DefaultAIPageContentOptions(true);
  options.screenshot_options = ScreenshotOptions::ViewportOnly(
      /*paint_preview_options=*/std::nullopt,
      /*screenshot_collection_options=*/std::nullopt);
  options.screenshot_options->set_redaction_color_for_testing(SkColors::kRed);
  FetchPageContext(*web_contents(), options, nullptr, future.GetCallback());

  ASSERT_OK_AND_ASSIGN(std::unique_ptr<FetchPageContextResult> result,
                       future.Take());

  ASSERT_TRUE(result);
  ASSERT_TRUE(result->screenshot_result.has_value());

  ScreenshotResult& screenshot = result->screenshot_result.value();
  SkBitmap bitmap = gfx::JPEGCodec::Decode(screenshot.screenshot_data);

  EXPECT_FALSE(bitmap.isNull());
  EXPECT_FALSE(bitmap.empty());
  EXPECT_THAT(bitmap.getColor(10, 10),
              IsColorWithinTolerance(SK_ColorRED, 0x20));
  histograms.ExpectUniqueSample("Glic.PageContextFetcher.ScreenshotRedacted",
                                true, 1);
}

IN_PROC_BROWSER_TEST_P(
    ElementCSSRedactionMultiSourcePageContextFetcherBrowserTest,
    DownscaledScreenshotRedaction) {
  base::HistogramTester histograms;
  ASSERT_NO_FATAL_FAILURE(NavigateToURLAndWaitForCopyableView(GetURL(
      kHostA, "/optimization_guide/div_with_webkit_text_security.html")));

  base::test::TestFuture<FetchPageContextResultCallbackArg> future;

  ScreenshotOptions::ScreenshotCollectionOptions collection_options;
  collection_options.max_width = 150;
  collection_options.max_height = 150;

  FetchPageContextOptions options;
  options.annotated_page_content_options =
      optimization_guide::DefaultAIPageContentOptions(true);
  options.screenshot_options = ScreenshotOptions::ViewportOnly(
      /*paint_preview_options=*/std::nullopt,
      /*screenshot_collection_options=*/collection_options);
  options.screenshot_options->set_redaction_color_for_testing(SkColors::kRed);
  FetchPageContext(*web_contents(), options, nullptr, future.GetCallback());

  ASSERT_OK_AND_ASSIGN(std::unique_ptr<FetchPageContextResult> result,
                       future.Take());

  ASSERT_TRUE(result);
  ASSERT_TRUE(result->screenshot_result.has_value());

  ScreenshotResult& screenshot = result->screenshot_result.value();
  SkBitmap bitmap = gfx::JPEGCodec::Decode(screenshot.screenshot_data);

  EXPECT_FALSE(bitmap.isNull());
  EXPECT_FALSE(bitmap.empty());
  EXPECT_LE(bitmap.width(), 150);
  EXPECT_LE(bitmap.height(), 150);
  EXPECT_THAT(bitmap.getColor(5, 5), IsColorWithinTolerance(SK_ColorRED, 0x20));
  EXPECT_THAT(bitmap.getColor(50, 50),
              testing::Not(IsColorWithinTolerance(SK_ColorRED, 0x20)));
  histograms.ExpectUniqueSample("Glic.PageContextFetcher.ScreenshotRedacted",
                                true, 1);
}

class IframeInfoMultiSourcePageContextFetcherBrowserTest
    : public MultiSourcePageContextFetcherBrowserTest {
 public:
  IframeInfoMultiSourcePageContextFetcherBrowserTest() {
    std::vector<base::test::FeatureRefAndParams> enabled_features{
        // Effectively disables timeouts.
        {kGlicTabScreenshotExperiment,
         {
             {"screenshot_timeout_ms", "30s"},
         }},
        {optimization_guide::features::kGetAIPageContentMainFrameTimeoutEnabled,
         {{"timeout", "30s"}}},
        // Enable blink element tracking and APC iframe info.
        {blink::features::kAIPageContentTrackedElementsIframe, {}}};
    features_.InitWithFeaturesAndParameters(enabled_features,
                                            /*disabled_features=*/{});
  }

  ~IframeInfoMultiSourcePageContextFetcherBrowserTest() override = default;

  void SetUp() override {
    EnablePixelOutput();
    MultiSourcePageContextFetcherBrowserTest::SetUp();
  }

 private:
  base::test::ScopedFeatureList features_;
};

IN_PROC_BROWSER_TEST_F(IframeInfoMultiSourcePageContextFetcherBrowserTest,
                       TakesScreenshot_AddsIframeInfoToAPC) {
  GURL top_frame_url = GetURL(kHostA, "/iframe.html");
  GURL iframe_url = GetURL(kHostB);
  url::Origin iframe_origin = url::Origin::Create(iframe_url);

  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), top_frame_url));
  ASSERT_TRUE(content::NavigateIframeToURL(web_contents(), "test", iframe_url));

  // Set the iframe's size and position.
  ASSERT_TRUE(content::ExecJs(web_contents(),
                              "const iframe = document.getElementById('test');"
                              "iframe.style.position = 'absolute';"
                              "iframe.style.left = '20px';"
                              "iframe.style.top = '10px';"
                              "iframe.style.width = '300px';"
                              "iframe.style.height = '200px';"));

  // Wait for main frame layout/render.
  {
    base::test::TestFuture<bool> future;
    web_contents()
        ->GetPrimaryMainFrame()
        ->GetRenderWidgetHost()
        ->InsertVisualStateCallback(future.GetCallback());
    ASSERT_TRUE(future.Wait()) << "Timeout waiting for syncing with renderer";
  }

  // Wait for cross-site subframe layout/render.
  {
    base::test::TestFuture<bool> sub_future;
    GetSubframe()->GetRenderWidgetHost()->InsertVisualStateCallback(
        sub_future.GetCallback());
    ASSERT_TRUE(sub_future.Wait());
  }

  // Ensure the compositor has caught up with the current web contents.
  content::WaitForCopyableViewInWebContents(web_contents());

  FetchPageContextOptions options;
  options.screenshot_options = ScreenshotOptions::ViewportOnly(
      /*paint_preview_options=*/std::nullopt,
      /*screenshot_collection_options=*/std::nullopt);
  options.annotated_page_content_options =
      optimization_guide::ActionableAIPageContentOptions(true);

  base::test::TestFuture<FetchPageContextResultCallbackArg> future;
  FetchPageContext(*web_contents(), options, nullptr, future.GetCallback());

  ASSERT_OK_AND_ASSIGN(std::unique_ptr<FetchPageContextResult> result,
                       future.Take());

  ASSERT_TRUE(result);
  ASSERT_TRUE(result->annotated_page_content_result.has_value());

  content::RenderWidgetHostView* view =
      web_contents()->GetRenderWidgetHostView();
  ASSERT_TRUE(view);
  gfx::Size expected_screenshot_size = gfx::ScaleToRoundedSize(
      view->GetViewBounds().size(), view->GetDeviceScaleFactor());

  const optimization_guide::proto::ScreenshotInfo& screenshot_info =
      result->annotated_page_content_result->proto
          .gemini_in_chrome_page_metadata()
          .screenshot_info();
  EXPECT_TRUE(screenshot_info.has_screenshot_size());
  EXPECT_EQ(screenshot_info.screenshot_size().width(),
            expected_screenshot_size.width());
  EXPECT_EQ(screenshot_info.screenshot_size().height(),
            expected_screenshot_size.height());

  // Verify that the iframe info has url, origin, and bounding box data.
  const auto& iframe_info = screenshot_info.iframe_info();
  ASSERT_EQ(iframe_info.size(), 1);
  EXPECT_EQ(iframe_info[0].url(), iframe_url.spec());
  EXPECT_EQ(iframe_info[0].security_origin().value(),
            iframe_origin.Serialize());
  EXPECT_EQ(iframe_info[0].bounding_box().x(), 20);
  EXPECT_EQ(iframe_info[0].bounding_box().y(), 10);
  // The iframe is 300x200, but the bounding box is 304x204 due to the border.
  EXPECT_EQ(iframe_info[0].bounding_box().width(), 304);
  EXPECT_EQ(iframe_info[0].bounding_box().height(), 204);
  EXPECT_TRUE(iframe_info[0].bounding_box().is_screenshot_relative());

  ASSERT_TRUE(result->screenshot_info.has_value());
  EXPECT_THAT(
      result->screenshot_info.value(),
      base::test::EqualsProto(result->annotated_page_content_result->proto
                                  .gemini_in_chrome_page_metadata()
                                  .screenshot_info()));
}

IN_PROC_BROWSER_TEST_F(
    IframeInfoMultiSourcePageContextFetcherBrowserTest,
    TakesScreenshot_AddsIframeInfoToAPC_IframeHasNoBorderAndLowOpacity) {
  GURL top_frame_url = GetURL(kHostA, "/iframe.html");
  GURL iframe_url = GetURL(kHostB);
  url::Origin iframe_origin = url::Origin::Create(iframe_url);

  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), top_frame_url));
  ASSERT_TRUE(content::NavigateIframeToURL(web_contents(), "test", iframe_url));

  // Set the iframe's size and position.
  ASSERT_TRUE(content::ExecJs(web_contents(),
                              "const iframe = document.getElementById('test');"
                              "iframe.style.position = 'absolute';"
                              "iframe.style.left = '20px';"
                              "iframe.style.top = '10px';"
                              "iframe.style.width = '300px';"
                              "iframe.style.height = '200px';"
                              "iframe.style.borderStyle = 'none';"
                              "iframe.style.borderWidth = '0';"
                              "iframe.style.opacity = '0.9';"));

  // Wait for main frame layout/render.
  {
    base::test::TestFuture<bool> future;
    web_contents()
        ->GetPrimaryMainFrame()
        ->GetRenderWidgetHost()
        ->InsertVisualStateCallback(future.GetCallback());
    ASSERT_TRUE(future.Wait()) << "Timeout waiting for syncing with renderer";
  }

  // Wait for cross-site subframe layout/render.
  {
    base::test::TestFuture<bool> sub_future;
    GetSubframe()->GetRenderWidgetHost()->InsertVisualStateCallback(
        sub_future.GetCallback());
    ASSERT_TRUE(sub_future.Wait());
  }

  // Ensure the compositor has caught up with the current web contents.
  content::WaitForCopyableViewInWebContents(web_contents());

  FetchPageContextOptions options;
  options.screenshot_options = ScreenshotOptions::ViewportOnly(
      /*paint_preview_options=*/std::nullopt,
      /*screenshot_collection_options=*/std::nullopt);
  options.annotated_page_content_options =
      optimization_guide::ActionableAIPageContentOptions(true);

  base::test::TestFuture<FetchPageContextResultCallbackArg> future;
  FetchPageContext(*web_contents(), options, nullptr, future.GetCallback());

  ASSERT_OK_AND_ASSIGN(std::unique_ptr<FetchPageContextResult> result,
                       future.Take());

  ASSERT_TRUE(result);
  ASSERT_TRUE(result->annotated_page_content_result.has_value());

  const auto& iframe_info = result->annotated_page_content_result->proto
                                .gemini_in_chrome_page_metadata()
                                .screenshot_info()
                                .iframe_info();

  // Verify that the iframe info has url, origin, and bounding box data.
  ASSERT_EQ(iframe_info.size(), 1);
  EXPECT_EQ(iframe_info[0].url(), iframe_url.spec());
  EXPECT_EQ(iframe_info[0].security_origin().value(),
            iframe_origin.Serialize());
  EXPECT_EQ(iframe_info[0].bounding_box().x(), 20);
  EXPECT_EQ(iframe_info[0].bounding_box().y(), 10);
  EXPECT_EQ(iframe_info[0].bounding_box().width(), 300);
  EXPECT_EQ(iframe_info[0].bounding_box().height(), 200);

  ASSERT_TRUE(result->screenshot_info.has_value());
  EXPECT_THAT(
      result->screenshot_info.value(),
      base::test::EqualsProto(result->annotated_page_content_result->proto
                                  .gemini_in_chrome_page_metadata()
                                  .screenshot_info()));
}

class OtpRedactionMultiSourcePageContextFetcherBrowserTest
    : public MultiSourcePageContextFetcherBrowserTest {
 public:
  OtpRedactionMultiSourcePageContextFetcherBrowserTest() {
    std::vector<base::test::FeatureRefAndParams> enabled_features{
        {optimization_guide::features::
             kAnnotatedPageContentWithAutofillAnnotations,
         {}},
        {optimization_guide::features::
             kAnnotatedPageContentAutofillOtpRedactions,
         {}},
        {kGlicTabScreenshotExperiment,
         {
             {"screenshot_timeout_ms", "30s"},
         }},
        {optimization_guide::features::kGetAIPageContentMainFrameTimeoutEnabled,
         {{"timeout", "30s"}}}};
    features_.InitWithFeaturesAndParameters(enabled_features,
                                            /*disabled_features=*/{});
  }

  ~OtpRedactionMultiSourcePageContextFetcherBrowserTest() override = default;

  void SetUp() override {
    EnablePixelOutput();
    MultiSourcePageContextFetcherBrowserTest::SetUp();
  }

 private:
  base::test::ScopedFeatureList features_;
};

IN_PROC_BROWSER_TEST_F(OtpRedactionMultiSourcePageContextFetcherBrowserTest,
                       BasicRedaction) {
  base::HistogramTester histograms;
  ASSERT_NO_FATAL_FAILURE(NavigateToURLAndWaitForAutofillForms(
      GetURL(kHostA, "/optimization_guide/otp_redaction.html")));

  base::test::TestFuture<FetchPageContextResultCallbackArg> future;

  FetchPageContextOptions options;
  options.annotated_page_content_options =
      optimization_guide::DefaultAIPageContentOptions(true);
  options.screenshot_options = ScreenshotOptions::ViewportOnly(
      /*paint_preview_options=*/std::nullopt,
      /*screenshot_collection_options=*/std::nullopt);
  options.screenshot_options->set_redaction_color_for_testing(SkColors::kRed);
  FetchPageContext(*web_contents(), options, nullptr, future.GetCallback());

  ASSERT_OK_AND_ASSIGN(std::unique_ptr<FetchPageContextResult> result,
                       future.Take());

  ASSERT_TRUE(result);
  ASSERT_TRUE(result->screenshot_result.has_value());

  ScreenshotResult& screenshot = result->screenshot_result.value();
  EXPECT_FALSE(screenshot.dimensions.IsZero());
  ASSERT_GT(screenshot.screenshot_data.size(), 0u);
  ASSERT_EQ(screenshot.mime_type, "image/jpeg");

  SkBitmap bitmap = gfx::JPEGCodec::Decode(screenshot.screenshot_data);
  EXPECT_FALSE(bitmap.isNull());
  EXPECT_FALSE(bitmap.empty());

  // The OTP input field is styled absolute at left: 40px, top: 40px, width:
  // 220px, height: 48px. So (150, 64) is well inside the redaction region.
  EXPECT_THAT(bitmap.getColor(150, 64),
              IsColorWithinTolerance(SK_ColorRED, 0x20));

  histograms.ExpectUniqueSample("Glic.PageContextFetcher.ScreenshotRedacted",
                                true, 1);
}

// Regression test for crbug.com/593895757. Verifies OTP redaction still maps
// accurately when the input's LayoutObject is re-attached without PrePaint
// running before synchronous default-mode APC extraction.
IN_PROC_BROWSER_TEST_F(OtpRedactionMultiSourcePageContextFetcherBrowserTest,
                       RedactionAfterLayoutObjectReattach) {
  base::HistogramTester histograms;
  ASSERT_NO_FATAL_FAILURE(NavigateToURLAndWaitForAutofillForms(
      GetURL(kHostA, "/optimization_guide/otp_redaction.html")));

  // Re-attach the OTP input's LayoutObject in place after each frame so the
  // document stays layout-dirty without pre-paint when synchronous APC
  // extraction runs.
  ASSERT_TRUE(content::ExecJs(web_contents(), R"JS(
    (() => {
      window.__stopReattach = false;
      const otp = document.getElementById('otp');
      const ch = new MessageChannel();
      const reattach = () => {
        if (window.__stopReattach) return;
        otp.style.display = 'none';
        otp.offsetTop;
        otp.style.display = 'block';
      };
      ch.port1.onmessage = reattach;
      const tick = () => {
        if (window.__stopReattach) return;
        ch.port2.postMessage(0);
        requestAnimationFrame(tick);
      };
      reattach();
      requestAnimationFrame(tick);
    })();
  )JS"));

  base::ScopedClosureRunner stop_reattach(base::BindOnce(
      [](content::WebContents* contents) {
        std::ignore =
            content::ExecJs(contents, "window.__stopReattach = true;");
      },
      web_contents()));

  base::test::TestFuture<FetchPageContextResultCallbackArg> future;

  FetchPageContextOptions options;
  options.annotated_page_content_options =
      optimization_guide::DefaultAIPageContentOptions(true);
  options.screenshot_options = ScreenshotOptions::ViewportOnly(
      /*paint_preview_options=*/std::nullopt,
      /*screenshot_collection_options=*/std::nullopt);
  options.screenshot_options->set_redaction_color_for_testing(SkColors::kRed);
  FetchPageContext(*web_contents(), options, nullptr, future.GetCallback());

  ASSERT_OK_AND_ASSIGN(std::unique_ptr<FetchPageContextResult> result,
                       future.Take());
  stop_reattach.RunAndReset();

  ASSERT_TRUE(result);
  ASSERT_TRUE(result->screenshot_result.has_value());

  ScreenshotResult& screenshot = *result->screenshot_result;
  EXPECT_FALSE(screenshot.dimensions.IsZero());
  ASSERT_GT(screenshot.screenshot_data.size(), 0u);
  EXPECT_EQ(screenshot.mime_type, "image/jpeg");

  SkBitmap bitmap = gfx::JPEGCodec::Decode(screenshot.screenshot_data);
  ASSERT_FALSE(bitmap.isNull());
  ASSERT_FALSE(bitmap.empty());
  ASSERT_GT(bitmap.width(), 150);
  ASSERT_GT(bitmap.height(), 64);

  // The OTP input field is styled at left: 40px, top: 40px, width: 220px,
  // height: 48px. Verify the redaction box covers the field rather than (0, 0).
  EXPECT_THAT(bitmap.getColor(150, 64),
              IsColorWithinTolerance(SK_ColorRED, 0x20));
  EXPECT_THAT(bitmap.getColor(10, 10),
              IsColorWithinTolerance(SK_ColorWHITE, 0x20));

  histograms.ExpectUniqueSample("Glic.PageContextFetcher.ScreenshotRedacted",
                                true, 1);
}

class HighDsfMultiSourcePageContextFetcherBrowserTest
    : public MultiSourcePageContextFetcherBrowserTest {
 public:
  HighDsfMultiSourcePageContextFetcherBrowserTest() {
    features_.InitAndEnableFeatureWithParameters(
        kGlicTabScreenshotExperiment, {{"screenshot_timeout_ms", "10s"}});
  }

  void SetUpCommandLine(base::CommandLine* command_line) override {
    MultiSourcePageContextFetcherBrowserTest::SetUpCommandLine(command_line);
    command_line->AppendSwitchASCII(switches::kForceDeviceScaleFactor, "2");
  }

 private:
  base::test::ScopedFeatureList features_;
};

IN_PROC_BROWSER_TEST_F(HighDsfMultiSourcePageContextFetcherBrowserTest,
                       ScreenshotSizeRespectsMaxWidthInPixels) {
  GURL url = embedded_https_test_server().GetURL("/empty.html");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url));

  SetBackground(web_contents()->GetPrimaryMainFrame(), "red");
  content::WaitForCopyableViewInWebContents(web_contents());

  content::RenderWidgetHostView* view =
      web_contents()->GetRenderWidgetHostView();
  ASSERT_TRUE(view);
  gfx::Size view_size_dips = view->GetViewBounds().size();
  ASSERT_FALSE(view_size_dips.IsEmpty());

  int expected_width_pixels = view_size_dips.width() * 2;
  int expected_height_pixels = view_size_dips.height() * 2;

  // Set max_width to be between DIP width and physical width.
  int max_width_pixels = (view_size_dips.width() + expected_width_pixels) / 2;

  ScreenshotOptions::ScreenshotCollectionOptions collection_options;
  collection_options.max_width = max_width_pixels;
  collection_options.max_height =
      100000;  // Large value to avoid height limiting

  base::test::TestFuture<FetchPageContextResultCallbackArg> future;
  FetchPageContextOptions options;
  options.screenshot_options = ScreenshotOptions::ViewportOnly(
      /*paint_preview_options=*/std::nullopt, collection_options);

  FetchPageContext(*web_contents(), options, nullptr, future.GetCallback());

  ASSERT_OK_AND_ASSIGN(std::unique_ptr<FetchPageContextResult> result,
                       future.Take());
  ASSERT_TRUE(result);
  ASSERT_TRUE(result->screenshot_result.has_value());

  ScreenshotResult& screenshot = result->screenshot_result.value();
  EXPECT_FALSE(screenshot.dimensions.IsZero());

  SkBitmap bitmap = gfx::JPEGCodec::Decode(screenshot.screenshot_data);
  EXPECT_FALSE(bitmap.isNull());

  int expected_scaled_height =
      expected_height_pixels * max_width_pixels / expected_width_pixels;

  EXPECT_EQ(bitmap.width(), max_width_pixels);
  EXPECT_NEAR(bitmap.height(), expected_scaled_height, 1);
}

#if BUILDFLAG(ENABLE_PDF)
class PdfMultiSourcePageContextFetcherBrowserTest
    : public base::test::WithFeatureOverride,
      public MultiSourcePageContextFetcherBrowserTest {
 public:
  PdfMultiSourcePageContextFetcherBrowserTest()
      : base::test::WithFeatureOverride(kGlicEmbeddedPdfBytesExtraction) {}
};

// The embedded PDF bytes extraction support should not affect the extraction of
// top-level document PDF.
IN_PROC_BROWSER_TEST_P(PdfMultiSourcePageContextFetcherBrowserTest,
                       FetchesTopLevelPdfBytes) {
  base::HistogramTester histograms;
  ASSERT_TRUE(
      ui_test_utils::NavigateToURL(browser(), GetURL(kHostA, "/pdf/test.pdf")));
  ASSERT_TRUE(pdf_extension_test_util::EnsurePDFHasLoaded(web_contents()));

  base::test::TestFuture<FetchPageContextResultCallbackArg> future;
  FetchPageContextOptions options;
  options.pdf_options.emplace(PdfOptions::Format::kBytes,
                              /*size_limit=*/1024 * 1024);

  FetchPageContext(*web_contents(), options, nullptr, future.GetCallback());

  ASSERT_OK_AND_ASSIGN(std::unique_ptr<FetchPageContextResult> result,
                       future.Take());
  ASSERT_TRUE(result);
  ASSERT_TRUE(result->pdf_result.has_value());
  const auto* pdf_bytes =
      std::get_if<std::vector<uint8_t>>(&result->pdf_result->data);
  ASSERT_TRUE(pdf_bytes);
  ASSERT_GT(pdf_bytes->size(), 0u);
  EXPECT_FALSE(result->pdf_result->size_exceeded);

  // The extraction request is on a top-level document PDF.
  histograms.ExpectUniqueSample(kPdfContentsRequestedHistogram,
                                PdfRequestStates::kPdfMainDoc_PdfFound, 1);

  // The extraction metrics are recorded to the top-level PDF variants only.
  histograms.ExpectTotalCount(kPdfBytesTopLevelLatencyHistogram, 1);
  histograms.ExpectTotalCount(kPdfBytesTopLevelSizeHistogram, 1);
  histograms.ExpectUniqueSample(kPdfBytesTopLevelSizeLimitExceededHistogram,
                                false, 1);
  histograms.ExpectTotalCount(kPdfBytesEmbeddedLatencyHistogram, 0);
  histograms.ExpectTotalCount(kPdfBytesEmbeddedSizeHistogram, 0);
  histograms.ExpectTotalCount(kPdfBytesEmbeddedSizeLimitExceededHistogram, 0);
}

// When feature is enabled, embedded PDF bytes are also extracted.
IN_PROC_BROWSER_TEST_P(PdfMultiSourcePageContextFetcherBrowserTest,
                       FetchesEmbeddedPdfBytes) {
  base::HistogramTester histograms;
  ASSERT_TRUE(
      ui_test_utils::NavigateToURL(browser(), GetURL(kHostA, "/iframe.html")));

  // Embeds a cross-origin PDF. This is for verifying the result PDF document
  // origin is actually the origin of the embedded PDF, instead of the top-level
  // page origin.
  ASSERT_TRUE(content::NavigateIframeToURL(web_contents(), /*iframe_id=*/"test",
                                           GetURL(kHostB, "/pdf/test.pdf")));
  content::RenderFrameHost* pdf_frame =
      content::ChildFrameAt(web_contents()->GetPrimaryMainFrame(), 0);
  ASSERT_TRUE(pdf_frame);
  ASSERT_TRUE(pdf_extension_test_util::EnsurePDFHasLoaded(pdf_frame));

  base::test::TestFuture<FetchPageContextResultCallbackArg> future;
  FetchPageContextOptions options;
  options.pdf_options.emplace(PdfOptions::Format::kBytes,
                              /*size_limit=*/1024 * 1024);

  FetchPageContext(*web_contents(), options, nullptr, future.GetCallback());

  ASSERT_OK_AND_ASSIGN(std::unique_ptr<FetchPageContextResult> result,
                       future.Take());
  ASSERT_TRUE(result);

  if (IsParamFeatureEnabled()) {
    ASSERT_TRUE(result->pdf_result.has_value());
    EXPECT_EQ(result->pdf_result->origin, url::Origin::Create(GetURL(kHostB)));
    const auto* pdf_bytes =
        std::get_if<std::vector<uint8_t>>(&result->pdf_result->data);
    ASSERT_TRUE(pdf_bytes);
    ASSERT_GT(pdf_bytes->size(), 0u);
    EXPECT_FALSE(result->pdf_result->size_exceeded);

    // When feature is enabled, `PageContextFetcher` searches and extracts
    // embedded PDF in the page.
    histograms.ExpectUniqueSample(kPdfContentsRequestedHistogram,
                                  PdfRequestStates::kNonPdfMainDoc_PdfFound, 1);

    // The extraction metrics are recorded to the embedded PDF variants only.
    histograms.ExpectTotalCount(kPdfBytesEmbeddedLatencyHistogram, 1);
    histograms.ExpectTotalCount(kPdfBytesEmbeddedSizeHistogram, 1);
    histograms.ExpectUniqueSample(kPdfBytesEmbeddedSizeLimitExceededHistogram,
                                  false, 1);
    histograms.ExpectTotalCount(kPdfBytesTopLevelLatencyHistogram, 0);
    histograms.ExpectTotalCount(kPdfBytesTopLevelSizeHistogram, 0);
    histograms.ExpectTotalCount(kPdfBytesTopLevelSizeLimitExceededHistogram, 0);
  } else {
    // When feature is disabled, the extraction is not attempted because it is
    // restricted to top-level PDF only.
    EXPECT_FALSE(result->pdf_result.has_value());

    histograms.ExpectUniqueSample(kPdfContentsRequestedHistogram,
                                  PdfRequestStates::kNonPdfMainDoc_PdfNotFound,
                                  1);

    // No extraction took place, so no extraction metrics are recorded.
    histograms.ExpectTotalCount(kPdfBytesEmbeddedLatencyHistogram, 0);
    histograms.ExpectTotalCount(kPdfBytesEmbeddedSizeHistogram, 0);
    histograms.ExpectTotalCount(kPdfBytesEmbeddedSizeLimitExceededHistogram, 0);
    histograms.ExpectTotalCount(kPdfBytesTopLevelLatencyHistogram, 0);
    histograms.ExpectTotalCount(kPdfBytesTopLevelSizeHistogram, 0);
    histograms.ExpectTotalCount(kPdfBytesTopLevelSizeLimitExceededHistogram, 0);
  }
}

// When there are multiple embedded PDFs, the extraction should prefer the one
// that is in viewport.
IN_PROC_BROWSER_TEST_P(PdfMultiSourcePageContextFetcherBrowserTest,
                       FetchesEmbeddedPdfBytesMultipleCandidates) {
  base::HistogramTester histograms;
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), GetURL(kHostA, "/pdf/two_embedded_pdfs.html")));
  content::RenderFrameHost* top_pdf_frame =
      content::ChildFrameAt(web_contents()->GetPrimaryMainFrame(), 0);
  content::RenderFrameHost* bottom_pdf_frame =
      content::ChildFrameAt(web_contents()->GetPrimaryMainFrame(), 1);
  ASSERT_TRUE(top_pdf_frame);
  ASSERT_TRUE(bottom_pdf_frame);
  ASSERT_TRUE(pdf_extension_test_util::EnsurePDFHasLoaded(top_pdf_frame));

  // Initially the extraction candidate should be top PDF as it is in viewport
  // while the bottom one is out of viewport.
  pdf::PDFDocumentHelper* top_candidate =
      GetPDFExtractionCandidateForTesting(*web_contents());
  ASSERT_TRUE(top_candidate);
  const content::GlobalRenderFrameHostId top_candidate_id =
      top_candidate->render_frame_host().GetGlobalId();

  // There is a very large space between the top PDF and the bottom PDF. When
  // page is opened, only the top PDF is in viewport. Scroll to the bottom of
  // the page so that the top PDF is out of viewport while the bottom PDF is in
  // viewport.
  ASSERT_TRUE(content::ExecJs(
      web_contents(), "window.scrollTo(0, document.body.scrollHeight);"));
  ASSERT_TRUE(pdf_extension_test_util::EnsurePDFHasLoaded(bottom_pdf_frame));

  // Wait until the window is scrolled to the bottom, so that the bottom PDF is
  // in viewport and becomes the extraction candidate.
  ASSERT_TRUE(base::test::RunUntil([&]() {
    pdf::PDFDocumentHelper* candidate =
        GetPDFExtractionCandidateForTesting(*web_contents());
    return candidate &&
           candidate->render_frame_host().GetGlobalId() != top_candidate_id;
  }));

  base::test::TestFuture<FetchPageContextResultCallbackArg> future;
  FetchPageContextOptions options;
  options.pdf_options.emplace(PdfOptions::Format::kBytes,
                              /*size_limit=*/1024 * 1024);

  FetchPageContext(*web_contents(), options, nullptr, future.GetCallback());

  ASSERT_OK_AND_ASSIGN(std::unique_ptr<FetchPageContextResult> result,
                       future.Take());
  ASSERT_TRUE(result);

  if (IsParamFeatureEnabled()) {
    ASSERT_TRUE(result->pdf_result.has_value());
    const auto* pdf_bytes =
        std::get_if<std::vector<uint8_t>>(&result->pdf_result->data);
    ASSERT_TRUE(pdf_bytes);

    // The bottom PDF is extracted because it is in viewport, which has a much
    // smaller size: 2376 bytes than the top one: 9500 bytes.
    ASSERT_GT(pdf_bytes->size(), 0u);
    ASSERT_LT(pdf_bytes->size(), 3000u);
    EXPECT_FALSE(result->pdf_result->size_exceeded);

    // When feature is enabled, `PageContextFetcher` searches and extracts
    // embedded PDF in the page.
    histograms.ExpectUniqueSample(kPdfContentsRequestedHistogram,
                                  PdfRequestStates::kNonPdfMainDoc_PdfFound, 1);
  } else {
    // When feature is disabled, the extraction is not attempted because it is
    // restricted to top-level PDF only.
    EXPECT_FALSE(result->pdf_result.has_value());

    histograms.ExpectUniqueSample(kPdfContentsRequestedHistogram,
                                  PdfRequestStates::kNonPdfMainDoc_PdfNotFound,
                                  1);
  }
}

// When there is no in-viewport embedded PDF, the out-of-viewport one should be
// extracted.
IN_PROC_BROWSER_TEST_P(PdfMultiSourcePageContextFetcherBrowserTest,
                       FetchesEmbeddedPdfBytesOutOfViewportPDF) {
  base::HistogramTester histograms;
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), GetURL(kHostA, "/pdf/out_of_viewport_embedded_pdf.html")));

  // The page has an embedded PDF with a very large space on top of it, so it is
  // out of viewport.
  content::RenderFrameHost* pdf_frame =
      content::ChildFrameAt(web_contents()->GetPrimaryMainFrame(), 0);
  ASSERT_TRUE(pdf_frame);

  // Since the PDF stays out-of-viewport the entire time, it never starts to
  // load. Use `EnsurePDFHasLoadedWithOptions` to force the PDF to load, which
  // simulates the scenario where user scrolls down so that the PDF loads, but
  // later scrolls away so that the PDF is out-of-viewport. Such PDF should
  // still be extracted.
  // Note: `wait_for_hit_test_data` is set to false, otherwise
  // `EnsurePDFHasLoadedWithOptions` will time out.
  pdf_extension_test_util::EnsurePDFHasLoadedOptions pdf_loaded_options{
      .wait_for_hit_test_data = false};
  ASSERT_TRUE(pdf_extension_test_util::EnsurePDFHasLoadedWithOptions(
      pdf_frame, pdf_loaded_options));

  base::test::TestFuture<FetchPageContextResultCallbackArg> future;
  FetchPageContextOptions options;
  options.pdf_options.emplace(PdfOptions::Format::kBytes,
                              /*size_limit=*/1024 * 1024);

  FetchPageContext(*web_contents(), options, nullptr, future.GetCallback());

  ASSERT_OK_AND_ASSIGN(std::unique_ptr<FetchPageContextResult> result,
                       future.Take());
  ASSERT_TRUE(result);

  if (IsParamFeatureEnabled()) {
    ASSERT_TRUE(result->pdf_result.has_value());
    const auto* pdf_bytes =
        std::get_if<std::vector<uint8_t>>(&result->pdf_result->data);
    ASSERT_TRUE(pdf_bytes);

    // The out-of-viewport PDF should be extracted.
    ASSERT_GT(pdf_bytes->size(), 0u);
    EXPECT_FALSE(result->pdf_result->size_exceeded);

    // When feature is enabled, `PageContextFetcher` searches and extracts
    // embedded PDF in the page.
    histograms.ExpectUniqueSample(kPdfContentsRequestedHistogram,
                                  PdfRequestStates::kNonPdfMainDoc_PdfFound, 1);
  } else {
    // When feature is disabled, the extraction is not attempted because it is
    // restricted to top-level PDF only.
    EXPECT_FALSE(result->pdf_result.has_value());

    histograms.ExpectUniqueSample(kPdfContentsRequestedHistogram,
                                  PdfRequestStates::kNonPdfMainDoc_PdfNotFound,
                                  1);
  }
}

IN_PROC_BROWSER_TEST_P(PdfMultiSourcePageContextFetcherBrowserTest,
                       PageWithoutPdf) {
  base::HistogramTester histograms;
  // This page does not contain any PDF.
  ASSERT_TRUE(
      ui_test_utils::NavigateToURL(browser(), GetURL(kHostA, "/iframe.html")));

  base::test::TestFuture<FetchPageContextResultCallbackArg> future;
  FetchPageContextOptions options;
  options.pdf_options.emplace(PdfOptions::Format::kBytes,
                              /*size_limit=*/1024 * 1024);

  FetchPageContext(*web_contents(), options, nullptr, future.GetCallback());

  ASSERT_OK_AND_ASSIGN(std::unique_ptr<FetchPageContextResult> result,
                       future.Take());
  ASSERT_TRUE(result);

  // No extraction should take place since there is no PDF.
  ASSERT_FALSE(result->pdf_result.has_value());

  // Histogram records a sample that this is not a top-level document PDF, and
  // there is also no embedded PDF found.
  histograms.ExpectUniqueSample(kPdfContentsRequestedHistogram,
                                PdfRequestStates::kNonPdfMainDoc_PdfNotFound,
                                1);
}

INSTANTIATE_FEATURE_OVERRIDE_TEST_SUITE(
    PdfMultiSourcePageContextFetcherBrowserTest);

#endif  // BUILDFLAG(ENABLE_PDF)

}  // namespace page_content_annotations
