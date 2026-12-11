// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/enterprise/connectors/core/cloud_content_scanning/resumable_uploader.h"

#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/base64.h"
#include "base/compiler_specific.h"
#include "base/containers/span.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/read_only_shared_memory_region.h"
#include "base/memory/scoped_refptr.h"
#include "base/no_destructor.h"
#include "base/run_loop.h"
#include "base/task/thread_pool/thread_pool_instance.h"
#include "base/test/bind.h"
#include "base/test/gmock_callback_support.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "build/build_config.h"
#include "components/enterprise/common/proto/connectors.pb.h"
#include "components/enterprise/connectors/core/cloud_content_scanning/common.h"
#include "components/enterprise/connectors/core/cloud_content_scanning/connector_upload_request.h"
#include "components/enterprise/connectors/core/common.h"
#include "components/enterprise/connectors/core/features.h"
#include "components/enterprise/connectors/core/uploader_test_utils.h"
#include "net/base/net_errors.h"
#include "net/http/http_request_headers.h"
#include "net/http/http_response_headers.h"
#include "net/http/http_status_code.h"
#include "net/traffic_annotation/network_traffic_annotation_test_helper.h"
#include "services/network/public/cpp/resource_request.h"
#include "services/network/public/cpp/resource_request_body.h"
#include "services/network/public/cpp/url_loader_completion_status.h"
#include "services/network/public/cpp/weak_wrapper_shared_url_loader_factory.h"
#include "services/network/public/mojom/url_response_head.mojom.h"
#include "services/network/test/test_data_pipe_getter.h"
#include "services/network/test/test_url_loader_factory.h"
#include "services/network/test/test_utils.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

namespace enterprise_connectors {

namespace {

using ::testing::_;

constexpr char kUploadUrl[] =
    "http://uploads.google.com?upload_id=ABC&upload_protocol=resumable";

std::string GetEncodedContentAnalysisResponse() {
  // Create a ContentAnalysisResponse instance with arbitrary values.
  ContentAnalysisResponse response;
  auto* result = response.mutable_results()->Add();
  result->set_status(ContentAnalysisResponse::Result::SUCCESS);
  return base::Base64EncodeEarlyStartup(
      base::as_byte_span(response.SerializeAsString()));
}

class MockResumableUploadRequest : public ResumableUploadRequest {
 public:
  using ResumableUploadRequest::ResumableUploadRequest;

  MockResumableUploadRequest(
      scoped_refptr<network::SharedURLLoaderFactory> url_loader_factory,
      const base::FilePath& path,
      ScanRequestUploadResult get_data_result,
      ResumableUploadRequest::VerdictReceivedCallback verdict_received_callback,
      ResumableUploadRequest::ContentUploadedCallback content_uploaded_callback,
      bool force_sync_upload,
      ResumableUploadRequest::OnceRegisterOnGotHashCallback
          register_on_got_hash_callback)
      : ResumableUploadRequest(
            url_loader_factory,
            GURL("https://google.com"),
            "metadata",
            get_data_result,
            path,
            123,
            false,
            "DummySuffix",
            TRAFFIC_ANNOTATION_FOR_TESTS,
            std::move(verdict_received_callback),
            std::move(content_uploaded_callback),
            force_sync_upload,
            std::move(register_on_got_hash_callback),
            base::SingleThreadTaskRunner::GetCurrentDefault()) {}

  MockResumableUploadRequest(
      scoped_refptr<network::SharedURLLoaderFactory> url_loader_factory,
      base::ReadOnlySharedMemoryRegion page_region,
      ScanRequestUploadResult get_data_result,
      ResumableUploadRequest::VerdictReceivedCallback verdict_received_callback,
      ResumableUploadRequest::ContentUploadedCallback content_uploaded_callback,
      bool force_sync_upload)
      : ResumableUploadRequest(
            url_loader_factory,
            GURL("https://google.com"),
            "metadata",
            get_data_result,
            std::move(page_region),
            "DummySuffix",
            TRAFFIC_ANNOTATION_FOR_TESTS,
            std::move(verdict_received_callback),
            std::move(content_uploaded_callback),
            force_sync_upload,
            base::SingleThreadTaskRunner::GetCurrentDefault()) {}

  MockResumableUploadRequest(
      scoped_refptr<network::SharedURLLoaderFactory> url_loader_factory,
      scoped_refptr<network::ResourceRequestBody> request_body,
      ScanRequestUploadResult get_data_result,
      ResumableUploadRequest::VerdictReceivedCallback verdict_received_callback,
      ResumableUploadRequest::ContentUploadedCallback content_uploaded_callback,
      bool force_sync_upload)
      : ResumableUploadRequest(
            url_loader_factory,
            GURL("https://google.com"),
            "metadata",
            get_data_result,
            std::move(request_body),
            "DummySuffix",
            TRAFFIC_ANNOTATION_FOR_TESTS,
            std::move(verdict_received_callback),
            std::move(content_uploaded_callback),
            force_sync_upload,
            base::SingleThreadTaskRunner::GetCurrentDefault()) {}
};

}  // namespace

class ResumableUploadRequestTest : public testing::Test {
 public:
  ResumableUploadRequestTest() {
    InitUploaderFeatureList(scoped_feature_list_);
  }

  base::FilePath CreateFile(const std::string& file_name,
                            const std::string& content) {
    if (!temp_dir_.IsValid()) {
      EXPECT_TRUE(temp_dir_.CreateUniqueTempDir());
    }

    base::FilePath path = temp_dir_.GetPath().AppendASCII(file_name);
    base::File file(path, base::File::FLAG_CREATE_ALWAYS |
                              base::File::FLAG_READ | base::File::FLAG_WRITE);
    file.WriteAtCurrentPos(base::as_byte_span(content));
    return path;
  }

  base::ReadOnlySharedMemoryRegion CreatePage(const std::string& content) {
    base::MappedReadOnlyRegion region =
        base::ReadOnlySharedMemoryRegion::Create(content.size());
    EXPECT_TRUE(region.IsValid());
    region.mapping.GetMemoryAsSpan<char>().copy_from(content);
    return std::move(region.region);
  }

  template <typename RequestT>
  std::unique_ptr<RequestT> CreateFileRequest(
      const std::string& content,
      ScanRequestUploadResult get_data_result,
      ResumableUploadRequest::VerdictReceivedCallback verdict_received_callback,
      ResumableUploadRequest::ContentUploadedCallback content_uploaded_callback,
      bool force_sync_upload,
      ResumableUploadRequest::OnceRegisterOnGotHashCallback
          register_on_got_hash_callback) {
    return std::make_unique<RequestT>(
        base::MakeRefCounted<network::WeakWrapperSharedURLLoaderFactory>(
            &test_url_loader_factory_),
        CreateFile("text.txt", content), get_data_result,
        std::move(verdict_received_callback),
        std::move(content_uploaded_callback), force_sync_upload,
        std::move(register_on_got_hash_callback));
  }

  template <typename RequestT>
  std::unique_ptr<RequestT> CreatePageRequest(
      const std::string& content,
      ScanRequestUploadResult get_data_result,
      ResumableUploadRequest::VerdictReceivedCallback verdict_received_callback,
      ResumableUploadRequest::ContentUploadedCallback content_uploaded_callback,
      bool force_sync_upload) {
    return std::make_unique<RequestT>(
        base::MakeRefCounted<network::WeakWrapperSharedURLLoaderFactory>(
            &test_url_loader_factory_),
        CreatePage(content), get_data_result,
        std::move(verdict_received_callback),
        std::move(content_uploaded_callback), force_sync_upload);
  }

  template <typename RequestT>
  std::unique_ptr<RequestT> CreateRequest(
      ScanRequestUploadResult get_data_result,
      ResumableUploadRequest::VerdictReceivedCallback verdict_received_callback,
      ResumableUploadRequest::ContentUploadedCallback content_uploaded_callback,
      bool force_sync_upload,
      ResumableUploadRequest::OnceRegisterOnGotHashCallback
          register_on_got_hash_callback) {
    return is_file_request()
               ? CreateFileRequest<RequestT>(
                     "file content", get_data_result,
                     std::move(verdict_received_callback),
                     std::move(content_uploaded_callback), force_sync_upload,
                     std::move(register_on_got_hash_callback))
               : CreatePageRequest<RequestT>(
                     "page content", get_data_result,
                     std::move(verdict_received_callback),
                     std::move(content_uploaded_callback), force_sync_upload);
  }

  virtual bool is_file_request() { return true; }

  void VerifyMetadataRequestHeaders(
      const network::ResourceRequest& resource_request,
      std::string expected_size,
      const std::string& expected_access_token,
      const std::string& expected_content_type = "application/octet-stream",
      bool hash_computation_is_synchronous = true) {
    ASSERT_TRUE(resource_request.headers.HasHeader("X-Goog-Upload-Protocol"));
    ASSERT_THAT(resource_request.headers.GetHeader("X-Goog-Upload-Protocol"),
                testing::Optional(std::string("resumable")));

    ASSERT_TRUE(resource_request.headers.HasHeader("X-Goog-Upload-Command"));
    ASSERT_THAT(resource_request.headers.GetHeader("X-Goog-Upload-Command"),
                testing::Optional(std::string("start")));

    ASSERT_TRUE(resource_request.headers.HasHeader(
        "X-Goog-Upload-Header-Content-Type"));
    ASSERT_THAT(
        resource_request.headers.GetHeader("X-Goog-Upload-Header-Content-Type"),
        testing::Optional(expected_content_type));

    if (hash_computation_is_synchronous) {
      ASSERT_TRUE(resource_request.headers.HasHeader(
          "X-Goog-Upload-Header-Content-Length"));
      ASSERT_THAT(resource_request.headers.GetHeader(
                      "X-Goog-Upload-Header-Content-Length"),
                  testing::Optional(expected_size));
    }

    ASSERT_TRUE(resource_request.headers.HasHeader("Authorization"));
    ASSERT_THAT(
        resource_request.headers.GetHeader("Authorization"),
        testing::Optional(std::string("Bearer ") + expected_access_token));
  }

