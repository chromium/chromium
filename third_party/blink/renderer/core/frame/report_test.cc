// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/frame/report.h"

#include <vector>

#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/abseil-cpp/absl/cleanup/cleanup.h"
#include "third_party/blink/public/common/scheme_registry.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_connection_allowlist_disposition.h"
#include "third_party/blink/renderer/core/frame/connection_allowlist_violation_report_body.h"
#include "third_party/blink/renderer/core/frame/csp/csp_hash_report_body.h"
#include "third_party/blink/renderer/core/frame/document_policy_violation_report_body.h"
#include "third_party/blink/renderer/core/frame/location_report_body.h"
#include "third_party/blink/renderer/core/frame/permissions_policy_violation_report_body.h"
#include "third_party/blink/renderer/platform/heap/garbage_collected.h"
#include "third_party/blink/renderer/platform/wtf/text/wtf_string.h"
#include "third_party/blink/renderer/platform/wtf/vector.h"

namespace blink {
namespace {

// Test whether Report::MatchId() is a pure function, i.e. same input
// will give same return value.
// The input values are randomly picked values.
TEST(ReportMatchIdTest, SameInputGeneratesSameMatchId) {
  String type = ReportType::kDocumentPolicyViolation;
  String url = "";
  String feature_id = "feature_id";
  String message = "";
  String disposition = "report";
  String resource_url = "";
  ReportBody* body = MakeGarbageCollected<DocumentPolicyViolationReportBody>(
      feature_id, message, disposition, resource_url);
  EXPECT_EQ(Report(type, url, body).MatchId(),
            Report(type, url, body).MatchId());

  type = ReportType::kDocumentPolicyViolation;
  url = "https://example.com";
  feature_id = "font-display-late-swap";
  message = "document policy violation";
  disposition = "enforce";
  resource_url = "https://example.com/resource.png";
  body = MakeGarbageCollected<DocumentPolicyViolationReportBody>(
      feature_id, message, disposition, resource_url);
  EXPECT_EQ(Report(type, url, body).MatchId(),
            Report(type, url, body).MatchId());
}

bool AllDistinct(const std::vector<unsigned>& match_ids) {
  return match_ids.size() ==
         std::set<unsigned>(match_ids.begin(), match_ids.end()).size();
}

const struct {
  const char* feature_id;
  const char* message;
  const char* disposition;
  const char* resource_url;
  const char* url;
} kReportInputs[] = {
    {"a", "b", "c", "d", ""},
    {"a", "b", "c", "d", "url"},
};

TEST(ReportMatchIdTest, DifferentInputsGenerateDifferentMatchId) {
  std::vector<unsigned> match_ids;
  for (const auto& input : kReportInputs) {
    match_ids.push_back(
        Report(ReportType::kDocumentPolicyViolation, input.url,
               MakeGarbageCollected<DocumentPolicyViolationReportBody>(
                   input.feature_id, input.message, input.disposition,
                   input.resource_url))
            .MatchId());
    match_ids.push_back(
        Report(ReportType::kPermissionsPolicyViolation, input.url,
               MakeGarbageCollected<PermissionsPolicyViolationReportBody>(
                   input.feature_id, input.message, input.disposition, "", "",
                   nullptr))
            .MatchId());
  }
  EXPECT_TRUE(AllDistinct(match_ids));
}

TEST(ReportMatchIdTest, MatchIdGeneratedShouldNotBeZero) {
  for (const auto& input : kReportInputs) {
    EXPECT_NE(Report(ReportType::kDocumentPolicyViolation, input.url,
                     MakeGarbageCollected<DocumentPolicyViolationReportBody>(
                         input.feature_id, input.message, input.disposition,
                         input.resource_url))
                  .MatchId(),
              0u);
  }
}

TEST(ReportTest, ExtensionURLsAreNotReported) {
  CommonSchemeRegistry::RegisterURLSchemeAsExtension("chrome-extension");
  EXPECT_TRUE(Report(ReportType::kDocumentPolicyViolation,
                     "https://example.com/",
                     MakeGarbageCollected<DocumentPolicyViolationReportBody>(
                         "feature", "message", "disposition",
                         "https://example.com/script.js"))
                  .ShouldSendReport());
  EXPECT_FALSE(Report(ReportType::kDocumentPolicyViolation,
                      "https://example.com/",
                      MakeGarbageCollected<DocumentPolicyViolationReportBody>(
                          "feature", "message", "disposition",
                          "chrome-extension://abcdefghijklmnopabcdefghijklmnop/"
                          "scripts/script.js"))
                   .ShouldSendReport());
  // This is false for now; all reports from extension scripts are blocked, even
  // if the report comes from the extension itself.
  EXPECT_FALSE(Report(ReportType::kDocumentPolicyViolation,
                      "chrome-extension://abcdefghijklmnopabcdefghijklmnop/"
                      "background_page.html",
                      MakeGarbageCollected<DocumentPolicyViolationReportBody>(
                          "feature", "message", "disposition",
                          "chrome-extension://abcdefghijklmnopabcdefghijklmnop/"
                          "scripts/script.js"))
                   .ShouldSendReport());
}

// Regression test for crbug.com/513824957.
TEST(ReportTest, CSPHashExtensionURLsAreNotReported) {
  CommonSchemeRegistry::RegisterURLSchemeAsExtension("chrome-extension");
  // A report for a web URL should be sent.
  EXPECT_TRUE(Report(ReportType::kCSPHash, "https://example.com/",
                     MakeGarbageCollected<CSPHashReportBody>(
                         "https://example.com/script.js", "hash", "type",
                         "destination"))
                  .ShouldSendReport());
  // A report for an extension URL should NOT be sent.
  // This test will FAIL if CSPHashReportBody does not override
  // IsExtensionSource.
  EXPECT_FALSE(Report(ReportType::kCSPHash, "https://example.com/",
                      MakeGarbageCollected<CSPHashReportBody>(
                          "chrome-extension", "hash", "type", "destination"))
                   .ShouldSendReport());
}

// Regression test for crbug.com/575309650.
TEST(ReportTest, ConnectionAllowlistExtensionURLsAreNotReported) {
  static constexpr char kExtensionScheme[] = "chrome-extension";
  CommonSchemeRegistry::RegisterURLSchemeAsExtension(kExtensionScheme);
  absl::Cleanup remove_scheme = [] {
    CommonSchemeRegistry::RemoveURLSchemeAsExtensionForTest(kExtensionScheme);
  };
  const Vector<String> allowlist = {"https://example.com"};
  const V8ConnectionAllowlistDisposition disposition(
      V8ConnectionAllowlistDisposition::Enum::kReport);
  // A report for a web URL should be sent.
  EXPECT_TRUE(
      Report(ReportType::kConnectionAllowlistViolation, "https://example.com/",
             MakeGarbageCollected<ConnectionAllowlistViolationReportBody>(
                 "https://example.com/", "https://other.example/resource.png",
                 allowlist, disposition, nullptr))
          .ShouldSendReport());
  // A report for an extension URL should not be sent.
  EXPECT_FALSE(
      Report(ReportType::kConnectionAllowlistViolation, "https://example.com/",
             MakeGarbageCollected<ConnectionAllowlistViolationReportBody>(
                 "https://example.com/", kExtensionScheme, allowlist,
                 disposition, nullptr))
          .ShouldSendReport());
}

}  // namespace
}  // namespace blink
