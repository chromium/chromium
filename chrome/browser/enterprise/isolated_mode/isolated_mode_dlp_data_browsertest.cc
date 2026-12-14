// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/base64.h"
#include "base/command_line.h"
#include "base/containers/flat_map.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/ref_counted_memory.h"
#include "base/memory/scoped_refptr.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "base/synchronization/lock.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "base/thread_annotations.h"
#include "base/threading/thread_restrictions.h"
#include "chrome/browser/download/download_core_service.h"
#include "chrome/browser/download/download_core_service_factory.h"
#include "chrome/browser/enterprise/connectors/analysis/content_analysis_delegate.h"
#include "chrome/browser/enterprise/connectors/test/deep_scanning_test_utils.h"
#include "chrome/browser/enterprise/data_protection/data_protection_clipboard_utils.h"
#include "chrome/browser/enterprise/data_protection/paste_allowed_request.h"
#include "chrome/browser/enterprise/data_protection/print_utils.h"
#include "chrome/browser/enterprise/isolated_mode/test/isolated_mode_browsing_data_browsertest_base.h"
#include "chrome/browser/policy/chrome_browser_policy_connector.h"
#include "chrome/browser/policy/dm_token_utils.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/safe_browsing/cloud_content_scanning/cloud_binary_upload_service_factory.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chrome/test/base/ui_test_utils.h"
#include "components/download/public/common/download_danger_type.h"
#include "components/download/public/common/download_interrupt_reasons.h"
#include "components/download/public/common/download_item.h"
#include "components/enterprise/common/proto/connectors.pb.h"
#include "components/enterprise/connectors/core/cloud_content_scanning/cloud_binary_upload_service_base.h"
#include "components/enterprise/connectors/core/cloud_content_scanning/common.h"
#include "components/enterprise/connectors/core/common.h"
#include "components/enterprise/connectors/core/features.h"
#include "components/enterprise/data_controls/content/browser/last_replaced_clipboard_data.h"
#include "components/enterprise/data_controls/core/browser/test_utils.h"
#include "components/policy/core/common/cloud/dm_token.h"
#include "components/safe_browsing/core/common/safebrowsing_switches.h"
#include "content/public/browser/clipboard_types.h"
#include "content/public/browser/download_manager.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/download_test_observer.h"
#include "net/http/http_status_code.h"
#include "net/test/embedded_test_server/http_request.h"
#include "net/test/embedded_test_server/http_response.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/clipboard/clipboard.h"
#include "ui/base/clipboard/clipboard_buffer.h"
#include "ui/base/clipboard/clipboard_format_type.h"
#include "ui/base/clipboard/clipboard_metadata.h"
#include "ui/base/clipboard/clipboard_sequence_number_token.h"
#include "ui/base/clipboard/test/test_clipboard.h"
#include "url/gurl.h"

