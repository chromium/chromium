// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/contextual_search/drive_file_sanitizer.h"

#include <optional>
#include <string_view>

#include "testing/gtest/include/gtest/gtest.h"

namespace contextual_search {

TEST(DriveFileSanitizerTest, IsValidDriveId) {
  EXPECT_TRUE(IsValidDriveId("valid-id_123"));
  EXPECT_FALSE(IsValidDriveId(""));
  EXPECT_FALSE(IsValidDriveId("invalid id with spaces"));
  EXPECT_FALSE(IsValidDriveId("bad/id"));
}

TEST(DriveFileSanitizerTest, StripsInvisibleCharactersFromFileName) {
  static constexpr struct {
    const char* description;
    std::string_view name;
  } kCases[] = {
      {"C0 controls", "re\x01po\trt\n.pdf\x7f"},
      {"Embedded NUL", std::string_view("re\0port.pdf", 11)},
      {"C1 controls", "re\u0080port\u009f.pdf"},
      {"Tag characters", "report\U000E0001\U000E0041\U000E007F.pdf"},
      {"Zero-width characters", "re\u200Bpo\u200Crt\u200D.\u2060pdf\uFEFF"},
      {"BiDi embeddings and overrides",
       "\u202Are\u202Bpo\u202Crt\u202D.pdf\u202E"},
      {"BiDi isolates", "\u2066re\u2067po\u2068rt\u2069.pdf"},
      {"BiDi marks", "re\u200Epo\u200Frt\u061C.pdf"},
      {"Variation selectors", "re\uFE00port\uFE0F.pdf\U000E0100"},
      {"Line and paragraph separators", "report\u2028.\u2029pdf"},
      {"Soft hyphen", "re\u00ADport.pdf"},
  };

  for (const auto& test_case : kCases) {
    SCOPED_TRACE(test_case.description);
    EXPECT_EQ(SanitizeDriveFileName(test_case.name), "report.pdf");
  }
}

TEST(DriveFileSanitizerTest, KeepsVisibleNonAsciiFileName) {
  for (const char* name :
       {"\u62A5\u544A \u8CC7\u6599.pdf",
        "R\u00E9sum\u00E9 d\u2019\u00E9t\u00E9.pdf",
        "\u062A\u0642\u0631\u064A\u0631.pdf", "Report \U0001F600.pdf"}) {
    SCOPED_TRACE(name);
    EXPECT_EQ(SanitizeDriveFileName(name), name);
  }
}

TEST(DriveFileSanitizerTest, RejectsEmptyInvisibleWhitespaceAndInvalidUtf8) {
  for (const char* name :
       {"", "\u200B\u202E\U000E0041\n", "   ", "\u200B ", "\u00A0\u3000",
        "report\xff.pdf", "report\xC3", "\xED\xA0\x80.pdf", "\xC0\xAF.pdf",
        "\xF4\x90\x80\x80.pdf"}) {
    SCOPED_TRACE(name);
    EXPECT_EQ(SanitizeDriveFileName(name), std::nullopt);
  }
}

}  // namespace contextual_search
