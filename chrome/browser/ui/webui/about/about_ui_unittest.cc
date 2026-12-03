// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/about/about_ui.h"

#include <stdint.h>

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "ash/constants/webui_url_constants.h"
#include "base/base64.h"
#include "base/containers/span.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/ref_counted_memory.h"
#include "base/strings/strcat.h"
#include "base/strings/string_util.h"
#include "chrome/browser/ash/login/demo_mode/demo_setup_controller.h"
#include "chrome/browser/ash/login/wizard_controller.h"
#include "chrome/browser/ui/ash/login/fake_login_display_host.h"
#include "chrome/browser/ui/webui/ash/login/demo_preferences_screen_handler.h"
#include "chrome/common/url_constants.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/grit/browser_resources.h"
#include "chrome/test/base/scoped_browser_locale.h"
#include "chromeos/ash/components/dbus/dbus_thread_manager.h"
#include "chromeos/ash/components/system/fake_statistics_provider.h"
#include "chromeos/ash/components/system/statistics_provider.h"
#include "content/public/browser/browser_thread.h"
#include "content/public/test/browser_task_environment.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/brotli/src/c/include/brotli/encode.h"
#include "third_party/zlib/google/compression_utils.h"
#include "ui/base/resource/resource_bundle.h"

namespace {

constexpr char kChromeOSCreditsPath[] =
    "/opt/google/chrome/resources/about_os_credits.html";
constexpr char kChromeOSCreditsGzipPath[] =
    "/opt/google/chrome/resources/about_os_credits.html.gz";
constexpr char kChromeOSCreditsBrotliPath[] =
    "/opt/google/chrome/resources/about_os_credits.html.br";

class TestDataReceiver {
 public:
  TestDataReceiver() = default;

  TestDataReceiver(const TestDataReceiver&) = delete;
  TestDataReceiver& operator=(const TestDataReceiver&) = delete;

  virtual ~TestDataReceiver() = default;

  bool data_received() const { return data_received_; }

  std::string data() const { return data_; }

  std::string Base64DecodedData() const {
    std::string decoded;
    base::Base64Decode(data_, &decoded);
    return decoded;
  }

  void OnDataReceived(scoped_refptr<base::RefCountedMemory> bytes) {
    data_received_ = true;
    data_ = std::string(std::string_view(
        reinterpret_cast<const char*>(bytes->front()), bytes->size()));
  }

 private:
  bool data_received_ = false;
  std::string data_;
};

}  // namespace

// Base class for ChromeOS offline terms tests.
class ChromeOSTermsTest : public testing::Test {
 public:
  ChromeOSTermsTest(const ChromeOSTermsTest&) = delete;
  ChromeOSTermsTest& operator=(const ChromeOSTermsTest&) = delete;

 protected:
  ChromeOSTermsTest() = default;
  ~ChromeOSTermsTest() override = default;

  void SetUp() override {
    // Create root tmp directory for fake ARC ToS data.
    base::FilePath root_path;
    base::CreateNewTempDirectory(FILE_PATH_LITERAL(""), &root_path);
    ASSERT_TRUE(preinstalled_offline_resources_dir_.Set(root_path));
    arc_tos_dir_ =
        preinstalled_offline_resources_dir_.GetPath().Append("arc_tos");
    ASSERT_TRUE(base::CreateDirectory(arc_tos_dir_));

    tested_html_source_ = std::make_unique<AboutUIHTMLSource>(
        chrome::kChromeUITermsHost, nullptr);
  }

  // Creates directory for the given |locale| that contains terms.html. Writes
  // the |locale| string to the created file.
  bool CreateTermsForLocale(const std::string& locale) {
    base::FilePath dir = arc_tos_dir_.Append(base::ToLowerASCII(locale));
    if (!base::CreateDirectory(dir)) {
      return false;
    }

    return base::WriteFile(dir.AppendASCII("terms.html"), locale);
  }

  // Creates directory for the given |locale| that contains privacy_policy.pdf.
  // Writes the |locale| string to the created file.
  bool CreatePrivacyPolicyForLocale(const std::string& locale) {
    base::FilePath dir = arc_tos_dir_.Append(base::ToLowerASCII(locale));
    if (!base::CreateDirectory(dir)) {
      return false;
    }

    return base::WriteFile(dir.AppendASCII("privacy_policy.pdf"), locale);
  }

  // Sets device region in VPD.
  void SetRegion(const std::string& region) {
    statistics_provider_.SetMachineStatistic(ash::system::kRegionKey, region);
  }

