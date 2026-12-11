// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/enterprise/connectors/core/cloud_content_scanning/multipart_uploader.h"

#include <memory>
#include <string>
#include <string_view>
#include <utility>

#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/scoped_refptr.h"
#include "base/run_loop.h"
#include "base/task/single_thread_task_runner.h"
#include "base/task/thread_pool/thread_pool_instance.h"
#include "base/test/bind.h"
#include "base/test/gmock_callback_support.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "components/enterprise/connectors/core/cloud_content_scanning/connector_upload_request.h"
#include "components/enterprise/connectors/core/features.h"
#include "components/enterprise/connectors/core/uploader_test_utils.h"
#include "components/file_access/test/mock_scoped_file_access_delegate.h"
#include "net/base/net_errors.h"
#include "net/http/http_status_code.h"
#include "net/traffic_annotation/network_traffic_annotation_test_helper.h"
#include "services/network/public/cpp/resource_request.h"
#include "services/network/public/cpp/shared_url_loader_factory.h"
#include "services/network/public/cpp/url_loader_completion_status.h"
#include "services/network/public/cpp/weak_wrapper_shared_url_loader_factory.h"
#include "services/network/test/test_url_loader_factory.h"
#include "services/network/test/test_utils.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

#if BUILDFLAG(IS_WIN)
#include "base/location.h"
#endif

namespace enterprise_connectors {

using ::testing::_;
using ::testing::Return;

namespace {

class MockMultipartUploadRequest : public MultipartUploadRequest {
 public:
  using MultipartUploadRequest::MultipartUploadRequest;

  MockMultipartUploadRequest()
      : MultipartUploadRequest(
            nullptr,
            GURL(),
            std::string(),
            std::string(),
            std::string(),
            TRAFFIC_ANNOTATION_FOR_TESTS,
            base::DoNothing(),
            base::SingleThreadTaskRunner::GetCurrentDefault()) {}

  MOCK_METHOD0(SendRequest, void());
};

class MockMultipartUploadDataPipeRequest : public MultipartUploadRequest {
 public:
  MockMultipartUploadDataPipeRequest(const base::FilePath& path,
                                     MultipartUploadRequest::Callback callback)
      : MultipartUploadRequest(
            nullptr,
            GURL(),
            "metadata",
            path,
            123,
            false,
            "histogram_suffix",
            TRAFFIC_ANNOTATION_FOR_TESTS,
            std::move(callback),
            base::SingleThreadTaskRunner::GetCurrentDefault()) {}

  MockMultipartUploadDataPipeRequest(
      base::ReadOnlySharedMemoryRegion page_region,
      MultipartUploadRequest::Callback callback)
      : MultipartUploadRequest(
            nullptr,
            GURL(),
            "metadata",
            std::move(page_region),
            "histogram_suffix",
            TRAFFIC_ANNOTATION_FOR_TESTS,
            std::move(callback),
            base::SingleThreadTaskRunner::GetCurrentDefault()) {}

  MOCK_METHOD1(CompleteSendRequest,
               void(std::unique_ptr<network::ResourceRequest> request));
};

}  // namespace

class MultipartUploadRequestTest : public testing::Test {
 public:
  MultipartUploadRequestTest() {
    InitUploaderFeatureList(scoped_feature_list_);
  }

