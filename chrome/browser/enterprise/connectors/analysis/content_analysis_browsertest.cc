// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <memory>
#include <string>
#include <utility>

#include "base/containers/span.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/run_loop.h"
#include "base/test/bind.h"
#include "base/test/test_future.h"
#include "base/threading/thread_restrictions.h"
#include "chrome/browser/enterprise/connectors/analysis/content_analysis_delegate.h"
#include "chrome/browser/enterprise/connectors/common.h"
#include "chrome/browser/enterprise/connectors/test/deep_scanning_test_utils.h"
#include "chrome/browser/enterprise/test/management_context_mixin.h"
#include "chrome/browser/policy/chrome_browser_policy_connector.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/safe_browsing/cloud_content_scanning/cloud_binary_upload_service.h"
#include "chrome/browser/safe_browsing/cloud_content_scanning/cloud_binary_upload_service_factory.h"
#include "chrome/browser/signin/identity_test_environment_profile_adaptor.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chrome/test/base/mixin_based_in_process_browser_test.h"
#include "components/enterprise/connectors/core/cloud_content_scanning/network_request_analysis_request.h"
#include "components/enterprise/connectors/core/content_analysis_browser_test_base.h"
#include "components/keyed_service/content/browser_context_dependency_manager.h"
#include "components/safe_browsing/core/common/safebrowsing_switches.h"
#include "components/signin/public/identity_manager/identity_test_environment.h"
#include "content/public/test/browser_test.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "mojo/public/cpp/system/data_pipe.h"
#include "net/base/net_errors.h"
#include "net/dns/mock_host_resolver.h"
#include "net/test/embedded_test_server/default_handlers.h"
#include "services/network/public/cpp/resource_request_body.h"
#include "services/network/public/mojom/chunked_data_pipe_getter.mojom.h"
#include "services/network/test/test_data_pipe_getter.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/clipboard/clipboard_format_type.h"

namespace enterprise_connectors {
namespace {

// Chunked data pipe getter that provides `data` and records whether it was
// read.
class FakeChunkedDataPipeGetter : public network::mojom::ChunkedDataPipeGetter {
 public:
  explicit FakeChunkedDataPipeGetter(std::string data)
      : data_(std::move(data)) {}
  ~FakeChunkedDataPipeGetter() override = default;

  mojo::PendingRemote<network::mojom::ChunkedDataPipeGetter>
  BindNewPipeAndPassRemote() {
    return receiver_.BindNewPipeAndPassRemote();
  }

  bool was_read() const { return was_read_; }

  // network::mojom::ChunkedDataPipeGetter:
  void GetSize(GetSizeCallback callback) override {
    std::move(callback).Run(net::OK, data_.size());
  }
  void StartReading(mojo::ScopedDataPipeProducerHandle pipe) override {
    was_read_ = true;
    // `data_` is small enough to be written to the pipe all at once.
    EXPECT_EQ(pipe->WriteAllData(base::as_byte_span(data_)), MOJO_RESULT_OK);
  }