  // Starts data request with the |request_url|.
  void StartRequest(const std::string& request_url,
                    TestDataReceiver* data_receiver) {
    content::WebContents::Getter wc_getter;
    tested_html_source_->StartDataRequest(
        GURL(base::StrCat(
            {"chrome://", chrome::kChromeUITermsHost, "/", request_url})),
        std::move(wc_getter),
        base::BindOnce(&TestDataReceiver::OnDataReceived,
                       base::Unretained(data_receiver)));
    task_environment_.RunUntilIdle();
  }

  const base::FilePath& PreinstalledOfflineResourcesPath() {
    return preinstalled_offline_resources_dir_.GetPath();
  }

 private:
  base::ScopedTempDir preinstalled_offline_resources_dir_;
  base::FilePath arc_tos_dir_;

  content::BrowserTaskEnvironment task_environment_;

  ash::system::ScopedFakeStatisticsProvider statistics_provider_;

  std::unique_ptr<AboutUIHTMLSource> tested_html_source_;
};

TEST_F(ChromeOSTermsTest, NoData) {
  SetRegion("ca");
  ScopedBrowserLocale browser_locale("en-CA");

  TestDataReceiver terms_data_receiver;
  StartRequest(ash::kChromeUITermsArcTermsURLPath, &terms_data_receiver);

  EXPECT_FALSE(terms_data_receiver.data_received());
  EXPECT_EQ("", terms_data_receiver.data());

  TestDataReceiver privacy_policy_data_receiver;
  StartRequest(ash::kChromeUITermsArcPrivacyPolicyURLPath,
               &privacy_policy_data_receiver);

  EXPECT_FALSE(privacy_policy_data_receiver.data_received());
  EXPECT_EQ("", privacy_policy_data_receiver.data());
}

// Base class for ChromeOS offline terms tests.
class ChromeOSCreditsTest : public testing::Test {
 public:
  ChromeOSCreditsTest(const ChromeOSCreditsTest&) = delete;
  ChromeOSCreditsTest& operator=(const ChromeOSCreditsTest&) = delete;

 protected:
  ChromeOSCreditsTest() = default;
  ~ChromeOSCreditsTest() override = default;

  void SetUp() override {
    ASSERT_TRUE(resources_dir_.CreateUniqueTempDir());

    tested_html_source_ = std::make_unique<AboutUIHTMLSource>(
        ash::kChromeUIOSCreditsHost, nullptr);
    tested_html_source_->SetOSCreditsPrefixForTesting(resources_dir_.GetPath());
  }

  bool CreateHtmlCredits(std::string_view contents = kTestHtml) {
    return base::WriteFile(resources_dir_.GetPath().Append(
                               base::FilePath(kChromeOSCreditsPath).BaseName()),
                           contents);
  }

  bool CreateCompressedHtmlCredits(std::string_view contents = kTestHtml) {
    std::string compressed;
    if (!compression::GzipCompress(std::string(contents), &compressed)) {
      return false;
    }
    return base::WriteFile(
        resources_dir_.GetPath().Append(
            base::FilePath(kChromeOSCreditsGzipPath).BaseName()),
        compressed);
  }

  std::optional<std::vector<uint8_t>> BrotliCompress(
      std::string_view contents,
      int window_bits = BROTLI_DEFAULT_WINDOW) {
    std::vector<uint8_t> compressed(
        BrotliEncoderMaxCompressedSize(contents.size()));
    size_t compressed_size = compressed.size();
    if (!BrotliEncoderCompress(BROTLI_DEFAULT_QUALITY, window_bits,
                               BROTLI_MODE_TEXT, contents.size(),
                               base::as_byte_span(contents).data(),
                               &compressed_size, compressed.data())) {
      return std::nullopt;
    }
    compressed.resize(compressed_size);
    return compressed;
  }

  bool WriteRawBrotliCredits(base::span<const uint8_t> data) {
    return base::WriteFile(
        resources_dir_.GetPath().Append(
            base::FilePath(kChromeOSCreditsBrotliPath).BaseName()),
        data);
  }

  bool CreateBrotliCompressedHtmlCredits(
      std::string_view contents = kTestHtml,
      int window_bits = BROTLI_DEFAULT_WINDOW) {
    std::optional<std::vector<uint8_t>> compressed =
        BrotliCompress(contents, window_bits);
    if (!compressed) {
      return false;
    }
    return WriteRawBrotliCredits(*compressed);
  }

  void ExpectBundledCredits(const TestDataReceiver& data_receiver) const {
    const std::string bundled =
        ui::ResourceBundle::GetSharedInstance().LoadDataResourceString(
            IDR_OS_CREDITS_HTML);
    ASSERT_FALSE(bundled.empty());
    EXPECT_TRUE(data_receiver.data_received());
    EXPECT_EQ(data_receiver.data(), bundled);
  }

