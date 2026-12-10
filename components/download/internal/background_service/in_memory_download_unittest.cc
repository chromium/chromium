// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/download/internal/background_service/in_memory_download.h"

#include <memory>
#include <optional>

#include "base/byte_size.h"
#include "base/compiler_specific.h"
#include "base/functional/bind.h"
#include "base/memory/scoped_refptr.h"
#include "base/message_loop/message_pump_type.h"
#include "base/run_loop.h"
#include "base/test/bind.h"
#include "base/test/run_until.h"
#include "base/test/task_environment.h"
#include "base/threading/thread.h"
#include "base/uuid.h"
#include "net/base/io_buffer.h"
#include "net/base/isolation_info.h"
#include "net/cookies/site_for_cookies.h"
#include "net/http/http_request_headers.h"
#include "net/traffic_annotation/network_traffic_annotation_test_helper.h"
#include "net/url_request/redirect_info.h"
#include "services/network/public/cpp/resource_request.h"
#include "services/network/public/cpp/weak_wrapper_shared_url_loader_factory.h"
#include "services/network/public/mojom/fetch_api.mojom-shared.h"
#include "services/network/public/mojom/url_response_head.mojom.h"
#include "services/network/test/test_url_loader_factory.h"
#include "storage/browser/blob/blob_reader.h"
#include "storage/browser/blob/blob_storage_context.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"
#include "url/origin.h"

using testing::_;
using testing::NiceMock;

namespace download {
namespace {

const char kTestDownloadData[] =
    "In earlier tellings, the dog had a better reputation than the cat, "
    "however the president veto it.";

MATCHER_P2(InMemoryDownloadMatcher,
           response_headers,
           url_chain,
           "Verify in memory download.") {
  return arg->response_headers()->raw_headers() == response_headers &&
         arg->url_chain() == url_chain;
}

// Dummy callback used for IO_PENDING state in blob operations, this is not
// called when the blob operation is done, but called when chained with other
// IO operations that might return IO_PENDING.
template <typename T>
void SetValue(T* address, T value) {
  *address = value;
}

// Must run on IO thread task runner.
base::WeakPtr<storage::BlobStorageContext> BlobStorageContextGetter(
    storage::BlobStorageContext* blob_context) {
  DCHECK(blob_context);
  return blob_context->AsWeakPtr();
}

class MockDelegate : public InMemoryDownload::Delegate {
 public:
  MockDelegate(BlobContextGetter blob_context_getter,
               network::TestURLLoaderFactory* url_loader_factory)
      : blob_context_getter_(blob_context_getter),
        url_loader_factory_(url_loader_factory) {}

  MockDelegate(const MockDelegate&) = delete;
  MockDelegate& operator=(const MockDelegate&) = delete;

  void WaitForCompletion() {
    DCHECK(!run_loop_.running());
    run_loop_.Run();
  }

  // InMemoryDownload::Delegate implementation.
  MOCK_METHOD1(OnDownloadProgress, void(InMemoryDownload*));
  MOCK_METHOD1(OnDownloadStarted, void(InMemoryDownload*));
  void OnDownloadComplete(InMemoryDownload* download) override {
    if (run_loop_.running())
      run_loop_.Quit();
  }
  MOCK_METHOD1(OnUploadProgress, void(InMemoryDownload*));
  void RetrieveBlobContextGetter(
      base::OnceCallback<void(BlobContextGetter)> callback) override {
    std::move(callback).Run(blob_context_getter_);
  }
  void RetrievedURLLoaderFactory(
      URLLoaderFactoryGetterCallback callback) override {
    std::move(callback).Run(
        base::MakeRefCounted<network::WeakWrapperSharedURLLoaderFactory>(
            url_loader_factory_));
  }

 private:
  base::RunLoop run_loop_;
  BlobContextGetter blob_context_getter_;
  network::TestURLLoaderFactory* url_loader_factory_;
};

class InMemoryDownloadTest : public testing::Test {
 public:
  InMemoryDownloadTest() = default;

  InMemoryDownloadTest(const InMemoryDownloadTest&) = delete;
  InMemoryDownloadTest& operator=(const InMemoryDownloadTest&) = delete;

  ~InMemoryDownloadTest() override = default;

  void SetUp() override {
    io_thread_ = std::make_unique<base::Thread>("Network and Blob IO thread");
    base::Thread::Options options(base::MessagePumpType::IO, 0);
    io_thread_->StartWithOptions(std::move(options));

    base::RunLoop loop;
    io_thread_->task_runner()->PostTask(
        FROM_HERE, base::BindLambdaForTesting([&]() {
          blob_storage_context_ =
              std::make_unique<storage::BlobStorageContext>();
          loop.Quit();
        }));
    loop.Run();

    auto blob_storage_context_getter = base::BindRepeating(
        &BlobStorageContextGetter, blob_storage_context_.get());
    mock_delegate_ = std::make_unique<NiceMock<MockDelegate>>(
        blob_storage_context_getter, &url_loader_factory_);
  }

