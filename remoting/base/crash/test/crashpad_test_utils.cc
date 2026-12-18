// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "remoting/base/crash/test/crashpad_test_utils.h"

#include <atomic>
#include <functional>
#include <map>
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
#include "base/strings/strcat.h"
#include "base/strings/string_util.h"
#include "base/test/run_until.h"
#include "base/test/scoped_run_loop_timeout.h"
#include "base/time/time.h"
#include "base/timer/timer.h"
#include "net/base/url_util.h"
#include "net/http/http_status_code.h"
#include "net/http/http_util.h"
#include "net/test/embedded_test_server/http_request.h"
#include "net/test/embedded_test_server/http_response.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/crashpad/crashpad/client/crash_report_database.h"
#include "third_party/zlib/google/compression_utils.h"
#include "url/gurl.h"

namespace remoting {
namespace {

struct ParsedMultipartBody {
  std::map<std::string, std::string, std::less<>> form_fields;
  std::map<std::string, std::string, std::less<>> file_attachments;
};

std::optional<ParsedMultipartBody> ParseMultipartFormData(
    std::string_view body,
    std::string_view boundary) {
  const std::string delimiter = base::StrCat({"--", boundary});
  const std::string next_delimiter = base::StrCat({"\r\n--", boundary});

  ParsedMultipartBody parsed;
  size_t pos = 0;
  while (pos < body.size()) {
    if (!body.substr(pos).starts_with(delimiter)) {
      return std::nullopt;
    }
    pos += delimiter.size();

    const std::string_view after_delim = body.substr(pos);
    if (after_delim.starts_with("--")) {
      const std::string_view trailer = after_delim.substr(2);
      if (trailer.empty() || trailer == "\r\n") {
        return parsed;
      }
      return std::nullopt;
    }
    if (!after_delim.starts_with("\r\n")) {
      return std::nullopt;
    }
    pos += 2;

    const size_t header_end = body.find("\r\n\r\n", pos);
    if (header_end == std::string_view::npos) {
      return std::nullopt;
    }

    const std::string_view headers_block = body.substr(pos, header_end - pos);
    if (headers_block.find(delimiter) != std::string_view::npos) {
      return std::nullopt;
    }

    std::optional<std::string> part_name;
    bool has_filename = false;
    bool saw_content_disposition = false;
    size_t line_start = 0;
    while (line_start <= headers_block.size()) {
      const size_t line_end = headers_block.find("\r\n", line_start);
      const std::string_view line =
          line_end == std::string_view::npos
              ? headers_block.substr(line_start)
              : headers_block.substr(line_start, line_end - line_start);

      const size_t colon_pos = line.find(':');
      if (colon_pos != std::string_view::npos) {
        const std::string_view header_name = base::TrimWhitespaceASCII(
            line.substr(0, colon_pos), base::TRIM_ALL);
        if (base::EqualsCaseInsensitiveASCII(header_name,
                                             "Content-Disposition")) {
          if (saw_content_disposition) {
            return std::nullopt;
          }
          saw_content_disposition = true;
          const std::string_view header_val = base::TrimWhitespaceASCII(
              line.substr(colon_pos + 1), base::TRIM_ALL);
          const size_t semi_pos = header_val.find(';');
          const std::string_view disposition_type = base::TrimWhitespaceASCII(
              header_val.substr(0, semi_pos), base::TRIM_ALL);
          if (!base::EqualsCaseInsensitiveASCII(disposition_type,
                                                "form-data")) {
            return std::nullopt;
          }
          if (semi_pos != std::string_view::npos) {
            net::HttpUtil::NameValuePairsIterator params(
                header_val.substr(semi_pos + 1), ';',
                net::HttpUtil::NameValuePairsIterator::Values::REQUIRED,
                net::HttpUtil::NameValuePairsIterator::Quotes::STRICT_QUOTES);
            while (params.GetNext()) {
              if (base::EqualsCaseInsensitiveASCII(params.name(), "name")) {
                if (part_name.has_value()) {
                  return std::nullopt;
                }
                part_name = std::string(params.value());
              } else if (base::EqualsCaseInsensitiveASCII(params.name(),
                                                          "filename")) {
                has_filename = true;
              }
            }
            if (!params.valid()) {
              return std::nullopt;
            }
          }
        }
      }

      if (line_end == std::string_view::npos) {
        break;
      }
      line_start = line_end + 2;
    }

    if (!part_name.has_value() || part_name->empty()) {
      return std::nullopt;
    }

    const size_t part_body_start = header_end + 4;
    size_t search_pos = part_body_start;
    size_t next_delim_pos = std::string_view::npos;
    while (search_pos < body.size()) {
      const size_t candidate = body.find(next_delimiter, search_pos);
      if (candidate == std::string_view::npos) {
        return std::nullopt;
      }
      const std::string_view tail =
          body.substr(candidate + next_delimiter.size());
      if (tail.starts_with("\r\n") || tail.starts_with("--")) {
        next_delim_pos = candidate;
        break;
      }
      search_pos = candidate + 1;
    }
    if (next_delim_pos == std::string_view::npos) {
      return std::nullopt;
    }

    if (parsed.form_fields.contains(*part_name) ||
        parsed.file_attachments.contains(*part_name)) {
      return std::nullopt;
    }

    const std::string_view part_body =
        body.substr(part_body_start, next_delim_pos - part_body_start);
    if (has_filename) {
      parsed.file_attachments.emplace(std::move(*part_name),
                                      std::string(part_body));
    } else {
      parsed.form_fields.emplace(std::move(*part_name), std::string(part_body));
    }

    pos = next_delim_pos + 2;
  }

  return std::nullopt;
}

}  // namespace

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
  if (net::GetValueForKeyInQuery(request.GetURL(), "product",
                                 &actual_product)) {
    EXPECT_EQ(actual_product, expected_product) << request.relative_url;
  } else {
    ADD_FAILURE() << "Missing `product` query parameter: "
                  << request.relative_url;
  }

