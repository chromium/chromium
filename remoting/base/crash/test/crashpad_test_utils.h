// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef REMOTING_BASE_CRASH_TEST_CRASHPAD_TEST_UTILS_H_
#define REMOTING_BASE_CRASH_TEST_CRASHPAD_TEST_UTILS_H_

#include <atomic>
#include <optional>
#include <string>
#include <string_view>

#include "base/functional/function_ref.h"
#include "base/test/test_future.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "net/test/embedded_test_server/http_request.h"

namespace base {
class FilePath;
class TimeDelta;
}  // namespace base

namespace remoting {

// Local HTTP server that accepts Crashpad minidump uploads on `/cr/report`,
// returns a synthetic crash report ID, and captures the first upload request.
//
// Threading and synchronization:
// All public methods and destruction must occur on the constructing sequence.
// `test_server_` handles incoming HTTP requests on its background IO thread;
// `upload_captured_` synchronizes capturing only the first upload request
// across threads and forwards it back to the constructing sequence via
// `upload_future_.GetSequenceBoundRepeatingCallback()`. `test_server_` is
// declared last so it stops serving requests before the other members are
// destroyed.
class MockCrashpadUploadServer {
 public:
  explicit MockCrashpadUploadServer(std::string mock_report_id);
  MockCrashpadUploadServer(const MockCrashpadUploadServer&) = delete;
  MockCrashpadUploadServer& operator=(const MockCrashpadUploadServer&) = delete;
  ~MockCrashpadUploadServer();

  bool Start();

  std::string GetUploadUrl() const;

  // Polls until the first upload request is captured, `get_abort_reason()`
  // returns a failure reason (which fails the test with that message), or
  // `timeout` elapses. Runs an internal repeating timer so external
  // abort-condition checks (e.g. child process exits) are polled without
  // requiring a caller-managed timer.
  void WaitForUpload(
      base::FunctionRef<std::optional<std::string>()> get_abort_reason,
      base::TimeDelta timeout);

  const net::test_server::HttpRequest& GetCapturedRequest();

 private:
  const std::string mock_report_id_;
  std::atomic<bool> upload_captured_{false};
  base::test::TestFuture<net::test_server::HttpRequest> upload_future_;
  // Declared last so it stops serving requests before the members above are
  // destroyed.
  net::EmbeddedTestServer test_server_;
};

// Asserts that `request` is a valid Crashpad minidump upload POST for
// `expected_product` (and optional `expected_platform`), decompressing a
// gzip-encoded payload if present. Verifies exact query `product` and parsed
// `multipart/form-data` `prod`, optional `plat`, and `upload_file_minidump`
// (`MDMP`) parts. Set `expect_crashpad_user_agent_prefix` to false on platforms
// whose HTTP transport uses a native User-Agent (e.g. CFNetwork on macOS).
void ExpectValidCrashpadUploadRequest(
    const net::test_server::HttpRequest& request,
    std::string_view expected_product,
    std::optional<std::string_view> expected_platform = std::nullopt,
    bool expect_crashpad_user_agent_prefix = true);

// Polls the Crashpad database at `db_dir` until a single uploaded completed
// report with `expected_report_id` is recorded, `get_abort_reason()` returns
// a failure reason (which fails the test with that message), or `timeout`
// elapses. Runs an internal repeating timer so external database updates and
// abort-condition checks are polled without requiring a caller-managed timer.
void ExpectUploadedCrashpadReport(
    const base::FilePath& db_dir,
    std::string_view expected_report_id,
    base::FunctionRef<std::optional<std::string>()> get_abort_reason,
    base::TimeDelta timeout);

}  // namespace remoting

#endif  // REMOTING_BASE_CRASH_TEST_CRASHPAD_TEST_UTILS_H_