namespace enterprise_isolated_mode {

namespace {

constexpr char kSafeBrowsingUploadHost[] = "safebrowsing.example";
constexpr char kBinaryUploadPath[] = "/safebrowsing/uploads/scan";
constexpr std::string_view kResumableUploadPathPrefix =
    "/safebrowsing/uploads/resumable/";
constexpr char kDlpCanaryHost[] = "isolated-dlp-host-canary.example";
constexpr char kBlockedDownloadCanaryHost[] =
    "isolated-blocked-dl-host.example";
constexpr char kBlockedDownloadPath[] = "/download/blocked";
constexpr char kBlockedDownloadCanaryFilename[] =
    "isolated-blocked-dl-canary.txt";
constexpr char kBlockedDownloadCanaryPayload[] =
    "isolated-blocked-dl-payload-canary";

struct DownloadPayload {
  std::string path;
  std::string filename;
  std::string body;
};

struct DlpHandlerConfig {
  bool block_upload_verdict = false;
  std::optional<DownloadPayload> download;
};

// Waits until `profile`'s `DownloadManager` finishes initializing and returns
// its download count, or `std::nullopt` on null input or timeout.
std::optional<size_t> GetDownloadCount(Profile* profile) {
  if (!profile) {
    return std::nullopt;
  }
  content::DownloadManager* download_manager = profile->GetDownloadManager();
  if (!download_manager) {
    return std::nullopt;
  }
  if (DownloadCoreService* service =
          DownloadCoreServiceFactory::GetForBrowserContext(profile)) {
    service->InitializeHistory();
  }
  if (!base::test::RunUntil(
          [&]() { return download_manager->IsManagerInitialized(); })) {
    return std::nullopt;
  }
  content::DownloadManager::DownloadVector downloads;
  download_manager->GetAllDownloads(&downloads);
  return downloads.size();
}

// Thread-safe fake cloud content analysis upload and download server handler.
// `HandleRequest()` runs on `https_server_`'s IO thread while
// `GetObservedAnalysisConnectors()` is called on the main test thread.
// `config_` is initialized at construction before `https_server_` starts and is
// never mutated; mutable upload-tracking state is synchronized via `lock_`.
class DlpRequestHandler : public HttpsRequestHandler {
 public:
  explicit DlpRequestHandler(DlpHandlerConfig config)
      : config_(std::move(config)) {}
  DlpRequestHandler(const DlpRequestHandler&) = delete;
  DlpRequestHandler& operator=(const DlpRequestHandler&) = delete;
  ~DlpRequestHandler() override = default;

  // HttpsRequestHandler:
  std::unique_ptr<net::test_server::HttpResponse> HandleRequest(
      const net::test_server::HttpRequest& request) override {
    const std::string path(request.GetURL().path());
    if (std::unique_ptr<net::test_server::HttpResponse> response =
            HandleDownloadRequest(path)) {
      return response;
    }
    if (path == kBinaryUploadPath ||
        base::StartsWith(path, kResumableUploadPathPrefix)) {
      return HandleBinaryUploadRequest(request, path);
    }
    return nullptr;
  }

  std::vector<enterprise_connectors::AnalysisConnector>
  GetObservedAnalysisConnectors() const {
    base::AutoLock auto_lock(lock_);
    return observed_connectors_;
  }

 private:
  static GURL ResolveUploadUrl(const net::test_server::HttpRequest& request,
                               std::string_view hostname,
                               std::string_view relative_url) {
    GURL local_url = request.base_url.Resolve(relative_url);
    GURL::Replacements replace_host;
    replace_host.SetHostStr(hostname);
    return local_url.ReplaceComponents(replace_host);
  }

  static std::optional<enterprise_connectors::ContentAnalysisRequest>
  ParseMultipartAnalysisRequest(const net::test_server::HttpRequest& request) {
    const std::string content_type = GetHeaderValue(request, "Content-Type");
    static constexpr std::string_view kBoundaryPrefix =
        "multipart/related; boundary=";
    std::optional<std::string_view> boundary = base::RemovePrefix(
        content_type, kBoundaryPrefix, base::CompareCase::INSENSITIVE_ASCII);
    if (!boundary.has_value()) {
      return std::nullopt;
    }
    const std::string_view content = request.content;
    const size_t metadata_end =
        content.find(base::StrCat({"\r\n--", *boundary}));
    if (metadata_end == std::string_view::npos || metadata_end < 4) {
      return std::nullopt;
    }
    size_t metadata_start = content.rfind("\r\n\r\n", metadata_end - 4);
    if (metadata_start == std::string_view::npos) {
      return std::nullopt;
    }
    metadata_start += 4;
    std::string decoded;
    if (!base::Base64Decode(
            content.substr(metadata_start, metadata_end - metadata_start),
            &decoded)) {
      return std::nullopt;
    }
    enterprise_connectors::ContentAnalysisRequest proto;
    if (!proto.ParseFromString(decoded)) {
      return std::nullopt;
    }
    return proto;
  }

