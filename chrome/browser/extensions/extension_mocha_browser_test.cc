// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/extensions/extension_mocha_browser_test.h"

#include <memory>
#include <string>
#include <utility>

#include "base/command_line.h"
#include "base/files/file_path.h"
#include "base/functional/bind.h"
#include "base/path_service.h"
#include "base/strings/strcat.h"
#include "chrome/browser/extensions/extension_test_resources.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/test/base/devtools_agent_coverage_observer.h"
#include "chrome/test/base/test_switches.h"
#include "chrome/test/base/web_ui_mocha_browser_test.h"
#include "chrome/test/base/web_ui_test_data_source.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test_utils.h"
#include "extensions/browser/extension_protocols.h"
#include "extensions/browser/extension_registry.h"
#include "extensions/common/extension.h"
#include "extensions/common/extension_id.h"
#include "extensions/common/switches.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/resource/resource_bundle.h"
#include "url/gurl.h"

namespace extensions {

ExtensionMochaBrowserTest::ExtensionMochaBrowserTest()
    : sub_test_reporter_(std::make_unique<SubTestReporter>()) {}

ExtensionMochaBrowserTest::~ExtensionMochaBrowserTest() = default;

void ExtensionMochaBrowserTest::SetUpCommandLine(
    base::CommandLine* command_line) {
  ExtensionApiTest::SetUpCommandLine(command_line);
  // Lets component extensions under test import helpers from
  // chrome://webui-test. See the switch for why this is test-only.
  command_line->AppendSwitch(switches::kAllowWebUITestInComponentExtensions);
}

void ExtensionMochaBrowserTest::SetUpOnMainThread() {
  ExtensionApiTest::SetUpOnMainThread();

  // Load the pak file holding the resources served from chrome://webui-test.
  ui::ResourceBundle::GetSharedInstance().AddDataPackFromPath(
      base::PathService::CheckedGet(base::DIR_ASSETS)
          .AppendASCII("browser_tests.pak"),
      ui::kScaleFactorNone);

  // Register the chrome://webui-test data source.
  webui::CreateAndAddWebUITestDataSource(profile());

  // Collect JavaScript code coverage if asked to, as WebUIMochaBrowserTest
  // does.
  const base::CommandLine* command_line =
      base::CommandLine::ForCurrentProcess();
  if (command_line->HasSwitch(::switches::kDevtoolsCodeCoverage)) {
    const base::FilePath coverage_dir =
        command_line->GetSwitchValuePath(::switches::kDevtoolsCodeCoverage);
    if (!coverage_dir.empty()) {
      coverage_handler_ =
          std::make_unique<DevToolsAgentCoverageObserver>(coverage_dir);
    }
  }
}

void ExtensionMochaBrowserTest::TearDownOnMainThread() {
  if (coverage_handler_ && coverage_handler_->CoverageEnabled()) {
    const testing::TestInfo* test_info =
        testing::UnitTest::GetInstance()->current_test_info();
    coverage_handler_->CollectCoverage(
        base::StrCat({test_info->test_suite_name(), test_info->name()}));
    coverage_handler_.reset();
  }
  ExtensionApiTest::TearDownOnMainThread();
}

void ExtensionMochaBrowserTest::SetSubTestResultReportingEnabled(bool enabled) {
  if (enabled) {
    sub_test_reporter_ = std::make_unique<SubTestReporter>();
  } else {
    sub_test_reporter_.reset();
  }
}

void ExtensionMochaBrowserTest::SetSubTestReporterForTesting(
    std::unique_ptr<SubTestReporter> reporter) {
  sub_test_reporter_ = std::move(reporter);
}

void ExtensionMochaBrowserTest::SetUpMochaTestProtocolHandler(
    const base::FilePath& test_dir_root) {
  ASSERT_TRUE(test_dir_root.IsAbsolute() && !test_dir_root.ReferencesParent())
      << test_dir_root << " must be an absolute path without \"..\"";

  mocha_protocol_handler_ = base::BindRepeating(
      &ResolveMochaTestResource,
      base::PathService::CheckedGet(base::DIR_SRC_TEST_DATA_ROOT),
      base::PathService::CheckedGet(base::DIR_GEN_TEST_DATA_ROOT),
      test_dir_root);
  SetExtensionProtocolTestHandler(&mocha_protocol_handler_);
}

testing::AssertionResult ExtensionMochaBrowserTest::NavigateToExtensionPage(
    const ExtensionId& extension_id,
    const std::string& relative_page_path) {
  const Extension* extension =
      extension_registry()->enabled_extensions().GetByID(extension_id);
  if (!extension) {
    return testing::AssertionFailure() << "Extension with ID " << extension_id
                                       << " not found or not enabled.";
  }

  content::WebContents* web_contents = GetActiveWebContents();
  if (!web_contents) {
    return testing::AssertionFailure() << "No active WebContents.";
  }

  const GURL url = extension->GetResourceURL(relative_page_path);
  if (!url.is_valid()) {
    return testing::AssertionFailure()
           << "Invalid extension page path: " << relative_page_path;
  }
  if (!NavigateToURL(web_contents, url)) {
    return testing::AssertionFailure()
           << "Failed to navigate to " << url.spec();
  }

  return testing::AssertionSuccess();
}

testing::AssertionResult ExtensionMochaBrowserTest::RunMochaTestsInFrame(
    content::RenderFrameHost* frame,
    const std::string& test_file_relative_path,
    const std::string& trigger) {
  if (!mocha_protocol_handler_) {
    return testing::AssertionFailure()
           << "Call SetUpMochaTestProtocolHandler() before "
              "RunMochaTestsInFrame().";
  }

  // The handler from SetUpMochaTestProtocolHandler() serves these files from
  // the extension's own origin, so they load under any extension CSP. The
  // paths are root-relative, so they also work from pages in subdirectories.
  const std::string module_path =
      base::StrCat({"/_test_resources/", test_file_relative_path});
  const std::string load_script = content::JsReplace(R"(
      (async () => {
        await import('/_test_resources/mocha/mocha.js');
        await import('/_test_resources/mocha/mocha_adapter_simple.js');
        await import($1);
      })()
  )",
                                                     module_path);