  void VerifyFileMappingBeforeVerdictCallback(net::HttpStatusCode status,
                                              bool expected_success,
                                              bool unmap_before_callback) {
    scoped_feature_list_.MutateRuntimeMutableFeature(
        kUnmapUploadFileBeforeCompletionCallback, unmap_before_callback);

    static constexpr char kContent[] = "file content";
    const base::FilePath file_path = CreateFile("blocked.crdownload", kContent);
    base::RunLoop run_loop;
    bool verdict_called = false;
    bool content_uploaded_called = false;

    std::unique_ptr<MockResumableUploadRequest> request;
    auto verdict_callback = base::BindLambdaForTesting(
        [&](bool success, int http_status, const std::string& response_data) {
          EXPECT_EQ(expected_success, success);
          EXPECT_EQ(status, http_status);
          EXPECT_EQ("final_response", response_data);
          EXPECT_FALSE(content_uploaded_called);
          if (unmap_before_callback) {
            EXPECT_FALSE(request->data_pipe_getter_for_testing());
            // On Windows, `base::DeleteFile` fails with `ERROR_ACCESS_DENIED`
            // if `base::MemoryMappedFile` still holds an active view/section.
            EXPECT_TRUE(base::DeleteFile(file_path));
            EXPECT_FALSE(base::PathExists(file_path));
          } else {
            EXPECT_TRUE(request->data_pipe_getter_for_testing());
          }
          verdict_called = true;
        });
    auto content_uploaded_callback = base::BindLambdaForTesting([&]() {
      EXPECT_TRUE(verdict_called);
      content_uploaded_called = true;
      run_loop.Quit();
    });

    request = std::make_unique<MockResumableUploadRequest>(
        base::MakeRefCounted<network::WeakWrapperSharedURLLoaderFactory>(
            &test_url_loader_factory_),
        file_path, ScanRequestUploadResult::kSuccess,
        std::move(verdict_callback), std::move(content_uploaded_callback),
        /*force_sync_upload=*/false,
        /*register_on_got_hash_callback=*/base::NullCallback());

    test_url_loader_factory_.SetInterceptor(base::BindLambdaForTesting(
        [&](const network::ResourceRequest& resource_request) {
          if (resource_request.url == GURL("https://google.com")) {
            network::mojom::URLResponseHeadPtr metadata_response_head =
                network::CreateURLResponseHead(net::HTTP_OK);
            metadata_response_head->headers->AddHeader("X-Goog-Upload-Status",
                                                       "active");
            metadata_response_head->headers->AddHeader("X-Goog-Upload-URL",
                                                       kUploadUrl);
            test_url_loader_factory_.AddResponse(
                GURL("https://google.com"), std::move(metadata_response_head),
                "metadata_response",
                network::URLLoaderCompletionStatus(net::OK));
          } else if (resource_request.url == GURL(kUploadUrl)) {
            network::mojom::URLResponseHeadPtr content_response_head =
                network::CreateURLResponseHead(status);
            content_response_head->headers->AddHeader("X-Goog-Upload-Status",
                                                      "final");
            test_url_loader_factory_.AddResponse(
                GURL(kUploadUrl), std::move(content_response_head),
                "final_response", network::URLLoaderCompletionStatus(net::OK));
          } else {
            FAIL() << "Unexpected request URL: " << resource_request.url;
          }
        }));

    request->Start();
    run_loop.Run();

    EXPECT_TRUE(verdict_called);
    EXPECT_TRUE(content_uploaded_called);
    request.reset();
    base::ThreadPoolInstance::Get()->FlushForTesting();
  }

  void VerifyMidFlightFeatureMutation(bool initial_enabled,
                                      bool mutated_enabled) {
    scoped_feature_list_.MutateRuntimeMutableFeature(
        kUnmapUploadFileBeforeCompletionCallback, initial_enabled);

    static constexpr char kContent[] = "file content";
    const base::FilePath file_path =
        CreateFile("mid_flight_mutation.crdownload", kContent);
    base::RunLoop content_upload_loop;
    base::RunLoop run_loop;
    bool verdict_called = false;
    bool content_uploaded_called = false;

    std::unique_ptr<MockResumableUploadRequest> request;
    auto verdict_callback = base::BindLambdaForTesting(
        [&](bool success, int http_status, const std::string& response_data) {
          EXPECT_TRUE(success);
          EXPECT_EQ(net::HTTP_OK, http_status);
          EXPECT_EQ("final_response", response_data);
          EXPECT_FALSE(content_uploaded_called);
          if (mutated_enabled) {
            EXPECT_FALSE(request->data_pipe_getter_for_testing());
            EXPECT_TRUE(base::DeleteFile(file_path));
            EXPECT_FALSE(base::PathExists(file_path));
          } else {
            EXPECT_TRUE(request->data_pipe_getter_for_testing());
          }
          verdict_called = true;
        });
    auto content_uploaded_callback = base::BindLambdaForTesting([&]() {
      EXPECT_TRUE(verdict_called);
      content_uploaded_called = true;
      run_loop.Quit();
    });

    request = std::make_unique<MockResumableUploadRequest>(
        base::MakeRefCounted<network::WeakWrapperSharedURLLoaderFactory>(
            &test_url_loader_factory_),
        file_path, ScanRequestUploadResult::kSuccess,
        std::move(verdict_callback), std::move(content_uploaded_callback),
        /*force_sync_upload=*/false,
        /*register_on_got_hash_callback=*/base::NullCallback());

    test_url_loader_factory_.SetInterceptor(base::BindLambdaForTesting(
        [&](const network::ResourceRequest& resource_request) {
          if (resource_request.url == GURL("https://google.com")) {
            network::mojom::URLResponseHeadPtr metadata_response_head =
                network::CreateURLResponseHead(net::HTTP_OK);
            metadata_response_head->headers->AddHeader("X-Goog-Upload-Status",
                                                       "active");
            metadata_response_head->headers->AddHeader("X-Goog-Upload-URL",
                                                       kUploadUrl);
            test_url_loader_factory_.AddResponse(
                GURL("https://google.com"), std::move(metadata_response_head),
                "metadata_response",
                network::URLLoaderCompletionStatus(net::OK));
          } else if (resource_request.url == GURL(kUploadUrl)) {
            content_upload_loop.Quit();
          } else {
            FAIL() << "Unexpected request URL: " << resource_request.url;
          }
        }));

    request->Start();
    content_upload_loop.Run();
    ASSERT_TRUE(request->data_pipe_getter_for_testing());

    // Flip the runtime-mutable feature while the content upload is in flight.
    scoped_feature_list_.MutateRuntimeMutableFeature(
        kUnmapUploadFileBeforeCompletionCallback, mutated_enabled);

    network::mojom::URLResponseHeadPtr content_response_head =
        network::CreateURLResponseHead(net::HTTP_OK);
    content_response_head->headers->AddHeader("X-Goog-Upload-Status", "final");
    test_url_loader_factory_.AddResponse(
        GURL(kUploadUrl), std::move(content_response_head), "final_response",
        network::URLLoaderCompletionStatus(net::OK));
    run_loop.Run();

    EXPECT_TRUE(verdict_called);
    EXPECT_TRUE(content_uploaded_called);
    request.reset();
  }

 protected:
  base::test::ScopedFeatureList scoped_feature_list_;
  base::ScopedTempDir temp_dir_;
  base::test::TaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  network::TestURLLoaderFactory test_url_loader_factory_;
};

TEST_F(ResumableUploadRequestTest,
       GeneratesCorrectMetadataHeaders_FileRequest) {
  network::ResourceRequest resource_request;
  auto request = std::make_unique<MockResumableUploadRequest>(
      nullptr, GURL(), "metadata", ScanRequestUploadResult::kSuccess,
      CreateFile("my_file_name.foo", "file_data"), 9, false, "histogram_suffix",
      TRAFFIC_ANNOTATION_FOR_TESTS, base::DoNothing(), base::DoNothing(), false,
      base::NullCallback(), base::SingleThreadTaskRunner::GetCurrentDefault());
  request->set_access_token("test-token");
  request->SetMetadataRequestHeaders(&resource_request);

  VerifyMetadataRequestHeaders(std::move(resource_request), "9", "test-token");
}

TEST_F(ResumableUploadRequestTest,
       GeneratesCorrectMetadataHeaders_FileRequest_TooLarge) {
  network::ResourceRequest resource_request;
  auto request = std::make_unique<MockResumableUploadRequest>(
      nullptr, GURL(), "metadata", ScanRequestUploadResult::kFileTooLarge,
      CreateFile("my_file_name.foo", "file_data"), 9, false, "histogram_suffix",
      TRAFFIC_ANNOTATION_FOR_TESTS, base::DoNothing(), base::DoNothing(), false,
      base::NullCallback(), base::SingleThreadTaskRunner::GetCurrentDefault());
  request->set_access_token("test-token");
  request->SetMetadataRequestHeaders(&resource_request);

  VerifyMetadataRequestHeaders(std::move(resource_request), "9", "test-token");
}

TEST_F(ResumableUploadRequestTest,
       GeneratesCorrectMetadataHeaders_FileRequest_Encrypted) {
  network::ResourceRequest resource_request;
  auto request = std::make_unique<MockResumableUploadRequest>(
      nullptr, GURL(), "metadata", ScanRequestUploadResult::kFileEncrypted,
      CreateFile("my_file_name.foo", "file_data"), 9, false, "histogram_suffix",
      TRAFFIC_ANNOTATION_FOR_TESTS, base::DoNothing(), base::DoNothing(), false,
      base::NullCallback(), base::SingleThreadTaskRunner::GetCurrentDefault());
  request->set_access_token("test-token");
  request->SetMetadataRequestHeaders(&resource_request);

  VerifyMetadataRequestHeaders(std::move(resource_request), "9", "test-token");
}

TEST_F(ResumableUploadRequestTest,
       GeneratesCorrectMetadataHeaders_FileRequest_ContentHashInFinalCall) {
  network::ResourceRequest resource_request;
  // Set RegisterOnGotHashCallback to base::DoNothing() to simulate the case
  // where the hash is not available yet.
  auto request = std::make_unique<MockResumableUploadRequest>(
      nullptr, GURL(), "metadata", ScanRequestUploadResult::kFileTooLarge,
      CreateFile("my_file_name.foo", "file_data"), 9, false, "histogram_suffix",
      TRAFFIC_ANNOTATION_FOR_TESTS, base::DoNothing(), base::DoNothing(), false,
      base::DoNothing(), base::SingleThreadTaskRunner::GetCurrentDefault());
  request->set_access_token("test-token");
  request->SetMetadataRequestHeaders(&resource_request);

  VerifyMetadataRequestHeaders(std::move(resource_request), "", "test-token",
                               "application/octet-stream", false);
  EXPECT_EQ(request->GetUploadInfo(),
            "Resumable - Pending, hash in final call");
}

TEST_F(ResumableUploadRequestTest,
       GeneratesCorrectMetadataHeaders_PageRequest) {
  network::ResourceRequest resource_request;
  auto request = std::make_unique<MockResumableUploadRequest>(
      nullptr, GURL(), "metadata", ScanRequestUploadResult::kSuccess,
      CreatePage("print_data"), "histogram_suffix",
      TRAFFIC_ANNOTATION_FOR_TESTS, base::DoNothing(), base::DoNothing(), false,
      base::SingleThreadTaskRunner::GetCurrentDefault());
  request->set_access_token("test-token");
  request->SetMetadataRequestHeaders(&resource_request);

  VerifyMetadataRequestHeaders(std::move(resource_request), "10", "test-token");
}

TEST_F(ResumableUploadRequestTest, OnMetadataUploadCompleted_UAF_Test) {
  base::RunLoop run_loop;

  std::unique_ptr<MockResumableUploadRequest> uploader;
  auto callback = base::BindLambdaForTesting(
      [&uploader, &run_loop](bool success, int http_status,
                             const std::string& response_body) {
        // Asynchronously destroy the uploader to replicate the new service-side
        // deferred deletion model (to prevent UAF inside active stack).
        base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
            FROM_HERE, base::BindLambdaForTesting([&uploader, &run_loop]() {
              uploader.reset();
              run_loop.Quit();
            }));
      });

