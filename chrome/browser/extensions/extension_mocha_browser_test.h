// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_EXTENSIONS_EXTENSION_MOCHA_BROWSER_TEST_H_
#define CHROME_BROWSER_EXTENSIONS_EXTENSION_MOCHA_BROWSER_TEST_H_

#include <memory>
#include <string>

#include "chrome/browser/extensions/extension_apitest.h"
#include "extensions/browser/extension_protocols.h"
#include "extensions/common/extension_id.h"

namespace base {
class CommandLine;
class FilePath;
}  // namespace base

class DevToolsAgentCoverageObserver;
class SubTestReporter;

namespace content {
class RenderFrameHost;
}  // namespace content

namespace testing {
class AssertionResult;
}  // namespace testing

namespace extensions {

// Runs Mocha tests on extension pages, as WebUIMochaBrowserTest does for WebUI
// pages.
//
// Inherit from this class and call RunTestOnExtensionPage(), or use
// SetUpMochaTestProtocolHandler() and RunMochaTestsInFrame() to target a
// specific frame.
//
// Mocha, its adapter, and the test's own files are served from the extension's
// origin under "_test_resources/", so they load under any extension CSP. Files
// that aren't in the test's directory are looked up in its build output
// directory and then in that directory's tsc/ subdirectory, so TypeScript tests
// are referenced by the name of their compiled .js file. Generated files must
// be in the `data` of the test target.
//
// Tests in component extensions (e.g. loaded with LoadExtensionAsComponent())
// can import helpers from chrome://webui-test, such as
// `chrome://webui-test/chai_assert.js`, as WebUI tests do. This class appends
// the test-only `switches::kAllowWebUITestInComponentExtensions` switch, which
// adds chrome://webui-test to component extensions' CSP. Helpers that import
// from chrome://resources also need chrome://resources in the CSP, which only
// allowlisted component extensions may use.
//
// Each Mocha test is also reported to ResultDB, so that it shows up in test
// history under the enclosing GTest. Tests that deliberately run failing Mocha
// tests should call SetSubTestResultReportingEnabled(false), so that their
// expected failures aren't recorded as real ones. When the
// --devtools-code-coverage switch is set, JavaScript code coverage is
// collected as well.
class ExtensionMochaBrowserTest : public ExtensionApiTest {
 public:
  ExtensionMochaBrowserTest();
  ExtensionMochaBrowserTest(const ExtensionMochaBrowserTest&) = delete;
  ExtensionMochaBrowserTest& operator=(const ExtensionMochaBrowserTest&) =
      delete;
  ~ExtensionMochaBrowserTest() override;

  // ExtensionApiTest:
  void SetUpCommandLine(base::CommandLine* command_line) override;
  void SetUpOnMainThread() override;
  void TearDownOnMainThread() override;

 protected:
  // Serves test resources requested under "_test_resources/" from
  // `test_dir_root`, in addition to Mocha and its adapter. This replaces the
  // handler installed by ExtensionBrowserTest for the remainder of the test.
  //
  // `test_dir_root`: the absolute path of the directory holding the test file
  //     and its dependencies. It must have no ".." components, e.g.
  //     base::PathService::CheckedGet(chrome::DIR_TEST_DATA)
  //         .AppendASCII("extensions").AppendASCII("my_test"), or
  //     TestExtensionDir::UnpackedPath().
  void SetUpMochaTestProtocolHandler(const base::FilePath& test_dir_root);

  // Navigates the active tab to `relative_page_path` within the given
  // extension.
  [[nodiscard]] testing::AssertionResult NavigateToExtensionPage(
      const ExtensionId& extension_id,
      const std::string& relative_page_path);

  // Loads Mocha, its adapter and `test_file_relative_path` into `frame`, then
  // evaluates `trigger` and waits for the results.
  //
  // `frame`: the non-null frame to run tests in.
  // `test_file_relative_path`: the test file, relative to the `test_dir_root`
  //     passed to SetUpMochaTestProtocolHandler() (e.g. "my_test.js").
  // `trigger`: the JS used to start the tests (e.g. "mocha.run()",
  //     "runMochaSuite('MySuite')" or "runMochaTest('MySuite', 'MyTest')").
  [[nodiscard]] testing::AssertionResult RunMochaTestsInFrame(
      content::RenderFrameHost* frame,
      const std::string& test_file_relative_path,
      const std::string& trigger);

  // Installs the protocol handler, navigates to `relative_page_path` within
  // the extension, and runs the tests in the resulting main frame.
  //
  // `extension_id`: the extension to test.
  // `relative_page_path`: the page to load, relative to the extension root
  //     (e.g. "popup.html").
  // `test_dir_root`: see SetUpMochaTestProtocolHandler().
  // `test_file_relative_path`: the test file, relative to `test_dir_root`.
  // `trigger`: the JS used to start the tests.
  [[nodiscard]] testing::AssertionResult RunTestOnExtensionPage(
      const ExtensionId& extension_id,
      const std::string& relative_page_path,
      const base::FilePath& test_dir_root,
      const std::string& test_file_relative_path,
      const std::string& trigger);

  // Turns reporting each Mocha test to ResultDB on or off. It's on by default.
  // Call this before running any tests.
  void SetSubTestResultReportingEnabled(bool enabled);

  // Replaces the reporter used to record Mocha results, so that tests of this
  // harness can check what would be reported. Pass null to disable sub-test
  // reporting.
  void SetSubTestReporterForTesting(std::unique_ptr<SubTestReporter> reporter);

 private:
  ExtensionProtocolTestHandler mocha_protocol_handler_;

  // Null when reporting is turned off.
  std::unique_ptr<SubTestReporter> sub_test_reporter_;

  // Null unless --devtools-code-coverage is set.
  std::unique_ptr<DevToolsAgentCoverageObserver> coverage_handler_;
};

}  // namespace extensions

#endif  // CHROME_BROWSER_EXTENSIONS_EXTENSION_MOCHA_BROWSER_TEST_H_
