// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/drive_picker_host/drive_picker_sanitizer.h"

#include <limits>
#include <optional>
#include <string>
#include <string_view>

#include "chrome/browser/ui/views/drive_picker_host/drive_picker_result_handler.mojom.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

namespace {

drive_picker_host::mojom::DriveFilePtr CreateValidFile() {
  auto file = drive_picker_host::mojom::DriveFile::New();
  file->id = "valid-id_123";
  file->mime_type = "application/pdf";
  file->name = "test.pdf";
  file->type = "document";
  file->size_bytes = 1024;
  return file;
}

}  // namespace

class DrivePickerSanitizerTest : public testing::Test {};

TEST_F(DrivePickerSanitizerTest, SanitizeValidDocument) {
  auto file = CreateValidFile();
  file->resource_key = "valid-key";

  auto sanitized = DrivePickerSanitizer::Sanitize(file);

  ASSERT_TRUE(sanitized.has_value());
  EXPECT_EQ(sanitized->drive_id, "valid-id_123");
  EXPECT_EQ(sanitized->mime_type, "application/pdf");
  EXPECT_EQ(sanitized->file_name, "test.pdf");
  EXPECT_EQ(sanitized->size_bytes, 1024u);
  EXPECT_EQ(sanitized->resource_key, "valid-key");
  EXPECT_FALSE(sanitized->thumbnail_url.has_value());
}

TEST_F(DrivePickerSanitizerTest, SanitizeValidFile) {
  auto file = CreateValidFile();
  file->type = "file";
  file->mime_type = "application/zip";
  file->name = "test.zip";
  file->resource_key = "valid-key";

  auto sanitized = DrivePickerSanitizer::Sanitize(file);

  ASSERT_TRUE(sanitized.has_value());
  EXPECT_EQ(sanitized->drive_id, "valid-id_123");
  EXPECT_EQ(sanitized->mime_type, "application/zip");
  EXPECT_EQ(sanitized->file_name, "test.zip");
  EXPECT_EQ(sanitized->size_bytes, 1024u);
  EXPECT_EQ(sanitized->resource_key, "valid-key");
  EXPECT_FALSE(sanitized->thumbnail_url.has_value());
}

TEST_F(DrivePickerSanitizerTest, SanitizeValidPhotoWithThumbnail) {
  auto file = CreateValidFile();
  file->type = "photo";
  GURL valid_url(
      "https://lh3.googleusercontent.com/drive-storage/"
      "AJQWtBOI_xcNPWAVolLfcNDZGWus_ELL8GP-ZYLdkxOcPlUxsVOMr5jn-"
      "i261zxtYVcpA0kZeP"
      "sVWT2Ghrxdg03aoJYX7t9vlc4ojecNyW7QNrP6muY9-"
      "wvmO77SsiXHrwnU2GbRCt2V9NDv62u2"
      "R96rpvI=s220");
  file->thumbnail_url = valid_url;

  auto sanitized = DrivePickerSanitizer::Sanitize(file);

  ASSERT_TRUE(sanitized.has_value());
  ASSERT_TRUE(sanitized->thumbnail_url.has_value());
  EXPECT_EQ(sanitized->thumbnail_url.value(), valid_url);
}

TEST_F(DrivePickerSanitizerTest, SanitizeValidPhotoWithDThumbnail) {
  auto file = CreateValidFile();
  file->type = "photo";
  GURL valid_url(
      "https://lh3.googleusercontent.com/d/"
      "1aBcD2eFgH3iJkL4mN-oPqR5sTuvWxYz0=s220");
  file->thumbnail_url = valid_url;

  auto sanitized = DrivePickerSanitizer::Sanitize(file);

  ASSERT_TRUE(sanitized.has_value());
  ASSERT_TRUE(sanitized->thumbnail_url.has_value());
  EXPECT_EQ(sanitized->thumbnail_url.value(), valid_url);
}