  uploader = CreateFileRequest<MockResumableUploadRequest>(
      "file content", ScanRequestUploadResult::kSuccess, std::move(callback),
      base::DoNothing(), /*force_sync_upload=*/false, base::NullCallback());

  test_url_loader_factory_.SetInterceptor(
      base::BindLambdaForTesting([&](const network::ResourceRequest& request) {
        if (request.url == GURL("https://google.com")) {
          auto metadata_response_head =
              network::CreateURLResponseHead(net::HTTP_OK);
          metadata_response_head->headers->AddHeader("X-Goog-Upload-Status",
                                                     "active");
          metadata_response_head->headers->AddHeader("X-Goog-Upload-URL",
                                                     kUploadUrl);
          metadata_response_head->headers->AddHeader(
              "X-Goog-Upload-Header-Cep-Response",
              GetEncodedContentAnalysisResponse());
          test_url_loader_factory_.AddResponse(
              GURL("https://google.com"), std::move(metadata_response_head),
              "metadata_response", network::URLLoaderCompletionStatus(net::OK));
        }
      }));

  uploader->Start();
  run_loop.Run();
}

TEST_F(ResumableUploadRequestTest, Finish_UAF_Test) {
  base::RunLoop run_loop;

  std::unique_ptr<MockResumableUploadRequest> uploader;
  auto callback = base::BindLambdaForTesting(
      [&uploader, &run_loop](bool success, int http_status,
                             const std::string& response_body) {
        // Asynchronously destroy the uploader to replicate the new service-side
        // deferred deletion model (to prevent UAF inside active stack).
        base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
            FROM_HERE, base::BindLambdaForTesting([&uploader, &run_loop]() {
              uploader.reset();
              run_loop.Quit();
            }));
      });

  uploader = CreateFileRequest<MockResumableUploadRequest>(
      "file content", ScanRequestUploadResult::kSuccess, std::move(callback),
      base::DoNothing(), /*force_sync_upload=*/false, base::NullCallback());

  test_url_loader_factory_.SetInterceptor(
      base::BindLambdaForTesting([&](const network::ResourceRequest& request) {
        if (request.url == GURL("https://google.com")) {
          test_url_loader_factory_.AddResponse(
              GURL("https://google.com"),
              network::CreateURLResponseHead(net::HTTP_UNAUTHORIZED),
              "unauthorized_response",
              network::URLLoaderCompletionStatus(net::OK));
        }
      }));

  uploader->Start();
  run_loop.Run();
}

TEST_F(ResumableUploadRequestTest, MaybeSendHashAndFinish_UAF_Test) {
  base::RunLoop run_loop;

  std::unique_ptr<MockResumableUploadRequest> uploader;
  auto callback = base::BindLambdaForTesting(
      [&uploader, &run_loop](bool success, int http_status,
                             const std::string& response_body) {
        // Asynchronously destroy the uploader to replicate the new service-side
        // deferred deletion model (to prevent UAF inside active stack).
        base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
            FROM_HERE, base::BindLambdaForTesting([&uploader, &run_loop]() {
              uploader.reset();
              run_loop.Quit();
            }));
      });

  auto register_on_got_hash_callback = base::BindLambdaForTesting(
      [&](enterprise_connectors::OnGotHashCallback got_hash_callback) {
        // Do nothing
      });

  uploader = CreateFileRequest<MockResumableUploadRequest>(
      "file content", ScanRequestUploadResult::kSuccess, std::move(callback),
      base::DoNothing(), /*force_sync_upload=*/false,
      std::move(register_on_got_hash_callback));

  test_url_loader_factory_.SetInterceptor(
      base::BindLambdaForTesting([&](const network::ResourceRequest& request) {
        if (request.url == GURL("https://google.com")) {
          auto metadata_response_head =
              network::CreateURLResponseHead(net::HTTP_OK);
          metadata_response_head->headers->AddHeader("X-Goog-Upload-Status",
                                                     "active");
          metadata_response_head->headers->AddHeader("X-Goog-Upload-URL",
                                                     kUploadUrl);
          metadata_response_head->headers->AddHeader(
              "X-Goog-Upload-Header-Cep-Response", "");
          test_url_loader_factory_.AddResponse(
              GURL("https://google.com"), std::move(metadata_response_head),
              "metadata_response", network::URLLoaderCompletionStatus(net::OK));
        }
      }));

  uploader->Start();
  run_loop.Run();
}

class ResumableUploadStringRequestTest : public ResumableUploadRequestTest {
 private:
  base::test::ScopedFeatureList scoped_feature_list_{{kDlpScanPastedImages}};
};

TEST_F(ResumableUploadStringRequestTest,
       GeneratesCorrectMetadataHeaders_StringRequest) {
  network::ResourceRequest resource_request;
  auto request = std::make_unique<MockResumableUploadRequest>(
      nullptr, GURL(), "metadata", "string_data",
      ConnectorUploadRequest::STRING, "histogram_suffix",
      TRAFFIC_ANNOTATION_FOR_TESTS, base::DoNothing(), base::DoNothing(), false,
      base::SingleThreadTaskRunner::GetCurrentDefault());
  request->set_access_token("test-token");
  request->SetMetadataRequestHeaders(&resource_request);

  VerifyMetadataRequestHeaders(std::move(resource_request), "11", "test-token");
}

TEST_F(ResumableUploadStringRequestTest,
       GeneratesCorrectMetadataHeaders_ImageRequest) {
  network::ResourceRequest resource_request;
  // PNG data.
  std::string png_data = "\x89PNG\r\n\x1a\n";
  auto request = std::make_unique<MockResumableUploadRequest>(
      nullptr, GURL(), "metadata", png_data, ConnectorUploadRequest::IMAGE,
      "histogram_suffix", TRAFFIC_ANNOTATION_FOR_TESTS, base::DoNothing(),
      base::DoNothing(), false,
      base::SingleThreadTaskRunner::GetCurrentDefault());
  request->set_access_token("test-token");
  request->SetMetadataRequestHeaders(&resource_request);

  VerifyMetadataRequestHeaders(std::move(resource_request), "8", "test-token",
                               "image/png");
}

TEST_F(ResumableUploadRequestTest,
       GeneratesCorrectMetadataHeaders_NetworkRequest) {
  network::ResourceRequest resource_request;
  auto request_body = base::MakeRefCounted<network::ResourceRequestBody>();
  auto request = std::make_unique<MockResumableUploadRequest>(
      nullptr, request_body, ScanRequestUploadResult::kSuccess,
      base::DoNothing(), base::DoNothing(), false);
  request->set_access_token("test-token");
  request->SetMetadataRequestHeaders(&resource_request);

  ASSERT_TRUE(resource_request.headers.HasHeader("X-Goog-Upload-Protocol"));
  EXPECT_THAT(resource_request.headers.GetHeader("X-Goog-Upload-Protocol"),
              testing::Optional(std::string("resumable")));

  ASSERT_TRUE(resource_request.headers.HasHeader("X-Goog-Upload-Command"));
  EXPECT_THAT(resource_request.headers.GetHeader("X-Goog-Upload-Command"),
              testing::Optional(std::string("start")));

  ASSERT_TRUE(
      resource_request.headers.HasHeader("X-Goog-Upload-Header-Content-Type"));
  EXPECT_THAT(
      resource_request.headers.GetHeader("X-Goog-Upload-Header-Content-Type"),
      testing::Optional(std::string("application/octet-stream")));

  // Since data_size_ is 0 for network requests, no content length header should
  // be set.
  EXPECT_FALSE(resource_request.headers.HasHeader(
      "X-Goog-Upload-Header-Content-Length"));

  ASSERT_TRUE(resource_request.headers.HasHeader("Authorization"));
  EXPECT_THAT(resource_request.headers.GetHeader("Authorization"),
              testing::Optional(std::string("Bearer test-token")));
}

TEST_F(ResumableUploadRequestTest, NetworkRequestStreamsDataPipe) {
  base::HistogramTester histogram_tester;
  base::RunLoop run_loop;
  const std::string kPayload = "streamed network body data via pipe";

  mojo::PendingRemote<network::mojom::DataPipeGetter> data_pipe_getter_remote;
  auto test_data_pipe_getter = std::make_unique<network::TestDataPipeGetter>(
      kPayload, data_pipe_getter_remote.InitWithNewPipeAndPassReceiver());
  auto request_body = base::MakeRefCounted<network::ResourceRequestBody>();
  request_body->AppendDataPipe(std::move(data_pipe_getter_remote));

  scoped_refptr<network::ResourceRequestBody> content_upload_request_body;
  std::string content_upload_method;
  std::string content_upload_command;
  std::string content_upload_offset;
  bool verdict_called = false;
  bool content_uploaded_called = false;

  auto verdict_callback = base::BindLambdaForTesting(
      [&](bool success, int http_status, const std::string& response_data) {
        EXPECT_TRUE(success);
        EXPECT_EQ(net::HTTP_OK, http_status);
        EXPECT_EQ("final_response", response_data);
        verdict_called = true;
      });

  auto content_callback = base::BindLambdaForTesting([&]() {
    content_uploaded_called = true;
    run_loop.Quit();
  });

  auto request = std::make_unique<MockResumableUploadRequest>(
      base::MakeRefCounted<network::WeakWrapperSharedURLLoaderFactory>(
          &test_url_loader_factory_),
      request_body, ScanRequestUploadResult::kSuccess,
      std::move(verdict_callback), std::move(content_callback),
      /*force_sync_upload=*/false);

  test_url_loader_factory_.SetInterceptor(
      base::BindLambdaForTesting([&](const network::ResourceRequest& req) {
        if (req.url == GURL("https://google.com")) {
          auto metadata_response_head =
              network::CreateURLResponseHead(net::HTTP_OK);
          metadata_response_head->headers->AddHeader("X-Goog-Upload-Status",
                                                     "active");
          metadata_response_head->headers->AddHeader("X-Goog-Upload-URL",
                                                     kUploadUrl);
          test_url_loader_factory_.AddResponse(
              GURL("https://google.com"), std::move(metadata_response_head),
              "metadata_response", network::URLLoaderCompletionStatus(net::OK));
        } else if (req.url == GURL(kUploadUrl)) {
          content_upload_request_body = req.request_body;
          content_upload_method = req.method;
          content_upload_command =
              req.headers.GetHeader("X-Goog-Upload-Command")
                  .value_or(std::string());
          content_upload_offset = req.headers.GetHeader("X-Goog-Upload-Offset")
                                      .value_or(std::string());
          auto content_response_head =
              network::CreateURLResponseHead(net::HTTP_OK);
          content_response_head->headers->AddHeader("X-Goog-Upload-Status",
                                                    "final");
          test_url_loader_factory_.AddResponse(
              GURL(kUploadUrl), std::move(content_response_head),
              "final_response", network::URLLoaderCompletionStatus(net::OK));
        } else {
          NOTREACHED();
        }
      }));

  request->Start();
  run_loop.Run();

  EXPECT_TRUE(verdict_called);
  EXPECT_TRUE(content_uploaded_called);
  EXPECT_EQ(content_upload_method, "POST");
  EXPECT_EQ(content_upload_command, "upload, finalize");
  EXPECT_EQ(content_upload_offset, "0");
  ASSERT_TRUE(content_upload_request_body);
  EXPECT_EQ(kPayload,
            GetBodyFromResourceRequestBody(*content_upload_request_body));
  EXPECT_EQ(request->GetUploadInfo(), "Resumable - Full content scan");

  histogram_tester.ExpectTotalCount(
      "Enterprise.ResumableRequest.ContentCheck.NetworkRequest.Duration", 1);
  histogram_tester.ExpectUniqueSample(
      "SafeBrowsing.ResumableUploader.NetworkResult.DummySuffix", net::HTTP_OK,
      1);
}