  static std::optional<enterprise_connectors::ContentAnalysisRequest>
  ParseResumableAnalysisRequest(const net::test_server::HttpRequest& request) {
    std::string decoded;
    if (!base::Base64Decode(
            base::TrimWhitespaceASCII(request.content, base::TRIM_ALL),
            &decoded)) {
      return std::nullopt;
    }
    enterprise_connectors::ContentAnalysisRequest proto;
    if (!proto.ParseFromString(decoded)) {
      return std::nullopt;
    }
    return proto;
  }

  static std::unique_ptr<net::test_server::HttpResponse>
  BuildBadRequestResponse() {
    auto response = std::make_unique<net::test_server::BasicHttpResponse>();
    response->set_code(net::HTTP_BAD_REQUEST);
    return response;
  }

  std::unique_ptr<net::test_server::HttpResponse> HandleDownloadRequest(
      std::string_view path) const {
    if (!config_.download.has_value() || path != config_.download->path) {
      return nullptr;
    }
    auto response = std::make_unique<net::test_server::BasicHttpResponse>();
    response->set_code(net::HTTP_OK);
    response->set_content_type("text/plain");
    response->AddCustomHeader("Content-Disposition",
                              base::StrCat({"attachment; filename=\"",
                                            config_.download->filename, "\""}));
    response->set_content(config_.download->body);
    return response;
  }

  std::unique_ptr<net::test_server::HttpResponse> HandleBinaryUploadRequest(
      const net::test_server::HttpRequest& request,
      std::string_view path) {
    base::AutoLock auto_lock(lock_);
    if (base::StartsWith(path, kResumableUploadPathPrefix)) {
      size_t upload_id = 0;
      const bool valid_id = base::StringToSizeT(
          path.substr(kResumableUploadPathPrefix.size()), &upload_id);
      EXPECT_TRUE(valid_id);
      if (!valid_id) {
        return BuildBadRequestResponse();
      }
      auto it = resumable_requests_.find(upload_id);
      EXPECT_NE(it, resumable_requests_.end());
      if (it == resumable_requests_.end()) {
        return BuildBadRequestResponse();
      }
      // Async-hash file uploads follow up with a final hash-only request
      // carrying `X-Goog-Upload-Header-File-Hash` and an empty body; record the
      // connector on the content-carrying upload step.
      if (GetHeaderValue(request, "X-Goog-Upload-Header-File-Hash").empty()) {
        EXPECT_FALSE(request.content.empty());
        if (it->second.has_request_data()) {
          observed_connectors_.push_back(it->second.analysis_connector());
        }
      }
      return BuildContentAnalysisResponse(it->second,
                                          /*is_resumable_final=*/true,
                                          config_.block_upload_verdict);
    }

    const std::string protocol =
        GetHeaderValue(request, "X-Goog-Upload-Protocol");
    const std::string command =
        GetHeaderValue(request, "X-Goog-Upload-Command");
    if (protocol == "multipart") {
      std::optional<enterprise_connectors::ContentAnalysisRequest> parsed =
          ParseMultipartAnalysisRequest(request);
      EXPECT_TRUE(parsed.has_value());
      if (!parsed.has_value()) {
        return BuildBadRequestResponse();
      }
      if (parsed->has_request_data()) {
        observed_connectors_.push_back(parsed->analysis_connector());
      }
      return BuildContentAnalysisResponse(*parsed,
                                          /*is_resumable_final=*/false,
                                          config_.block_upload_verdict);
    }

    if (protocol == "resumable" && command.find("start") != std::string::npos) {
      std::optional<enterprise_connectors::ContentAnalysisRequest> parsed =
          ParseResumableAnalysisRequest(request);
      EXPECT_TRUE(parsed.has_value());
      if (!parsed.has_value()) {
        return BuildBadRequestResponse();
      }
      const size_t upload_id = ++next_resumable_id_;
      resumable_requests_[upload_id] = std::move(*parsed);
      auto response = std::make_unique<net::test_server::BasicHttpResponse>();
      response->set_code(net::HTTP_OK);
      response->AddCustomHeader("X-Goog-Upload-Status", "active");
      response->AddCustomHeader(
          "X-Goog-Upload-URL",
          ResolveUploadUrl(request, kSafeBrowsingUploadHost,
                           base::StrCat({kResumableUploadPathPrefix,
                                         base::NumberToString(upload_id)}))
              .spec());
      return response;
    }

    ADD_FAILURE() << "Unexpected binary upload request.";
    return BuildBadRequestResponse();
  }

