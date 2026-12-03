// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/web/public/navigation/browser_url_rewriter.h"

#import <memory>
#import <vector>

#import "base/strings/strcat.h"
#import "ios/web/public/test/fakes/fake_web_client.h"
#import "ios/web/public/test/web_test.h"
#import "ios/web/public/web_client.h"
#import "ios/web/test/test_url_constants.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "url/gurl.h"
#import "url/url_constants.h"

namespace web {
namespace {

bool RewriteToJavaScriptAndClaimHandled(GURL* url,
                                        BrowserState* browser_state) {
  *url = GURL("javascript:alert(1)");
  return true;
}

bool MutateToJavaScriptWithoutClaimingHandled(GURL* url,
                                              BrowserState* browser_state) {
  *url = GURL("javascript:alert(2)");
  return false;
}

bool RewriteToHttps(GURL* url, BrowserState* browser_state) {
  *url = GURL("https://rewritten.example/");
  return true;
}

}  // namespace

class BrowserURLRewriterTest : public WebTest {
 protected:
  BrowserURLRewriterTest() : WebTest(std::make_unique<FakeWebClient>()) {}
};

// Tests that `RewriteURLIfNecessary` rewrites `javascript:` URLs to
// `about:blank` and does not unwrap nested `view-source:javascript:` URLs.
TEST_F(BrowserURLRewriterTest, RewritesJavaScriptURLToAboutBlank) {
  GURL js_url("javascript:alert(1)");
  EXPECT_TRUE(BrowserURLRewriter::GetInstance()->RewriteURLIfNecessary(
      &js_url, GetBrowserState()));
  EXPECT_EQ(GURL(url::kAboutBlankURL), js_url);

  const GURL nested_view_source_js("view-source:javascript:alert(1)");
  GURL rewritten_nested = nested_view_source_js;
  EXPECT_FALSE(BrowserURLRewriter::GetInstance()->RewriteURLIfNecessary(
      &rewritten_nested, GetBrowserState()));
  EXPECT_FALSE(rewritten_nested.SchemeIs(url::kJavaScriptScheme));
  EXPECT_EQ(nested_view_source_js, rewritten_nested);
}

// Tests that `HandleViewSource` only unwraps valid `http:` and `https:` URLs,
// so it never unwraps into an app-specific URL.
TEST_F(BrowserURLRewriterTest,
       HandleViewSourceOnlyUnwrapsValidHttpOrHttpsURLs) {
  struct TestCase {
    const char* input;
    bool expected_rewritten;
    const char* expected_output;
  };
  const TestCase cases[] = {
      {"view-source:http://example.com/path?a=b", true,
       "http://example.com/path?a=b"},
      {"view-source:https://example.com/path", true,
       "https://example.com/path"},
      {"view-source:javascript:alert(1)", false,
       "view-source:javascript:alert(1)"},
      {"view-source:data:text/html,<h1>hi</h1>", false,
       "view-source:data:text/html,<h1>hi</h1>"},
      {"view-source:blob:https://example.com/id", false,
       "view-source:blob:https://example.com/id"},
      {"view-source:file:///etc/passwd", false,
       "view-source:file:///etc/passwd"},
      {"view-source:about:blank", false, "view-source:about:blank"},
      {"view-source:view-source:https://example.com/", false,
       "view-source:view-source:https://example.com/"},
      {"view-source:", false, "view-source:"},
  };

  for (const TestCase& test_case : cases) {
    GURL url(test_case.input);
    const bool rewritten =
        BrowserURLRewriter::GetInstance()->RewriteURLIfNecessary(
            &url, GetBrowserState());
    EXPECT_EQ(test_case.expected_rewritten, rewritten) << test_case.input;
    EXPECT_EQ(GURL(test_case.expected_output), url) << test_case.input;
  }

  const std::string app_specific_spec =
      base::StrCat({kTestWebUIScheme, "://test/"});
  ASSERT_TRUE(GetWebClient()->IsAppSpecificURL(GURL(app_specific_spec)));
  const GURL view_source_app_specific(
      base::StrCat({url::kViewSourceScheme, ":", app_specific_spec}));
  GURL rewritten_app_specific = view_source_app_specific;
  EXPECT_FALSE(BrowserURLRewriter::GetInstance()->RewriteURLIfNecessary(
      &rewritten_app_specific, GetBrowserState()));
  EXPECT_EQ(view_source_app_specific, rewritten_app_specific);
}

// Tests that `RewriteURLWithWriters` sanitizes any `javascript:` URL produced
// by registered writers before returning.
TEST_F(BrowserURLRewriterTest, RewriteURLWithWritersSanitizesJavaScriptOutput) {
  GURL url("https://example.com/");
  EXPECT_TRUE(BrowserURLRewriter::RewriteURLWithWriters(
      &url, GetBrowserState(), {&RewriteToJavaScriptAndClaimHandled}));
  EXPECT_EQ(GURL(url::kAboutBlankURL), url);

  GURL mutated_url("https://example.com/");
  EXPECT_TRUE(BrowserURLRewriter::RewriteURLWithWriters(
      &mutated_url, GetBrowserState(),
      {&MutateToJavaScriptWithoutClaimingHandled}));
  EXPECT_EQ(GURL(url::kAboutBlankURL), mutated_url);

  GURL normal_url("https://example.com/");
  EXPECT_TRUE(BrowserURLRewriter::RewriteURLWithWriters(
      &normal_url, GetBrowserState(), {&RewriteToHttps}));
  EXPECT_EQ(GURL("https://rewritten.example/"), normal_url);
}

}  // namespace web