TEST_F(ResumableUploadRequestTest, NetworkRequestStreamsLargeDataPipe) {
  base::HistogramTester histogram_tester;
  base::RunLoop run_loop;
  // Create a large payload (100 KB) to ensure chunked streaming across multiple
  // reads.
  const std::string kPayload(100 * 1024, 'A');

  mojo::PendingRemote<network::mojom::DataPipeGetter> data_pipe_getter_remote;
  auto test_data_pipe_getter = std::make_unique<network::TestDataPipeGetter>(
      kPayload, data_pipe_getter_remote.InitWithNewPipeAndPassReceiver());
  auto request_body = base::MakeRefCounted<network::ResourceRequestBody>();
  request_body->AppendDataPipe(std::move(data_pipe_getter_remote));

  scoped_refptr<network::ResourceRequestBody> content_upload_request_body;
  std::string content_upload_method;
  std::string content_upload_command;
  std::string content_upload_offset;
  bool verdict_called = false;
  bool content_uploaded_called = false;

  auto verdict_callback = base::BindLambdaForTesting(
      [&](bool success, int http_status, const std::string& response_data) {
        EXPECT_TRUE(success);
        EXPECT_EQ(net::HTTP_OK, http_status);
        EXPECT_EQ("final_response", response_data);
        verdict_called = true;
      });

  auto content_callback = base::BindLambdaForTesting([&]() {
    content_uploaded_called = true;
    run_loop.Quit();
  });

  auto request = std::make_unique<MockResumableUploadRequest>(
      base::MakeRefCounted<network::WeakWrapperSharedURLLoaderFactory>(
          &test_url_loader_factory_),
      request_body, ScanRequestUploadResult::kSuccess,
      std::move(verdict_callback), std::move(content_callback),
      /*force_sync_upload=*/false);

  test_url_loader_factory_.SetInterceptor(
      base::BindLambdaForTesting([&](const network::ResourceRequest& req) {
        if (req.url == GURL("https://google.com")) {
          auto metadata_response_head =
              network::CreateURLResponseHead(net::HTTP_OK);
          metadata_response_head->headers->AddHeader("X-Goog-Upload-Status",
                                                     "active");
          metadata_response_head->headers->AddHeader("X-Goog-Upload-URL",
                                                     kUploadUrl);
          test_url_loader_factory_.AddResponse(
              GURL("https://google.com"), std::move(metadata_response_head),
              "metadata_response", network::URLLoaderCompletionStatus(net::OK));
        } else if (req.url == GURL(kUploadUrl)) {
          content_upload_request_body = req.request_body;
          content_upload_method = req.method;
          content_upload_command =
              req.headers.GetHeader("X-Goog-Upload-Command")
                  .value_or(std::string());
          content_upload_offset = req.headers.GetHeader("X-Goog-Upload-Offset")
                                      .value_or(std::string());
          auto content_response_head =
              network::CreateURLResponseHead(net::HTTP_OK);
          content_response_head->headers->AddHeader("X-Goog-Upload-Status",
                                                    "final");
          test_url_loader_factory_.AddResponse(
              GURL(kUploadUrl), std::move(content_response_head),
              "final_response", network::URLLoaderCompletionStatus(net::OK));
        } else {
          NOTREACHED();
        }
      }));

  request->Start();
  run_loop.Run();

  EXPECT_TRUE(verdict_called);
  EXPECT_TRUE(content_uploaded_called);
  EXPECT_EQ(content_upload_method, "POST");
  EXPECT_EQ(content_upload_command, "upload, finalize");
  EXPECT_EQ(content_upload_offset, "0");
  ASSERT_TRUE(content_upload_request_body);
  EXPECT_EQ(kPayload,
            GetBodyFromResourceRequestBody(*content_upload_request_body));
  EXPECT_EQ(request->GetUploadInfo(), "Resumable - Full content scan");

  histogram_tester.ExpectTotalCount(
      "Enterprise.ResumableRequest.ContentCheck.NetworkRequest.Duration", 1);
  histogram_tester.ExpectUniqueSample(
      "SafeBrowsing.ResumableUploader.NetworkResult.DummySuffix", net::HTTP_OK,
      1);
}

TEST_F(ResumableUploadRequestTest, NetworkRequestStreamsEmptyDataPipe) {
  base::HistogramTester histogram_tester;
  base::RunLoop run_loop;
  const std::string kPayload = "";

  mojo::PendingRemote<network::mojom::DataPipeGetter> data_pipe_getter_remote;
  auto test_data_pipe_getter = std::make_unique<network::TestDataPipeGetter>(
      kPayload, data_pipe_getter_remote.InitWithNewPipeAndPassReceiver());
  auto request_body = base::MakeRefCounted<network::ResourceRequestBody>();
  request_body->AppendDataPipe(std::move(data_pipe_getter_remote));

  scoped_refptr<network::ResourceRequestBody> content_upload_request_body;
  bool verdict_called = false;
  bool content_uploaded_called = false;

  auto verdict_callback = base::BindLambdaForTesting(
      [&](bool success, int http_status, const std::string& response_data) {
        EXPECT_TRUE(success);
        EXPECT_EQ(net::HTTP_OK, http_status);
        EXPECT_EQ("final_response", response_data);
        verdict_called = true;
      });

  auto content_callback = base::BindLambdaForTesting([&]() {
    content_uploaded_called = true;
    run_loop.Quit();
  });

  auto request = std::make_unique<MockResumableUploadRequest>(
      base::MakeRefCounted<network::WeakWrapperSharedURLLoaderFactory>(
          &test_url_loader_factory_),
      request_body, ScanRequestUploadResult::kSuccess,
      std::move(verdict_callback), std::move(content_callback),
      /*force_sync_upload=*/false);

  test_url_loader_factory_.SetInterceptor(
      base::BindLambdaForTesting([&](const network::ResourceRequest& req) {
        if (req.url == GURL("https://google.com")) {
          auto metadata_response_head =
              network::CreateURLResponseHead(net::HTTP_OK);
          metadata_response_head->headers->AddHeader("X-Goog-Upload-Status",
                                                     "active");
          metadata_response_head->headers->AddHeader("X-Goog-Upload-URL",
                                                     kUploadUrl);
          test_url_loader_factory_.AddResponse(
              GURL("https://google.com"), std::move(metadata_response_head),
              "metadata_response", network::URLLoaderCompletionStatus(net::OK));
        } else if (req.url == GURL(kUploadUrl)) {
          content_upload_request_body = req.request_body;
          auto content_response_head =
              network::CreateURLResponseHead(net::HTTP_OK);
          content_response_head->headers->AddHeader("X-Goog-Upload-Status",
                                                    "final");
          test_url_loader_factory_.AddResponse(
              GURL(kUploadUrl), std::move(content_response_head),
              "final_response", network::URLLoaderCompletionStatus(net::OK));
        } else {
          NOTREACHED();
        }
      }));

  request->Start();
  run_loop.Run();

  EXPECT_TRUE(verdict_called);
  EXPECT_TRUE(content_uploaded_called);
  ASSERT_TRUE(content_upload_request_body);
  EXPECT_EQ(kPayload,
            GetBodyFromResourceRequestBody(*content_upload_request_body));
  EXPECT_EQ(request->GetUploadInfo(), "Resumable - Full content scan");
}

TEST_F(ResumableUploadRequestTest, FileOpenFailure) {
  ASSERT_TRUE(temp_dir_.CreateUniqueTempDir());
  base::RunLoop run_loop;
  bool verdict_called = false;
  bool content_upload_requested = false;

  auto request = std::make_unique<MockResumableUploadRequest>(
      base::MakeRefCounted<network::WeakWrapperSharedURLLoaderFactory>(
          &test_url_loader_factory_),
      temp_dir_.GetPath().AppendASCII("does_not_exist.txt"),
      ScanRequestUploadResult::kSuccess,
      base::BindLambdaForTesting(
          [&verdict_called](bool success, int http_status,
                            const std::string& response_data) {
            EXPECT_FALSE(success);
            EXPECT_EQ(0, http_status);
            EXPECT_EQ("", response_data);
            verdict_called = true;
          }),
      base::BindLambdaForTesting([&run_loop]() { run_loop.Quit(); }),
      /*force_sync_upload=*/false,
      /*register_on_got_hash_callback=*/base::NullCallback());

  test_url_loader_factory_.SetInterceptor(base::BindLambdaForTesting(
      [&content_upload_requested, this](const network::ResourceRequest& req) {
        if (req.url == GURL("https://google.com")) {
          auto metadata_response_head =
              network::CreateURLResponseHead(net::HTTP_OK);
          metadata_response_head->headers->AddHeader("X-Goog-Upload-Status",
                                                     "active");
          metadata_response_head->headers->AddHeader("X-Goog-Upload-URL",
                                                     kUploadUrl);
          test_url_loader_factory_.AddResponse(
              GURL("https://google.com"), std::move(metadata_response_head),
              "metadata_response", network::URLLoaderCompletionStatus(net::OK));
        } else if (req.url == GURL(kUploadUrl)) {
          // Not expected. Respond anyway so a regression fails the
          // expectations below instead of hanging the test.
          content_upload_requested = true;
          auto content_response_head =
              network::CreateURLResponseHead(net::HTTP_OK);
          content_response_head->headers->AddHeader("X-Goog-Upload-Status",
                                                    "final");
          test_url_loader_factory_.AddResponse(
              GURL(kUploadUrl), std::move(content_response_head),
              "final_response", network::URLLoaderCompletionStatus(net::OK));
        }
      }));

  request->Start();
  run_loop.Run();

  EXPECT_TRUE(verdict_called);
  EXPECT_FALSE(content_upload_requested);
  EXPECT_FALSE(request->data_pipe_getter_for_testing());
}

TEST_F(ResumableUploadRequestTest, FileUnmappedBeforeVerdictCallback) {
  VerifyFileMappingBeforeVerdictCallback(net::HTTP_OK,
                                         /*expected_success=*/true,
                                         /*unmap_before_callback=*/true);
}

