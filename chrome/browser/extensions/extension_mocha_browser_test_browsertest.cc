// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/extensions/extension_mocha_browser_test.h"

#include <string>
#include <string_view>

#include "base/files/file_path.h"
#include "base/path_service.h"
#include "chrome/common/chrome_paths.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "extensions/common/extension.h"
#include "extensions/test/test_extension_dir.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace extensions {

namespace {

using ::testing::HasSubstr;
using ::testing::Not;

// The test extensions live outside the api_test/ directory that
// ExtensionApiTest points `test_data_dir_` at.
base::FilePath GetTestExtensionPath(std::string_view name) {
  return base::PathService::CheckedGet(chrome::DIR_TEST_DATA)
      .AppendASCII("extensions")
      .AppendASCII(name);
}

base::FilePath GetMochaTestExtensionPath() {
  return GetTestExtensionPath("mocha_test");
}

constexpr char kPassingTests[] = "tests.js";
constexpr char kFailingTests[] = "failing_tests.js";

}  // namespace

// Tests of the ExtensionMochaBrowserTest harness itself.
using ExtensionMochaSelfTest = ExtensionMochaBrowserTest;

IN_PROC_BROWSER_TEST_F(ExtensionMochaSelfTest, RunTests) {
  const base::FilePath extension_path = GetMochaTestExtensionPath();
  const Extension* extension = LoadExtensionAsComponent(extension_path);
  ASSERT_TRUE(extension);

  EXPECT_TRUE(RunTestOnExtensionPage(extension->id(), "test.html",
                                     extension_path, kPassingTests,
                                     "mocha.run()"));
}

// Verifies that a failing Mocha test fails the C++ test, and that the failure
// message gives the failing test and its reason but not the passing tests.
IN_PROC_BROWSER_TEST_F(ExtensionMochaSelfTest, ReportsFailures) {
  const base::FilePath extension_path = GetMochaTestExtensionPath();
  const Extension* extension = LoadExtensionAsComponent(extension_path);
  ASSERT_TRUE(extension);

  const testing::AssertionResult result =
      RunTestOnExtensionPage(extension->id(), "test.html", extension_path,
                             kFailingTests, "mocha.run()");

  EXPECT_FALSE(result);
  EXPECT_THAT(result.message(),
              HasSubstr("Mocha tests in /_test_resources/failing_tests.js"));
  EXPECT_THAT(result.message(), HasSubstr("MixedSuite_Fails"));
  EXPECT_THAT(result.message(), HasSubstr("the actual value"));
  EXPECT_THAT(result.message(), Not(HasSubstr("MixedSuite_Passes")));
  EXPECT_THAT(result.message(), Not(HasSubstr("PassingSuite_Passes")));
  EXPECT_THAT(result.message(), Not(HasSubstr("No Mocha tests ran")));
}

// Verifies that a test file which fails to load fails the C++ test at the load
// step. If the load error were swallowed instead, Mocha would run no tests and
// the failure would say so.
IN_PROC_BROWSER_TEST_F(ExtensionMochaSelfTest, ReportsModuleLoadFailures) {
  const base::FilePath extension_path = GetMochaTestExtensionPath();
  const Extension* extension = LoadExtensionAsComponent(extension_path);
  ASSERT_TRUE(extension);

  const testing::AssertionResult result =
      RunTestOnExtensionPage(extension->id(), "test.html", extension_path,
                             "does_not_exist.js", "mocha.run()");

  EXPECT_FALSE(result);
  EXPECT_THAT(result.message(), HasSubstr("does_not_exist.js"));
  EXPECT_THAT(result.message(), Not(HasSubstr("No Mocha tests ran")));
}

// Verifies that a trigger that throws fails the C++ test right away.
IN_PROC_BROWSER_TEST_F(ExtensionMochaSelfTest, ReportsInvalidTrigger) {
  const base::FilePath extension_path = GetMochaTestExtensionPath();
  const Extension* extension = LoadExtensionAsComponent(extension_path);
  ASSERT_TRUE(extension);

  const testing::AssertionResult result =
      RunTestOnExtensionPage(extension->id(), "test.html", extension_path,
                             kPassingTests, "notAFunction()");

  EXPECT_FALSE(result);
  EXPECT_THAT(result.message(), HasSubstr("notAFunction"));
}

