// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_CONTENT_EXTRACTION_CORE_TEST_ANNOTATED_PAGE_CONTENT_EXTRACTION_JS_TEST_SUITE_H_
#define COMPONENTS_CONTENT_EXTRACTION_CORE_TEST_ANNOTATED_PAGE_CONTENT_EXTRACTION_JS_TEST_SUITE_H_

// Shared cross-engine test suite for the TypeScript APC extractor. Defines the
// test driver interface, shared HTTP fixture and ES module server container,
// and GTest cases; engine-specific harness logic belongs in the Blink and
// WebKit runner files.

#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "testing/gtest/include/gtest/gtest.h"

class GURL;

namespace net::test_server {
class EmbeddedTestServer;
}  // namespace net::test_server

namespace content_extraction::test {

// Relative URL on the primary test server serving the ES module test entry
// point that registers `window.__apcExtractorTest`.
inline constexpr std::string_view kApcTestModuleEntryUrl =
    "/__apc_test/annotated_page_content_extraction_test_entry.js";

// Engine-specific test harness implemented by the Blink and WebKit runners to
// execute the shared TypeScript APC extractor suite.
class AnnotatedPageContentExtractionJsTestDriver {
 public:
  virtual ~AnnotatedPageContentExtractionJsTestDriver();

  // Navigates to `url`, waits for the document to finish loading, and loads
  // the compiled APC extractor test ES module entry point.
  virtual testing::AssertionResult NavigateAndInject(const GURL& url) = 0;

  // Executes `script` for side effects in the loaded page.
  virtual testing::AssertionResult ExecJs(std::string_view script) = 0;

  // Evaluates `script` and stores the resulting string in `out` (overwritten on
  // success).
  virtual testing::AssertionResult EvalJsString(std::string_view script,
                                                std::string& out) = 0;

  // Evaluates `script` and stores the resulting integer in `out` (overwritten
  // on success).
  virtual testing::AssertionResult EvalJsInt(std::string_view script,
                                             int& out) = 0;

  // Returns URLs served from the primary and cross-origin test servers.
  virtual GURL GetPrimaryUrl(std::string_view relative_url) const = 0;
  virtual GURL GetCrossOriginUrl(std::string_view relative_url) const = 0;
};

// Holds the HTTP test servers serving shared fixtures, compiled ES test
// modules, and same/cross-origin iframe harnesses on distinct `127.0.0.1`
// ports.
struct AnnotatedPageContentExtractionJsTestServers {
  AnnotatedPageContentExtractionJsTestServers();
  AnnotatedPageContentExtractionJsTestServers(
      AnnotatedPageContentExtractionJsTestServers&&);
  AnnotatedPageContentExtractionJsTestServers& operator=(
      AnnotatedPageContentExtractionJsTestServers&&);
  ~AnnotatedPageContentExtractionJsTestServers();

  std::unique_ptr<net::test_server::EmbeddedTestServer> primary_server;
  std::unique_ptr<net::test_server::EmbeddedTestServer> cross_origin_server;
};

// Reads the compiled TypeScript APC extractor ES modules and starts both HTTP
// test servers serving `components/test/data/optimization_guide`,
// `/__apc_test/` module endpoints, `/__test_same_origin_iframes.html`, and
// `/__test_cross_origin_iframes.html`, storing them in `out_servers`
// (overwritten on success).
testing::AssertionResult StartAnnotatedPageContentTestServers(
    AnnotatedPageContentExtractionJsTestServers& out_servers);

// Named shared test case entry point for parameterized GTest suites.
struct AnnotatedPageContentExtractionJsTestCase {
  std::string_view name;
  void (*run)(AnnotatedPageContentExtractionJsTestDriver& driver);
};

// Returns all shared TypeScript APC extractor test cases.
std::vector<AnnotatedPageContentExtractionJsTestCase>
GetAnnotatedPageContentExtractionJsTestCases();

// Formats `AnnotatedPageContentExtractionJsTestCase` names for
// `INSTANTIATE_TEST_SUITE_P`.
std::string AnnotatedPageContentExtractionJsTestCaseName(
    const testing::TestParamInfo<AnnotatedPageContentExtractionJsTestCase>&
        info);

}  // namespace content_extraction::test

#endif  // COMPONENTS_CONTENT_EXTRACTION_CORE_TEST_ANNOTATED_PAGE_CONTENT_EXTRACTION_JS_TEST_SUITE_H_
