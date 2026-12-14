// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_ENTERPRISE_ISOLATED_MODE_TEST_ISOLATED_MODE_BROWSING_DATA_BROWSERTEST_BASE_H_
#define CHROME_BROWSER_ENTERPRISE_ISOLATED_MODE_TEST_ISOLATED_MODE_BROWSING_DATA_BROWSERTEST_BASE_H_

#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "base/containers/span.h"
#include "base/files/file_path.h"
#include "base/files/scoped_temp_dir.h"
#include "base/test/scoped_feature_list.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "components/enterprise/isolated_mode/scoped_isolated_mode_override_for_testing.h"
#include "net/test/embedded_test_server/embedded_test_server.h"

class BrowserWindowInterface;
class GURL;
class Profile;

namespace base {
class ScopedPathOverride;
}  // namespace base

namespace content {
class WebContents;
}  // namespace content

namespace net::test_server {
struct HttpRequest;
class HttpResponse;
}  // namespace net::test_server

namespace enterprise_isolated_mode {

// Standalone request handler for `IsolatedModeBrowsingDataBrowserTestBase`'s
// embedded HTTPS server. Owned by the base fixture in a member declared before
// `https_server_` so `~EmbeddedTestServer()` shuts down and joins its IO
// thread before the handler (and any state it owns) is destroyed.
class HttpsRequestHandler {
 public:
  HttpsRequestHandler();
  HttpsRequestHandler(const HttpsRequestHandler&) = delete;
  HttpsRequestHandler& operator=(const HttpsRequestHandler&) = delete;
  virtual ~HttpsRequestHandler();

  // Handles `request` on `https_server_`'s IO thread. Returns `nullptr` to
  // fall through to default static file handlers.
  virtual std::unique_ptr<net::test_server::HttpResponse> HandleRequest(
      const net::test_server::HttpRequest& request) = 0;

  // Returns the ASCII-whitespace-trimmed value of `header_name` in `request`
  // (matched case-insensitively), or an empty string if absent.
  static std::string GetHeaderValue(
      const net::test_server::HttpRequest& request,
      std::string_view header_name);
};

// Base fixture for end-to-end disk and in-memory forensic browsertests in
// Enterprise Isolated Mode. Sets up Isolated Mode feature flags, forensic
// directory overrides (`user_data_dir_`, `downloads_dir_`, and browser-process
// `base::DIR_TEMP` via `isolated_temp_dir_`), an embedded HTTPS test server,
// and OTR teardown + canary verification helpers.
class IsolatedModeBrowsingDataBrowserTestBase : public InProcessBrowserTest {
 public:
  IsolatedModeBrowsingDataBrowserTestBase();
  IsolatedModeBrowsingDataBrowserTestBase(
      const IsolatedModeBrowsingDataBrowserTestBase&) = delete;
  IsolatedModeBrowsingDataBrowserTestBase& operator=(
      const IsolatedModeBrowsingDataBrowserTestBase&) = delete;
  ~IsolatedModeBrowsingDataBrowserTestBase() override;

  // InProcessBrowserTest:
  void SetUp() override;
  void SetUpOnMainThread() override;
  void TearDown() override;

 protected:
  // Returns the active `WebContents` in `browser`.
  static content::WebContents* GetActiveWebContents(
      BrowserWindowInterface* browser);

  // Returns additional subjectAltName hostnames for `https_server_`'s test
  // certificate. Called in `SetUp()` before `InitializeAndListen()`.
  virtual std::vector<std::string> GetHttpsCertHostnames() const;

  // Returns an optional custom request handler for `https_server_`. Called in
  // `SetUp()` before `InitializeAndListen()`.
  virtual std::unique_ptr<HttpsRequestHandler> CreateHttpsRequestHandler();

  // Opens an Isolated Mode window and validates that it runs on an Enterprise
  // Isolated Mode OTR profile rather than standard Incognito.
  BrowserWindowInterface* CreateIsolatedModeBrowser();

  // Closes `isolated_browser` and waits for its Isolated Mode OTR `Profile` to
  // be completely destroyed.
  void CloseIsolatedBrowser(BrowserWindowInterface* isolated_browser);

  // Terminates the Isolated Mode session by closing `isolated_browser`, waits
  // for complete OTR profile and renderer teardown, scans `user_data_dir_`,
  // `downloads_dir_`, and `isolated_temp_dir_` immediately, and schedules a
  // post-shutdown LevelDB + raw byte scan across all three directories in
  // `TearDown()`.
  //
  // `canaries` are unique printable ASCII marker strings (such as test
  // hostnames, storage/cookie values, DLP payloads, or Base64-encoded protos)
  // introduced exclusively inside the Isolated Mode session; finding any of
  // them in file paths, raw file contents, or LevelDB dumps outside the session
  // fails the test as a data-persistence leak.
  void CloseIsolatedBrowserAndVerifyClean(
      BrowserWindowInterface* isolated_browser,
      base::span<const std::string_view> canaries);

  GURL GetHttpsURL(std::string_view hostname,
                   std::string_view relative_url) const;

  const base::FilePath& downloads_dir_path() const { return downloads_dir_; }

 private:
  void ConfigureDownloadDirectory(Profile* profile);
  void ScanForensicDirectories(base::span<const std::string> canaries,
                               bool check_leveldb_files) const;

  base::test::ScopedFeatureList feature_list_;
  ScopedIsolatedModeOverrideForTesting scoped_isolated_mode_;

  base::ScopedTempDir isolated_temp_dir_;
  base::FilePath downloads_dir_;
  base::FilePath user_data_dir_;

  std::unique_ptr<base::ScopedPathOverride> temp_dir_override_;
  std::vector<std::string> post_shutdown_canaries_;

  // Must be declared before `https_server_` so `~EmbeddedTestServer()` shuts
  // down and joins its IO thread before `request_handler_` is destroyed.
  std::unique_ptr<HttpsRequestHandler> request_handler_;
  net::EmbeddedTestServer https_server_{net::EmbeddedTestServer::TYPE_HTTPS};
};

}  // namespace enterprise_isolated_mode

#endif  // CHROME_BROWSER_ENTERPRISE_ISOLATED_MODE_TEST_ISOLATED_MODE_BROWSING_DATA_BROWSERTEST_BASE_H_
