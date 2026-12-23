// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/frame/connection_allowlist_violation_report_body.h"

#include <set>
#include <vector>

#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/abseil-cpp/absl/cleanup/cleanup.h"
#include "third_party/blink/public/common/scheme_registry.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_connection_allowlist_disposition.h"
#include "third_party/blink/renderer/platform/wtf/text/wtf_string.h"
#include "third_party/blink/renderer/platform/wtf/vector.h"

namespace blink {
namespace {

// Test whether ConnectionAllowlistViolationReportBody::MatchId() is a pure
// function, i.e. same input will give same return value. The input values are
// randomly picked values.
TEST(ConnectionAllowlistViolationReportBodyMatchIdTest,
     SameInputGeneratesSameMatchId) {
  String url = "https://example.com/url";
  String connection = "https://destination.com/url";
  Vector<String> allowlist = {"pattern1", "pattern2"};
  V8ConnectionAllowlistDisposition disposition(
      V8ConnectionAllowlistDisposition::Enum::kEnforce);

  EXPECT_EQ(ConnectionAllowlistViolationReportBody(url, connection, allowlist,
                                                   disposition, nullptr)
                .MatchId(),
            ConnectionAllowlistViolationReportBody(url, connection, allowlist,
                                                   disposition, nullptr)
                .MatchId());

  url = "https://test.org";
  connection = "https://test2.org";
  allowlist = {"pattern3"};
  disposition = V8ConnectionAllowlistDisposition(
      V8ConnectionAllowlistDisposition::Enum::kReport);

  EXPECT_EQ(ConnectionAllowlistViolationReportBody(url, connection, allowlist,
                                                   disposition, nullptr)
                .MatchId(),
            ConnectionAllowlistViolationReportBody(url, connection, allowlist,
                                                   disposition, nullptr)
                .MatchId());
}

TEST(ConnectionAllowlistViolationReportBodyMatchIdTest,
     DifferentInputsGenerateDifferentMatchId) {
  const V8ConnectionAllowlistDisposition enforce(
      V8ConnectionAllowlistDisposition::Enum::kEnforce);
  const V8ConnectionAllowlistDisposition report(
      V8ConnectionAllowlistDisposition::Enum::kReport);

  std::set<unsigned> match_ids;

  // Input 1
  match_ids.insert(ConnectionAllowlistViolationReportBody(
                       "https://example1.com", "https://conn1.com",
                       {"a.com", "b.com"}, enforce, nullptr)
                       .MatchId());

  // Input 2 (different URL)
  match_ids.insert(ConnectionAllowlistViolationReportBody(
                       "https://example2.com", "https://conn1.com",
                       {"a.com", "b.com"}, enforce, nullptr)
                       .MatchId());

  // Input 3 (different connection)
  match_ids.insert(ConnectionAllowlistViolationReportBody(
                       "https://example1.com", "https://conn2.com",
                       {"a.com", "b.com"}, enforce, nullptr)
                       .MatchId());

  // Input 4 (different allowlist)
  match_ids.insert(ConnectionAllowlistViolationReportBody(
                       "https://example1.com", "https://conn1.com",
                       {"a.com", "c.com"}, enforce, nullptr)
                       .MatchId());

  // Input 5 (different disposition)
  match_ids.insert(ConnectionAllowlistViolationReportBody(
                       "https://example1.com", "https://conn1.com",
                       {"a.com", "b.com"}, report, nullptr)
                       .MatchId());

  // Ensure the match IDs are all distinct (meaning, the size of the set is
  // equal to the number of IDs we added).
  EXPECT_EQ(match_ids.size(), 5u);
}

TEST(ConnectionAllowlistViolationReportBodyMatchIdTest,
     MatchIdGeneratedShouldNotBeZero) {
  const V8ConnectionAllowlistDisposition enforce(
      V8ConnectionAllowlistDisposition::Enum::kEnforce);

  EXPECT_NE(ConnectionAllowlistViolationReportBody(
                "https://example1.com", "https://conn1.com", {"a.com", "b.com"},
                enforce, nullptr)
                .MatchId(),
            0u);
}

TEST(ConnectionAllowlistViolationReportBodyTest, ExtensionURLsAreIdentified) {
  const V8ConnectionAllowlistDisposition report(
      V8ConnectionAllowlistDisposition::Enum::kReport);
  const Vector<String> allowlist = {"https://example.com"};
  static constexpr char kHttpsUrl[] = "https://example.com/Path";
  static constexpr char kOtherHttpsUrl[] = "https://other.example/Resource.png";
  static constexpr char kWebRtc[] = "webrtc";
  static constexpr char kExtensionScheme[] = "chrome-extension";
  static constexpr char kUpperExtensionScheme[] = "CHROME-EXTENSION";
  static constexpr char kExtensionUrl[] =
      "chrome-extension://abcdefghijklmnopabcdefghijklmnop/icon.png";
  static constexpr char kMixedCaseExtensionUrl[] =
      "CHROME-EXTENSION://abcdefghijklmnopabcdefghijklmnop/Icon.png";

  const auto IsExtensionSource = [&](const String& url,
                                     const String& connection) -> bool {
    return ConnectionAllowlistViolationReportBody(url, connection, allowlist,
                                                  report, nullptr)
        .IsExtensionSource();
  };

  CommonSchemeRegistry::RemoveURLSchemeAsExtensionForTest(kExtensionScheme);
  absl::Cleanup remove_scheme = [] {
    CommonSchemeRegistry::RemoveURLSchemeAsExtensionForTest(kExtensionScheme);
  };

  EXPECT_FALSE(IsExtensionSource(kHttpsUrl, kExtensionScheme));
  EXPECT_FALSE(IsExtensionSource(kHttpsUrl, kExtensionUrl));
  EXPECT_FALSE(IsExtensionSource(kExtensionScheme, kHttpsUrl));
  EXPECT_FALSE(IsExtensionSource(kExtensionUrl, kHttpsUrl));

  CommonSchemeRegistry::RegisterURLSchemeAsExtension(kExtensionScheme);

  // Standard web URLs (including mixed-case paths), `"webrtc"`, and empty
  // strings are not extension sources.
  EXPECT_FALSE(IsExtensionSource(kHttpsUrl, kOtherHttpsUrl));
  EXPECT_FALSE(IsExtensionSource(kHttpsUrl, kWebRtc));
  EXPECT_FALSE(IsExtensionSource("", ""));
  EXPECT_FALSE(IsExtensionSource(kHttpsUrl, ""));
  EXPECT_FALSE(IsExtensionSource("", kHttpsUrl));

  // Bare and full extension URLs (lowercase and mixed/uppercase) in
  // `connection_` or `url_` are identified as extension sources.
  EXPECT_TRUE(IsExtensionSource(kHttpsUrl, kExtensionScheme));
  EXPECT_TRUE(IsExtensionSource(kHttpsUrl, kUpperExtensionScheme));
  EXPECT_TRUE(IsExtensionSource(kHttpsUrl, kExtensionUrl));
  EXPECT_TRUE(IsExtensionSource(kHttpsUrl, kMixedCaseExtensionUrl));
  EXPECT_TRUE(IsExtensionSource(kExtensionScheme, kHttpsUrl));
  EXPECT_TRUE(IsExtensionSource(kUpperExtensionScheme, kHttpsUrl));
  EXPECT_TRUE(IsExtensionSource(kExtensionUrl, kHttpsUrl));
  EXPECT_TRUE(IsExtensionSource(kMixedCaseExtensionUrl, kHttpsUrl));
}

}  // namespace
}  // namespace blink