  auto ua_it = request.headers.find("User-Agent");
  ASSERT_NE(ua_it, request.headers.end()) << "Missing User-Agent header";
  if (expect_crashpad_user_agent_prefix) {
    EXPECT_TRUE(base::StartsWith(ua_it->second, "Crashpad/",
                                 base::CompareCase::SENSITIVE))
        << ua_it->second;
  } else {
    EXPECT_FALSE(ua_it->second.empty()) << "Empty User-Agent header";
  }

  auto ct_it = request.headers.find("Content-Type");
  ASSERT_NE(ct_it, request.headers.end()) << "Missing Content-Type header";
  std::string mime_type;
  std::string charset;
  bool had_charset = false;
  std::string boundary;
  net::HttpUtil::ParseContentType(ct_it->second, &mime_type, &charset,
                                  &had_charset, &boundary);
  ASSERT_EQ(mime_type, "multipart/form-data") << ct_it->second;
  ASSERT_FALSE(boundary.empty())
      << "Missing multipart boundary: " << ct_it->second;

  std::string body = request.content;
  auto encoding_it = request.headers.find("Content-Encoding");
  if (encoding_it != request.headers.end() && encoding_it->second == "gzip") {
    ASSERT_TRUE(compression::GzipUncompress(request.content, &body))
        << "Failed to decompress gzip Crashpad upload body";
  }

  std::optional<ParsedMultipartBody> parsed =
      ParseMultipartFormData(body, boundary);
  ASSERT_TRUE(parsed.has_value()) << "Malformed multipart/form-data body";

  auto prod_it = parsed->form_fields.find("prod");
  if (prod_it != parsed->form_fields.end()) {
    EXPECT_EQ(prod_it->second, expected_product);
  } else {
    ADD_FAILURE() << "Missing `prod` form field in Crashpad upload body";
  }

  if (expected_platform.has_value()) {
    auto plat_it = parsed->form_fields.find("plat");
    if (plat_it != parsed->form_fields.end()) {
      EXPECT_EQ(plat_it->second, *expected_platform);
    } else {
      ADD_FAILURE() << "Missing `plat` form field in Crashpad upload body";
    }
  }

  auto dump_it = parsed->file_attachments.find("upload_file_minidump");
  if (dump_it != parsed->file_attachments.end()) {
    EXPECT_TRUE(base::StartsWith(dump_it->second, "MDMP",
                                 base::CompareCase::SENSITIVE));
  } else {
    ADD_FAILURE()
        << "Missing `upload_file_minidump` attachment in Crashpad upload body";
  }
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