TEST_F(ResumableUploadRequestTest, FileUnmappedBeforeFailureVerdictCallback) {
  VerifyFileMappingBeforeVerdictCallback(net::HTTP_UNAUTHORIZED,
                                         /*expected_success=*/false,
                                         /*unmap_before_callback=*/true);
}

TEST_F(ResumableUploadRequestTest,
       FileNotUnmappedBeforeVerdictCallbackWhenFeatureDisabled) {
  VerifyFileMappingBeforeVerdictCallback(net::HTTP_OK,
                                         /*expected_success=*/true,
                                         /*unmap_before_callback=*/false);
}

TEST_F(ResumableUploadRequestTest,
       MidFlightEnableUnmapsFileBeforeVerdictCallback) {
  VerifyMidFlightFeatureMutation(/*initial_enabled=*/false,
                                 /*mutated_enabled=*/true);
}

TEST_F(ResumableUploadRequestTest,
       MidFlightDisableSkipsUnmapBeforeVerdictCallback) {
  VerifyMidFlightFeatureMutation(/*initial_enabled=*/true,
                                 /*mutated_enabled=*/false);
}

class ResumableUploadRequestQueuedThreadPoolTest : public testing::Test {
 protected:
  void StartContentUploadAndRespond(
      ResumableUploadRequest::VerdictReceivedCallback verdict_callback,
      ResumableUploadRequest::ContentUploadedCallback
          content_uploaded_callback) {
    InitUploaderFeatureList(scoped_feature_list_);
    scoped_feature_list_.MutateRuntimeMutableFeature(
        kUnmapUploadFileBeforeCompletionCallback, /*enabled=*/true);
    ASSERT_TRUE(temp_dir_.CreateUniqueTempDir());
    file_path_ =
        temp_dir_.GetPath().AppendASCII("queued_thread_pool.crdownload");
    ASSERT_TRUE(base::WriteFile(file_path_, "file content"));

    request_ = std::make_unique<MockResumableUploadRequest>(
        base::MakeRefCounted<network::WeakWrapperSharedURLLoaderFactory>(
            &test_url_loader_factory_),
        file_path_, ScanRequestUploadResult::kSuccess,
        std::move(verdict_callback), std::move(content_uploaded_callback),
        /*force_sync_upload=*/false,
        /*register_on_got_hash_callback=*/base::NullCallback());

    network::mojom::URLResponseHeadPtr metadata_response_head =
        network::CreateURLResponseHead(net::HTTP_OK);
    metadata_response_head->headers->AddHeader("X-Goog-Upload-Status",
                                               "active");
    metadata_response_head->headers->AddHeader("X-Goog-Upload-URL", kUploadUrl);
    test_url_loader_factory_.AddResponse(
        GURL("https://google.com"), std::move(metadata_response_head),
        "metadata_response", network::URLLoaderCompletionStatus(net::OK));

    request_->Start();
    // Drain metadata response and ThreadPool data-pipe creation until the
    // content upload request is pending on `kUploadUrl`.
    task_environment_.FastForwardUntilNoTasksRemain();
    ASSERT_TRUE(request_->data_pipe_getter_for_testing());
    ASSERT_EQ(test_url_loader_factory_.NumPending(), 1);

    network::mojom::URLResponseHeadPtr content_response_head =
        network::CreateURLResponseHead(net::HTTP_OK);
    content_response_head->headers->AddHeader("X-Goog-Upload-Status", "final");
    test_url_loader_factory_.AddResponse(
        GURL(kUploadUrl), std::move(content_response_head), "final_response",
        network::URLLoaderCompletionStatus(net::OK));
  }

  base::test::ScopedFeatureList scoped_feature_list_;
  base::ScopedTempDir temp_dir_;
  base::test::TaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME,
      base::test::TaskEnvironment::ThreadPoolExecutionMode::QUEUED};
  network::TestURLLoaderFactory test_url_loader_factory_;
  base::FilePath file_path_;
  std::unique_ptr<MockResumableUploadRequest> request_;
};

#if BUILDFLAG(IS_WIN)
// Only Windows waits for the ThreadPool unmap reply before invoking verdict and
// completion callbacks.
TEST_F(ResumableUploadRequestQueuedThreadPoolTest,
       DestroyedWhileUnmappingFile) {
  bool verdict_called = false;
  bool content_uploaded_called = false;
  ASSERT_NO_FATAL_FAILURE(StartContentUploadAndRespond(
      base::BindLambdaForTesting(
          [&verdict_called](bool /*success*/, int /*http_status*/,
                            const std::string& /*response_data*/) {
            verdict_called = true;
          }),
      base::BindLambdaForTesting(
          [&content_uploaded_called]() { content_uploaded_called = true; })));

  // Run only main-thread tasks so `OnSendContentCompleted()` triggers
  // `ReleaseDataPipeFile()`, while `CloseMemoryMappedFileBlocking()` stays
  // queued on the ThreadPool.
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return !request_->data_pipe_getter_for_testing(); }));
  ASSERT_FALSE(verdict_called);
  ASSERT_FALSE(content_uploaded_called);

  // Destroy the request before the ThreadPool unmap task and reply run.
  request_.reset();
  task_environment_.FastForwardUntilNoTasksRemain();

  EXPECT_FALSE(verdict_called);
  EXPECT_FALSE(content_uploaded_called);
  EXPECT_TRUE(base::DeleteFile(file_path_));
  EXPECT_FALSE(base::PathExists(file_path_));
}
#else
TEST_F(ResumableUploadRequestQueuedThreadPoolTest,
       VerdictCallbackDoesNotWaitForThreadPoolUnmap) {
  bool verdict_called = false;
  bool content_uploaded_called = false;
  ASSERT_NO_FATAL_FAILURE(StartContentUploadAndRespond(
      base::BindLambdaForTesting(
          [&verdict_called](bool /*success*/, int /*http_status*/,
                            const std::string& /*response_data*/) {
            verdict_called = true;
          }),
      base::BindLambdaForTesting(
          [&content_uploaded_called]() { content_uploaded_called = true; })));

  // Run only main-thread tasks; on non-Windows platforms, callbacks run
  // immediately without waiting for `CloseMemoryMappedFileBlocking()` on the
  // ThreadPool.
  ASSERT_TRUE(base::test::RunUntil([&]() { return content_uploaded_called; }));
  EXPECT_TRUE(verdict_called);
  EXPECT_FALSE(request_->data_pipe_getter_for_testing());

  request_.reset();
  task_environment_.FastForwardUntilNoTasksRemain();
  EXPECT_TRUE(base::DeleteFile(file_path_));
  EXPECT_FALSE(base::PathExists(file_path_));
}
#endif  // BUILDFLAG(IS_WIN)

TEST_F(ResumableUploadRequestTest,
       FileUnmappedBeforeVerdictCallbackWithAsyncHash) {
  scoped_feature_list_.MutateRuntimeMutableFeature(
      kUnmapUploadFileBeforeCompletionCallback, /*enabled=*/true);
  static constexpr char kHashValue[] = "123456";
  const base::FilePath file_path =
      CreateFile("async_hash.crdownload", "file content");

  base::RunLoop run_loop;
  bool verdict_called = false;
  bool hash_callback_called = false;
  bool finalize_request_sent = false;
  bool content_uploaded_called = false;

  std::unique_ptr<MockResumableUploadRequest> request;
  auto verdict_callback = base::BindLambdaForTesting(
      [&](bool success, int http_status, const std::string& response_data) {
        EXPECT_TRUE(success);
        EXPECT_EQ(net::HTTP_OK, http_status);
        EXPECT_EQ("upload_response", response_data);
        EXPECT_FALSE(finalize_request_sent);
        EXPECT_FALSE(content_uploaded_called);
        EXPECT_FALSE(request->data_pipe_getter_for_testing());
        EXPECT_TRUE(base::DeleteFile(file_path));
        EXPECT_FALSE(base::PathExists(file_path));
        verdict_called = true;
      });
  auto content_uploaded_callback = base::BindLambdaForTesting([&]() {
    EXPECT_TRUE(verdict_called);
    EXPECT_TRUE(hash_callback_called);
    EXPECT_TRUE(finalize_request_sent);
    content_uploaded_called = true;
    run_loop.Quit();
  });
  auto register_on_got_hash_callback =
      base::BindLambdaForTesting([&](OnGotHashCallback got_hash_callback) {
        EXPECT_TRUE(verdict_called);
        EXPECT_FALSE(request->data_pipe_getter_for_testing());
        hash_callback_called = true;
        std::move(got_hash_callback).Run(kHashValue);
      });

  request = std::make_unique<MockResumableUploadRequest>(
      base::MakeRefCounted<network::WeakWrapperSharedURLLoaderFactory>(
          &test_url_loader_factory_),
      file_path, ScanRequestUploadResult::kSuccess, std::move(verdict_callback),
      std::move(content_uploaded_callback), /*force_sync_upload=*/false,
      std::move(register_on_got_hash_callback));

  test_url_loader_factory_.SetInterceptor(base::BindLambdaForTesting(
      [&](const network::ResourceRequest& resource_request) {
        if (resource_request.url == GURL("https://google.com")) {
          network::mojom::URLResponseHeadPtr metadata_response_head =
              network::CreateURLResponseHead(net::HTTP_OK);
          metadata_response_head->headers->AddHeader("X-Goog-Upload-Status",
                                                     "active");
          metadata_response_head->headers->AddHeader("X-Goog-Upload-URL",
                                                     kUploadUrl);
          test_url_loader_factory_.AddResponse(
              GURL("https://google.com"), std::move(metadata_response_head),
              "metadata_response", network::URLLoaderCompletionStatus(net::OK));
        } else if (resource_request.url == GURL(kUploadUrl)) {
          if (resource_request.headers.GetHeader("X-Goog-Upload-Command") ==
              "upload") {
            test_url_loader_factory_.AddResponse(
                GURL(kUploadUrl), network::CreateURLResponseHead(net::HTTP_OK),
                "upload_response", network::URLLoaderCompletionStatus(net::OK));
          } else if (resource_request.headers.GetHeader(
                         "X-Goog-Upload-Command") == "upload, finalize") {
            EXPECT_EQ(resource_request.headers.GetHeader(
                          "X-Goog-Upload-Header-File-Hash"),
                      kHashValue);
            finalize_request_sent = true;
            network::mojom::URLResponseHeadPtr final_response_head =
                network::CreateURLResponseHead(net::HTTP_OK);
            final_response_head->headers->AddHeader("X-Goog-Upload-Status",
                                                    "final");
            test_url_loader_factory_.AddResponse(
                GURL(kUploadUrl), std::move(final_response_head),
                "final_response", network::URLLoaderCompletionStatus(net::OK));
          } else {
            FAIL() << "Unexpected upload command header";
          }
        } else {
          FAIL() << "Unexpected request URL: " << resource_request.url;
        }
      }));

  request->Start();
  run_loop.Run();

  EXPECT_TRUE(verdict_called);
  EXPECT_TRUE(hash_callback_called);
  EXPECT_TRUE(finalize_request_sent);
  EXPECT_TRUE(content_uploaded_called);
  request.reset();
}