// Running all of `failing_tests.js` fails, so succeeding here demonstrates
// that runMochaSuite() excluded the suite containing the failing test.
IN_PROC_BROWSER_TEST_F(ExtensionMochaSelfTest, RunMochaSuite) {
  const base::FilePath extension_path = GetMochaTestExtensionPath();
  const Extension* extension = LoadExtensionAsComponent(extension_path);
  ASSERT_TRUE(extension);

  EXPECT_TRUE(RunTestOnExtensionPage(extension->id(), "test.html",
                                     extension_path, kFailingTests,
                                     "runMochaSuite('PassingSuite')"));
}

// Succeeding here demonstrates that runMochaTest() excluded the failing test
// that lives in the same suite as the selected one.
IN_PROC_BROWSER_TEST_F(ExtensionMochaSelfTest, RunMochaTest) {
  const base::FilePath extension_path = GetMochaTestExtensionPath();
  const Extension* extension = LoadExtensionAsComponent(extension_path);
  ASSERT_TRUE(extension);

  EXPECT_TRUE(RunTestOnExtensionPage(extension->id(), "test.html",
                                     extension_path, kFailingTests,
                                     "runMochaTest('MixedSuite', 'Passes')"));
}

// Verifies that a trigger that selects no tests fails, so that a typo in a
// suite name can't make a test pass without running anything.
IN_PROC_BROWSER_TEST_F(ExtensionMochaSelfTest, FailsWhenFilterMatchesNoTests) {
  const base::FilePath extension_path = GetMochaTestExtensionPath();
  const Extension* extension = LoadExtensionAsComponent(extension_path);
  ASSERT_TRUE(extension);

  const testing::AssertionResult result =
      RunTestOnExtensionPage(extension->id(), "test.html", extension_path,
                             kFailingTests, "runMochaSuite('NoSuchSuite')");

  EXPECT_FALSE(result);
  EXPECT_THAT(result.message(), HasSubstr("No Mocha tests ran"));
  EXPECT_THAT(result.message(), HasSubstr("runMochaSuite('NoSuchSuite')"));
}

IN_PROC_BROWSER_TEST_F(ExtensionMochaSelfTest, FailsForMissingPage) {
  const base::FilePath extension_path = GetMochaTestExtensionPath();
  const Extension* extension = LoadExtensionAsComponent(extension_path);
  ASSERT_TRUE(extension);

  const testing::AssertionResult result =
      RunTestOnExtensionPage(extension->id(), "missing.html", extension_path,
                             kPassingTests, "mocha.run()");

  EXPECT_FALSE(result);
  EXPECT_THAT(result.message(), HasSubstr("missing.html"));
}

IN_PROC_BROWSER_TEST_F(ExtensionMochaSelfTest, FailsForInvalidPagePath) {
  const base::FilePath extension_path = GetMochaTestExtensionPath();
  const Extension* extension = LoadExtensionAsComponent(extension_path);
  ASSERT_TRUE(extension);

  const testing::AssertionResult result =
      RunTestOnExtensionPage(extension->id(), "https://example.com/test.html",
                             extension_path, kPassingTests, "mocha.run()");

  EXPECT_FALSE(result);
  EXPECT_THAT(result.message(), HasSubstr("Invalid extension page path"));
}

IN_PROC_BROWSER_TEST_F(ExtensionMochaSelfTest, FailsForUnknownExtension) {
  const testing::AssertionResult result = RunTestOnExtensionPage(
      std::string(32, 'a'), "test.html", GetMochaTestExtensionPath(),
      kPassingTests, "mocha.run()");

  EXPECT_FALSE(result);
  EXPECT_THAT(result.message(), HasSubstr("not found or not enabled"));
}

// The harness imports Mocha and the test file with root-relative paths, so
// tests also run on pages in subdirectories of the extension.
IN_PROC_BROWSER_TEST_F(ExtensionMochaSelfTest, RunTestsOnNestedPage) {
  const base::FilePath extension_path = GetMochaTestExtensionPath();
  const Extension* extension = LoadExtensionAsComponent(extension_path);
  ASSERT_TRUE(extension);

  EXPECT_TRUE(RunTestOnExtensionPage(extension->id(), "nested/test.html",
                                     extension_path, kPassingTests,
                                     "mocha.run()"));
}

// Test files in subdirectories of the test directory can import their
// siblings.
IN_PROC_BROWSER_TEST_F(ExtensionMochaSelfTest, RunNestedTestFile) {
  const base::FilePath extension_path = GetMochaTestExtensionPath();
  const Extension* extension = LoadExtensionAsComponent(extension_path);
  ASSERT_TRUE(extension);

  EXPECT_TRUE(RunTestOnExtensionPage(extension->id(), "test.html",
                                     extension_path, "nested/nested_tests.js",
                                     "mocha.run()"));
}