  void TearDown() override {
    // Say goodbye to |blob_storage_context_| on IO thread.
    io_thread_->task_runner()->DeleteSoon(FROM_HERE,
                                          blob_storage_context_.release());
  }

 protected:
  // Helper method to create a download with request_params.
  void CreateDownload(const RequestParams& request_params) {
    download_ = std::make_unique<InMemoryDownloadImpl>(
        base::Uuid::GenerateRandomV4().AsLowercaseString(), request_params,
        /* request_body= */ nullptr, TRAFFIC_ANNOTATION_FOR_TESTS, delegate(),
        io_thread_->task_runner());
  }

  InMemoryDownload* download() { return download_.get(); }
  MockDelegate* delegate() { return mock_delegate_.get(); }
  network::TestURLLoaderFactory* url_loader_factory() {
    return &url_loader_factory_;
  }

  // Verifies if data read from |blob| is identical as |expected|.
  void VerifyBlobData(const std::string& expected,
                      storage::BlobDataHandle* blob) {
    base::RunLoop run_loop;
    // BlobReader needs to work on IO thread of BlobStorageContext.
    io_thread_->task_runner()->PostTaskAndReply(
        FROM_HERE,
        base::BindOnce(&InMemoryDownloadTest::VerifyBlobDataOnIO,
                       base::Unretained(this), expected, blob),
        run_loop.QuitClosure());
    run_loop.Run();
  }

 private:
  void VerifyBlobDataOnIO(const std::string& expected,
                          storage::BlobDataHandle* blob) {
    DCHECK(blob);
    int bytes_read = 0;
    int async_bytes_read = 0;
    auto buffer = base::MakeRefCounted<net::IOBufferWithSize>(expected.size());

    auto blob_reader = blob->CreateReader();

    int blob_size = 0;
    blob_reader->CalculateSize(base::BindRepeating(&SetValue<int>, &blob_size));
    EXPECT_EQ(blob_size, 0) << "In memory blob read data synchronously.";
    EXPECT_FALSE(blob->IsBeingBuilt())
        << "InMemoryDownload ensures blob construction completed.";
    storage::BlobReader::Status status = blob_reader->Read(
        buffer.get(), expected.size(), &bytes_read,
        base::BindRepeating(&SetValue<int>, &async_bytes_read));
    EXPECT_EQ(storage::BlobReader::Status::DONE, status);
    EXPECT_EQ(bytes_read, static_cast<int>(expected.size()));
    EXPECT_EQ(async_bytes_read, 0);
    EXPECT_EQ(expected, base::as_chars(buffer->first(bytes_read)));
  }

  // IO thread used by network and blob IO tasks.
  std::unique_ptr<base::Thread> io_thread_;

  // Created before other objects to provide test environment.
  base::test::TaskEnvironment task_environment_;

  std::unique_ptr<InMemoryDownloadImpl> download_;
  std::unique_ptr<NiceMock<MockDelegate>> mock_delegate_;

  // Used by SimpleURLLoader network backend.
  network::TestURLLoaderFactory url_loader_factory_{
      /*observe_loader_requests=*/true};

