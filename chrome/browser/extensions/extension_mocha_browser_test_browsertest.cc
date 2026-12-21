// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/extensions/extension_mocha_browser_test.h"

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/command_line.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/memory/raw_ref.h"
#include "base/path_service.h"
#include "base/threading/thread_restrictions.h"
#include "chrome/common/chrome_paths.h"
#include "chrome/test/base/test_switches.h"
#include "chrome/test/base/web_ui_mocha_browser_test.h"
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

using ::testing::ElementsAre;
using ::testing::HasSubstr;
using ::testing::IsEmpty;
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

// Captures what would have been reported to ResultDB, so that tests can assert
// on it without inspecting the XML output. Installing one also keeps expected
// failures out of the real results.
class RecordingSubTestReporter : public SubTestReporter {
 public:
  // The name a Mocha test was reported under, and why it failed, if it did.
  using Entry = std::pair<std::string, std::optional<std::string>>;

  // `entries` must be non-null and outlive this reporter.
  explicit RecordingSubTestReporter(std::vector<Entry>* entries)
      : entries_(raw_ref<std::vector<Entry>>::from_ptr(entries)) {}

  // SubTestReporter:
  void Report(std::string_view name,
              testing::TimeInMillis elapsed_time,
              std::optional<std::string_view> failure_message) const override {
    std::optional<std::string> failure;
    if (failure_message.has_value()) {
      failure.emplace(*failure_message);
    }
    entries_->emplace_back(std::string(name), std::move(failure));
  }

 private:
  const raw_ref<std::vector<Entry>> entries_;
};

using Entry = RecordingSubTestReporter::Entry;

}  // namespace

// Tests of the ExtensionMochaBrowserTest harness itself.
using ExtensionMochaSelfTest = ExtensionMochaBrowserTest;

IN_PROC_BROWSER_TEST_F(ExtensionMochaSelfTest, RunTests) {
  const base::FilePath extension_path = GetMochaTestExtensionPath();
  const Extension* extension = LoadExtensionAsComponent(extension_path);
  ASSERT_TRUE(extension);

  std::vector<Entry> reported;
  SetSubTestReporterForTesting(
      std::make_unique<RecordingSubTestReporter>(&reported));

  EXPECT_TRUE(RunTestOnExtensionPage(extension->id(), "test.html",
                                     extension_path, kPassingTests,
                                     "mocha.run()"));
  SetSubTestReporterForTesting(nullptr);

  // Each Mocha test is reported individually, under a name safe to use as a
  // GTest identifier.
  EXPECT_THAT(
      reported,
      ElementsAre(
          Entry("ExtensionMochaTest_AssertionHelpers", std::nullopt),
          Entry("ExtensionMochaTest_TestUtilHelpers", std::nullopt),
          Entry("ExtensionMochaTest_ExtensionApiAccess", std::nullopt)));
}

// Verifies that reporting can be turned off and back on. Turning it off is
// needed by tests that deliberately run failing Mocha tests so their failures
// aren't recorded as real ones.
IN_PROC_BROWSER_TEST_F(ExtensionMochaSelfTest, SubTestReportingCanBeDisabled) {
  TestExtensionDir test_dir;
  test_dir.WriteManifest(R"({
    "name": "Overlong Name Test",
    "version": "1.0",
    "manifest_version": 3
  })");
  test_dir.WriteFile(FILE_PATH_LITERAL("test.html"),
                     "<!doctype html><html><body></body></html>");
  test_dir.WriteFile(FILE_PATH_LITERAL("long_name_tests.js"), R"(
    suite('LongNameSuite', () => {
      test('a'.repeat(520), () => {});
    });
  )");

  const Extension* extension = LoadExtension(test_dir.UnpackedPath());
  ASSERT_TRUE(extension);

  // With reporting disabled, the >512-byte identifier check is skipped.
  SetSubTestResultReportingEnabled(false);
  EXPECT_TRUE(RunTestOnExtensionPage(extension->id(), "test.html",
                                     test_dir.UnpackedPath(),
                                     "long_name_tests.js", "mocha.run()"));

  // Re-enabling reporting restores the identifier check.
  SetSubTestResultReportingEnabled(true);
  const testing::AssertionResult result = RunTestOnExtensionPage(
      extension->id(), "test.html", test_dir.UnpackedPath(),
      "long_name_tests.js", "mocha.run()");
  EXPECT_FALSE(result);
  EXPECT_THAT(result.message(), HasSubstr("Test name too long"));
}

// Verifies that if any Mocha test identifier exceeds ResultDB's 512-byte limit,
// the run fails and no partial sub-test results are reported.
IN_PROC_BROWSER_TEST_F(ExtensionMochaSelfTest, FailsForOverlongTestName) {
  TestExtensionDir test_dir;
  test_dir.WriteManifest(R"({
    "name": "Overlong Name Test",
    "version": "1.0",
    "manifest_version": 3
  })");
  test_dir.WriteFile(FILE_PATH_LITERAL("test.html"),
                     "<!doctype html><html><body></body></html>");
  test_dir.WriteFile(FILE_PATH_LITERAL("long_name_tests.js"), R"(
    suite('LongNameSuite', () => {
      test('ShortTest', () => {});
      test('a'.repeat(520), () => {});
    });
  )");

  const Extension* extension = LoadExtension(test_dir.UnpackedPath());
  ASSERT_TRUE(extension);

  std::vector<Entry> reported;
  SetSubTestReporterForTesting(
      std::make_unique<RecordingSubTestReporter>(&reported));

  const testing::AssertionResult result = RunTestOnExtensionPage(
      extension->id(), "test.html", test_dir.UnpackedPath(),
      "long_name_tests.js", "mocha.run()");
  SetSubTestReporterForTesting(nullptr);

  EXPECT_FALSE(result);
  EXPECT_THAT(result.message(), HasSubstr("Test name too long"));
  EXPECT_THAT(reported, IsEmpty());
}