  static std::unique_ptr<net::test_server::HttpResponse>
  BuildContentAnalysisResponse(
      const enterprise_connectors::ContentAnalysisRequest& request_proto,
      bool is_resumable_final,
      bool block_upload_verdict) {
    enterprise_connectors::ContentAnalysisResponse response_proto;
    response_proto.set_request_token(request_proto.request_token());
    if (request_proto.has_request_data()) {
      const auto add_result_for_tag = [&](const std::string& tag) {
        enterprise_connectors::ContentAnalysisResponse::Result* result =
            response_proto.add_results();
        result->set_tag(tag);
        result->set_status(
            enterprise_connectors::ContentAnalysisResponse::Result::SUCCESS);
        if (block_upload_verdict) {
          enterprise_connectors::TriggeredRule* rule =
              result->add_triggered_rules();
          rule->set_action(enterprise_connectors::TriggeredRule::BLOCK);
          rule->set_rule_name("isolated_dlp_block_rule");
        }
      };
      for (const std::string& tag : request_proto.tags()) {
        add_result_for_tag(tag);
      }
      if (response_proto.results().empty()) {
        add_result_for_tag("dlp");
      }
    }

    auto http_response =
        std::make_unique<net::test_server::BasicHttpResponse>();
    http_response->set_code(net::HTTP_OK);
    if (is_resumable_final) {
      http_response->AddCustomHeader("X-Goog-Upload-Status", "final");
    }
    http_response->set_content(response_proto.SerializeAsString());
    return http_response;
  }