class ResumableUploadSendMetadataRequestTest
    : public ResumableUploadRequestTest,
      public testing::WithParamInterface<bool> {
 public:
  bool is_file_request() override { return GetParam(); }
};

INSTANTIATE_TEST_SUITE_P(,
                         ResumableUploadSendMetadataRequestTest,
                         testing::Bool());

TEST_P(ResumableUploadSendMetadataRequestTest, SendsCorrectRequest) {
  base::RunLoop run_loop;
  std::string metadata_content_type;
  std::string auth_header;
  std::string method;
  std::string body;
  GURL url;

  test_url_loader_factory_.SetInterceptor(
      base::BindLambdaForTesting([&](const network::ResourceRequest& request) {
        metadata_content_type =
            request.headers.GetHeader(net::HttpRequestHeaders::kContentType)
                .value_or(std::string());
        auth_header =
            request.headers.GetHeader(net::HttpRequestHeaders::kAuthorization)
                .value_or(std::string());
        method = request.method;
        url = request.url;
        body = network::GetUploadData(request);
      }));

  auto callback = base::BindLambdaForTesting(
      [&run_loop](bool success, int http_status,
                  const std::string& response_data) { run_loop.Quit(); });
  auto mock_request = CreateRequest<MockResumableUploadRequest>(
      ScanRequestUploadResult::kSuccess, std::move(callback), base::DoNothing(),
      false, base::NullCallback());
  mock_request->set_access_token("test-token");
  mock_request->Start();

  ASSERT_EQ(test_url_loader_factory_.NumPending(), 1);
  EXPECT_EQ(metadata_content_type, "application/json");
  EXPECT_EQ(auth_header, "Bearer test-token");
  EXPECT_EQ(method, "POST");
  EXPECT_EQ(body, "metadata\r\n");
  EXPECT_EQ(url, GURL("https://google.com"));
  EXPECT_EQ(mock_request->GetUploadInfo(), "Resumable - Pending");
}

TEST_P(ResumableUploadSendMetadataRequestTest, HandlesFailedMetadataScan) {
  base::HistogramTester histogram_tester;
  base::RunLoop run_loop;

  auto callback =
      base::BindLambdaForTesting([&run_loop](bool success, int http_status,
                                             const std::string& response_data) {
        EXPECT_FALSE(success);
        EXPECT_EQ(net::HTTP_UNAUTHORIZED, http_status);
        EXPECT_EQ("response", response_data);
        run_loop.Quit();
      });
  auto mock_request = CreateRequest<MockResumableUploadRequest>(
      ScanRequestUploadResult::kSuccess, std::move(callback), base::DoNothing(),
      false, base::NullCallback());
  mock_request->Start();

  ASSERT_EQ(test_url_loader_factory_.NumPending(), 1);
  auto* pending_request = test_url_loader_factory_.GetPendingRequest(0U);
  ASSERT_TRUE(pending_request);
  test_url_loader_factory_.SimulateResponseWithoutRemovingFromPendingList(
      pending_request, network::CreateURLResponseHead(net::HTTP_UNAUTHORIZED),
      "response", network::URLLoaderCompletionStatus(net::OK));

  run_loop.Run();
  EXPECT_EQ(mock_request->GetUploadInfo(), "Resumable - Metadata only scan");

  histogram_tester.ExpectUniqueSample(
      /*name=*/"SafeBrowsing.ResumableUploader.NetworkResult.DummySuffix",
      /*sample=*/net::HTTP_UNAUTHORIZED,
      /*expected_bucket_count=*/1);
}

TEST_P(ResumableUploadSendMetadataRequestTest,
       HandlesSuccessfulMetadataOnlyScan) {
  base::HistogramTester histogram_tester;
  base::RunLoop run_loop;

  auto callback =
      base::BindLambdaForTesting([&run_loop](bool success, int http_status,
                                             const std::string& response_data) {
        EXPECT_TRUE(success);
        EXPECT_EQ(net::HTTP_OK, http_status);
        EXPECT_EQ("final_response", response_data);
        run_loop.Quit();
      });

  auto mock_request = CreateRequest<MockResumableUploadRequest>(
      ScanRequestUploadResult::kSuccess, std::move(callback), base::DoNothing(),
      false, base::NullCallback());
  mock_request->Start();

  ASSERT_EQ(test_url_loader_factory_.NumPending(), 1);
  auto* pending_request = test_url_loader_factory_.GetPendingRequest(0U);
  ASSERT_TRUE(pending_request);
  auto head = network::CreateURLResponseHead(net::HTTP_OK);
  head->headers->AddHeader("X-Goog-Upload-Status", "final");
  test_url_loader_factory_.SimulateResponseWithoutRemovingFromPendingList(
      pending_request, std::move(head), "final_response",
      network::URLLoaderCompletionStatus(net::OK));

  run_loop.Run();
  EXPECT_EQ(mock_request->GetUploadInfo(), "Resumable - Metadata only scan");

  histogram_tester.ExpectUniqueSample(
      /*name=*/"SafeBrowsing.ResumableUploader.NetworkResult.DummySuffix",
      /*sample=*/net::HTTP_OK,
      /*expected_bucket_count=*/1);
}

enum class UploadRequestType { kFile, kPage, kString, kNetworkRequest };

class ResumableUploadSendContentRequestTest
    : public ResumableUploadRequestTest,
      public testing::WithParamInterface<UploadRequestType> {
 public:
  ResumableUploadSendContentRequestTest() {
    if (GetRequestType() == UploadRequestType::kString) {
      feature_list_.InitWithFeatures({kDlpScanPastedImages}, {});
    }
  }

  UploadRequestType GetRequestType() { return GetParam(); }

  std::unique_ptr<ConnectorUploadRequest> CreateTestRequest(
      ScanRequestUploadResult get_data_result,
      ResumableUploadRequest::VerdictReceivedCallback verdict_received_callback,
      ResumableUploadRequest::ContentUploadedCallback content_uploaded_callback,
      bool force_sync_upload,
      ResumableUploadRequest::OnceRegisterOnGotHashCallback
          register_on_got_hash_callback = base::NullCallback()) {
    switch (GetRequestType()) {
      case UploadRequestType::kFile:
        return CreateFileRequest<MockResumableUploadRequest>(
            GetContent(), get_data_result, std::move(verdict_received_callback),
            std::move(content_uploaded_callback), force_sync_upload,
            std::move(register_on_got_hash_callback));
      case UploadRequestType::kPage:
        return CreatePageRequest<MockResumableUploadRequest>(
            GetContent(), get_data_result, std::move(verdict_received_callback),
            std::move(content_uploaded_callback), force_sync_upload);
      case UploadRequestType::kString:
        return std::make_unique<MockResumableUploadRequest>(
            base::MakeRefCounted<network::WeakWrapperSharedURLLoaderFactory>(
                &test_url_loader_factory_),
            GURL("https://google.com"), "metadata", GetContent(),
            ConnectorUploadRequest::STRING, "DummySuffix",
            TRAFFIC_ANNOTATION_FOR_TESTS, std::move(verdict_received_callback),
            std::move(content_uploaded_callback), force_sync_upload,
            base::SingleThreadTaskRunner::GetCurrentDefault());
      case UploadRequestType::kNetworkRequest:
        return std::make_unique<MockResumableUploadRequest>(
            base::MakeRefCounted<network::WeakWrapperSharedURLLoaderFactory>(
                &test_url_loader_factory_),
            CreateNetworkRequestBody(GetContent()), get_data_result,
            std::move(verdict_received_callback),
            std::move(content_uploaded_callback), force_sync_upload);
    }
  }

  std::string GetContent() {
    switch (GetRequestType()) {
      case UploadRequestType::kFile:
        return "file content";
      case UploadRequestType::kPage:
        return "page content";
      case UploadRequestType::kString:
        return "string content";
      case UploadRequestType::kNetworkRequest:
        return "network request content";
    }
  }

  scoped_refptr<network::ResourceRequestBody> CreateNetworkRequestBody(
      const std::string& content) {
    mojo::PendingRemote<network::mojom::DataPipeGetter> data_pipe_getter_remote;
    test_data_pipe_getter_ = std::make_unique<network::TestDataPipeGetter>(
        content, data_pipe_getter_remote.InitWithNewPipeAndPassReceiver());
    auto body = base::MakeRefCounted<network::ResourceRequestBody>();
    body->AppendDataPipe(std::move(data_pipe_getter_remote));
    return body;
  }

 private:
  base::test::ScopedFeatureList feature_list_;
  std::unique_ptr<network::TestDataPipeGetter> test_data_pipe_getter_;
};

INSTANTIATE_TEST_SUITE_P(,
                         ResumableUploadSendContentRequestTest,
                         testing::Values(UploadRequestType::kFile,
                                         UploadRequestType::kPage,
                                         UploadRequestType::kString,
                                         UploadRequestType::kNetworkRequest));

TEST_P(ResumableUploadSendContentRequestTest, HandlesSuccessfulContentScan) {
  base::HistogramTester histogram_tester;
  base::RunLoop content_upload_run_loop;
  base::RunLoop run_loop;
  std::string content_upload_body;
  std::string content_upload_method;
  std::string content_upload_command;
  std::string content_upload_offset;

  scoped_refptr<network::ResourceRequestBody> content_upload_request_body;

  auto callback =
      base::BindLambdaForTesting([&run_loop](bool success, int http_status,
                                             const std::string& response_data) {
        EXPECT_TRUE(success);
        EXPECT_EQ(net::HTTP_OK, http_status);
        EXPECT_EQ("final_response", response_data);
        run_loop.Quit();
      });

  auto connector_request =
      CreateTestRequest(ScanRequestUploadResult::kSuccess, std::move(callback),
                        base::DoNothing(), false);
  auto* request = static_cast<ResumableUploadRequest*>(connector_request.get());

  test_url_loader_factory_.SetInterceptor(
      base::BindLambdaForTesting([&](const network::ResourceRequest& request) {
        if (request.url == GURL("https://google.com")) {
          auto metadata_response_head =
              network::CreateURLResponseHead(net::HTTP_OK);
          metadata_response_head->headers->AddHeader("X-Goog-Upload-Status",
                                                     "active");
          metadata_response_head->headers->AddHeader("X-Goog-Upload-URL",
                                                     kUploadUrl);
          test_url_loader_factory_.AddResponse(
              GURL("https://google.com"), std::move(metadata_response_head),
              "metadata_response", network::URLLoaderCompletionStatus(net::OK));
        } else if (request.url == GURL(kUploadUrl)) {
          if (GetRequestType() == UploadRequestType::kString) {
            content_upload_body = network::GetUploadData(request);
          } else {
            content_upload_request_body = request.request_body;
          }
          content_upload_method = request.method;
          content_upload_command =
              request.headers.GetHeader("X-Goog-Upload-Command")
                  .value_or(std::string());
          content_upload_offset =
              request.headers.GetHeader("X-Goog-Upload-Offset")
                  .value_or(std::string());
          content_upload_run_loop.Quit();
        } else {
          NOTREACHED();
        }
      }));
  request->Start();
  content_upload_run_loop.Run();

  if (GetRequestType() != UploadRequestType::kString) {
    ASSERT_TRUE(content_upload_request_body);
    content_upload_body =
        GetBodyFromResourceRequestBody(*content_upload_request_body);
  }

  network::mojom::URLResponseHeadPtr content_response_head =
      network::CreateURLResponseHead(net::HTTP_OK);
  content_response_head->headers->AddHeader("X-Goog-Upload-Status", "final");
  test_url_loader_factory_.AddResponse(
      GURL(kUploadUrl), std::move(content_response_head), "final_response",
      network::URLLoaderCompletionStatus(net::OK));
  run_loop.Run();

  EXPECT_EQ(GetContent(), content_upload_body);

  EXPECT_EQ(content_upload_method, "POST");
  EXPECT_EQ(content_upload_command, "upload, finalize");
  EXPECT_EQ(content_upload_offset, "0");
  EXPECT_EQ(request->GetUploadInfo(), "Resumable - Full content scan");

  histogram_tester.ExpectUniqueSample(
      /*name=*/"SafeBrowsing.ResumableUploader.NetworkResult.DummySuffix",
      /*sample=*/net::HTTP_OK,
      /*expected_bucket_count=*/1);
}