// Mocha, its adapter and the test file are served from the extension's own
// origin, so tests also run in an extension whose CSP only allows its own
// scripts. This one isn't a component extension and can't use
// chrome://webui-test.
IN_PROC_BROWSER_TEST_F(ExtensionMochaSelfTest, RunTestsWithDefaultCsp) {
  const base::FilePath extension_path =
      GetTestExtensionPath("mocha_test_default_csp");
  const Extension* extension = LoadExtension(extension_path);
  ASSERT_TRUE(extension);

  EXPECT_TRUE(RunTestOnExtensionPage(extension->id(), "test.html",
                                     extension_path, "default_csp_tests.js",
                                     "mocha.run()"));
}

// Verifies that TestExtensionDir (which lives in a temp directory outside the
// source tree) works with ExtensionMochaBrowserTest.
IN_PROC_BROWSER_TEST_F(ExtensionMochaSelfTest, RunTestsInTestExtensionDir) {
  TestExtensionDir test_dir;
  test_dir.WriteManifest(R"({
    "name": "Temp Mocha Test",
    "version": "1.0",
    "manifest_version": 3
  })");
  test_dir.WriteFile(FILE_PATH_LITERAL("test.html"),
                     "<!doctype html><html><body></body></html>");
  test_dir.WriteFile(FILE_PATH_LITERAL("temp_tests.js"), R"(
    suite('TempExtensionSuite', () => {
      test('Passes', () => {
        if (!chrome.runtime || !chrome.runtime.id) {
          throw new Error('Expected chrome.runtime.id');
        }
      });
    });
  )");

  const Extension* extension = LoadExtension(test_dir.UnpackedPath());
  ASSERT_TRUE(extension);

  EXPECT_TRUE(RunTestOnExtensionPage(extension->id(), "test.html",
                                     test_dir.UnpackedPath(), "temp_tests.js",
                                     "mocha.run()"));
}

IN_PROC_BROWSER_TEST_F(ExtensionMochaSelfTest, RunTestsInIframe) {
  const base::FilePath extension_path = GetMochaTestExtensionPath();
  const Extension* extension = LoadExtensionAsComponent(extension_path);
  ASSERT_TRUE(extension);

  SetUpMochaTestProtocolHandler(extension_path);

  // Navigate to the host page, which embeds the test page in an iframe.
  ASSERT_TRUE(NavigateToExtensionPage(extension->id(), "host.html"));
  content::RenderFrameHost* main_frame =
      GetActiveWebContents()->GetPrimaryMainFrame();
  content::RenderFrameHost* iframe = content::ChildFrameAt(main_frame, 0);
  ASSERT_TRUE(iframe);
  EXPECT_EQ(extension->GetResourceURL("test.html"),
            iframe->GetLastCommittedURL());

  EXPECT_TRUE(RunMochaTestsInFrame(iframe, kPassingTests, "mocha.run()"));

  // The host page is also an extension page, so check that the tests ran in
  // the iframe and not in the host page.
  EXPECT_EQ("undefined", content::EvalJs(main_frame, "typeof mocha"));
}

IN_PROC_BROWSER_TEST_F(ExtensionMochaSelfTest, RunTestsInCrossOriginIframe) {
  ASSERT_TRUE(embedded_test_server()->Start());

  const base::FilePath extension_path = GetMochaTestExtensionPath();
  const Extension* extension = LoadExtensionAsComponent(extension_path);
  ASSERT_TRUE(extension);

  SetUpMochaTestProtocolHandler(extension_path);

  // Embed the extension's test page in an iframe on a web page.
  content::WebContents* web_contents = GetActiveWebContents();
  ASSERT_TRUE(NavigateToURL(
      web_contents, embedded_test_server()->GetURL("/iframe_blank.html")));
  const GURL test_page_url = extension->GetResourceURL("test.html");
  ASSERT_TRUE(
      content::NavigateIframeToURL(web_contents, "test", test_page_url));

  content::RenderFrameHost* main_frame = web_contents->GetPrimaryMainFrame();
  content::RenderFrameHost* iframe = content::ChildFrameAt(main_frame, 0);
  ASSERT_TRUE(iframe);
  EXPECT_EQ(test_page_url, iframe->GetLastCommittedURL());
  EXPECT_NE(main_frame->GetLastCommittedOrigin(),
            iframe->GetLastCommittedOrigin());
  EXPECT_TRUE(iframe->IsCrossProcessSubframe());

  EXPECT_TRUE(RunMochaTestsInFrame(iframe, kPassingTests, "mocha.run()"));
}

}  // namespace extensions