  // Memory backed blob storage that can never page to disk.
  std::unique_ptr<storage::BlobStorageContext> blob_storage_context_;
};

TEST_F(InMemoryDownloadTest, DownloadTest) {
  RequestParams request_params;
  CreateDownload(request_params);
  url_loader_factory()->AddResponse(request_params.url.spec(),
                                    kTestDownloadData);

  EXPECT_CALL(*delegate(), OnDownloadStarted(_));
  // TODO(xingliu): More tests on pause/resume.
  download()->Start();
  delegate()->WaitForCompletion();

  EXPECT_EQ(InMemoryDownload::State::COMPLETE, download()->state());
  auto blob = download()->ResultAsBlob();
  VerifyBlobData(kTestDownloadData, blob.get());
}

TEST_F(InMemoryDownloadTest, RedirectResponseHeaders) {
  RequestParams request_params;
  request_params.url = GURL("https://example.com/firsturl");
  CreateDownload(request_params);

  // Add a redirect.
  net::RedirectInfo redirect_info;
  redirect_info.new_url = GURL("https://example.com/redirect12345");
  network::TestURLLoaderFactory::Redirects redirects;
  redirects.push_back({redirect_info, network::mojom::URLResponseHead::New()});

  // Add some random header.
  auto response_head = network::mojom::URLResponseHead::New();
  response_head->headers = base::MakeRefCounted<net::HttpResponseHeaders>("");
  response_head->headers->SetHeader("X-Random-Test-Header", "123");

  // The size must match for download as stream from SimpleUrlLoader.
  network::URLLoaderCompletionStatus status;
  status.decoded_body_length = base::ByteSize(std::size(kTestDownloadData) - 1);

  url_loader_factory()->AddResponse(request_params.url, response_head.Clone(),
                                    kTestDownloadData, status,
                                    std::move(redirects));

  std::vector<GURL> expected_url_chain = {request_params.url,
                                          redirect_info.new_url};

  EXPECT_CALL(*delegate(),
              OnDownloadStarted(InMemoryDownloadMatcher(
                  response_head->headers->raw_headers(), expected_url_chain)));

  download()->Start();
  delegate()->WaitForCompletion();
  EXPECT_EQ(InMemoryDownload::State::COMPLETE, download()->state());

  // Verify the response headers and URL chain. The URL chain should contain
  // the original URL and redirect URL, and should not contain the final URL.
  EXPECT_EQ(download()->url_chain(), expected_url_chain);
  EXPECT_EQ(download()->response_headers()->raw_headers(),
            response_head->headers->raw_headers());

  // Verfiy the data persisted to disk after redirect chain.
  auto blob = download()->ResultAsBlob();
  VerifyBlobData(kTestDownloadData, blob.get());
}

TEST_F(InMemoryDownloadTest, RequestParamsPropagatedToResourceRequest) {
  RequestParams request_params;
  request_params.url = GURL("https://example.com/resource");
  request_params.method = "POST";
  request_params.credentials_mode = network::mojom::CredentialsMode::kOmit;
  request_params.fetch_request_mode = network::mojom::RequestMode::kCors;
  url::Origin initiator_origin =
      url::Origin::Create(GURL("https://initiator.example.com"));
  request_params.initiator = initiator_origin;
  request_params.update_first_party_url_on_redirect = false;
  request_params.isolation_info = net::IsolationInfo::Create(
      net::IsolationInfo::RequestType::kOther, initiator_origin,
      initiator_origin, net::SiteForCookies::FromOrigin(initiator_origin));

  std::optional<network::ResourceRequest> intercepted_request;
  url_loader_factory()->SetInterceptor(base::BindLambdaForTesting(
      [&](const network::ResourceRequest& resource_request) {
        intercepted_request = resource_request;
      }));
  url_loader_factory()->AddResponse(request_params.url.spec(),
                                    kTestDownloadData);

  CreateDownload(request_params);
  EXPECT_CALL(*delegate(), OnDownloadStarted(_));
  download()->Start();
  delegate()->WaitForCompletion();

  EXPECT_EQ(InMemoryDownload::State::COMPLETE, download()->state());
  ASSERT_TRUE(intercepted_request.has_value());
  EXPECT_EQ(request_params.url, intercepted_request->url);
  EXPECT_EQ(request_params.method, intercepted_request->method);
  EXPECT_EQ(network::mojom::CredentialsMode::kOmit,
            intercepted_request->credentials_mode);
  EXPECT_EQ(network::mojom::RequestMode::kCors, intercepted_request->mode);
  EXPECT_EQ(initiator_origin, intercepted_request->request_initiator);
  EXPECT_FALSE(intercepted_request->update_first_party_url_on_redirect);
  ASSERT_TRUE(intercepted_request->trusted_params.has_value());
  EXPECT_TRUE(
      intercepted_request->trusted_params->isolation_info.IsEqualForTesting(
          *request_params.isolation_info));
  EXPECT_TRUE(intercepted_request->site_for_cookies.IsEquivalent(
      request_params.isolation_info->site_for_cookies()));

  auto blob = download()->ResultAsBlob();
  VerifyBlobData(kTestDownloadData, blob.get());
}

TEST_F(InMemoryDownloadTest, DefaultRequestParamsResourceRequest) {
  RequestParams request_params;
  request_params.url = GURL("https://example.com/default");

  std::optional<network::ResourceRequest> intercepted_request;
  url_loader_factory()->SetInterceptor(base::BindLambdaForTesting(
      [&](const network::ResourceRequest& resource_request) {
        intercepted_request = resource_request;
      }));
  url_loader_factory()->AddResponse(request_params.url.spec(),
                                    kTestDownloadData);

  CreateDownload(request_params);
  EXPECT_CALL(*delegate(), OnDownloadStarted(_));
  download()->Start();
  delegate()->WaitForCompletion();

  EXPECT_EQ(InMemoryDownload::State::COMPLETE, download()->state());
  ASSERT_TRUE(intercepted_request.has_value());
  EXPECT_EQ(network::mojom::RequestMode::kNavigate, intercepted_request->mode);
  EXPECT_EQ(network::mojom::CredentialsMode::kInclude,
            intercepted_request->credentials_mode);
  EXPECT_FALSE(intercepted_request->request_initiator.has_value());
  EXPECT_TRUE(intercepted_request->update_first_party_url_on_redirect);
  EXPECT_FALSE(intercepted_request->trusted_params.has_value());
}

TEST_F(InMemoryDownloadTest,
       NavigateModeWithNonIncludeCredentialsFallsBackToNoCors) {
  RequestParams request_params;
  request_params.url = GURL("https://example.com/fallback");
  request_params.fetch_request_mode = network::mojom::RequestMode::kNavigate;
  request_params.credentials_mode = network::mojom::CredentialsMode::kOmit;

  std::optional<network::ResourceRequest> intercepted_request;
  url_loader_factory()->SetInterceptor(base::BindLambdaForTesting(
      [&](const network::ResourceRequest& resource_request) {
        intercepted_request = resource_request;
      }));
  url_loader_factory()->AddResponse(request_params.url.spec(),
                                    kTestDownloadData);

  CreateDownload(request_params);
  EXPECT_CALL(*delegate(), OnDownloadStarted(_));
  download()->Start();
  delegate()->WaitForCompletion();

  EXPECT_EQ(InMemoryDownload::State::COMPLETE, download()->state());
  ASSERT_TRUE(intercepted_request.has_value());
  EXPECT_EQ(network::mojom::RequestMode::kNoCors, intercepted_request->mode);
  EXPECT_EQ(network::mojom::CredentialsMode::kOmit,
            intercepted_request->credentials_mode);
}

TEST_F(InMemoryDownloadTest, EmptyIsolationInfoDoesNotSetTrustedParams) {
  RequestParams request_params;
  request_params.url = GURL("https://example.com/empty-isolation");
  request_params.isolation_info = net::IsolationInfo();

  std::optional<network::ResourceRequest> intercepted_request;
  url_loader_factory()->SetInterceptor(base::BindLambdaForTesting(
      [&](const network::ResourceRequest& resource_request) {
        intercepted_request = resource_request;
      }));
  url_loader_factory()->AddResponse(request_params.url.spec(),
                                    kTestDownloadData);

  CreateDownload(request_params);
  EXPECT_CALL(*delegate(), OnDownloadStarted(_));
  download()->Start();
  delegate()->WaitForCompletion();

  EXPECT_EQ(InMemoryDownload::State::COMPLETE, download()->state());
  ASSERT_TRUE(intercepted_request.has_value());
  EXPECT_FALSE(intercepted_request->trusted_params.has_value());
}

TEST_F(InMemoryDownloadTest, StripAuthorizationOnCrossOriginRedirect) {
  RequestParams request_params;
  request_params.url = GURL("https://example.com/start");
  request_params.request_headers.SetHeader(
      net::HttpRequestHeaders::kAuthorization, "Bearer secret");
  CreateDownload(request_params);

  download()->Start();
  url_loader_factory()->WaitForRequest(request_params.url);
  network::TestURLLoaderFactory::PendingRequest* pending_request =
      url_loader_factory()->GetPendingRequest(0);
  ASSERT_TRUE(pending_request);
  ASSERT_TRUE(pending_request->test_url_loader);

  net::RedirectInfo same_origin_redirect;
  same_origin_redirect.new_url = GURL("https://example.com/same");
  pending_request->client->OnReceiveRedirect(
      same_origin_redirect, network::mojom::URLResponseHead::New());
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return pending_request->test_url_loader->follow_redirect_params().size() ==
           1;
  }));
  EXPECT_THAT(pending_request->test_url_loader->follow_redirect_params()[0]
                  .headers_update_params.removed_headers,
              testing::IsEmpty());

  net::RedirectInfo cross_origin_redirect;
  cross_origin_redirect.new_url = GURL("https://other.example/cross");
  pending_request->client->OnReceiveRedirect(
      cross_origin_redirect, network::mojom::URLResponseHead::New());
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return pending_request->test_url_loader->follow_redirect_params().size() ==
           2;
  }));
  EXPECT_THAT(pending_request->test_url_loader->follow_redirect_params()[1]
                  .headers_update_params.removed_headers,
              testing::ElementsAre(net::HttpRequestHeaders::kAuthorization));
}

}  // namespace

}  // namespace download