 private:
  std::string data_;
  bool was_read_ = false;
  mojo::Receiver<network::mojom::ChunkedDataPipeGetter> receiver_{this};
};

class ContentAnalysisBrowserTest : public MixinBasedPlatformBrowserTest,
                                   public test::ContentAnalysisBrowserTestBase {
 public:
  ContentAnalysisBrowserTest()
      : test::ContentAnalysisBrowserTestBase(&embedded_https_test_server()) {
    management_context_mixin_ =
        enterprise::test::ManagementContextMixin::Create(
            &mixin_host_, this,
            {.is_cloud_user_managed = true,
             .is_cloud_machine_managed = true,
             .affiliated = true});
  }
  ~ContentAnalysisBrowserTest() override = default;

  void SetUp() override {
    net::test_server::RegisterDefaultHandlers(&embedded_https_test_server());
    CHECK(embedded_https_test_server().InitializeAndListen());

    MixinBasedPlatformBrowserTest::SetUp();
  }

  void SetUpOnMainThread() override {
    host_resolver()->AddRule("*", "127.0.0.1");
    embedded_https_test_server().RegisterRequestHandler(base::BindRepeating(
        &test::ContentAnalysisBrowserTestBase::HandleRequest,
        base::Unretained(this)));
    embedded_https_test_server().StartAcceptingConnections();

    identity_test_env_adaptor_ =
        std::make_unique<IdentityTestEnvironmentProfileAdaptor>(
            browser()->GetProfile());

    MixinBasedPlatformBrowserTest::SetUpOnMainThread();
  }

  void SetUpCommandLine(base::CommandLine* command_line) override {
    command_line->AppendSwitchASCII(
        safe_browsing::switches::kCloudBinaryUploadServiceUrlFlag,
        embedded_https_test_server()
            .GetURL("/safebrowsing/uploads/scan")
            .spec());
  }

  void SetUpInProcessBrowserTestFixture() override {
    policy::ChromeBrowserPolicyConnector::EnableCommandLineSupportForTesting();

    create_services_subscription_ =
        BrowserContextDependencyManager::GetInstance()
            ->RegisterCreateServicesCallbackForTesting(base::BindRepeating(
                &ContentAnalysisBrowserTest::OnWillCreateBrowserContextServices,
                base::Unretained(this)));

    MixinBasedPlatformBrowserTest::SetUpInProcessBrowserTestFixture();
  }

  void OnWillCreateBrowserContextServices(content::BrowserContext* context) {
    IdentityTestEnvironmentProfileAdaptor::
        SetIdentityTestEnvironmentFactoriesOnBrowserContext(context);
  }

  signin::IdentityTestEnvironment* identity_test_env() {
    return identity_test_env_adaptor_->identity_test_env();
  }

  void EnableScanning(AnalysisConnector connector, bool machine_scope) {
    constexpr char kBlockingDlpScans[] = R"({
      "service_provider": "google",
      "enable": [
        {
          "url_list": ["*"],
          "tags": ["dlp"]
        }
      ],
      "block_until_verdict": 1
    })";

    test::SetAnalysisConnector(browser()->GetProfile()->GetPrefs(), connector,
                               kBlockingDlpScans, machine_scope);
  }

  std::string text() { return "b" + std::string(100, 'a') + "b"; }

  ContentAnalysisRequest CreateNetworkAnalysisRequest(
      const GURL& url,
      const std::string& dm_token) {
    ContentAnalysisRequest request;
    request.set_analysis_connector(AnalysisConnector::NETWORK_REQUEST);
    request.set_device_token(dm_token);
    request.set_blocking(true);
    request.add_tags("dlp");
    request.set_user_action_requests_count(1);

    auto* client_metadata = request.mutable_client_metadata();
    client_metadata->mutable_device()->set_dm_token(dm_token);
    client_metadata->mutable_profile()->set_dm_token("profile_dm_token");
    client_metadata->set_is_chrome_os_managed_guest_session(false);

    auto* request_data = request.mutable_request_data();
    request_data->set_destination(url.spec());
    request_data->set_tab_url(url.spec());
    request_data->set_url(url.spec());

    return request;
  }

  std::unique_ptr<NetworkRequestAnalysisRequest> CreateNetworkUploadRequest(
      const ContentAnalysisRequest& expected_request,
      scoped_refptr<network::ResourceRequestBody> request_body,
      BinaryUploadRequest::ContentAnalysisCallback callback) {
    CloudAnalysisSettings cloud_settings;
    cloud_settings.dm_token = expected_request.device_token();
    auto request = std::make_unique<NetworkRequestAnalysisRequest>(
        std::move(cloud_settings), std::move(request_body), std::move(callback),
        base::BindRepeating(&GetBrowserPolicyConnector));
    request->set_device_token(expected_request.device_token());
    request->set_blocking(expected_request.blocking());
    for (const auto& tag : expected_request.tags()) {
      request->add_tag(tag);
    }
    request->set_user_action_requests_count(
        expected_request.user_action_requests_count());
    request->set_user_action_id("user_action_id");
    if (expected_request.has_client_metadata()) {
      request->set_client_metadata(expected_request.client_metadata());
    }
    if (expected_request.has_request_data()) {
      request->set_destination(expected_request.request_data().destination());
      request->set_tab_url(GURL(expected_request.request_data().tab_url()));
      request->set_url(GURL(expected_request.request_data().url()));
    }
    return request;
  }

