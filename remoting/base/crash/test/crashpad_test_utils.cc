// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "remoting/base/crash/test/crashpad_test_utils.h"

#include <atomic>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/files/file_path.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/functional/function_ref.h"
#include "base/location.h"
#include "base/strings/string_util.h"
#include "base/test/run_until.h"
#include "base/test/scoped_run_loop_timeout.h"
#include "base/time/time.h"
#include "base/timer/timer.h"
#include "net/base/url_util.h"
#include "net/http/http_status_code.h"
#include "net/test/embedded_test_server/http_request.h"
#include "net/test/embedded_test_server/http_response.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/crashpad/crashpad/client/crash_report_database.h"
#include "third_party/zlib/google/compression_utils.h"
#include "url/gurl.h"

namespace remoting {

MockCrashpadUploadServer::MockCrashpadUploadServer(std::string mock_report_id)
    : mock_report_id_(std::move(mock_report_id)) {}

MockCrashpadUploadServer::~MockCrashpadUploadServer() = default;

bool MockCrashpadUploadServer::Start() {
  test_server_.RegisterRequestHandler(base::BindRepeating(
      [](std::atomic<bool>* captured,
         base::RepeatingCallback<void(net::test_server::HttpRequest)> on_upload,
         std::string report_id, const net::test_server::HttpRequest& request)
          -> std::unique_ptr<net::test_server::HttpResponse> {
        if (!base::StartsWith(request.relative_url, "/cr/report",
                              base::CompareCase::SENSITIVE)) {
          return nullptr;
        }
        if (!captured->exchange(true)) {
          on_upload.Run(request);
        }
        auto response = std::make_unique<net::test_server::BasicHttpResponse>();
        response->set_code(net::HTTP_OK);
        response->set_content_type("text/plain");
        response->set_content(report_id);
        return response;
      },
      &upload_captured_, upload_future_.GetSequenceBoundRepeatingCallback(),
      mock_report_id_));
  return test_server_.Start();
}

std::string MockCrashpadUploadServer::GetUploadUrl() const {
  return test_server_.GetURL("/cr/report").spec();
}

void MockCrashpadUploadServer::WaitForUpload(
    base::FunctionRef<std::optional<std::string>()> get_abort_reason,
    base::TimeDelta timeout) {
  // Periodically wake the task environment while RunUntil() polls external
  // abort conditions (e.g., child process exits) that do not post tasks.
  base::RepeatingTimer poll_timer;
  poll_timer.Start(FROM_HERE, base::Milliseconds(25), base::DoNothing());

  std::optional<std::string> abort_reason;
  {
    base::test::ScopedRunLoopTimeout upload_timeout(FROM_HERE, timeout);
    ASSERT_TRUE(base::test::RunUntil([&]() {
      if (upload_future_.IsReady()) {
        return true;
      }
      abort_reason = get_abort_reason();
      return abort_reason.has_value();
    }));
  }
  if (!abort_reason.has_value()) {
    abort_reason = get_abort_reason();
  }
  ASSERT_FALSE(abort_reason.has_value()) << *abort_reason;
}

const net::test_server::HttpRequest&
MockCrashpadUploadServer::GetCapturedRequest() {
  return upload_future_.Get();
}

void ExpectValidCrashpadUploadRequest(
    const net::test_server::HttpRequest& request,
    std::string_view expected_product,
    std::optional<std::string_view> expected_platform,
    bool expect_crashpad_user_agent_prefix) {
  EXPECT_EQ(request.method, net::test_server::METHOD_POST);
  std::string actual_product;
  EXPECT_TRUE(
      net::GetValueForKeyInQuery(request.GetURL(), "product", &actual_product))
      << request.relative_url;
  EXPECT_EQ(actual_product, expected_product) << request.relative_url;

  auto ua_it = request.headers.find("User-Agent");
  ASSERT_NE(ua_it, request.headers.end());
  if (expect_crashpad_user_agent_prefix) {
    EXPECT_TRUE(base::StartsWith(ua_it->second, "Crashpad/",
                                 base::CompareCase::SENSITIVE))
        << ua_it->second;
  } else {
    EXPECT_FALSE(ua_it->second.empty());
  }

  std::string body = request.content;
  auto encoding_it = request.headers.find("Content-Encoding");
  if (encoding_it != request.headers.end() && encoding_it->second == "gzip") {
    ASSERT_TRUE(compression::GzipUncompress(request.content, &body));
  }
  EXPECT_NE(body.find(expected_product), std::string::npos);
  if (expected_platform.has_value()) {
    EXPECT_NE(body.find(*expected_platform), std::string::npos);
  }
  EXPECT_NE(body.find("MDMP"), std::string::npos);
}

void ExpectUploadedCrashpadReport(
    const base::FilePath& db_dir,
    std::string_view expected_report_id,
    base::FunctionRef<std::optional<std::string>()> get_abort_reason,
    base::TimeDelta timeout) {
  auto db = crashpad::CrashReportDatabase::InitializeWithoutCreating(db_dir);
  ASSERT_NE(db, nullptr);

  // Periodically wake the task environment while RunUntil() polls external
  // Crashpad database updates and child process exits that do not post tasks.
  base::RepeatingTimer poll_timer;
  poll_timer.Start(FROM_HERE, base::Milliseconds(25), base::DoNothing());

  std::optional<std::string> abort_reason;
  std::vector<crashpad::CrashReportDatabase::Report> completed_reports;
  {
    base::test::ScopedRunLoopTimeout db_timeout(FROM_HERE, timeout);
    ASSERT_TRUE(base::test::RunUntil([&]() {
      abort_reason = get_abort_reason();
      if (abort_reason.has_value()) {
        return true;
      }
      completed_reports.clear();
      return db->GetCompletedReports(&completed_reports) ==
                 crashpad::CrashReportDatabase::kNoError &&
             !completed_reports.empty() && completed_reports[0].uploaded;
    }));
  }
  ASSERT_FALSE(abort_reason.has_value()) << *abort_reason;
  ASSERT_EQ(completed_reports.size(), 1u);
  EXPECT_TRUE(completed_reports[0].uploaded);
  EXPECT_EQ(completed_reports[0].id, expected_report_id);
}

}  // namespace remoting