  void SetUp() override {
    testing::Test::SetUp();

    test_shared_loader_factory_ =
        base::MakeRefCounted<network::WeakWrapperSharedURLLoaderFactory>(
            &test_url_loader_factory_);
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

  void VerifyFileMappingBeforeCallback(net::HttpStatusCode status,
                                       bool expected_success,
                                       bool unmap_before_callback) {
    scoped_feature_list_.MutateRuntimeMutableFeature(
        kUnmapUploadFileBeforeCompletionCallback, unmap_before_callback);

    static constexpr std::string_view kContent = "file content";
    const base::FilePath file_path =
        CreateFile("blocked.crdownload", std::string(kContent));
    const GURL upload_url("https://google.com");

    base::RunLoop run_loop;
    bool callback_called = false;
    std::unique_ptr<ConnectorUploadRequest> connector_request;
    auto callback = base::BindLambdaForTesting(
        [&](bool success, int http_status, const std::string& response_data) {
          EXPECT_EQ(expected_success, success);
          EXPECT_EQ(status, http_status);
          EXPECT_EQ("response", response_data);
          if (unmap_before_callback) {
            EXPECT_FALSE(connector_request->data_pipe_getter_for_testing());
            // On Windows, `base::DeleteFile` fails with `ERROR_ACCESS_DENIED`
            // if `base::MemoryMappedFile` still holds an active view/section.
            EXPECT_TRUE(base::DeleteFile(file_path));
            EXPECT_FALSE(base::PathExists(file_path));
          } else {
            EXPECT_TRUE(connector_request->data_pipe_getter_for_testing());
          }
          callback_called = true;
          run_loop.Quit();
        });

    test_url_loader_factory_.AddResponse(
        upload_url, network::CreateURLResponseHead(status), "response",
        network::URLLoaderCompletionStatus(net::OK));

    connector_request = MultipartUploadRequest::CreateFileRequest(
        test_shared_loader_factory_, upload_url, "metadata", file_path,
        kContent.size(), /*is_obfuscated=*/false, "DummySuffix",
        TRAFFIC_ANNOTATION_FOR_TESTS, std::move(callback),
        base::SingleThreadTaskRunner::GetCurrentDefault());

    connector_request->Start();
    run_loop.Run();

    EXPECT_TRUE(callback_called);
    connector_request.reset();
    base::ThreadPoolInstance::Get()->FlushForTesting();
  }

 protected:
  base::test::ScopedFeatureList scoped_feature_list_;
  base::ScopedTempDir temp_dir_;
  base::test::TaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  network::TestURLLoaderFactory test_url_loader_factory_;
  scoped_refptr<network::SharedURLLoaderFactory> test_shared_loader_factory_;
};

TEST_F(MultipartUploadRequestTest, RetriesCorrectly) {
  {
    MockMultipartUploadRequest mock_request;

    EXPECT_CALL(mock_request, SendRequest())
        .Times(1)
        .WillRepeatedly([&mock_request]() {
          mock_request.RetryOrFinish(net::OK, net::HTTP_BAD_REQUEST,
                                     "response");
        });
    mock_request.Start();
    task_environment_.FastForwardUntilNoTasksRemain();
  }
  {
    MockMultipartUploadRequest mock_request;

    EXPECT_CALL(mock_request, SendRequest())
        .Times(3)
        .WillRepeatedly([&mock_request]() {
          mock_request.RetryOrFinish(net::OK, net::HTTP_SERVICE_UNAVAILABLE,
                                     "response");
        });
    mock_request.Start();
    task_environment_.FastForwardUntilNoTasksRemain();
  }
}

TEST_F(MultipartUploadRequestTest, StringRequest_Failure) {
  base::HistogramTester histogram_tester;
  auto dummy_upload_url = GURL("https://google.com");

  base::RunLoop run_loop;
  auto callback =
      base::BindLambdaForTesting([&run_loop](bool success, int http_status,
                                             const std::string& response_data) {
        EXPECT_FALSE(success);
        run_loop.Quit();
      });

  test_url_loader_factory_.AddResponse(
      dummy_upload_url, network::CreateURLResponseHead(net::HTTP_UNAUTHORIZED),
      "", network::URLLoaderCompletionStatus(net::OK));

  auto connector_request = MultipartUploadRequest::CreateStringRequest(
      test_shared_loader_factory_, dummy_upload_url, "metadata", "data",
      "DummySuffix", TRAFFIC_ANNOTATION_FOR_TESTS, std::move(callback),
      base::SingleThreadTaskRunner::GetCurrentDefault());

  connector_request->Start();
  run_loop.Run();

  histogram_tester.ExpectUniqueSample(
      /*name=*/"SafeBrowsing.MultipartUploader.NetworkResult.DummySuffix",
      /*sample=*/net::HTTP_UNAUTHORIZED,
      /*expected_bucket_count=*/1);
}

TEST_F(MultipartUploadRequestTest, StringRequest_Success) {
  base::HistogramTester histogram_tester;
  auto dummy_upload_url = GURL("https://google.com");

  base::RunLoop run_loop;
  auto callback =
      base::BindLambdaForTesting([&run_loop](bool success, int http_status,
                                             const std::string& response_data) {
        EXPECT_TRUE(success);
        run_loop.Quit();
      });

  test_url_loader_factory_.AddResponse(
      dummy_upload_url, network::CreateURLResponseHead(net::HTTP_OK), "",
      network::URLLoaderCompletionStatus(net::OK));

  auto connector_request = MultipartUploadRequest::CreateStringRequest(
      test_shared_loader_factory_, dummy_upload_url, "metadata", "data",
      "DummySuffix", TRAFFIC_ANNOTATION_FOR_TESTS, std::move(callback),
      base::SingleThreadTaskRunner::GetCurrentDefault());

  connector_request->Start();
  run_loop.Run();

  histogram_tester.ExpectUniqueSample(
      /*name=*/"SafeBrowsing.MultipartUploader.NetworkResult.DummySuffix",
      /*sample=*/net::HTTP_OK,
      /*expected_bucket_count=*/1);
}

TEST_F(MultipartUploadRequestTest, GeneratesCorrectBody) {
  auto request = std::make_unique<MockMultipartUploadRequest>(
      nullptr, GURL(), "metadata", "data", "histogram_suffix",
      TRAFFIC_ANNOTATION_FOR_TESTS, base::DoNothing(),
      base::SingleThreadTaskRunner::GetCurrentDefault());

  std::string expected_body =
      "--boundary\r\n"
      "Content-Type: application/octet-stream\r\n"
      "\r\n"
      "metadata\r\n"
      "--boundary\r\n"
      "Content-Type: application/octet-stream\r\n"
      "\r\n"
      "file data\r\n"
      "--boundary--\r\n";

  request->set_boundary("boundary");
  EXPECT_EQ(request->GenerateRequestBody("metadata", "file data"),
            expected_body);
}

TEST_F(MultipartUploadRequestTest, GeneratesCorrectHeaders_StringRequest) {
  network::ResourceRequest resource_request;

  auto request = std::make_unique<MockMultipartUploadRequest>(
      nullptr, GURL(), "metadata", "data", "histogram_suffix",
      TRAFFIC_ANNOTATION_FOR_TESTS, base::DoNothing(),
      base::SingleThreadTaskRunner::GetCurrentDefault());
  request->set_access_token("test-token");

  request->SetRequestHeaders(&resource_request);
  ASSERT_TRUE(resource_request.headers.HasHeader("X-Goog-Upload-Protocol"));
  ASSERT_THAT(resource_request.headers.GetHeader("X-Goog-Upload-Protocol"),
              testing::Optional(std::string("multipart")));
  ASSERT_TRUE(resource_request.headers.HasHeader(
      "X-Goog-Upload-Header-Content-Length"));
  ASSERT_THAT(
      resource_request.headers.GetHeader("X-Goog-Upload-Header-Content-Length"),
      testing::Optional(std::string("4")));
  ASSERT_TRUE(resource_request.headers.HasHeader("Authorization"));
  ASSERT_THAT(resource_request.headers.GetHeader("Authorization"),
              testing::Optional(std::string("Bearer test-token")));
  EXPECT_EQ(request->GetUploadInfo(), "Multipart - Pending");
}

TEST_F(MultipartUploadRequestTest, GeneratesCorrectHeaders_FileRequest) {
  network::ResourceRequest resource_request;

  auto request = std::make_unique<MockMultipartUploadRequest>(
      nullptr, GURL(), "metadata", CreateFile("my_file_name.foo", "file_data"),
      9, false, "histogram_suffix", TRAFFIC_ANNOTATION_FOR_TESTS,
      base::DoNothing(), base::SingleThreadTaskRunner::GetCurrentDefault());
  request->set_access_token("test-token");

  request->SetRequestHeaders(&resource_request);
  ASSERT_TRUE(resource_request.headers.HasHeader("X-Goog-Upload-Protocol"));
  ASSERT_THAT(resource_request.headers.GetHeader("X-Goog-Upload-Protocol"),
              testing::Optional(std::string("multipart")));
  ASSERT_TRUE(resource_request.headers.HasHeader(
      "X-Goog-Upload-Header-Content-Length"));
  ASSERT_THAT(
      resource_request.headers.GetHeader("X-Goog-Upload-Header-Content-Length"),
      testing::Optional(std::string("9")));
  ASSERT_TRUE(resource_request.headers.HasHeader("Authorization"));
  ASSERT_THAT(resource_request.headers.GetHeader("Authorization"),
              testing::Optional(std::string("Bearer test-token")));
  EXPECT_EQ(request->GetUploadInfo(), "Multipart - Pending");
}

TEST_F(MultipartUploadRequestTest, GeneratesCorrectHeaders_PageRequest) {
  network::ResourceRequest resource_request;

  auto request = std::make_unique<MockMultipartUploadRequest>(
      nullptr, GURL(), "metadata", CreatePage("print_data"), "histogram_suffix",
      TRAFFIC_ANNOTATION_FOR_TESTS, base::DoNothing(),
      base::SingleThreadTaskRunner::GetCurrentDefault());
  request->set_access_token("test-token");

  request->SetRequestHeaders(&resource_request);
  ASSERT_TRUE(resource_request.headers.HasHeader("X-Goog-Upload-Protocol"));
  ASSERT_THAT(resource_request.headers.GetHeader("X-Goog-Upload-Protocol"),
              testing::Optional(std::string("multipart")));
  ASSERT_TRUE(resource_request.headers.HasHeader(
      "X-Goog-Upload-Header-Content-Length"));
  ASSERT_THAT(
      resource_request.headers.GetHeader("X-Goog-Upload-Header-Content-Length"),
      testing::Optional(std::string("10")));
  ASSERT_TRUE(resource_request.headers.HasHeader("Authorization"));
  ASSERT_THAT(resource_request.headers.GetHeader("Authorization"),
              testing::Optional(std::string("Bearer test-token")));
  EXPECT_EQ(request->GetUploadInfo(), "Multipart - Pending");
}

class MultipartUploadDataPipeRequestTest
    : public MultipartUploadRequestTest,
      public testing::WithParamInterface<bool> {
 public:
  bool is_file_request() { return GetParam(); }

  std::unique_ptr<MockMultipartUploadDataPipeRequest> CreateRequest(
      const std::string& content,
      base::OnceCallback<void(bool success,
                              int http_status,
                              const std::string& response_data)> callback) {
    if (is_file_request()) {
      return std::make_unique<MockMultipartUploadDataPipeRequest>(
          CreateFile("text.txt", content), std::move(callback));
    } else {
      return std::make_unique<MockMultipartUploadDataPipeRequest>(
          CreatePage(content), std::move(callback));
    }
  }
};

INSTANTIATE_TEST_SUITE_P(, MultipartUploadDataPipeRequestTest, testing::Bool());

// Disabled due to flakiness on Windows https://crbug.com/1286638
#if BUILDFLAG(IS_WIN)
#define MAYBE_Retries DISABLED_Retries
#else
#define MAYBE_Retries Retries
#endif
TEST_P(MultipartUploadDataPipeRequestTest, MAYBE_Retries) {
  std::string expected_body =
      "--boundary\r\n"
      "Content-Type: application/octet-stream\r\n"
      "\r\n"
      "metadata\r\n"
      "--boundary\r\n"
      "Content-Type: application/octet-stream\r\n"
      "\r\n"
      "file content\r\n"
      "--boundary--\r\n";
  {
    base::RunLoop run_loop;
    std::unique_ptr<MockMultipartUploadDataPipeRequest> mock_request =
        CreateRequest("file content",
                      base::BindLambdaForTesting(
                          [&run_loop](bool success, int http_status,
                                      const std::string& response_data) {
                            EXPECT_TRUE(success);
                            EXPECT_EQ(net::HTTP_OK, http_status);
                            EXPECT_EQ("response", response_data);
                            run_loop.Quit();
                          }));
    mock_request->set_boundary("boundary");

    EXPECT_CALL(*mock_request, CompleteSendRequest(_))
        .WillOnce([&mock_request, &expected_body](
                      std::unique_ptr<network::ResourceRequest> request) {
          EXPECT_EQ(expected_body,
                    enterprise_connectors::GetBodyFromFileOrPageRequest(
                        mock_request->data_pipe_getter_for_testing()));
          mock_request->RetryOrFinish(net::OK, net::HTTP_OK, "response");
          mock_request->MarkScanAsCompleteForTesting();
        });
    mock_request->Start();
    task_environment_.FastForwardUntilNoTasksRemain();
    run_loop.Run();
    EXPECT_EQ(mock_request->GetUploadInfo(), "Multipart - Complete");
  }
  {
    int retry_count = 0;
    base::RunLoop run_loop;
    std::unique_ptr<MockMultipartUploadDataPipeRequest> mock_request =
        CreateRequest(
            "file content",
            base::BindLambdaForTesting(
                [&run_loop, &retry_count](bool success, int http_status,
                                          const std::string& response_data) {
                  EXPECT_TRUE(success);
                  EXPECT_EQ(net::HTTP_OK, http_status);
                  EXPECT_EQ("response", response_data);
                  EXPECT_EQ(3, retry_count);
                  run_loop.Quit();
                }));
    mock_request->set_boundary("boundary");

    EXPECT_CALL(*mock_request, CompleteSendRequest(_))
        .Times(3)
        .WillRepeatedly([&mock_request, &expected_body, &retry_count](
                            std::unique_ptr<network::ResourceRequest> request) {
          // Every call to CompleteSendRequest should be able to get the
          // same body from the request's data pipe getter.
          EXPECT_EQ(expected_body,
                    enterprise_connectors::GetBodyFromFileOrPageRequest(
                        mock_request->data_pipe_getter_for_testing()));

          ++retry_count;
          mock_request->RetryOrFinish(
              net::OK,
              retry_count < 3 ? net::HTTP_SERVICE_UNAVAILABLE : net::HTTP_OK,
              "response");
          if (retry_count == 3) {
            mock_request->MarkScanAsCompleteForTesting();
          }
        });
    mock_request->Start();
    task_environment_.FastForwardUntilNoTasksRemain();
    run_loop.Run();
    EXPECT_EQ(mock_request->GetUploadInfo(), "Multipart - Complete");
  }
}

TEST_P(MultipartUploadDataPipeRequestTest, DataControls) {
  std::string expected_body =
      "--boundary\r\n"
      "Content-Type: application/octet-stream\r\n"
      "\r\n"
      "metadata\r\n"
      "--boundary\r\n"
      "Content-Type: application/octet-stream\r\n"
      "\r\n"
      "file content\r\n"
      "--boundary--\r\n";
  file_access::MockScopedFileAccessDelegate scoped_files_access_delegate;

  if (is_file_request()) {
    EXPECT_CALL(scoped_files_access_delegate, RequestFilesAccessForSystem)
        .WillOnce(base::test::RunOnceCallback<1>(
            file_access::ScopedFileAccess::Allowed()));
  } else {
    EXPECT_CALL(scoped_files_access_delegate, RequestFilesAccessForSystem)
        .Times(0);
  }

  base::RunLoop run_loop;
  std::unique_ptr<MockMultipartUploadDataPipeRequest> mock_request =
      CreateRequest("file content",
                    base::BindLambdaForTesting(
                        [&run_loop](bool success, int http_status,
                                    const std::string& response_data) {
                          EXPECT_TRUE(success);
                          EXPECT_EQ(net::HTTP_OK, http_status);
                          EXPECT_EQ("response", response_data);
                          run_loop.Quit();
                        }));
  mock_request->set_boundary("boundary");

  EXPECT_CALL(*mock_request, CompleteSendRequest(_))
      .WillOnce([&mock_request, &expected_body](
                    std::unique_ptr<network::ResourceRequest> request) {
        EXPECT_EQ(expected_body,
                  enterprise_connectors::GetBodyFromFileOrPageRequest(
                      mock_request->data_pipe_getter_for_testing()));
        mock_request->RetryOrFinish(net::OK, net::HTTP_OK, "response");
        mock_request->MarkScanAsCompleteForTesting();
      });
  mock_request->Start();
  task_environment_.FastForwardUntilNoTasksRemain();
  run_loop.Run();
  EXPECT_EQ(mock_request->GetUploadInfo(), "Multipart - Complete");
}

TEST_P(MultipartUploadDataPipeRequestTest, EquivalentToStringRequest) {
  // The request body should be identical when obtained through a string request
  // and a data pipe request with equivalent content.
  std::unique_ptr<MockMultipartUploadDataPipeRequest> data_pipe_request =
      CreateRequest("data", base::DoNothing());
  data_pipe_request->set_boundary("boundary");

  // Start the data pipe request to initialize the internal data pipe getter.
  ASSERT_FALSE(data_pipe_request->data_pipe_getter_for_testing());
  EXPECT_CALL(*data_pipe_request, CompleteSendRequest(_)).Times(1);
  data_pipe_request->Start();
  task_environment_.FastForwardUntilNoTasksRemain();
  ASSERT_TRUE(data_pipe_request->data_pipe_getter_for_testing());

  MockMultipartUploadRequest string_request;
  string_request.set_boundary("boundary");

  std::string expected_body =
      "--boundary\r\n"
      "Content-Type: application/octet-stream\r\n"
      "\r\n"
      "metadata\r\n"
      "--boundary\r\n"
      "Content-Type: application/octet-stream\r\n"
      "\r\n"
      "data\r\n"
      "--boundary--\r\n";

  EXPECT_EQ(expected_body,
            string_request.GenerateRequestBody("metadata", "data"));
  EXPECT_EQ(expected_body,
            enterprise_connectors::GetBodyFromFileOrPageRequest(
                data_pipe_request->data_pipe_getter_for_testing()));
}

TEST_F(MultipartUploadRequestTest, FileOpenFailure) {
  ASSERT_TRUE(temp_dir_.CreateUniqueTempDir());
  base::RunLoop run_loop;
  bool upload_failed = false;
  bool request_sent = false;
  MockMultipartUploadDataPipeRequest request(
      temp_dir_.GetPath().AppendASCII("does_not_exist.txt"),
      base::BindLambdaForTesting(
          [&upload_failed, &run_loop](bool success, int http_status,
                                      const std::string& response_data) {
            EXPECT_FALSE(success);
            EXPECT_EQ(0, http_status);
            EXPECT_EQ("", response_data);
            upload_failed = true;
            run_loop.Quit();
          }));

  // Quit on an unexpected request too, so a regression fails the expectations
  // below instead of hanging the test.
  EXPECT_CALL(request, CompleteSendRequest(_))
      .WillRepeatedly([&request_sent,
                       &run_loop](std::unique_ptr<network::ResourceRequest>) {
        request_sent = true;
        run_loop.Quit();
      });
  request.Start();
  run_loop.Run();

  EXPECT_TRUE(upload_failed);
  EXPECT_FALSE(request_sent);
  EXPECT_FALSE(request.data_pipe_getter_for_testing());
}

TEST_F(MultipartUploadRequestTest, FileUnmappedBeforeCompletionCallback) {
  VerifyFileMappingBeforeCallback(net::HTTP_OK, /*expected_success=*/true,
                                  /*unmap_before_callback=*/true);
}

TEST_F(MultipartUploadRequestTest, FileUnmappedBeforeFailureCallback) {
  VerifyFileMappingBeforeCallback(net::HTTP_UNAUTHORIZED,
                                  /*expected_success=*/false,
                                  /*unmap_before_callback=*/true);
}

TEST_F(MultipartUploadRequestTest,
       FileNotUnmappedBeforeCompletionCallbackWhenFeatureDisabled) {
  VerifyFileMappingBeforeCallback(net::HTTP_OK, /*expected_success=*/true,
                                  /*unmap_before_callback=*/false);
}

#if BUILDFLAG(IS_WIN)
// Only Windows waits for the ThreadPool unmap reply before invoking the
// completion callback.
TEST_F(MultipartUploadRequestTest, DestroyedWhileUnmappingFile) {
  scoped_feature_list_.MutateRuntimeMutableFeature(
      kUnmapUploadFileBeforeCompletionCallback, /*enabled=*/true);
  const base::FilePath file_path =
      CreateFile("destroyed_mid_unmap.crdownload", "file content");

  base::RunLoop complete_send_loop;
  bool callback_called = false;
  auto mock_request = std::make_unique<MockMultipartUploadDataPipeRequest>(
      file_path, base::BindLambdaForTesting(
                     [&callback_called](bool /*success*/, int /*http_status*/,
                                        const std::string& /*response_data*/) {
                       callback_called = true;
                     }));

  EXPECT_CALL(*mock_request, CompleteSendRequest(_))
      .WillOnce([&mock_request, &complete_send_loop](
                    std::unique_ptr<network::ResourceRequest>) {
        base::ScopedClosureRunner quit_loop(complete_send_loop.QuitClosure());
        ASSERT_TRUE(mock_request->data_pipe_getter_for_testing());
        mock_request->RetryOrFinish(net::OK, net::HTTP_OK, "response");
        EXPECT_FALSE(mock_request->data_pipe_getter_for_testing());
        // Destroy the request synchronously before the ThreadPool reply can run
        // on this sequence.
        mock_request.reset();
      });

  mock_request->Start();
  complete_send_loop.Run();
  base::ThreadPoolInstance::Get()->FlushForTesting();
  base::RunLoop flush_ui_loop;
  base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, flush_ui_loop.QuitClosure());
  flush_ui_loop.Run();