// Verifies that a failing Mocha test fails the C++ test, and that the failure
// message gives the failing test and its reason but not the passing tests.
IN_PROC_BROWSER_TEST_F(ExtensionMochaSelfTest, ReportsFailures) {
  const base::FilePath extension_path = GetMochaTestExtensionPath();
  const Extension* extension = LoadExtensionAsComponent(extension_path);
  ASSERT_TRUE(extension);

  // These Mocha failures are expected, so keep them out of the real results
  // while still checking what would have been reported.
  std::vector<Entry> reported;
  SetSubTestReporterForTesting(
      std::make_unique<RecordingSubTestReporter>(&reported));

  const testing::AssertionResult result =
      RunTestOnExtensionPage(extension->id(), "test.html", extension_path,
                             kFailingTests, "mocha.run()");
  SetSubTestReporterForTesting(nullptr);

  EXPECT_FALSE(result);
  EXPECT_THAT(result.message(),
              HasSubstr("Mocha tests in /_test_resources/failing_tests.js"));
  EXPECT_THAT(result.message(), HasSubstr("MixedSuite_Fails"));
  EXPECT_THAT(result.message(), HasSubstr("the actual value"));
  EXPECT_THAT(result.message(), Not(HasSubstr("MixedSuite_Passes")));
  EXPECT_THAT(result.message(), Not(HasSubstr("PassingSuite_Passes")));
  EXPECT_THAT(result.message(), Not(HasSubstr("No Mocha tests ran")));

  // Failures are reported along with the passes, each with its reason.
  ASSERT_EQ(3u, reported.size());
  EXPECT_EQ(Entry("PassingSuite_Passes", std::nullopt), reported[0]);
  EXPECT_EQ(Entry("MixedSuite_Passes", std::nullopt), reported[1]);
  EXPECT_EQ("MixedSuite_Fails", reported[2].first);
  ASSERT_TRUE(reported[2].second.has_value());
  EXPECT_THAT(reported[2].second.value(), HasSubstr("the actual value"));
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

// Verifies that the harness collects JavaScript code coverage when the
// --devtools-code-coverage switch is set.
class ExtensionMochaCoverageTest : public ExtensionMochaBrowserTest {
 public:
  // ExtensionMochaBrowserTest:
  void SetUpCommandLine(base::CommandLine* command_line) override {
    ASSERT_TRUE(coverage_dir_.CreateUniqueTempDir());
    command_line->AppendSwitchPath(::switches::kDevtoolsCodeCoverage,
                                   coverage_dir_.GetPath());
    ExtensionMochaBrowserTest::SetUpCommandLine(command_line);
  }

  void TearDownOnMainThread() override {
    ExtensionMochaBrowserTest::TearDownOnMainThread();
    if (expect_coverage_files_) {
      base::ScopedAllowBlockingForTesting allow_blocking;
      // The coverage directory gets "scripts" and "tests" subdirectories.
      const base::FilePath js_coverage_dir =
          coverage_dir_.GetPath().AppendASCII("webui_javascript_code_coverage");
      EXPECT_FALSE(
          base::IsDirectoryEmpty(js_coverage_dir.AppendASCII("scripts")));
      EXPECT_FALSE(
          base::IsDirectoryEmpty(js_coverage_dir.AppendASCII("tests")));
    }
  }

 protected:
  base::ScopedTempDir coverage_dir_;
  bool expect_coverage_files_ = false;
};

IN_PROC_BROWSER_TEST_F(ExtensionMochaCoverageTest, CollectsCoverage) {
  {
    base::ScopedAllowBlockingForTesting allow_blocking;
    ASSERT_TRUE(base::IsDirectoryEmpty(coverage_dir_.GetPath()));
  }
  expect_coverage_files_ = true;

  const base::FilePath extension_path = GetMochaTestExtensionPath();
  const Extension* extension = LoadExtensionAsComponent(extension_path);
  ASSERT_TRUE(extension);

  EXPECT_TRUE(RunTestOnExtensionPage(extension->id(), "test.html",
                                     extension_path, kPassingTests,
                                     "mocha.run()"));
}

// Verifies that an early failure before Mocha completes still detaches the
// coverage observer cleanly during teardown.
IN_PROC_BROWSER_TEST_F(ExtensionMochaCoverageTest, CleansUpOnEarlyFailure) {
  const base::FilePath extension_path = GetMochaTestExtensionPath();
  const Extension* extension = LoadExtensionAsComponent(extension_path);
  ASSERT_TRUE(extension);

  EXPECT_FALSE(RunTestOnExtensionPage(extension->id(), "test.html",
                                      extension_path, "does_not_exist.js",
                                      "mocha.run()"));
}

}  // namespace extensions