  testing::AssertionResult result = content::ExecJs(frame, load_script);
  if (!result) {
    return result;
  }

  result = content::ExecJs(frame, trigger);
  if (!result) {
    return result;
  }

  // Wait for and process messages from the Mocha reporter.
  auto [status, sub_test_results] = webui::ProcessMessagesFromJsTest(
      content::WebContents::FromRenderFrameHost(frame));

  // Report each Mocha test, passing or failing, so that it shows up in test
  // history.
  if (sub_test_reporter_) {
    testing::AssertionResult reported =
        webui::ReportSubTestResults(*sub_test_reporter_, sub_test_results);
    if (!reported) {
      return reported;
    }
  }

  std::string message;
  switch (status) {
    case webui::JsTestStatus::kSuccess:
      return testing::AssertionSuccess();
    case webui::JsTestStatus::kFailure:
      message = base::StrCat({"Mocha tests in ", module_path,
                              " failed, triggered by '", trigger, "'"});
      if (sub_test_results.empty()) {
        base::StrAppend(&message,
                        {": No Mocha tests ran. Check that the trigger "
                         "selects at least one test."});
      }
      break;
    case webui::JsTestStatus::kAborted:
      message =
          base::StrCat({"Stopped waiting for messages from Mocha tests in ",
                        module_path, ", triggered by '", trigger,
                        "' (test timed out or renderer crashed)"});
      break;
  }
  for (const SubTestResult& sub_test_result : sub_test_results) {
    if (sub_test_result.failure_reason.has_value()) {
      base::StrAppend(&message, {"\n  ", sub_test_result.name, ": ",
                                 sub_test_result.failure_reason.value()});
    }
  }
  return testing::AssertionFailure() << message;
}

testing::AssertionResult ExtensionMochaBrowserTest::RunTestOnExtensionPage(
    const ExtensionId& extension_id,
    const std::string& relative_page_path,
    const base::FilePath& test_dir_root,
    const std::string& test_file_relative_path,
    const std::string& trigger) {
  SetUpMochaTestProtocolHandler(test_dir_root);
  if (HasFatalFailure()) {
    return testing::AssertionFailure();
  }

  if (testing::AssertionResult navigated =
          NavigateToExtensionPage(extension_id, relative_page_path);
      !navigated) {
    return navigated;
  }

  return RunMochaTestsInFrame(GetActiveWebContents()->GetPrimaryMainFrame(),
                              test_file_relative_path, trigger);
}

}  // namespace extensions