  const DlpHandlerConfig config_;
  mutable base::Lock lock_;
  size_t next_resumable_id_ GUARDED_BY(lock_) = 0;
  base::flat_map<size_t, enterprise_connectors::ContentAnalysisRequest>
      resumable_requests_ GUARDED_BY(lock_);
  std::vector<enterprise_connectors::AnalysisConnector> observed_connectors_
      GUARDED_BY(lock_);
};

// Reads plain text from the copy-paste clipboard buffer as UTF-8.
std::string ReadClipboardText() {
  base::test::TestFuture<std::u16string> future;
  ui::Clipboard::GetForCurrentThread()->ReadText(
      ui::ClipboardBuffer::kCopyPaste, /*data_dst=*/std::nullopt,
      future.GetCallback());
  return base::UTF16ToUTF8(future.Get());
}

}  // namespace

class IsolatedModeDlpDataBrowserTest
    : public IsolatedModeBrowsingDataBrowserTestBase {
 public:
  IsolatedModeDlpDataBrowserTest() {
    ui::TestClipboard::CreateForCurrentThread();
  }
  IsolatedModeDlpDataBrowserTest(const IsolatedModeDlpDataBrowserTest&) =
      delete;
  IsolatedModeDlpDataBrowserTest& operator=(
      const IsolatedModeDlpDataBrowserTest&) = delete;
  ~IsolatedModeDlpDataBrowserTest() override {
    ui::Clipboard::DestroyClipboardForCurrentThread();
  }

  // InProcessBrowserTest:
  void SetUpInProcessBrowserTestFixture() override {
    policy::ChromeBrowserPolicyConnector::EnableCommandLineSupportForTesting();
    IsolatedModeBrowsingDataBrowserTestBase::SetUpInProcessBrowserTestFixture();
  }

  void SetUpCommandLine(base::CommandLine* command_line) override {
    IsolatedModeBrowsingDataBrowserTestBase::SetUpCommandLine(command_line);
    command_line->AppendSwitchASCII(
        safe_browsing::switches::kCloudBinaryUploadServiceUrlFlag,
        GetHttpsURL(kSafeBrowsingUploadHost, kBinaryUploadPath).spec());
  }

  void TearDownOnMainThread() override {
    enterprise_data_protection::PasteAllowedRequest::
        CleanupRequestsForTesting();
    enterprise_connectors::ContentAnalysisDelegate::EnableUIAfterTesting();
    policy::SetDMTokenForTesting(policy::DMToken::CreateEmptyToken());
    IsolatedModeBrowsingDataBrowserTestBase::TearDownOnMainThread();
  }

  // IsolatedModeBrowsingDataBrowserTestBase:
  void SetUpOnMainThread() override {
    IsolatedModeBrowsingDataBrowserTestBase::SetUpOnMainThread();
    base::ScopedAllowBlockingForTesting allow_blocking;
    ASSERT_TRUE(external_source_dir_.CreateUniqueTempDir());
  }

 protected:
  virtual DlpHandlerConfig GetDlpHandlerConfig() const { return {}; }

  // IsolatedModeBrowsingDataBrowserTestBase:
  std::vector<std::string> GetHttpsCertHostnames() const override {
    return {
        kSafeBrowsingUploadHost,
        kDlpCanaryHost,
    };
  }

  std::unique_ptr<HttpsRequestHandler> CreateHttpsRequestHandler() override {
    auto handler = std::make_unique<DlpRequestHandler>(GetDlpHandlerConfig());
    dlp_handler_ = handler.get();
    return handler;
  }

  void AuthorizeCloudContentScanning() {
    policy::SetDMTokenForTesting(policy::DMToken::CreateValidToken("dm_token"));
    auto* upload_service =
        static_cast<enterprise_connectors::CloudBinaryUploadServiceBase*>(
            safe_browsing::CloudBinaryUploadServiceFactory::GetForProfile(
                browser()->GetProfile()));
    ASSERT_NE(upload_service, nullptr);
    upload_service->SetAuthForTesting(
        "dm_token", enterprise_connectors::ScanRequestUploadResult::kSuccess);
  }

  void EnableBlockingDlpConnector(
      enterprise_connectors::AnalysisConnector connector) {
    static constexpr char kBlockingDlpConnectorPolicy[] = R"({
      "service_provider": "google",
      "enable": [
        {
          "url_list": ["*"],
          "tags": ["dlp"]
        }
      ],
      "block_until_verdict": 1,
      "default_action": "block",
      "minimum_data_size": 1
    })";
    enterprise_connectors::test::SetAnalysisConnector(
        browser()->GetProfile()->GetPrefs(), connector,
        kBlockingDlpConnectorPolicy, /*machine_scope=*/true);
  }

  std::vector<enterprise_connectors::AnalysisConnector>
  GetObservedAnalysisConnectors() const {
    if (!dlp_handler_) {
      ADD_FAILURE() << "Expected non-null DlpRequestHandler.";
      return {};
    }
    return dlp_handler_->GetObservedAnalysisConnectors();
  }

  const base::FilePath& external_source_dir_path() const {
    return external_source_dir_.GetPath();
  }

 private:
  raw_ptr<DlpRequestHandler> dlp_handler_ = nullptr;
  // Ensures uploaded files (such as transient `.crdownload` files) are unmapped
  // before scan completion callbacks run, allowing Windows to delete blocked
  // download files immediately.
  base::test::ScopedFeatureList scoped_feature_list_{
      enterprise_connectors::kUnmapUploadFileBeforeCompletionCallback};
  base::ScopedTempDir external_source_dir_;
};