TEST_F(DrivePickerSanitizerTest, BlocksInvalidThumbnailUrl) {
  {
    auto file = CreateValidFile();
    file->type = "photo";
    file->thumbnail_url = GURL("https://malicious.com/not-drive-storage/AJQWt");
    auto sanitized = DrivePickerSanitizer::Sanitize(file);
    ASSERT_TRUE(sanitized.has_value());
    EXPECT_FALSE(sanitized->thumbnail_url.has_value());
  }
  // Blocks http scheme even if host is valid.
  {
    auto file = CreateValidFile();
    file->type = "photo";
    file->thumbnail_url =
        GURL("http://lh3.googleusercontent.com/drive-storage/AJQWt");
    auto sanitized = DrivePickerSanitizer::Sanitize(file);
    ASSERT_TRUE(sanitized.has_value());
    EXPECT_FALSE(sanitized->thumbnail_url.has_value());
  }
  // Blocks chrome-extension scheme even if host is valid.
  {
    auto file = CreateValidFile();
    file->type = "photo";
    file->thumbnail_url = GURL(
        "chrome-extension://lh3.googleusercontent.com/drive-storage/AJQWt");
    auto sanitized = DrivePickerSanitizer::Sanitize(file);
    ASSERT_TRUE(sanitized.has_value());
    EXPECT_FALSE(sanitized->thumbnail_url.has_value());
  }
}

TEST_F(DrivePickerSanitizerTest, BlocksThumbnailForNonPhotoOrVideo) {
  auto file = CreateValidFile();
  file->type = "document";
  file->thumbnail_url = GURL(
      "https://lh3.googleusercontent.com/drive-storage/"
      "AJQWtBOI_xcNPWAVolLfcNDZGWus_ELL8GP-ZYLdkxOcPlUxsVOMr5jn-"
      "i261zxtYVcpA0kZeP"
      "sVWT2Ghrxdg03aoJYX7t9vlc4ojecNyW7QNrP6muY9-"
      "wvmO77SsiXHrwnU2GbRCt2V9NDv62u2"
      "R96rpvI=s220");

  auto sanitized = DrivePickerSanitizer::Sanitize(file);

  ASSERT_TRUE(sanitized.has_value());
  EXPECT_FALSE(sanitized->thumbnail_url.has_value());
}

TEST_F(DrivePickerSanitizerTest, SanitizeValidVideoWithThumbnail) {
  auto file = CreateValidFile();
  file->type = "video";
  GURL valid_url(
      "https://lh3.googleusercontent.com/drive-storage/"
      "AJQWtBOI_xcNPWAVolLfcNDZGWus_ELL8GP-ZYLdkxOcPlUxsVOMr5jn-"
      "i261zxtYVcpA0kZeP"
      "sVWT2Ghrxdg03aoJYX7t9vlc4ojecNyW7QNrP6muY9-"
      "wvmO77SsiXHrwnU2GbRCt2V9NDv62u2"
      "R96rpvI=s220");
  file->thumbnail_url = valid_url;

  auto sanitized = DrivePickerSanitizer::Sanitize(file);

  ASSERT_TRUE(sanitized.has_value());
  ASSERT_TRUE(sanitized->thumbnail_url.has_value());
  EXPECT_EQ(sanitized->thumbnail_url.value(), valid_url);
}

TEST_F(DrivePickerSanitizerTest, BlocksInvalidThumbnailUrlForVideo) {
  auto file = CreateValidFile();
  file->type = "video";
  file->thumbnail_url = GURL("https://malicious.com/not-drive-storage/AJQWt");
  auto sanitized = DrivePickerSanitizer::Sanitize(file);
  ASSERT_TRUE(sanitized.has_value());
  EXPECT_FALSE(sanitized->thumbnail_url.has_value());
}

TEST_F(DrivePickerSanitizerTest, AllowsCorrectDriveGoogleComUrls) {
  auto valid_cases = {"https://drive.google.com/thumbnail",
                      "https://drive.google.com/thumbnail?id=123"};

  for (const auto* url : valid_cases) {
    auto file = CreateValidFile();
    file->type = "photo";
    file->thumbnail_url = GURL(url);
    auto sanitized = DrivePickerSanitizer::Sanitize(file);
    ASSERT_TRUE(sanitized.has_value());
    EXPECT_TRUE(sanitized->thumbnail_url.has_value()) << "Failed for: " << url;
  }
}

