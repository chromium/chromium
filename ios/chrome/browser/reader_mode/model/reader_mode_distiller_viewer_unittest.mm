// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/reader_mode/model/reader_mode_distiller_viewer.h"

#import <memory>
#import <optional>
#import <string>
#import <string_view>

#import "base/test/bind.h"
#import "base/test/ios/wait_util.h"
#import "components/prefs/pref_service.h"
#import "components/web_distiller/core/distiller.h"
#import "components/web_distiller/core/distiller_page.h"
#import "components/web_distiller/core/mojom/distilled_page_prefs.mojom.h"
#import "components/web_distiller/core/proto/distilled_article.pb.h"
#import "components/web_distiller/core/viewer.h"
#import "ios/chrome/browser/reader_mode/model/reader_mode_distiller_page.h"
#import "ios/chrome/browser/web_distiller/model/distiller_service.h"
#import "ios/chrome/test/ios_chrome_test_with_web_state.h"
#import "ios/web/public/test/web_state_test_util.h"
#import "ios/web/public/web_state.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/gtest_mac.h"
#import "url/gurl.h"

namespace {

constexpr char kTestArticleUrl[] = "https://example.com/article";
constexpr char kTestArticleTitle[] = "Article Title";
constexpr char kTestCspNonce[] = "secret_nonce_12345678";

// Minimal `DistillerService` that ignores `DistillPage()` requests so tests can
// invoke `ReaderModeDistillerViewer::OnArticleReady()` directly.
class NoOpDistillerService : public DistillerService {
 public:
  explicit NoOpDistillerService(PrefService* pref_service)
      : DistillerService(nullptr, pref_service) {}
  ~NoOpDistillerService() override = default;

  // DistillerService:
  void DistillPage(const GURL& url,
                   std::unique_ptr<web_distiller::DistillerPage> distiller_page,
                   web_distiller::Distiller::DistillationFinishedCallback
                       finished_cb) override {}
};

// Arguments received by `ReaderModeDistillerViewer`'s completion callback.
struct DistillationCallbackResult {
  GURL url;
  std::string html;
  std::string title;
  std::string csp_nonce;
};

// Creates a `ReaderModeDistillerViewer`, triggers `OnArticleReady()` with
// `article_html` (empty to simulate an empty distillation result), destroys the
// viewer synchronously inside the completion callback, and returns copies of
// the callback arguments read after destruction.
std::optional<DistillationCallbackResult> CompleteDistillationDestroyingViewer(
    web::WebState* web_state,
    PrefService* pref_service,
    const GURL& article_url,
    std::string_view article_html) {
  NoOpDistillerService distiller_service(pref_service);
  std::optional<DistillationCallbackResult> result;
  std::unique_ptr<ReaderModeDistillerViewer> viewer;
  viewer = std::make_unique<ReaderModeDistillerViewer>(
      web_state, &distiller_service,
      std::make_unique<ReaderModeDistillerPage>(web_state), article_url,
      base::BindLambdaForTesting([&](const GURL& url, const std::string& html,
                                     const std::string& title,
                                     const std::string& csp_nonce) {
        viewer.reset();
        // Copy reference arguments after destroying `viewer` to verify none
        // alias freed viewer members.
        result = DistillationCallbackResult{
            .url = url,
            .html = html,
            .title = title,
            .csp_nonce = csp_nonce,
        };
      }));

  web_distiller::DistilledArticleProto article;
  article.set_title(kTestArticleTitle);
  if (!article_html.empty()) {
    article.add_pages()->set_html(std::string(article_html));
  }
  viewer->OnArticleReady(&article);
  EXPECT_EQ(viewer, nullptr);
  return result;
}

}  // namespace

// Test fixture verifying Content Security Policy enforcement for Reader Mode
// documents committed via WebState::LoadData().
using ReaderModeDistillerViewerTest = IOSChromeTestWithWebState;

// Tests that when Reader Mode HTML is generated with a CSP nonce and loaded via
// WebState::LoadData(), inline event handlers (e.g. onerror) do NOT execute,
// while nonced scripts execute successfully.
TEST_F(ReaderModeDistillerViewerTest,
       TestCspBlocksInlineEventHandlersInLoadData) {
  const GURL article_url(kTestArticleUrl);
  const std::string csp_nonce(kTestCspNonce);

  // Load an initial page so the WebState commits a navigation item and realizes
  // its web view, matching the state when Reader Mode loads data over an
  // article.
  web::test::LoadHtml(@"<html><body>Initial Page</body></html>", article_url,
                      web_state());

  // Generate article template HTML with the CSP nonce.
  std::string html = web_distiller::viewer::GetArticleTemplateHtml(
      web_distiller::mojom::Theme::kLight,
      web_distiller::mojom::FontFamily::kSansSerif, csp_nonce);

  // Embed an inline event handler on an image that fails to load (surviving
  // distillation), an un-nonced script, and a valid nonced script representing
  // the viewer bootstrap script.
  html += "<div id='content'>";
  html += "<img src='data:image/png,malformed' "
          "onerror='window.inlineEventHandlerRan = true'>";
  html += "</div>";
  html += "<script>window.unnoncedScriptRan = true;</script>";
  html += "<script nonce='" + csp_nonce + "'>";
  html += "window.noncedScriptRan = true;";
  html += "</script>";

  NSData* data = [NSData dataWithBytes:html.data() length:html.length()];
  web_state()->LoadData(data, @"text/html", article_url);

  ASSERT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
      base::test::ios::kWaitForPageLoadTimeout, ^bool {
        return !web_state()->IsLoading();
      }));

  // Wait for the nonced script to execute.
  ASSERT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
      base::test::ios::kWaitForJSCompletionTimeout, ^bool {
        id result = web::test::ExecuteJavaScript(
            @"window.noncedScriptRan === true", web_state());
        return [result isEqual:@YES];
      }));

  id nonced_ran = web::test::ExecuteJavaScript(
      @"window.noncedScriptRan === true", web_state());
  EXPECT_NSEQ(@YES, nonced_ran);

  // Verify that the inline event handler was blocked by CSP and did not
  // execute.
  id inline_event_handler_ran = web::test::ExecuteJavaScript(
      @"window.inlineEventHandlerRan === true", web_state());
  EXPECT_NSEQ(@NO, inline_event_handler_ran);

  // Verify that the un-nonced script was blocked by CSP and did not execute.
  id unnonced_ran = web::test::ExecuteJavaScript(
      @"window.unnoncedScriptRan === true", web_state());
  EXPECT_NSEQ(@NO, unnonced_ran);
}