 protected:
  std::unique_ptr<enterprise::test::ManagementContextMixin>
      management_context_mixin_;
  base::CallbackListSubscription create_services_subscription_;
  std::unique_ptr<IdentityTestEnvironmentProfileAdaptor>
      identity_test_env_adaptor_;
};

}  // namespace

IN_PROC_BROWSER_TEST_F(ContentAnalysisBrowserTest, PasteAllowed) {
  EnableScanning(BULK_DATA_ENTRY, /*machine_scope=*/true);

  ContentAnalysisDelegate::Data data;
  data.text.emplace_back(ui::ClipboardFormatType::PlainTextType(), text());
  data.reason = ContentAnalysisRequest::CLIPBOARD_PASTE;
  data.clipboard_source.set_url("https://source.com/");

  ASSERT_TRUE(ContentAnalysisDelegate::IsEnabled(browser()->GetProfile(),
                                                 browser()
                                                     ->GetTabStripModel()
                                                     ->GetActiveWebContents()
                                                     ->GetLastCommittedURL(),
                                                 &data, BULK_DATA_ENTRY));
  AddExpectedScanningRequest(data, text());

  base::RunLoop run_loop;
  ContentAnalysisDelegate::CreateForWebContents(
      browser()->GetTabStripModel()->GetActiveWebContents(), std::move(data),
      base::BindLambdaForTesting(
          [&run_loop](const ContentAnalysisDelegate::Data& data,
                      ContentAnalysisDelegate::Result& result) {
            ASSERT_TRUE(result.paths_results.empty());
            ASSERT_EQ(result.text_results.size(), 1u);
            ASSERT_TRUE(result.text_results[0]);
            run_loop.Quit();
          }),
      DeepScanAccessPoint::PASTE);
  run_loop.Run();
}

IN_PROC_BROWSER_TEST_F(ContentAnalysisBrowserTest, FileAttachAllowed) {
  identity_test_env()->MakePrimaryAccountAvailable(
      "test@example.com", signin::ConsentLevel::kSignin);
  identity_test_env()->SetAutomaticIssueOfAccessTokens(true);

  EnableScanning(FILE_ATTACHED, /*machine_scope=*/false);

  base::ScopedAllowBlockingForTesting allow_blocking;
  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());
  base::FilePath file_path = temp_dir.GetPath().AppendASCII("test.txt");
  ASSERT_TRUE(base::WriteFile(file_path, text()));

  ContentAnalysisDelegate::Data data;
  data.paths.emplace_back(file_path);

  ASSERT_TRUE(ContentAnalysisDelegate::IsEnabled(browser()->GetProfile(),
                                                 browser()
                                                     ->GetTabStripModel()
                                                     ->GetActiveWebContents()
                                                     ->GetLastCommittedURL(),
                                                 &data, FILE_ATTACHED));

  AddExpectedScanningRequest(data, text(),
                             {"Authorization: Bearer access_token"});

  base::RunLoop run_loop;
  ContentAnalysisDelegate::CreateForWebContents(
      browser()->GetTabStripModel()->GetActiveWebContents(), std::move(data),
      base::BindLambdaForTesting(
          [&run_loop](const ContentAnalysisDelegate::Data& data,
                      ContentAnalysisDelegate::Result& result) {
            ASSERT_TRUE(result.text_results.empty());
            ASSERT_EQ(result.paths_results.size(), 1u);
            ASSERT_TRUE(result.paths_results[0]);
            run_loop.Quit();
          }),
      DeepScanAccessPoint::UPLOAD);
  run_loop.Run();
}

