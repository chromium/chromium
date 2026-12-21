// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <string>
#include <string_view>

#include "base/command_line.h"
#include "base/strings/stringprintf.h"
#include "components/content_extraction/core/test/annotated_page_content_extraction_js_test_suite.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/content_browser_test.h"
#include "content/shell/browser/shell.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/display/display_switches.h"
#include "url/gurl.h"

namespace content_extraction::test {
namespace {

class AnnotatedPageContentExtractionJsBrowserTest
    : public content::ContentBrowserTest,
      public testing::WithParamInterface<
          AnnotatedPageContentExtractionJsTestCase>,
      public AnnotatedPageContentExtractionJsTestDriver {
 public:
  AnnotatedPageContentExtractionJsBrowserTest() = default;
  ~AnnotatedPageContentExtractionJsBrowserTest() override = default;

  void SetUpCommandLine(base::CommandLine* command_line) override {
    content::ContentBrowserTest::SetUpCommandLine(command_line);
    command_line->AppendSwitchASCII(switches::kForceDeviceScaleFactor, "1.0");
  }

  void SetUpOnMainThread() override {
    content::ContentBrowserTest::SetUpOnMainThread();
    ASSERT_TRUE(StartAnnotatedPageContentTestServers(servers_));
  }

 protected:
  content::WebContents* web_contents() { return shell()->web_contents(); }

  testing::AssertionResult NavigateAndInject(const GURL& url) override {
    if (!content::NavigateToURL(web_contents(), url)) {
      return testing::AssertionFailure() << "Failed to navigate to " << url;
    }
    std::string load_module_script = base::StringPrintf(
        R"js(
          new Promise((resolve, reject) => {
            const script = document.createElement('script');
            script.type = 'module';
            script.src = '%s';
            script.onload = () => {
              script.remove();
              if (window.__apcExtractorTest) {
                resolve(true);
              } else {
                reject(new Error('window.__apcExtractorTest not initialized'));
              }
            };
            script.onerror = () => {
              script.remove();
              reject(new Error('Failed to load APC test ES module'));
            };
            (document.head || document.documentElement).appendChild(script);
          });
        )js",
        std::string(kApcTestModuleEntryUrl).c_str());
    content::EvalJsResult eval_result =
        content::EvalJs(web_contents(), load_module_script);
    if (!eval_result.is_ok()) {
      return testing::AssertionFailure() << "Failed to load APC test module: "
                                         << eval_result.ExtractError();
    }
    return testing::AssertionSuccess();
  }

  testing::AssertionResult ExecJs(std::string_view script) override {
    return content::ExecJs(web_contents(), script);
  }

  testing::AssertionResult EvalJsString(std::string_view script,
                                        std::string& out) override {
    content::EvalJsResult eval_result = content::EvalJs(web_contents(), script);
    if (!eval_result.is_ok()) {
      return testing::AssertionFailure() << eval_result.ExtractError();
    }
    if (!eval_result.is_string()) {
      return testing::AssertionFailure()
             << "Expected string result from JS evaluation, got: "
             << eval_result;
    }
    out = eval_result.ExtractString();
    return testing::AssertionSuccess();
  }

  testing::AssertionResult EvalJsInt(std::string_view script,
                                     int& out) override {
    content::EvalJsResult eval_result = content::EvalJs(web_contents(), script);
    if (!eval_result.is_ok()) {
      return testing::AssertionFailure() << eval_result.ExtractError();
    }
    if (!eval_result.is_int()) {
      return testing::AssertionFailure()
             << "Expected int result from JS evaluation, got: " << eval_result;
    }
    out = eval_result.ExtractInt();
    return testing::AssertionSuccess();
  }

  GURL GetPrimaryUrl(std::string_view relative_url) const override {
    return servers_.primary_server->GetURL(relative_url);
  }

  GURL GetCrossOriginUrl(std::string_view relative_url) const override {
    return servers_.cross_origin_server->GetURL(relative_url);
  }

 private:
  AnnotatedPageContentExtractionJsTestServers servers_;
};

IN_PROC_BROWSER_TEST_P(AnnotatedPageContentExtractionJsBrowserTest, Run) {
  GetParam().run(*this);
}

INSTANTIATE_TEST_SUITE_P(
    All,
    AnnotatedPageContentExtractionJsBrowserTest,
    testing::ValuesIn(GetAnnotatedPageContentExtractionJsTestCases()),
    AnnotatedPageContentExtractionJsTestCaseName);

}  // namespace
}  // namespace content_extraction::test