// Verifies that Paste, Copy (Data Controls clipboard replacement), Print, and
// File Upload DLP scans in Isolated Mode leave zero forensic artifacts on disk
// after termination.
IN_PROC_BROWSER_TEST_F(IsolatedModeDlpDataBrowserTest,
                       DlpPasteCopyPrintAndUploadScansDoNotLeaveArtifacts) {
  static constexpr char kCopyCanary[] = "isolated-copy-secret-canary-payload";
  static constexpr char16_t kCopyCanary16[] =
      u"isolated-copy-secret-canary-payload";
  static constexpr std::string_view kPasteCanary =
      "isolated-paste-secret-canary-payload";
  static constexpr char16_t kPasteCanary16[] =
      u"isolated-paste-secret-canary-payload";
  static constexpr char kPrintCanary[] = "isolated-print-page-canary-payload";
  static constexpr char kUploadCanary[] = "isolated-upload-file-canary-payload";

  enterprise_connectors::ContentAnalysisDelegate::DisableUIForTesting();
  ASSERT_NO_FATAL_FAILURE(AuthorizeCloudContentScanning());
  EnableBlockingDlpConnector(enterprise_connectors::BULK_DATA_ENTRY);
  EnableBlockingDlpConnector(enterprise_connectors::PRINT);
  EnableBlockingDlpConnector(enterprise_connectors::FILE_ATTACHED);

  // Restrict copying to the OS clipboard so Data Controls replaces the OS
  // clipboard text while caching the original payload in
  // `data_controls::GetLastReplacedClipboardData()`. Omit `sources` in the
  // machine-scoped policy rule so the policy pref itself does not embed the
  // canary hostname in the regular profile's `Preferences` file.
  data_controls::SetDataControls(browser()->GetProfile()->GetPrefs(), {R"({
        "name": "keep_isolated_copy_in_chrome",
        "rule_id": "9001",
        "destinations": { "os_clipboard": true },
        "restrictions": [
          { "class": "CLIPBOARD", "level": "BLOCK" }
        ]
      })"},
                                 /*machine_scope=*/true);

  BrowserWindowInterface* isolated_browser = CreateIsolatedModeBrowser();
  ASSERT_TRUE(isolated_browser);
  content::WebContents* isolated_contents =
      GetActiveWebContents(isolated_browser);
  ASSERT_TRUE(isolated_contents);
  const GURL page_url = GetHttpsURL(kDlpCanaryHost, "/title1.html");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(isolated_browser, page_url));
  content::RenderFrameHost* isolated_rfh =
      isolated_contents->GetPrimaryMainFrame();
  ASSERT_TRUE(isolated_rfh);

  // 1. Copy with Data Controls OS clipboard replacement.
  base::test::TestFuture<bool> copy_future;
  enterprise_data_protection::CopyTextToClipboard(*isolated_rfh, kCopyCanary16,
                                                  copy_future.GetCallback());
  EXPECT_FALSE(copy_future.Get());
  ASSERT_EQ(
      data_controls::GetLastReplacedClipboardData().clipboard_paste_data.text,
      kCopyCanary16);
  // Verify the OS clipboard actually received non-empty replacement text (and
  // not the raw canary) so the final check below isn't trivially satisfied by
  // an empty `TestClipboard`.
  const std::string replaced_clipboard_text = ReadClipboardText();
  EXPECT_THAT(replaced_clipboard_text, testing::Not(testing::IsEmpty()));
  EXPECT_THAT(replaced_clipboard_text,
              testing::Not(testing::HasSubstr(kCopyCanary)));

  // 2. Paste DLP scan via `PasteAllowedRequest` + `CloudBinaryUploadService`.
  // Use a fresh `ClipboardSequenceNumberToken` distinct from step 1's copy so
  // `IsClipboardOwner()` treats the paste as external and runs cloud scanning.
  {
    ui::ClipboardMetadata paste_metadata;
    paste_metadata.size = kPasteCanary.size();
    paste_metadata.format_type = ui::ClipboardFormatType::PlainTextType();
    paste_metadata.seqno = ui::ClipboardSequenceNumberToken();

    content::ClipboardPasteData paste_data;
    paste_data.text = kPasteCanary16;

    content::ClipboardEndpoint source =
        content::ClipboardEndpoint::ForOutsideChrome(std::nullopt);
    content::ClipboardEndpoint destination =
        content::CreateClipboardEndpoint(*isolated_rfh);

    base::test::TestFuture<std::optional<content::ClipboardPasteData>>
        paste_future;
    enterprise_data_protection::PasteAllowedRequest::StartPasteAllowedRequest(
        source, destination, paste_metadata, std::move(paste_data),
        paste_future.GetCallback());
    std::optional<content::ClipboardPasteData> paste_result =
        paste_future.Get();
    ASSERT_TRUE(paste_result.has_value());
    EXPECT_EQ(paste_result->text, kPasteCanary16);
    EXPECT_GE(enterprise_data_protection::PasteAllowedRequest::
                  requests_count_for_testing(),
              1u);
  }

  // 3. Print DLP scan via `PrintIfAllowedByPolicy()` +
  // `CloudBinaryUploadService`.
  {
    auto print_bytes =
        base::MakeRefCounted<base::RefCountedString>(std::string(kPrintCanary));
    base::test::TestFuture<bool> print_future;
    enterprise_data_protection::PrintIfAllowedByPolicy(
        print_bytes, isolated_contents, /*printer_name=*/"test_printer",
        enterprise_data_protection::PrintScanningContext::
            kNormalPrintAfterPreview,
        print_future.GetCallback(), /*hide_preview=*/base::DoNothing());
    EXPECT_TRUE(print_future.Get());
  }

  // 4. File Upload DLP scan via
  // `ContentAnalysisDelegate::CreateForFilesInWebContents()`. Source file is
  // staged in `external_source_dir_` (outside `user_data_dir_`,
  // `downloads_dir_`, and `isolated_temp_dir_`).
  {
    const base::FilePath upload_file =
        external_source_dir_path().AppendASCII("upload_input.txt");
    {
      base::ScopedAllowBlockingForTesting allow_blocking;
      ASSERT_TRUE(base::WriteFile(upload_file, kUploadCanary));
    }

    enterprise_connectors::ContentAnalysisDelegate::Data upload_data;
    ASSERT_TRUE(enterprise_connectors::ContentAnalysisDelegate::IsEnabled(
        isolated_browser->GetProfile(), page_url, &upload_data,
        enterprise_connectors::FILE_ATTACHED));
    upload_data.paths.push_back(upload_file);

    base::test::TestFuture<std::vector<base::FilePath>, std::vector<bool>>
        upload_future;
    enterprise_connectors::ContentAnalysisDelegate::CreateForFilesInWebContents(
        isolated_contents, std::move(upload_data), upload_future.GetCallback(),
        enterprise_connectors::DeepScanAccessPoint::UPLOAD);
    const auto& [paths, results] = upload_future.Get();
    EXPECT_THAT(paths, testing::ElementsAre(upload_file));
    EXPECT_THAT(results, testing::ElementsAre(true));
  }

  EXPECT_THAT(GetObservedAnalysisConnectors(),
              testing::IsSupersetOf({enterprise_connectors::BULK_DATA_ENTRY,
                                     enterprise_connectors::PRINT,
                                     enterprise_connectors::FILE_ATTACHED}));

  CloseIsolatedBrowserAndVerifyClean(
      isolated_browser,
      {kDlpCanaryHost, kCopyCanary, kPasteCanary, kPrintCanary, kUploadCanary});

  // Also confirm the OS clipboard does not hold the raw copied canary text.
  EXPECT_THAT(ReadClipboardText(),
              testing::Not(testing::HasSubstr(kCopyCanary)));
}