  EXPECT_FALSE(callback_called);
  EXPECT_TRUE(base::DeleteFile(file_path));
  EXPECT_FALSE(base::PathExists(file_path));
}
#endif  // BUILDFLAG(IS_WIN)

TEST_F(MultipartUploadRequestTest,
       FileKeptAcrossRetriesAndUnmappedBeforeCallback) {
  scoped_feature_list_.MutateRuntimeMutableFeature(
      kUnmapUploadFileBeforeCompletionCallback, /*enabled=*/true);
  const base::FilePath file_path =
      CreateFile("retry_success.crdownload", "file content");

  int attempt = 0;
  bool callback_called = false;
  base::RunLoop first_attempt_loop;
  base::RunLoop callback_loop;
  std::unique_ptr<MockMultipartUploadDataPipeRequest> mock_request;
  mock_request = std::make_unique<MockMultipartUploadDataPipeRequest>(
      file_path,
      base::BindLambdaForTesting(
          [&](bool success, int http_status, const std::string& response_data) {
            EXPECT_TRUE(success);
            EXPECT_EQ(net::HTTP_OK, http_status);
            EXPECT_EQ("response", response_data);
            EXPECT_FALSE(mock_request->data_pipe_getter_for_testing());
            EXPECT_TRUE(base::DeleteFile(file_path));
            EXPECT_FALSE(base::PathExists(file_path));
            callback_called = true;
            callback_loop.Quit();
          }));

  EXPECT_CALL(*mock_request, CompleteSendRequest(_))
      .Times(2)
      .WillRepeatedly([&](std::unique_ptr<network::ResourceRequest>) {
        ++attempt;
        EXPECT_TRUE(mock_request->data_pipe_getter_for_testing());
        if (attempt == 1) {
          mock_request->RetryOrFinish(net::OK, net::HTTP_SERVICE_UNAVAILABLE,
                                      "retry");
          EXPECT_TRUE(mock_request->data_pipe_getter_for_testing());
          first_attempt_loop.Quit();
        } else {
          mock_request->RetryOrFinish(net::OK, net::HTTP_OK, "response");
        }
      });

  mock_request->Start();
  first_attempt_loop.Run();
  task_environment_.FastForwardBy(base::Seconds(1));
  callback_loop.Run();

  EXPECT_EQ(attempt, 2);
  EXPECT_TRUE(callback_called);
  mock_request.reset();
}

TEST_F(MultipartUploadRequestTest, FileUnmappedAfterRetryExhaustion) {
  scoped_feature_list_.MutateRuntimeMutableFeature(
      kUnmapUploadFileBeforeCompletionCallback, /*enabled=*/true);
  const base::FilePath file_path =
      CreateFile("retry_exhausted.crdownload", "file content");

  int attempt = 0;
  bool callback_called = false;
  base::RunLoop first_attempt_loop;
  base::RunLoop second_attempt_loop;
  base::RunLoop callback_loop;
  std::unique_ptr<MockMultipartUploadDataPipeRequest> mock_request;
  mock_request = std::make_unique<MockMultipartUploadDataPipeRequest>(
      file_path,
      base::BindLambdaForTesting(
          [&](bool success, int http_status, const std::string& response_data) {
            EXPECT_FALSE(success);
            EXPECT_EQ(net::HTTP_SERVICE_UNAVAILABLE, http_status);
            EXPECT_EQ("unavailable", response_data);
            EXPECT_FALSE(mock_request->data_pipe_getter_for_testing());
            EXPECT_TRUE(base::DeleteFile(file_path));
            EXPECT_FALSE(base::PathExists(file_path));
            callback_called = true;
            callback_loop.Quit();
          }));

  EXPECT_CALL(*mock_request, CompleteSendRequest(_))
      .Times(3)
      .WillRepeatedly([&](std::unique_ptr<network::ResourceRequest>) {
        ++attempt;
        EXPECT_TRUE(mock_request->data_pipe_getter_for_testing());
        mock_request->RetryOrFinish(net::OK, net::HTTP_SERVICE_UNAVAILABLE,
                                    "unavailable");
        if (attempt == 1) {
          EXPECT_TRUE(mock_request->data_pipe_getter_for_testing());
          first_attempt_loop.Quit();
        } else if (attempt == 2) {
          EXPECT_TRUE(mock_request->data_pipe_getter_for_testing());
          second_attempt_loop.Quit();
        }
      });

  mock_request->Start();
  first_attempt_loop.Run();
  task_environment_.FastForwardBy(base::Seconds(1));
  second_attempt_loop.Run();
  task_environment_.FastForwardBy(base::Seconds(2));
  callback_loop.Run();

  EXPECT_EQ(attempt, 3);
  EXPECT_TRUE(callback_called);
  mock_request.reset();
}

}  // namespace enterprise_connectors