TEST_F(DrivePickerSanitizerTest, BlocksInvalidDriveGoogleComUrls) {
  auto invalid_cases = {
      "https://drive.google.com/thumbnail_abc",
      "https://drive.google.com/file/d/ABC-123_xyz=/edit",
      "https://drive.google.com/file/d//view",
      "https://drive.google.com/file/d/abc^def/view",
      "https://drive.google.com/file/d/ABC-123_xyz=/view",
      "https://drive.google.com/file/d/ABC-123_xyz=/preview",
      "https://drive.google.com/file/d/ABC-123_xyz=/view?usp=sharing"};

  for (const auto* url : invalid_cases) {
    auto file = CreateValidFile();
    file->type = "photo";
    file->thumbnail_url = GURL(url);
    auto sanitized = DrivePickerSanitizer::Sanitize(file);
    ASSERT_TRUE(sanitized.has_value());
    EXPECT_FALSE(sanitized->thumbnail_url.has_value())
        << "Should have failed for: " << url;
  }
}

TEST_F(DrivePickerSanitizerTest, ThrowsOnInvalidId) {
  auto file = CreateValidFile();
  file->id = "invalid id with spaces";

  auto sanitized = DrivePickerSanitizer::Sanitize(file);

  EXPECT_FALSE(sanitized.has_value());
}

TEST_F(DrivePickerSanitizerTest, ThrowsOnUnsupportedType) {
  auto file = CreateValidFile();
  file->type = "unsupported";

  auto sanitized = DrivePickerSanitizer::Sanitize(file);

  EXPECT_FALSE(sanitized.has_value());
}

TEST_F(DrivePickerSanitizerTest, SanitizesInvalidResourceKey) {
  auto file = CreateValidFile();
  file->resource_key = "invalid key";

  auto sanitized = DrivePickerSanitizer::Sanitize(file);

  ASSERT_TRUE(sanitized.has_value());
  EXPECT_FALSE(sanitized->resource_key.has_value());
}

TEST_F(DrivePickerSanitizerTest, SanitizeDriveIconUrl) {
  // Valid hosts and paths.
  EXPECT_EQ(DrivePickerSanitizer::SanitizeDriveIconUrl(
                "https://drive-thirdparty.googleusercontent.com/16/type/pdf"),
            GURL("https://drive-thirdparty.googleusercontent.com/16/type/pdf"));
  EXPECT_EQ(DrivePickerSanitizer::SanitizeDriveIconUrl(
                "https://lh3.googleusercontent.com/16/hype/image/png"),
            GURL("https://lh3.googleusercontent.com/16/hype/image/png"));
  EXPECT_EQ(DrivePickerSanitizer::SanitizeDriveIconUrl(
                "https://lh6.googleusercontent.com/16/type/video/mp4"),
            GURL("https://lh6.googleusercontent.com/16/type/video/mp4"));

  // Invalid hosts
  EXPECT_TRUE(DrivePickerSanitizer::SanitizeDriveIconUrl(
                  "https://malicious.com/16/type/pdf")
                  .is_empty());
  EXPECT_TRUE(DrivePickerSanitizer::SanitizeDriveIconUrl(
                  "https://lh7.googleusercontent.com/16/type/pdf")
                  .is_empty());

  // Invalid URL string
  EXPECT_TRUE(
      DrivePickerSanitizer::SanitizeDriveIconUrl("not-a-url").is_empty());
}

TEST_F(DrivePickerSanitizerTest, SanitizeCopiesSanitizedIconUrl) {
  auto file = CreateValidFile();
  GURL valid_icon_url(
      "https://drive-thirdparty.googleusercontent.com/16/type/pdf");
  file->icon_url = valid_icon_url;

  auto sanitized = DrivePickerSanitizer::Sanitize(file);

  ASSERT_TRUE(sanitized.has_value());
  ASSERT_TRUE(sanitized->icon_url.has_value());
  EXPECT_EQ(sanitized->icon_url.value(), valid_icon_url);
}