TEST_P(ResumableUploadSendContentRequestTest, HandlesFileTooLarge) {
  if (GetRequestType() == UploadRequestType::kString) {
    GTEST_SKIP();
  }
  base::HistogramTester histogram_tester;
  base::RunLoop run_loop;

  auto callback =
      base::BindLambdaForTesting([&run_loop](bool success, int http_status,
                                             const std::string& response_data) {
        EXPECT_FALSE(success);
        EXPECT_EQ(net::HTTP_BAD_REQUEST, http_status);
        run_loop.Quit();
      });

  auto mock_request =
      CreateTestRequest(ScanRequestUploadResult::kFileTooLarge,
                        std::move(callback), base::DoNothing(), false);

  test_url_loader_factory_.SetInterceptor(
      base::BindLambdaForTesting([&](const network::ResourceRequest& request) {
        // Return a response that asks for more data.
        if (request.url == GURL("https://google.com")) {
          auto metadata_response_head =
              network::CreateURLResponseHead(net::HTTP_OK);
          metadata_response_head->headers->AddHeader("X-Goog-Upload-Status",
                                                     "active");
          metadata_response_head->headers->AddHeader("X-Goog-Upload-URL",
                                                     kUploadUrl);
          test_url_loader_factory_.AddResponse(
              GURL("https://google.com"), std::move(metadata_response_head),
              "metadata_response", network::URLLoaderCompletionStatus(net::OK));
        } else {
          NOTREACHED();
        }
      }));
  mock_request->Start();
  run_loop.Run();

  histogram_tester.ExpectUniqueSample(
      /*name=*/"SafeBrowsing.ResumableUploader.NetworkResult.DummySuffix",
      /*sample=*/net::ERR_FAILED,
      /*expected_bucket_count=*/1);
}

TEST_P(ResumableUploadSendContentRequestTest,
       HandlesEncryptedFileWhenFeatureDisabled) {
  if (GetRequestType() == UploadRequestType::kString ||
      GetRequestType() == UploadRequestType::kNetworkRequest) {
    GTEST_SKIP();
  }
  base::test::ScopedFeatureList scoped_feature_list;
  InitUploaderFeatureList(scoped_feature_list,
                          /*enabled_features=*/{},
                          /*disabled_features=*/{kEnableEncryptedFileUpload});
  base::HistogramTester histogram_tester;
  base::RunLoop run_loop;

  auto callback =
      base::BindLambdaForTesting([&run_loop](bool success, int http_status,
                                             const std::string& response_data) {
        EXPECT_FALSE(success);
        EXPECT_EQ(net::HTTP_BAD_REQUEST, http_status);
        run_loop.Quit();
      });

  auto mock_request =
      CreateTestRequest(ScanRequestUploadResult::kFileEncrypted,
                        std::move(callback), base::DoNothing(), false);

  test_url_loader_factory_.SetInterceptor(
      base::BindLambdaForTesting([&](const network::ResourceRequest& request) {
        // Return a response that asks for more data.
        if (request.url == GURL("https://google.com")) {
          auto metadata_response_head =
              network::CreateURLResponseHead(net::HTTP_OK);
          metadata_response_head->headers->AddHeader("X-Goog-Upload-Status",
                                                     "active");
          metadata_response_head->headers->AddHeader("X-Goog-Upload-URL",
                                                     kUploadUrl);
          test_url_loader_factory_.AddResponse(
              GURL("https://google.com"), std::move(metadata_response_head),
              "metadata_response", network::URLLoaderCompletionStatus(net::OK));
        } else {
          NOTREACHED();
        }
      }));
  mock_request->Start();
  run_loop.Run();

  histogram_tester.ExpectUniqueSample(
      /*name=*/"SafeBrowsing.ResumableUploader.NetworkResult.DummySuffix",
      /*sample=*/net::ERR_FAILED,
      /*expected_bucket_count=*/1);
}

TEST_P(ResumableUploadSendContentRequestTest, FileTooLargeStillSendsHash) {
  if (GetRequestType() != UploadRequestType::kFile) {
    GTEST_SKIP();
  }
  std::string hash_value = "123456";
  bool called = false;
  base::RunLoop run_loop;

  auto mock_request = CreateTestRequest(
      ScanRequestUploadResult::kFileTooLarge, base::DoNothing(),
      base::BindLambdaForTesting([&]() { run_loop.Quit(); }), false,
      base::BindLambdaForTesting(
          [&](enterprise_connectors::OnGotHashCallback callback) {
            std::move(callback).Run(hash_value);
            called = true;
          }));

  test_url_loader_factory_.SetInterceptor(
      base::BindLambdaForTesting([&](const network::ResourceRequest& request) {
        if (request.url == GURL("https://google.com")) {
          auto metadata_response_head =
              network::CreateURLResponseHead(net::HTTP_OK);
          metadata_response_head->headers->AddHeader("X-Goog-Upload-Status",
                                                     "active");
          metadata_response_head->headers->AddHeader("X-Goog-Upload-URL",
                                                     kUploadUrl);
          metadata_response_head->headers->AddHeader(
              "X-Goog-Upload-Header-Cep-Response",
              GetEncodedContentAnalysisResponse());
          test_url_loader_factory_.AddResponse(
              GURL("https://google.com"), std::move(metadata_response_head),
              "metadata_response", network::URLLoaderCompletionStatus(net::OK));
        } else if (request.url == GURL(kUploadUrl)) {
          EXPECT_EQ(request.headers.GetHeader("X-Goog-Upload-Header-File-Hash"),
                    hash_value);
          auto content_response_head =
              network::CreateURLResponseHead(net::HTTP_OK);
          content_response_head->headers->AddHeader("X-Goog-Upload-Status",
                                                    "final");
          test_url_loader_factory_.AddResponse(
              GURL(kUploadUrl), std::move(content_response_head),
              "final_response", network::URLLoaderCompletionStatus(net::OK));
        }
      }));

  mock_request->Start();
  run_loop.Run();

  EXPECT_TRUE(called);
}

TEST_P(ResumableUploadSendContentRequestTest, HandlesFailedContentScan) {
  base::HistogramTester histogram_tester;
  base::RunLoop content_upload_run_loop;
  base::RunLoop run_loop;
  std::string content_upload_body;
  std::string content_upload_method;
  std::string content_upload_command;
  std::string content_upload_offset;

  scoped_refptr<network::ResourceRequestBody> content_upload_request_body;

  auto callback =
      base::BindLambdaForTesting([&run_loop](bool success, int http_status,
                                             const std::string& response_data) {
        EXPECT_FALSE(success);
        EXPECT_EQ(net::HTTP_UNAUTHORIZED, http_status);
        EXPECT_EQ("final_response", response_data);
        run_loop.Quit();
      });
  auto connector_request =
      CreateTestRequest(ScanRequestUploadResult::kSuccess, std::move(callback),
                        base::DoNothing(), false);
  auto* request = static_cast<ResumableUploadRequest*>(connector_request.get());

  test_url_loader_factory_.SetInterceptor(
      base::BindLambdaForTesting([&](const network::ResourceRequest& request) {
        if (request.url == GURL("https://google.com")) {
          auto metadata_response_head =
              network::CreateURLResponseHead(net::HTTP_OK);
          metadata_response_head->headers->AddHeader("X-Goog-Upload-Status",
                                                     "active");
          metadata_response_head->headers->AddHeader("X-Goog-Upload-URL",
                                                     kUploadUrl);
          test_url_loader_factory_.AddResponse(
              GURL("https://google.com"), std::move(metadata_response_head),
              "metadata_response", network::URLLoaderCompletionStatus(net::OK));
        } else if (request.url == GURL(kUploadUrl)) {
          if (GetRequestType() == UploadRequestType::kString) {
            content_upload_body = network::GetUploadData(request);
          } else {
            content_upload_request_body = request.request_body;
          }
          content_upload_method = request.method;
          content_upload_command =
              request.headers.GetHeader("X-Goog-Upload-Command")
                  .value_or(std::string());
          content_upload_offset =
              request.headers.GetHeader("X-Goog-Upload-Offset")
                  .value_or(std::string());
          content_upload_run_loop.Quit();
        } else {
          NOTREACHED();
        }
      }));

  request->Start();
  content_upload_run_loop.Run();

  if (GetRequestType() != UploadRequestType::kString) {
    ASSERT_TRUE(content_upload_request_body);
    content_upload_body =
        GetBodyFromResourceRequestBody(*content_upload_request_body);
  }

  test_url_loader_factory_.AddResponse(
      GURL(kUploadUrl), network::CreateURLResponseHead(net::HTTP_UNAUTHORIZED),
      "final_response", network::URLLoaderCompletionStatus(net::OK));
  run_loop.Run();

  EXPECT_EQ(GetContent(), content_upload_body);

  EXPECT_EQ(content_upload_method, "POST");
  EXPECT_EQ(content_upload_command, "upload, finalize");
  EXPECT_EQ(content_upload_offset, "0");
  EXPECT_EQ(request->GetUploadInfo(), "Resumable - Full content scan");

  histogram_tester.ExpectUniqueSample(
      /*name=*/"SafeBrowsing.ResumableUploader.NetworkResult.DummySuffix",
      /*sample=*/net::HTTP_UNAUTHORIZED,
      /*expected_bucket_count=*/1);
}