class IsolatedModeDlpBlockedDownloadBrowserTest
    : public IsolatedModeDlpDataBrowserTest {
 public:
  IsolatedModeDlpBlockedDownloadBrowserTest() = default;
  IsolatedModeDlpBlockedDownloadBrowserTest(
      const IsolatedModeDlpBlockedDownloadBrowserTest&) = delete;
  IsolatedModeDlpBlockedDownloadBrowserTest& operator=(
      const IsolatedModeDlpBlockedDownloadBrowserTest&) = delete;
  ~IsolatedModeDlpBlockedDownloadBrowserTest() override = default;

 protected:
  // IsolatedModeBrowsingDataBrowserTestBase:
  std::vector<std::string> GetHttpsCertHostnames() const override {
    return {
        kSafeBrowsingUploadHost,
        kBlockedDownloadCanaryHost,
    };
  }

  // IsolatedModeDlpDataBrowserTest:
  DlpHandlerConfig GetDlpHandlerConfig() const override {
    return {
        .block_upload_verdict = true,
        .download =
            DownloadPayload{
                .path = kBlockedDownloadPath,
                .filename = kBlockedDownloadCanaryFilename,
                .body = kBlockedDownloadCanaryPayload,
            },
    };
  }
};

// Verifies that a file download blocked by an enterprise DLP scan in Isolated
// Mode deletes its transient `.crdownload` / target file and leaves zero disk
// or DownloadManager artifacts after session termination.
IN_PROC_BROWSER_TEST_F(IsolatedModeDlpBlockedDownloadBrowserTest,
                       DlpBlockedFileDownloadDoesNotLeaveArtifacts) {
  ASSERT_NO_FATAL_FAILURE(AuthorizeCloudContentScanning());
  EnableBlockingDlpConnector(enterprise_connectors::FILE_DOWNLOADED);

  BrowserWindowInterface* isolated_browser = CreateIsolatedModeBrowser();
  ASSERT_TRUE(isolated_browser);
  {
    Profile* isolated_profile = isolated_browser->GetProfile();
    ASSERT_TRUE(isolated_profile);
    content::DownloadManager* isolated_download_manager =
        isolated_profile->GetDownloadManager();
    ASSERT_TRUE(isolated_download_manager);

    content::DownloadTestObserverTerminal download_observer(
        isolated_download_manager, /*wait_count=*/1,
        content::DownloadTestObserver::ON_DANGEROUS_DOWNLOAD_QUIT);

    const GURL download_url =
        GetHttpsURL(kBlockedDownloadCanaryHost, kBlockedDownloadPath);
    ASSERT_TRUE(ui_test_utils::NavigateToURL(isolated_browser, download_url));
    download_observer.WaitForFinished();

    content::DownloadManager::DownloadVector items;
    isolated_download_manager->GetAllDownloads(&items);
    ASSERT_EQ(items.size(), 1u);
    EXPECT_EQ(items[0]->GetTargetFilePath(),
              downloads_dir_path().AppendASCII(kBlockedDownloadCanaryFilename));
    EXPECT_TRUE(items[0]->GetFullPath().empty());
    EXPECT_EQ(items[0]->GetDangerType(),
              download::DOWNLOAD_DANGER_TYPE_SENSITIVE_CONTENT_BLOCK);
    EXPECT_EQ(items[0]->GetState(), download::DownloadItem::INTERRUPTED);
    EXPECT_EQ(items[0]->GetLastReason(),
              download::DOWNLOAD_INTERRUPT_REASON_FILE_BLOCKED);
  }
  EXPECT_THAT(GetObservedAnalysisConnectors(),
              testing::ElementsAre(enterprise_connectors::FILE_DOWNLOADED));

  ASSERT_NO_FATAL_FAILURE(CloseIsolatedBrowserAndVerifyClean(
      isolated_browser,
      {kBlockedDownloadCanaryHost, kBlockedDownloadCanaryFilename,
       kBlockedDownloadCanaryPayload}));

  EXPECT_THAT(GetDownloadCount(browser()->GetProfile()), testing::Optional(0u));

  {
    base::ScopedAllowBlockingForTesting allow_blocking;
    EXPECT_TRUE(base::IsDirectoryEmpty(downloads_dir_path()));
  }
}

}  // namespace enterprise_isolated_mode