TEST_F(DrivePickerSanitizerTest, ThrowsOnInvalidMetadata) {
  {
    auto file = CreateValidFile();
    file->name = "";
    auto sanitized = DrivePickerSanitizer::Sanitize(file);
    EXPECT_FALSE(sanitized.has_value());
  }
  {
    auto file = CreateValidFile();
    file->mime_type = "";
    auto sanitized = DrivePickerSanitizer::Sanitize(file);
    EXPECT_FALSE(sanitized.has_value());
  }
  {
    auto file = CreateValidFile();
    file->mime_type = "invalid-mime-no-slash";
    auto sanitized = DrivePickerSanitizer::Sanitize(file);
    EXPECT_FALSE(sanitized.has_value());
  }
  {
    auto file = CreateValidFile();
    file->mime_type = "text / html";  // Spaces are generally not allowed in the
                                      // type/subtype tokens
    auto sanitized = DrivePickerSanitizer::Sanitize(file);
    EXPECT_FALSE(sanitized.has_value());
  }
}

TEST_F(DrivePickerSanitizerTest, SanitizesVideoDurationSec) {
  {
    auto file = CreateValidFile();
    file->type = "video";
    file->mime_type = "video/mp4";
    file->video_duration_sec = 3660.5;
    auto sanitized = DrivePickerSanitizer::Sanitize(file);
    ASSERT_TRUE(sanitized.has_value());
    EXPECT_EQ(sanitized->video_duration_sec, 3660.5);
  }
  {
    auto file = CreateValidFile();
    file->video_duration_sec = 0.0;
    auto sanitized = DrivePickerSanitizer::Sanitize(file);
    ASSERT_TRUE(sanitized.has_value());
    EXPECT_EQ(sanitized->video_duration_sec, 0.0);
  }
  for (double invalid : {-1.0, std::numeric_limits<double>::quiet_NaN(),
                         std::numeric_limits<double>::infinity(),
                         -std::numeric_limits<double>::infinity()}) {
    auto file = CreateValidFile();
    file->video_duration_sec = invalid;
    auto sanitized = DrivePickerSanitizer::Sanitize(file);
    ASSERT_TRUE(sanitized.has_value());
    EXPECT_EQ(sanitized->video_duration_sec, std::nullopt);
  }
}

TEST_F(DrivePickerSanitizerTest, StripsInvisibleCharactersFromFileName) {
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
    auto file = CreateValidFile();
    file->name = std::string(test_case.name);
    auto sanitized = DrivePickerSanitizer::Sanitize(file);
    ASSERT_TRUE(sanitized.has_value());
    EXPECT_EQ(sanitized->file_name, "report.pdf");
  }
}

TEST_F(DrivePickerSanitizerTest, KeepsVisibleNonAsciiFileName) {
  for (const char* name :
       {"\u62A5\u544A \u8CC7\u6599.pdf",
        "R\u00E9sum\u00E9 d\u2019\u00E9t\u00E9.pdf",
        "\u062A\u0642\u0631\u064A\u0631.pdf", "Report \U0001F600.pdf"}) {
    SCOPED_TRACE(name);
    auto file = CreateValidFile();
    file->name = name;
    auto sanitized = DrivePickerSanitizer::Sanitize(file);
    ASSERT_TRUE(sanitized.has_value());
    EXPECT_EQ(sanitized->file_name, name);
  }
}

TEST_F(DrivePickerSanitizerTest,
       RejectsFileNameWithOnlyInvisibleOrWhitespaceCharacters) {
  for (const char* name :
       {"\u200B\u202E\U000E0041\n", "   ", "\u200B ", "\u00A0\u3000"}) {
    SCOPED_TRACE(name);
    auto file = CreateValidFile();
    file->name = name;
    EXPECT_FALSE(DrivePickerSanitizer::Sanitize(file).has_value());
  }
}

TEST_F(DrivePickerSanitizerTest, RejectsFileNameWithInvalidUtf8) {
  // A Mojo `string` is not validated as UTF-8 when it is deserialized in C++.
  for (const char* name : {"report\xff.pdf", "report\xC3", "\xED\xA0\x80.pdf",
                           "\xC0\xAF.pdf", "\xF4\x90\x80\x80.pdf"}) {
    SCOPED_TRACE(name);
    auto file = CreateValidFile();
    file->name = name;
    EXPECT_FALSE(DrivePickerSanitizer::Sanitize(file).has_value());
  }
}
