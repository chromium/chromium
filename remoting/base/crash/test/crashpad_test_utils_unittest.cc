// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "remoting/base/crash/test/crashpad_test_utils.h"

#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/strings/strcat.h"
#include "net/test/embedded_test_server/http_request.h"
#include "testing/gtest/include/gtest/gtest-spi.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/zlib/google/compression_utils.h"

namespace remoting {
namespace {

constexpr char kTestBoundary[] = "---MultipartBoundary-Test1234567890---";

std::string MakeBinaryMinidumpPayload() {
  static constexpr char kPayload[] = "MDMP\x93\xa7\x00\x00payload";
  return std::string(kPayload, sizeof(kPayload) - 1);
}

struct MultipartAttachment {
  std::string name;
  std::string filename;
  std::string content;
};

std::string BuildMultipartBody(
    std::string_view boundary,
    const std::vector<std::pair<std::string, std::string>>& form_fields,
    const std::vector<MultipartAttachment>& attachments) {
  std::string body;
  for (const auto& [name, value] : form_fields) {
    base::StrAppend(&body, {"--", boundary, "\r\n",
                            "Content-Disposition: form-data; name=\"", name,
                            "\"\r\n\r\n", value, "\r\n"});
  }
  for (const auto& attachment : attachments) {
    base::StrAppend(
        &body,
        {"--", boundary, "\r\n", "Content-Disposition: form-data; name=\"",
         attachment.name, "\"; filename=\"", attachment.filename, "\"\r\n",
         "Content-Type: application/octet-stream\r\n\r\n", attachment.content,
         "\r\n"});
  }
  base::StrAppend(&body, {"--", boundary, "--\r\n"});
  return body;
}

net::test_server::HttpRequest MakeValidUploadRequest(
    std::string_view url_product = "Chromoting",
    std::string_view body_product = "Chromoting",
    std::optional<std::string_view> platform = "Win64",
    bool gzip = false,
    std::string minidump_content = MakeBinaryMinidumpPayload()) {
  net::test_server::HttpRequest request;
  request.method = net::test_server::METHOD_POST;
  request.relative_url =
      base::StrCat({"/cr/report?product=", url_product,
                    "&version=160.0.8195.14&guid=test-guid"});
  request.headers["User-Agent"] = "Crashpad/0.8.0 WinHTTP/10.0";
  request.headers["Content-Type"] =
      base::StrCat({"multipart/form-data; boundary=", kTestBoundary});

  std::vector<std::pair<std::string, std::string>> fields = {
      {"prod", std::string(body_product)},
      {"ver", "160.0.8195.14"},
  };
  if (platform.has_value()) {
    fields.emplace_back("plat", std::string(*platform));
  }
  std::vector<MultipartAttachment> attachments = {
      {"upload_file_minidump", "report.dmp", std::move(minidump_content)},
  };
  std::string body = BuildMultipartBody(kTestBoundary, fields, attachments);
  if (gzip) {
    std::string compressed;
    EXPECT_TRUE(compression::GzipCompress(body, &compressed));
    request.headers["Content-Encoding"] = "gzip";
    request.content = std::move(compressed);
  } else {
    request.content = std::move(body);
  }
  request.has_content = true;
  return request;
}

std::vector<std::string> CaptureExpectValidCrashpadUploadFailures(
    const net::test_server::HttpRequest& request,
    std::string_view expected_product,
    std::optional<std::string_view> expected_platform = std::nullopt,
    bool expect_crashpad_user_agent_prefix = true) {
  testing::TestPartResultArray results;
  {
    testing::ScopedFakeTestPartResultReporter reporter(
        testing::ScopedFakeTestPartResultReporter::
            INTERCEPT_ONLY_CURRENT_THREAD,
        &results);
    ExpectValidCrashpadUploadRequest(request, expected_product,
                                     expected_platform,
                                     expect_crashpad_user_agent_prefix);
  }
  std::vector<std::string> messages;
  messages.reserve(results.size());
  for (int i = 0; i < results.size(); ++i) {
    messages.emplace_back(results.GetTestPartResult(i).message());
  }
  return messages;
}

}  // namespace

TEST(CrashpadTestUtilsTest, AcceptsValidUploadRequests) {
  struct ValidCase {
    const char* name;
    net::test_server::HttpRequest request;
    std::string_view expected_product;
    std::optional<std::string_view> expected_platform;
    bool expect_ua_prefix = true;
  };

  std::vector<ValidCase> cases;

  cases.push_back({"uncompressed_with_platform",
                   MakeValidUploadRequest("Chromoting", "Chromoting", "Win64",
                                          /*gzip=*/false),
                   "Chromoting", "Win64"});
  cases.push_back(
      {"gzip_compressed",
       MakeValidUploadRequest("Chromoting_Linux", "Chromoting_Linux", "Linux",
                              /*gzip=*/true),
       "Chromoting_Linux", "Linux"});
  {
    auto req = MakeValidUploadRequest("Chromoting", "Chromoting", "Win64");
    req.headers["Content-Type"] =
        base::StrCat({"multipart/form-data; boundary=\"", kTestBoundary, "\""});
    cases.push_back(
        {"quoted_boundary_param", std::move(req), "Chromoting", "Win64"});
  }
  cases.push_back({"omitted_expected_platform",
                   MakeValidUploadRequest("Chromoting_Linux",
                                          "Chromoting_Linux", std::nullopt),
                   "Chromoting_Linux", std::nullopt});
  {
    auto req =
        MakeValidUploadRequest("Chromoting_Mac", "Chromoting_Mac", "Mac");
    req.headers["User-Agent"] = "CFNetwork/1496.0.7";
    cases.push_back({"custom_user_agent_without_prefix", std::move(req),
                     "Chromoting_Mac", "Mac", /*expect_ua_prefix=*/false});
  }
  {
    // Minidump bytes containing a false boundary prefix must not split the
    // attachment before the real delimiter.
    std::string dump_with_false_boundary = base::StrCat(
        {MakeBinaryMinidumpPayload(), "\r\n--", kTestBoundary, "XXtail"});
    cases.push_back({"minidump_with_false_boundary_prefix",
                     MakeValidUploadRequest(
                         "Chromoting", "Chromoting", "Win64",
                         /*gzip=*/false, std::move(dump_with_false_boundary)),
                     "Chromoting", "Win64"});
  }
  {
    // RFC 6266 / RFC 7578 / RFC 9110: MIME header names, disposition types,
    // and parameter names are case-insensitive.
    auto req = MakeValidUploadRequest("Chromoting", "Chromoting", "Win64");
    req.content = base::StrCat(
        {"--", kTestBoundary,
         "\r\ncontent-disposition: FORM-DATA; NAME=\"prod\"\r\n\r\n"
         "Chromoting\r\n--",
         kTestBoundary,
         "\r\nCONTENT-DISPOSITION: Form-Data; Name=\"plat\"\r\n\r\n"
         "Win64\r\n--",
         kTestBoundary,
         "\r\nContent-disposition: form-DATA; NAME=\"upload_file_minidump\"; "
         "FILENAME=\"report.dmp\"\r\n"
         "Content-Type: application/octet-stream\r\n\r\n",
         MakeBinaryMinidumpPayload(), "\r\n--", kTestBoundary, "--\r\n"});
    cases.push_back({"case_insensitive_disposition_headers_and_params",
                     std::move(req), "Chromoting", "Win64"});
  }

  for (const auto& test_case : cases) {
    SCOPED_TRACE(test_case.name);
    const auto failures = CaptureExpectValidCrashpadUploadFailures(
        test_case.request, test_case.expected_product,
        test_case.expected_platform, test_case.expect_ua_prefix);
    EXPECT_TRUE(failures.empty()) << (failures.empty() ? "" : failures.front());
  }
}

TEST(CrashpadTestUtilsTest, RejectsPrefixMismatchedProductInQueryAndBody) {
  // Prefix mismatch in URL query only ("Chromoting_Win" vs "Chromoting").
  {
    const auto failures = CaptureExpectValidCrashpadUploadFailures(
        MakeValidUploadRequest(/*url_product=*/"Chromoting_Win",
                               /*body_product=*/"Chromoting", "Win64"),
        "Chromoting", "Win64");
    ASSERT_EQ(failures.size(), 1u);
    EXPECT_NE(failures[0].find("Chromoting_Win"), std::string::npos)
        << failures[0];
  }

  // Prefix mismatch in multipart `prod` field only ("Chromoting_Win" vs
  // "Chromoting") must fail even when the URL query parameter matches.
  {
    const auto failures = CaptureExpectValidCrashpadUploadFailures(
        MakeValidUploadRequest(/*url_product=*/"Chromoting",
                               /*body_product=*/"Chromoting_Win", "Win64"),
        "Chromoting", "Win64");
    ASSERT_EQ(failures.size(), 1u);
    EXPECT_NE(failures[0].find("Chromoting_Win"), std::string::npos)
        << failures[0];
  }
}

TEST(CrashpadTestUtilsTest, RejectsInvalidMetadataAndMinidumpAttachment) {
  struct InvalidCase {
    const char* name;
    net::test_server::HttpRequest request;
    std::string_view expected_product;
    std::optional<std::string_view> expected_platform;
    bool expect_ua_prefix;
    std::string_view expected_message_substring;
  };

  std::vector<InvalidCase> cases;

  {
    auto req = MakeValidUploadRequest();
    req.method = net::test_server::METHOD_GET;
    cases.push_back({"non_post_method", std::move(req), "Chromoting", "Win64",
                     /*expect_ua_prefix=*/true, "METHOD_POST"});
  }
  {
    auto req = MakeValidUploadRequest();
    req.relative_url = "/cr/report?version=160.0.8195.14";
    cases.push_back({"missing_query_product", std::move(req), "Chromoting",
                     "Win64", /*expect_ua_prefix=*/true,
                     "Missing `product` query parameter"});
  }
  {
    auto req = MakeValidUploadRequest();
    req.headers["User-Agent"] = "OtherClient/1.0";
    cases.push_back({"non_crashpad_user_agent", std::move(req), "Chromoting",
                     "Win64", /*expect_ua_prefix=*/true, "OtherClient/1.0"});
  }
  {
    auto req = MakeValidUploadRequest();
    req.headers["User-Agent"] = "";
    cases.push_back({"empty_user_agent_without_prefix", std::move(req),
                     "Chromoting", "Win64", /*expect_ua_prefix=*/false,
                     "Empty User-Agent header"});
  }
  {
    auto req = MakeValidUploadRequest();
    req.content = BuildMultipartBody(
        kTestBoundary, {{"ver", "160.0.8195.14"}, {"plat", "Win64"}},
        {{"upload_file_minidump", "report.dmp", MakeBinaryMinidumpPayload()}});
    cases.push_back({"missing_prod_field", std::move(req), "Chromoting",
                     "Win64", /*expect_ua_prefix=*/true,
                     "Missing `prod` form field"});
  }
  {
    auto req = MakeValidUploadRequest("Chromoting", "Chromoting",
                                      /*platform=*/"Win64_extra");
    cases.push_back({"prefix_mismatched_plat", std::move(req), "Chromoting",
                     "Win64", /*expect_ua_prefix=*/true, "Win64_extra"});
  }
  {
    auto req = MakeValidUploadRequest("Chromoting", "Chromoting",
                                      /*platform=*/std::nullopt);
    cases.push_back({"missing_plat_field", std::move(req), "Chromoting",
                     "Win64", /*expect_ua_prefix=*/true,
                     "Missing `plat` form field"});
  }
  {
    // "MDMP" present in another form field, but upload_file_minidump is absent.
    auto req = MakeValidUploadRequest();
    req.content = BuildMultipartBody(
        kTestBoundary,
        {{"prod", "Chromoting"}, {"plat", "Win64"}, {"notes", "MDMP"}}, {});
    cases.push_back({"missing_minidump_attachment", std::move(req),
                     "Chromoting", "Win64", /*expect_ua_prefix=*/true,
                     "Missing `upload_file_minidump` attachment"});
  }
  {
    // Minidump attachment does not start with the "MDMP" header signature.
    auto req = MakeValidUploadRequest();
    req.content = BuildMultipartBody(
        kTestBoundary, {{"prod", "Chromoting"}, {"plat", "Win64"}},
        {{"upload_file_minidump", "report.dmp", "XXXXMDMP"}});
    cases.push_back({"minidump_bad_magic_prefix", std::move(req), "Chromoting",
                     "Win64", /*expect_ua_prefix=*/true, "MDMP"});
  }

  for (const auto& test_case : cases) {
    SCOPED_TRACE(test_case.name);
    const auto failures = CaptureExpectValidCrashpadUploadFailures(
        test_case.request, test_case.expected_product,
        test_case.expected_platform, test_case.expect_ua_prefix);
    ASSERT_EQ(failures.size(), 1u);
    EXPECT_NE(failures[0].find(test_case.expected_message_substring),
              std::string::npos)
        << failures[0];
  }
}

TEST(CrashpadTestUtilsTest, RejectsMalformedHeadersGzipOrMultipartFraming) {
  struct MalformedCase {
    const char* name;
    net::test_server::HttpRequest request;
    std::string_view expected_message_substring;
  };

  std::vector<MalformedCase> cases;

  {
    auto req = MakeValidUploadRequest();
    req.headers.erase("User-Agent");
    cases.push_back(
        {"missing_user_agent", std::move(req), "Missing User-Agent header"});
  }
  {
    auto req = MakeValidUploadRequest();
    req.headers.erase("Content-Type");
    cases.push_back({"missing_content_type", std::move(req),
                     "Missing Content-Type header"});
  }
  {
    // Keep a valid boundary parameter so only the MIME-type check fails.
    auto req = MakeValidUploadRequest();
    req.headers["Content-Type"] =
        base::StrCat({"application/octet-stream; boundary=", kTestBoundary});
    cases.push_back(
        {"non_multipart_content_type", std::move(req), "multipart/form-data"});
  }
  {
    auto req = MakeValidUploadRequest();
    req.headers["Content-Type"] = "multipart/form-data";
    cases.push_back({"missing_boundary_param", std::move(req),
                     "Missing multipart boundary"});
  }
  {
    // Frame the body with an empty boundary so only the non-empty boundary
    // assertion rejects the request.
    auto req = MakeValidUploadRequest();
    req.headers["Content-Type"] = "multipart/form-data; boundary=\"\"";
    req.content = BuildMultipartBody(
        "", {{"prod", "Chromoting"}, {"plat", "Win64"}},
        {{"upload_file_minidump", "report.dmp", MakeBinaryMinidumpPayload()}});
    cases.push_back(
        {"empty_boundary_param", std::move(req), "Missing multipart boundary"});
  }
  {
    auto req = MakeValidUploadRequest();
    req.headers["Content-Encoding"] = "gzip";
    req.content = "not valid gzip bytes";
    cases.push_back({"corrupt_gzip_body", std::move(req),
                     "Failed to decompress gzip Crashpad upload body"});
  }
  {
    auto req = MakeValidUploadRequest();
    req.content = "not a multipart body";
    cases.push_back({"missing_leading_boundary", std::move(req),
                     "Malformed multipart/form-data body"});
  }
  {
    // Replace only the first delimiter's trailing CRLF with two non-CRLF bytes
    // so skipping those bytes would otherwise parse a valid upload.
    auto req = MakeValidUploadRequest();
    const size_t first_crlf_pos = std::string_view(kTestBoundary).size() + 2;
    req.content.replace(first_crlf_pos, 2, "XX");
    cases.push_back({"delimiter_not_followed_by_crlf", std::move(req),
                     "Malformed multipart/form-data body"});
  }
  {
    auto req = MakeValidUploadRequest();
    req.content = base::StrCat({"--", kTestBoundary,
                                "\r\nContent-Disposition: form-data; "
                                "name=\"prod\"\r\n--",
                                kTestBoundary, "--\r\n"});
    cases.push_back({"missing_part_header_separator", std::move(req),
                     "Malformed multipart/form-data body"});
  }
  {
    // Part 1 is missing its blank header separator while part 2 has one; use a
    // non-disposition header in part 1 so only the delimiter-in-headers check
    // rejects it.
    auto req = MakeValidUploadRequest();
    req.content =
        base::StrCat({"--", kTestBoundary, "\r\nX-Other: 1\r\n", req.content});
    cases.push_back({"multi_part_missing_header_separator", std::move(req),
                     "Malformed multipart/form-data body"});
  }
  {
    auto req = MakeValidUploadRequest();
    req.content = base::StrCat(
        {"--", kTestBoundary,
         "\r\nContent-Disposition: form-data; name=\"prod\"\r\n\r\n"
         "Chromoting\r\n"});
    cases.push_back({"missing_closing_boundary", std::move(req),
                     "Malformed multipart/form-data body"});
  }
  {
    auto req = MakeValidUploadRequest();
    req.content.append("trailing_garbage");
    cases.push_back({"trailing_garbage_after_closing_boundary", std::move(req),
                     "Malformed multipart/form-data body"});
  }
  {
    auto req = MakeValidUploadRequest();
    req.content = base::StrCat(
        {"--", kTestBoundary,
         "\r\nContent-Disposition: attachment; name=\"prod\"\r\n\r\n"
         "Chromoting\r\n--",
         kTestBoundary, "--\r\n"});
    cases.push_back({"non_form_data_disposition", std::move(req),
                     "Malformed multipart/form-data body"});
  }
  {
    auto req = MakeValidUploadRequest();
    req.content = base::StrCat(
        {"--", kTestBoundary,
         "\r\nContent-Disposition: form-data\r\n\r\nChromoting\r\n--",
         kTestBoundary, "--\r\n"});
    cases.push_back({"nameless_part", std::move(req),
                     "Malformed multipart/form-data body"});
  }
  {
    // Valid `name="prod"` followed by a malformed parameter with no `=` value.
    auto req = MakeValidUploadRequest();
    const std::string_view kTarget = "name=\"prod\"";
    const size_t pos = req.content.find(kTarget);
    ASSERT_NE(pos, std::string::npos);
    req.content.insert(pos + kTarget.size(), "; bogus");
    cases.push_back({"malformed_disposition_params", std::move(req),
                     "Malformed multipart/form-data body"});
  }
  {
    // A single part with two Content-Disposition headers must be rejected.
    auto req = MakeValidUploadRequest();
    const std::string_view kTarget =
        "Content-Disposition: form-data; name=\"prod\"\r\n";
    const size_t pos = req.content.find(kTarget);
    ASSERT_NE(pos, std::string::npos);
    req.content.insert(pos + kTarget.size(), kTarget);
    cases.push_back({"duplicate_content_disposition_header", std::move(req),
                     "Malformed multipart/form-data body"});
  }
  {
    // A single Content-Disposition header with repeated `name=` parameters
    // must be rejected.
    auto req = MakeValidUploadRequest();
    const std::string_view kTarget = "name=\"prod\"";
    const size_t pos = req.content.find(kTarget);
    ASSERT_NE(pos, std::string::npos);
    req.content.insert(pos + kTarget.size(), "; name=\"prod\"");
    cases.push_back({"duplicate_name_param", std::move(req),
                     "Malformed multipart/form-data body"});
  }
  {
    auto req = MakeValidUploadRequest();
    req.content = BuildMultipartBody(
        kTestBoundary,
        {{"prod", "Chromoting"}, {"prod", "Chromoting_Win"}, {"plat", "Win64"}},
        {{"upload_file_minidump", "report.dmp", MakeBinaryMinidumpPayload()}});
    cases.push_back({"duplicate_form_field", std::move(req),
                     "Malformed multipart/form-data body"});
  }

  for (const auto& test_case : cases) {
    SCOPED_TRACE(test_case.name);
    const auto failures = CaptureExpectValidCrashpadUploadFailures(
        test_case.request, "Chromoting", "Win64");
    ASSERT_EQ(failures.size(), 1u);
    EXPECT_NE(failures[0].find(test_case.expected_message_substring),
              std::string::npos)
        << failures[0];
  }
}

}  // namespace remoting