TEST_P(ResumableUploadSendContentRequestTest,
       HandlesEncryptedFileContentUploadIfEnabled) {
  if (GetRequestType() == UploadRequestType::kString ||
      GetRequestType() == UploadRequestType::kNetworkRequest) {
    GTEST_SKIP();
  }

  base::RunLoop run_loop;
  base::RunLoop async_content_upload_run_loop;

  base::test::ScopedFeatureList scoped_feature_list;
  InitUploaderFeatureList(scoped_feature_list,
                          /*enabled_features=*/{kEnableEncryptedFileUpload});

  // The verdict comes from the content upload, not the metadata request.
  auto verdict_callback = base::BindLambdaForTesting(
      [&](bool success, int http_status, const std::string& response_data) {
        EXPECT_TRUE(success);
        EXPECT_EQ(net::HTTP_OK, http_status);
        EXPECT_EQ("final_response", response_data);
        run_loop.Quit();
      });

  auto content_callback =
      base::BindLambdaForTesting([&async_content_upload_run_loop]() {
        async_content_upload_run_loop.Quit();
      });

  auto mock_request = CreateTestRequest(ScanRequestUploadResult::kFileEncrypted,
                                        std::move(verdict_callback),
                                        std::move(content_callback), false);

  test_url_loader_factory_.SetInterceptor(
      base::BindLambdaForTesting([&](const network::ResourceRequest& request) {
        if (request.url == GURL("https://google.com")) {
          auto metadata_response_head =
              network::CreateURLResponseHead(net::HTTP_OK);
          metadata_response_head->headers->AddHeader("X-Goog-Upload-Status",
                                                     "active");
          metadata_response_head->headers->AddHeader("X-Goog-Upload-URL",
                                                     kUploadUrl);
          test_url_loader_factory_.AddResponse(
              GURL("https://google.com"), std::move(metadata_response_head),
              "metadata_response", network::URLLoaderCompletionStatus(net::OK));
        } else if (request.url == GURL(kUploadUrl)) {
          ASSERT_EQ(request.method, "POST");
          auto content_response_head =
              network::CreateURLResponseHead(net::HTTP_OK);
          content_response_head->headers->AddHeader("X-Goog-Upload-Status",
                                                    "final");
          test_url_loader_factory_.AddResponse(
              GURL(kUploadUrl), std::move(content_response_head),
              "final_response", network::URLLoaderCompletionStatus(net::OK));
        } else {
          NOTREACHED();
        }
      }));
  mock_request->Start();
  run_loop.Run();
  async_content_upload_run_loop.Run();
}

struct AsyncScanRequestUploadResult {
  bool success;
  net::HttpStatusCode response_code;
  bool decode_result;
  std::string intermediate_value;
  bool force_sync_upload;
};

const std::vector<AsyncScanRequestUploadResult>& GetTestCases() {
  static const base::NoDestructor<std::vector<AsyncScanRequestUploadResult>>
      kTestCases({{.success = true,
                   .response_code = net::HTTP_OK,
                   .decode_result = true,
                   .intermediate_value = GetEncodedContentAnalysisResponse(),
                   .force_sync_upload = false},
                  {.success = false,
                   .response_code = net::HTTP_BAD_REQUEST,
                   .decode_result = false,
                   .intermediate_value = "bad-cep-header",
                   .force_sync_upload = false},
                  {.success = true,
                   .response_code = net::HTTP_OK,
                   .decode_result = true,
                   .intermediate_value = GetEncodedContentAnalysisResponse(),
                   .force_sync_upload = true}});
  return *kTestCases;
}

class MockResumableUploadRequestForAsync : public MockResumableUploadRequest {
 public:
  MockResumableUploadRequestForAsync(
      scoped_refptr<network::SharedURLLoaderFactory> url_loader_factory,
      const base::FilePath& path,
      ScanRequestUploadResult get_data_result,
      ResumableUploadRequest::VerdictReceivedCallback verdict_received_callback,
      ResumableUploadRequest::ContentUploadedCallback content_uploaded_callback,
      bool force_sync_upload,
      ResumableUploadRequest::OnceRegisterOnGotHashCallback
          register_on_got_hash_callback)
      : MockResumableUploadRequest(url_loader_factory,
                                   path,
                                   get_data_result,
                                   std::move(verdict_received_callback),
                                   std::move(content_uploaded_callback),
                                   force_sync_upload,
                                   std::move(register_on_got_hash_callback)) {}

  MockResumableUploadRequestForAsync(
      scoped_refptr<network::SharedURLLoaderFactory> url_loader_factory,
      base::ReadOnlySharedMemoryRegion page_region,
      ScanRequestUploadResult get_data_result,
      ResumableUploadRequest::VerdictReceivedCallback verdict_received_callback,
      ResumableUploadRequest::ContentUploadedCallback content_uploaded_callback,
      bool force_sync_upload)
      : MockResumableUploadRequest(url_loader_factory,
                                   std::move(page_region),
                                   get_data_result,
                                   std::move(verdict_received_callback),
                                   std::move(content_uploaded_callback),
                                   force_sync_upload) {}

  void SendContentSoon() override {
    // a null callback indicates that the user has already been unblocked.
    ASSERT_EQ(verdict_received_callback_.is_null(), !force_sync_upload());

    // Invoke the callback here to quit the run loop.
    if (!verdict_received_callback_.is_null()) {
      std::move(verdict_received_callback_)
          .Run(/*success=*/true, net::HTTP_OK, /*response=*/"");
    } else {
      ASSERT_EQ(GetUploadInfo(), "Resumable - Async content upload");
    }
  }
};

class ResumableUploadSendContentAsyncTest
    : public ResumableUploadRequestTest,
      public testing::WithParamInterface<
          std::tuple<bool, AsyncScanRequestUploadResult>> {
 public:
  ResumableUploadSendContentAsyncTest() = default;

  bool is_file_request() override { return std::get<0>(GetParam()); }

  const AsyncScanRequestUploadResult& get_upload_result() {
    return std::get<1>(GetParam());
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

TEST_P(ResumableUploadSendContentAsyncTest,
       CallsRegisterOnGotHashCallbackOnUpload) {
  if (!is_file_request()) {
    GTEST_SKIP();
  }
  base::RunLoop run_loop;
  std::string hash_value = "123456";

  bool hash_callback_called = false;
  auto mock_request = CreateRequest<MockResumableUploadRequest>(
      ScanRequestUploadResult::kSuccess, base::DoNothing(),
      base::BindLambdaForTesting([&]() { run_loop.Quit(); }),
      get_upload_result().force_sync_upload,
      base::BindLambdaForTesting(
          [&](enterprise_connectors::OnGotHashCallback callback) {
            std::move(callback).Run(hash_value);
            hash_callback_called = true;
          }));

  bool metadata_request_sent = false;
  bool finalize_request_sent = false;
  test_url_loader_factory_.SetInterceptor(
      base::BindLambdaForTesting([&](const network::ResourceRequest& request) {
        if (request.url == GURL("https://google.com")) {
          auto metadata_response_head =
              network::CreateURLResponseHead(get_upload_result().response_code);
          metadata_response_head->headers->AddHeader("X-Goog-Upload-Status",
                                                     "active");
          metadata_response_head->headers->AddHeader("X-Goog-Upload-URL",
                                                     kUploadUrl);
          metadata_response_head->headers->AddHeader(
              "X-Goog-Upload-Header-Cep-Response",
              get_upload_result().intermediate_value);
          metadata_request_sent = true;
          test_url_loader_factory_.AddResponse(
              GURL("https://google.com"), std::move(metadata_response_head),
              "metadata_response", network::URLLoaderCompletionStatus(net::OK));
        } else if (request.url == GURL(kUploadUrl)) {
          if (request.headers.GetHeader("X-Goog-Upload-Command") ==
              "upload, finalize") {
            EXPECT_EQ(request.headers.GetHeader("X-Goog-Upload-Offset"), "123");
            EXPECT_EQ(
                request.headers.GetHeader("X-Goog-Upload-Header-File-Hash"),
                hash_value);
            auto content_response_head =
                network::CreateURLResponseHead(net::HTTP_OK);
            content_response_head->headers->AddHeader("X-Goog-Upload-Status",
                                                      "final");
            test_url_loader_factory_.AddResponse(
                GURL(kUploadUrl), std::move(content_response_head),
                "final_response", network::URLLoaderCompletionStatus(net::OK));
            finalize_request_sent = true;
          } else if (request.headers.GetHeader("X-Goog-Upload-Command") ==
                     "upload") {
            EXPECT_EQ(request.headers.GetHeader("X-Goog-Upload-Offset"), "0");
            test_url_loader_factory_.AddResponse(
                GURL(kUploadUrl), network::CreateURLResponseHead(net::HTTP_OK),
                "upload_response", network::URLLoaderCompletionStatus(net::OK));
          } else {
            NOTREACHED();
          }
        }
      }));

  mock_request->Start();
  run_loop.Run();

  EXPECT_TRUE((metadata_request_sent && hash_callback_called &&
               finalize_request_sent) ||
              !get_upload_result().success);
}

TEST_P(ResumableUploadSendContentAsyncTest,
       VerdictCallbackInvokedBeforeContentUpload) {
  base::RunLoop run_loop;

  auto mock_request = CreateRequest<MockResumableUploadRequestForAsync>(
      ScanRequestUploadResult::kSuccess,
      base::BindLambdaForTesting(
          [&](bool success, int http_status, const std::string& response_data) {
            std::string decoded_response;
            bool decode_result = base::Base64Decode(
                get_upload_result().intermediate_value, &decoded_response);
            EXPECT_EQ(get_upload_result().decode_result, decode_result);
            EXPECT_EQ(get_upload_result().success, success);
            EXPECT_EQ(get_upload_result().response_code, http_status);
            run_loop.Quit();
          }),
      base::DoNothing(), get_upload_result().force_sync_upload,
      base::NullCallback());

  test_url_loader_factory_.SetInterceptor(
      base::BindLambdaForTesting([&](const network::ResourceRequest& request) {
        if (request.url == GURL("https://google.com")) {
          auto metadata_response_head =
              network::CreateURLResponseHead(get_upload_result().response_code);
          metadata_response_head->headers->AddHeader("X-Goog-Upload-Status",
                                                     "active");
          metadata_response_head->headers->AddHeader("X-Goog-Upload-URL",
                                                     kUploadUrl);
          metadata_response_head->headers->AddHeader(
              "X-Goog-Upload-Header-Cep-Response",
              get_upload_result().intermediate_value);
          test_url_loader_factory_.AddResponse(
              GURL("https://google.com"), std::move(metadata_response_head),
              "metadata_response", network::URLLoaderCompletionStatus(net::OK));
        } else {
          EXPECT_EQ(request.url, GURL(kUploadUrl));
        }
      }));

  mock_request->Start();
  run_loop.Run();
}

INSTANTIATE_TEST_SUITE_P(
    ,
    ResumableUploadSendContentAsyncTest,
    ::testing::Combine(::testing::Bool(), ::testing::ValuesIn(GetTestCases())));

}  // namespace enterprise_connectors