  // Starts data request with the |request_url|.
  void StartRequest(TestDataReceiver* data_receiver) {
    content::WebContents::Getter wc_getter;
    tested_html_source_->StartDataRequest(
        GURL(base::StrCat({"chrome://", ash::kChromeUIOSCreditsHost, "/"})),
        std::move(wc_getter),
        base::BindOnce(&TestDataReceiver::OnDataReceived,
                       base::Unretained(data_receiver)));
    task_environment_.RunUntilIdle();
  }

 protected:
  static constexpr char kTestHtml[] = "<html><body>test</body></html>";

 private:
  base::ScopedTempDir resources_dir_;

  content::BrowserTaskEnvironment task_environment_;

  ash::system::ScopedFakeStatisticsProvider statistics_provider_;

  std::unique_ptr<AboutUIHTMLSource> tested_html_source_;
};

// Verify that it reads decompressed html file
TEST_F(ChromeOSCreditsTest, Decompressed) {
  ASSERT_TRUE(CreateHtmlCredits());
  TestDataReceiver data_receiver;
  StartRequest(&data_receiver);

  EXPECT_TRUE(data_receiver.data_received());
  EXPECT_EQ(data_receiver.data(), kTestHtml);
}

// Verify that it reads compressed html file
TEST_F(ChromeOSCreditsTest, Compressed) {
  ASSERT_TRUE(CreateCompressedHtmlCredits());
  TestDataReceiver data_receiver;
  StartRequest(&data_receiver);

  EXPECT_TRUE(data_receiver.data_received());
  EXPECT_EQ(data_receiver.data(), kTestHtml);
}

// Verify that it reads brotli compressed html file
TEST_F(ChromeOSCreditsTest, BrotliCompressed) {
  ASSERT_TRUE(CreateBrotliCompressedHtmlCredits());
  TestDataReceiver data_receiver;
  StartRequest(&data_receiver);

  EXPECT_TRUE(data_receiver.data_received());
  EXPECT_EQ(data_receiver.data(), kTestHtml);
}

// Verify that streaming brotli decompression handles payloads larger than the
// internal output chunk buffer.
TEST_F(ChromeOSCreditsTest, BrotliCompressedLarge) {
  std::string large_html;
  large_html.reserve(150 * 1024);
  for (int i = 0; i < 5000; ++i) {
    large_html += kTestHtml;
  }
  ASSERT_TRUE(CreateBrotliCompressedHtmlCredits(large_html));
  TestDataReceiver data_receiver;
  StartRequest(&data_receiver);

  EXPECT_TRUE(data_receiver.data_received());
  EXPECT_EQ(data_receiver.data(), large_html);
}

// Verify that brotli decompression supports large-window streams.
TEST_F(ChromeOSCreditsTest, BrotliCompressedLargeWindow) {
  ASSERT_TRUE(CreateBrotliCompressedHtmlCredits(kTestHtml,
                                                BROTLI_LARGE_MAX_WINDOW_BITS));
  TestDataReceiver data_receiver;
  StartRequest(&data_receiver);

  EXPECT_TRUE(data_receiver.data_received());
  EXPECT_EQ(data_receiver.data(), kTestHtml);
}

// Verify that gzip is preferred over brotli when both exist.
TEST_F(ChromeOSCreditsTest, GzipPreferredOverBrotli) {
  constexpr char kGzipHtml[] = "<html><body>gzip</body></html>";
  constexpr char kBrotliHtml[] = "<html><body>brotli</body></html>";
  ASSERT_TRUE(CreateCompressedHtmlCredits(kGzipHtml));
  ASSERT_TRUE(CreateBrotliCompressedHtmlCredits(kBrotliHtml));
  TestDataReceiver data_receiver;
  StartRequest(&data_receiver);

  EXPECT_TRUE(data_receiver.data_received());
  EXPECT_EQ(data_receiver.data(), kGzipHtml);
}

// Verify that a corrupted brotli file falls back to the bundled resource.
TEST_F(ChromeOSCreditsTest, BrotliCorrupted) {
  // 0x91 triggers BROTLI_DECODER_ERROR_FORMAT_WINDOW_BITS in the header.
  constexpr uint8_t kCorruptedBrotli[] = {0x91, 0xff, 0xff, 0xff};
  ASSERT_TRUE(WriteRawBrotliCredits(kCorruptedBrotli));
  TestDataReceiver data_receiver;
  StartRequest(&data_receiver);

  ExpectBundledCredits(data_receiver);
}

// Verify that it falls back to a default
TEST_F(ChromeOSCreditsTest, Neither) {
  TestDataReceiver data_receiver;
  StartRequest(&data_receiver);

  EXPECT_TRUE(data_receiver.data_received());
  EXPECT_NE(data_receiver.data(), kTestHtml);
  EXPECT_FALSE(data_receiver.data().empty());
}