IN_PROC_BROWSER_TEST_F(ContentAnalysisBrowserTest, NetworkRequestAllowed) {
  mojo::PendingRemote<network::mojom::DataPipeGetter> data_pipe_getter_remote;
  network::TestDataPipeGetter test_data_pipe_getter(
      text(), data_pipe_getter_remote.InitWithNewPipeAndPassReceiver());
  auto request_body = base::MakeRefCounted<network::ResourceRequestBody>();
  request_body->AppendDataPipe(std::move(data_pipe_getter_remote));

  GURL url = browser()
                 ->GetTabStripModel()
                 ->GetActiveWebContents()
                 ->GetLastCommittedURL();
  ContentAnalysisRequest expected_request =
      CreateNetworkAnalysisRequest(url, ExpectedDeviceToken());

  AddExpectedScanningRequest(expected_request, text());

  base::RunLoop run_loop;
  auto request = CreateNetworkUploadRequest(
      expected_request, std::move(request_body),
      base::BindLambdaForTesting([&run_loop](ScanRequestUploadResult result,
                                             ContentAnalysisResponse response) {
        ASSERT_EQ(result, ScanRequestUploadResult::kSuccess);
        ASSERT_EQ(response.results().size(), 1);
        ASSERT_EQ(response.results()[0].status(),
                  ContentAnalysisResponse::Result::SUCCESS);
        ASSERT_EQ(response.results()[0].tag(), "dlp");
        run_loop.Quit();
      }));

  safe_browsing::CloudBinaryUploadServiceFactory::GetForProfile(
      browser()->GetProfile())
      ->MaybeUploadForDeepScanning(std::move(request));
  run_loop.Run();
}

// Chunked bodies have no size advertised up front, so they can't be checked
// against the upload size limit. Only their metadata should be sent, even if
// the server asks for the content.
IN_PROC_BROWSER_TEST_F(ContentAnalysisBrowserTest,
                       NetworkRequestChunkedDataNotUploaded) {
  FakeChunkedDataPipeGetter chunked_data_pipe_getter(text());
  auto request_body = base::MakeRefCounted<network::ResourceRequestBody>();
  request_body->SetToChunkedDataPipe(
      chunked_data_pipe_getter.BindNewPipeAndPassRemote(),
      network::ResourceRequestBody::ReadOnlyOnce(false));
  // Chunked bodies are only sent over HTTP/2 or HTTP/3 by default. Allow
  // HTTP/1.1 so the embedded test server would receive the content if it was
  // uploaded.
  request_body->SetAllowHTTP1ForStreamingUpload(true);

  GURL url = browser()
                 ->GetTabStripModel()
                 ->GetActiveWebContents()
                 ->GetLastCommittedURL();
  ContentAnalysisRequest expected_request =
      CreateNetworkAnalysisRequest(url, ExpectedDeviceToken());

  AddExpectedMetadataOnlyScanningRequest(expected_request);

  base::test::TestFuture<ScanRequestUploadResult, ContentAnalysisResponse>
      future;
  auto request = CreateNetworkUploadRequest(
      expected_request, std::move(request_body), future.GetCallback());

  safe_browsing::CloudBinaryUploadServiceFactory::GetForProfile(
      browser()->GetProfile())
      ->MaybeUploadForDeepScanning(std::move(request));

  // No verdict is received since the content isn't uploaded.
  EXPECT_EQ(future.Get<ScanRequestUploadResult>(),
            ScanRequestUploadResult::kUploadFailure);
  EXPECT_FALSE(chunked_data_pipe_getter.was_read());
}

}  // namespace enterprise_connectors