// Tests that without a CSP nonce (the pre-fix condition), inline event
// handlers and un-nonced scripts DO execute, confirming that the CSP is
// responsible for blocking them.
TEST_F(ReaderModeDistillerViewerTest,
       TestInlineEventHandlerExecutesWithoutCsp) {
  const GURL article_url(kTestArticleUrl);

  // Load an initial page so the WebState commits a navigation item and realizes
  // its web view, matching the state when Reader Mode loads data over an
  // article.
  web::test::LoadHtml(@"<html><body>Initial Page</body></html>", article_url,
                      web_state());

  // Generate article template HTML without a CSP nonce.
  std::string html = web_distiller::viewer::GetArticleTemplateHtml(
      web_distiller::mojom::Theme::kLight,
      web_distiller::mojom::FontFamily::kSansSerif,
      /*csp_nonce=*/"");

  html += "<div id='content'>";
  html += "<img src='data:image/png,malformed' "
          "onerror='window.inlineEventHandlerRan = true'>";
  html += "</div>";
  html += "<script>window.unnoncedScriptRan = true;</script>";

  NSData* data = [NSData dataWithBytes:html.data() length:html.length()];
  web_state()->LoadData(data, @"text/html", article_url);

  ASSERT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
      base::test::ios::kWaitForPageLoadTimeout, ^bool {
        return !web_state()->IsLoading();
      }));

  // Wait for the onerror handler to execute.
  ASSERT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
      base::test::ios::kWaitForJSCompletionTimeout, ^bool {
        id result = web::test::ExecuteJavaScript(
            @"window.inlineEventHandlerRan === true", web_state());
        return [result isEqual:@YES];
      }));

  id inline_event_handler_ran = web::test::ExecuteJavaScript(
      @"window.inlineEventHandlerRan === true", web_state());
  EXPECT_NSEQ(@YES, inline_event_handler_ran);

  // Wait for the un-nonced script to execute.
  ASSERT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
      base::test::ios::kWaitForJSCompletionTimeout, ^bool {
        id result = web::test::ExecuteJavaScript(
            @"window.unnoncedScriptRan === true", web_state());
        return [result isEqual:@YES];
      }));

  id unnonced_ran = web::test::ExecuteJavaScript(
      @"window.unnoncedScriptRan === true", web_state());
  EXPECT_NSEQ(@YES, unnonced_ran);
}

// Tests that destroying `ReaderModeDistillerViewer` synchronously from its
// completion callback when distillation succeeds does not access freed state or
// leave callback reference parameters dangling.
TEST_F(ReaderModeDistillerViewerTest,
       TestCallbackDestroyingViewerOnNonEmptyArticle) {
  const GURL article_url(kTestArticleUrl);
  const std::optional<DistillationCallbackResult> result =
      CompleteDistillationDestroyingViewer(web_state(), profile()->GetPrefs(),
                                           article_url, "<p>Article body</p>");
  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(result->url, article_url);
  EXPECT_FALSE(result->html.empty());
  EXPECT_EQ(result->title, kTestArticleTitle);
  EXPECT_FALSE(result->csp_nonce.empty());
  EXPECT_NE(result->html.find(result->csp_nonce), std::string::npos);
}

// Tests that destroying `ReaderModeDistillerViewer` synchronously from its
// completion callback when distillation produces empty content keeps callback
// reference parameters valid.
TEST_F(ReaderModeDistillerViewerTest,
       TestCallbackDestroyingViewerOnEmptyArticle) {
  const GURL article_url(kTestArticleUrl);
  const std::optional<DistillationCallbackResult> result =
      CompleteDistillationDestroyingViewer(web_state(), profile()->GetPrefs(),
                                           article_url, /*article_html=*/"");
  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(result->url, article_url);
  EXPECT_TRUE(result->html.empty());
  EXPECT_TRUE(result->title.empty());
  EXPECT_TRUE(result->csp_nonce.empty());
}
