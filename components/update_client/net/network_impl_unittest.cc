// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/update_client/net/network_impl.h"

#include <stdint.h>

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "base/byte_size.h"
#include "base/containers/span.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/scoped_refptr.h"
#include "base/run_loop.h"
#include "base/test/bind.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "base/time/time.h"
#include "components/update_client/net/network_chromium.h"
#include "components/update_client/network.h"
#include "mojo/public/c/system/types.h"
#include "mojo/public/cpp/system/data_pipe.h"
#include "net/base/net_errors.h"
#include "net/http/http_request_headers.h"
#include "net/http/http_response_headers.h"
#include "net/http/http_status_code.h"
#include "services/network/public/cpp/resource_request.h"
#include "services/network/public/cpp/url_loader_completion_status.h"
#include "services/network/public/cpp/weak_wrapper_shared_url_loader_factory.h"
#include "services/network/public/mojom/url_loader.mojom.h"
#include "services/network/public/mojom/url_response_head.mojom.h"
#include "services/network/test/test_url_loader_factory.h"
#include "services/network/test/test_utils.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

namespace update_client {
namespace {

constexpr char kDownloadUrl[] = "https://example.com/download.crx";

class NetworkFetcherImplTest : public testing::Test {
 protected:
  void SetUp() override {
    ASSERT_TRUE(temp_dir_.CreateUniqueTempDir());
    shared_url_loader_factory_ =
        base::MakeRefCounted<network::WeakWrapperSharedURLLoaderFactory>(
            &test_url_loader_factory_);
    fetcher_ = std::make_unique<NetworkFetcherImpl>(
        shared_url_loader_factory_,
        base::BindRepeating([](const GURL&) { return false; }));
  }

  void TearDown() override {
    fetcher_.reset();
    shared_url_loader_factory_->Detach();
    shared_url_loader_factory_.reset();
  }

  struct DownloadHandle {
    base::OnceClosure cancel;
    base::test::TestFuture<int, int64_t> response_started;
    base::test::TestFuture<int, int64_t> completed;
    int64_t last_progress = -1;
    int completion_count = 0;
  };

  std::unique_ptr<DownloadHandle> StartDownload(
      const base::FilePath& file_path) {
    auto handle = std::make_unique<DownloadHandle>();
    DownloadHandle* raw_handle = handle.get();
    handle->cancel = fetcher_->DownloadToFile(
        GURL(kDownloadUrl), file_path,
        handle->response_started.GetRepeatingCallback(),
        base::BindRepeating(
            [](DownloadHandle* handle, int64_t current) {
              handle->last_progress = current;
            },
            base::Unretained(raw_handle)),
        base::BindOnce(
            [](DownloadHandle* handle, int net_error, int64_t content_size) {
              ++handle->completion_count;
              handle->completed.SetValue(net_error, content_size);
            },
            base::Unretained(raw_handle)));
    task_environment_.RunUntilIdle();
    return handle;
  }

  mojo::ScopedDataPipeProducerHandle SendResponseHeaders(
      network::TestURLLoaderFactory::PendingRequest* pending) {
    mojo::ScopedDataPipeProducerHandle producer;
    mojo::ScopedDataPipeConsumerHandle consumer;
    CHECK_EQ(mojo::CreateDataPipe(nullptr, producer, consumer), MOJO_RESULT_OK);
    pending->client->OnReceiveResponse(
        network::CreateURLResponseHead(net::HTTP_OK), std::move(consumer),
        std::nullopt);
    task_environment_.RunUntilIdle();
    return producer;
  }

  void SendCompleteOk(network::TestURLLoaderFactory::PendingRequest* pending,
                      uint64_t body_bytes) {
    network::URLLoaderCompletionStatus status(net::OK);
    status.decoded_body_length = base::ByteSize(body_bytes);
    pending->client->OnComplete(status);
    task_environment_.RunUntilIdle();
  }

  base::test::TaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  base::ScopedTempDir temp_dir_;
  network::TestURLLoaderFactory test_url_loader_factory_;
  scoped_refptr<network::WeakWrapperSharedURLLoaderFactory>
      shared_url_loader_factory_;
  std::unique_ptr<NetworkFetcherImpl> fetcher_;
};

TEST_F(NetworkFetcherImplTest, DownloadTimesOutWithoutResponse) {
  const base::FilePath dest = temp_dir_.GetPath().AppendASCII("out.crx");
  auto download = StartDownload(dest);
  ASSERT_NE(test_url_loader_factory_.GetPendingRequest(0), nullptr);

  task_environment_.FastForwardBy(
      NetworkFetcherImpl::kDownloadNoProgressTimeout - base::Seconds(1));
  EXPECT_FALSE(download->completed.IsReady());

  task_environment_.FastForwardBy(base::Seconds(1));
  ASSERT_TRUE(download->completed.IsReady());
  EXPECT_EQ(download->completed.Get<0>(), net::ERR_TIMED_OUT);
  EXPECT_EQ(download->completed.Get<1>(), 0);
  EXPECT_EQ(download->completion_count, 1);
}

TEST_F(NetworkFetcherImplTest, DownloadTimesOutAfterResponseStartedStalls) {
  const base::FilePath dest = temp_dir_.GetPath().AppendASCII("out.crx");
  auto download = StartDownload(dest);
  auto* pending = test_url_loader_factory_.GetPendingRequest(0);
  ASSERT_NE(pending, nullptr);

  // Headers arrive after 10 minutes and reset the no-progress timer.
  task_environment_.FastForwardBy(base::Minutes(10));
  EXPECT_FALSE(download->completed.IsReady());
  mojo::ScopedDataPipeProducerHandle producer = SendResponseHeaders(pending);
  ASSERT_TRUE(download->response_started.IsReady());
  EXPECT_EQ(download->response_started.Get<0>(), net::HTTP_OK);

  // The body then stalls: still active at +14m59s, timed out at +15m.
  task_environment_.FastForwardBy(
      NetworkFetcherImpl::kDownloadNoProgressTimeout - base::Seconds(1));
  EXPECT_FALSE(download->completed.IsReady());

  task_environment_.FastForwardBy(base::Seconds(1));
  ASSERT_TRUE(download->completed.IsReady());
  EXPECT_EQ(download->completed.Get<0>(), net::ERR_TIMED_OUT);
  EXPECT_EQ(download->completed.Get<1>(), 0);
}

TEST_F(NetworkFetcherImplTest, DownloadProgressResetsTimeoutAndSucceeds) {
  const base::FilePath dest = temp_dir_.GetPath().AppendASCII("out.crx");
  auto download = StartDownload(dest);
  auto* pending = test_url_loader_factory_.GetPendingRequest(0);
  ASSERT_NE(pending, nullptr);

  mojo::ScopedDataPipeProducerHandle producer = SendResponseHeaders(pending);
  ASSERT_TRUE(download->response_started.IsReady());

  // Deliver two chunks 10 minutes apart, exceeding the 15-minute window in
  // total while staying under it between updates.
  task_environment_.FastForwardBy(base::Minutes(10));
  ASSERT_EQ(
      producer->WriteAllData(base::as_byte_span(std::string_view("abcde"))),
      MOJO_RESULT_OK);
  task_environment_.RunUntilIdle();
  EXPECT_EQ(download->last_progress, 5);
  EXPECT_FALSE(download->completed.IsReady());

  task_environment_.FastForwardBy(base::Minutes(10));
  ASSERT_EQ(
      producer->WriteAllData(base::as_byte_span(std::string_view("fghij"))),
      MOJO_RESULT_OK);
  task_environment_.RunUntilIdle();
  EXPECT_EQ(download->last_progress, 10);
  EXPECT_FALSE(download->completed.IsReady());

  task_environment_.FastForwardBy(base::Minutes(10));
  EXPECT_FALSE(download->completed.IsReady());

  producer.reset();
  SendCompleteOk(pending, /*body_bytes=*/10u);
  ASSERT_TRUE(download->completed.IsReady());
  EXPECT_EQ(download->completed.Get<0>(), net::OK);
  EXPECT_EQ(download->completed.Get<1>(), 10);

  std::string contents;
  ASSERT_TRUE(base::ReadFileToString(dest, &contents));
  EXPECT_EQ(contents, "abcdefghij");
}

TEST_F(NetworkFetcherImplTest, DownloadTimesOutAfterPartialProgressStalls) {
  const base::FilePath dest = temp_dir_.GetPath().AppendASCII("out.crx");
  auto download = StartDownload(dest);
  auto* pending = test_url_loader_factory_.GetPendingRequest(0);
  ASSERT_NE(pending, nullptr);

  mojo::ScopedDataPipeProducerHandle producer = SendResponseHeaders(pending);
  ASSERT_TRUE(download->response_started.IsReady());
  ASSERT_EQ(
      producer->WriteAllData(base::as_byte_span(std::string_view("abcde"))),
      MOJO_RESULT_OK);
  task_environment_.RunUntilIdle();
  EXPECT_EQ(download->last_progress, 5);

  task_environment_.FastForwardBy(
      NetworkFetcherImpl::kDownloadNoProgressTimeout - base::Seconds(1));
  EXPECT_FALSE(download->completed.IsReady());

  task_environment_.FastForwardBy(base::Seconds(1));
  ASSERT_TRUE(download->completed.IsReady());
  EXPECT_EQ(download->completed.Get<0>(), net::ERR_TIMED_OUT);
}

TEST_F(NetworkFetcherImplTest,
       NonMonotonicProgressOnNetworkChangeRetryResetsTimeout) {
  const base::FilePath dest = temp_dir_.GetPath().AppendASCII("out.crx");
  auto download = StartDownload(dest);
  auto* pending0 = test_url_loader_factory_.GetPendingRequest(0);
  ASSERT_NE(pending0, nullptr);

  // First attempt transfers 10 bytes, then fails with ERR_NETWORK_CHANGED
  // after 10 minutes so SimpleURLLoader retries from 0 without firing
  // OnResponseStarted again.
  mojo::ScopedDataPipeProducerHandle producer0 = SendResponseHeaders(pending0);
  ASSERT_TRUE(download->response_started.IsReady());
  ASSERT_EQ(producer0->WriteAllData(
                base::as_byte_span(std::string_view("0123456789"))),
            MOJO_RESULT_OK);
  task_environment_.RunUntilIdle();
  EXPECT_EQ(download->last_progress, 10);

  task_environment_.FastForwardBy(base::Minutes(10));
  producer0.reset();
  pending0->client->OnComplete(
      network::URLLoaderCompletionStatus(net::ERR_NETWORK_CHANGED));
  task_environment_.RunUntilIdle();

  auto* pending1 = test_url_loader_factory_.GetPendingRequest(1);
  ASSERT_NE(pending1, nullptr);
  mojo::ScopedDataPipeProducerHandle producer1 = SendResponseHeaders(pending1);

  // Retry delivers 4 bytes (less than the pre-retry 10 bytes). That must still
  // reset the timer so another 10 minutes (20 minutes since the first attempt's
  // progress) does not time out.
  ASSERT_EQ(
      producer1->WriteAllData(base::as_byte_span(std::string_view("abcd"))),
      MOJO_RESULT_OK);
  task_environment_.RunUntilIdle();
  EXPECT_EQ(download->last_progress, 4);

  task_environment_.FastForwardBy(base::Minutes(10));
  EXPECT_FALSE(download->completed.IsReady());

  ASSERT_EQ(
      producer1->WriteAllData(base::as_byte_span(std::string_view("efgh"))),
      MOJO_RESULT_OK);
  task_environment_.RunUntilIdle();
  EXPECT_EQ(download->last_progress, 8);

  producer1.reset();
  SendCompleteOk(pending1, /*body_bytes=*/8u);

  ASSERT_TRUE(download->completed.IsReady());
  EXPECT_EQ(download->completed.Get<0>(), net::OK);
  EXPECT_EQ(download->completed.Get<1>(), 8);

  std::string contents;
  ASSERT_TRUE(base::ReadFileToString(dest, &contents));
  EXPECT_EQ(contents, "abcdefgh");
}

TEST_F(NetworkFetcherImplTest, CancelBeforeTimeoutPreventsTimeout) {
  const base::FilePath dest = temp_dir_.GetPath().AppendASCII("out.crx");
  auto download = StartDownload(dest);
  ASSERT_NE(test_url_loader_factory_.GetPendingRequest(0), nullptr);

  std::move(download->cancel).Run();
  task_environment_.RunUntilIdle();
  ASSERT_TRUE(download->completed.IsReady());
  EXPECT_EQ(download->completed.Get<0>(), net::ERR_ABORTED);
  EXPECT_EQ(download->completion_count, 1);

  // Advancing past the timeout window must not fire the callback again.
  task_environment_.FastForwardBy(
      NetworkFetcherImpl::kDownloadNoProgressTimeout + base::Minutes(1));
  EXPECT_EQ(download->completion_count, 1);
}

TEST_F(NetworkFetcherImplTest, CanReuseFetcherAfterTimeout) {
  const base::FilePath dest1 = temp_dir_.GetPath().AppendASCII("out1.crx");
  auto first = StartDownload(dest1);
  ASSERT_NE(test_url_loader_factory_.GetPendingRequest(0), nullptr);

  task_environment_.FastForwardBy(
      NetworkFetcherImpl::kDownloadNoProgressTimeout);
  ASSERT_TRUE(first->completed.IsReady());
  EXPECT_EQ(first->completed.Get<0>(), net::ERR_TIMED_OUT);

  // Running the stale cancel closure after timeout is a no-op.
  std::move(first->cancel).Run();
  task_environment_.RunUntilIdle();
  EXPECT_EQ(first->completion_count, 1);

  // A subsequent download on the same NetworkFetcherImpl succeeds cleanly.
  const base::FilePath dest2 = temp_dir_.GetPath().AppendASCII("out2.crx");
  auto second = StartDownload(dest2);
  auto* pending1 = test_url_loader_factory_.GetPendingRequest(1);
  ASSERT_NE(pending1, nullptr);
  mojo::ScopedDataPipeProducerHandle producer = SendResponseHeaders(pending1);
  ASSERT_TRUE(second->response_started.IsReady());
  ASSERT_EQ(producer->WriteAllData(base::as_byte_span(std::string_view("ok"))),
            MOJO_RESULT_OK);
  producer.reset();
  SendCompleteOk(pending1, /*body_bytes=*/2u);

  ASSERT_TRUE(second->completed.IsReady());
  EXPECT_EQ(second->completed.Get<0>(), net::OK);
  EXPECT_EQ(second->completed.Get<1>(), 2);
}

constexpr char kTestUrl[] = "http://localhost/download/payload.bin";

void AddResponse(network::TestURLLoaderFactory& factory,
                 std::string_view raw_headers,
                 std::string_view body) {
  auto head = network::mojom::URLResponseHead::New();
  head->headers = net::HttpResponseHeaders::TryToCreate(raw_headers);
  head->content_length = body.size();
  network::URLLoaderCompletionStatus status(net::OK);
  status.decoded_body_length = base::ByteSize(body.size());
  factory.AddResponse(GURL(kTestUrl), std::move(head), body, status);
}

class NetworkFetcherImplResumableTest : public testing::Test {
 protected:
  NetworkFetcherImplResumableTest()
      : task_environment_(base::test::TaskEnvironment::MainThreadType::IO,
                          base::test::TaskEnvironment::TimeSource::MOCK_TIME),
        factory_(base::MakeRefCounted<NetworkFetcherChromiumFactory>(
            test_url_loader_factory_.GetSafeWeakWrapper(),
            base::BindRepeating([](const GURL&) { return false; }))) {}

  void SetUp() override;

  base::FilePath PartPath() const {
    return temp_dir_.GetPath().AppendASCII("payload.part");
  }

  void SendStreamingHeaders(std::optional<std::string_view> raw_headers,
                            int64_t content_length,
                            mojo::ScopedDataPipeProducerHandle& producer);

  base::ScopedTempDir temp_dir_;
  base::test::TaskEnvironment task_environment_;
  network::TestURLLoaderFactory test_url_loader_factory_;
  scoped_refptr<NetworkFetcherFactory> factory_;
};

void NetworkFetcherImplResumableTest::SetUp() {
  ASSERT_TRUE(temp_dir_.CreateUniqueTempDir());
}

void NetworkFetcherImplResumableTest::SendStreamingHeaders(
    std::optional<std::string_view> raw_headers,
    int64_t content_length,
    mojo::ScopedDataPipeProducerHandle& producer) {
  mojo::ScopedDataPipeConsumerHandle consumer;
  ASSERT_EQ(mojo::CreateDataPipe(nullptr, producer, consumer), MOJO_RESULT_OK);
  test_url_loader_factory_.WaitForRequest(GURL(kTestUrl));
  network::TestURLLoaderFactory::PendingRequest* pending =
      test_url_loader_factory_.GetPendingRequest(0);
  ASSERT_TRUE(pending);
  auto head = network::mojom::URLResponseHead::New();
  if (raw_headers.has_value()) {
    head->headers = net::HttpResponseHeaders::TryToCreate(*raw_headers);
  }
  head->content_length = content_length;
  pending->client->OnReceiveResponse(std::move(head), std::move(consumer),
                                     std::nullopt);
}

TEST_F(NetworkFetcherImplResumableTest, KeepsPartialFileOnCancel) {
  base::RunLoop progress_loop;
  base::test::TestFuture<NetworkFetcher::ResumableDownloadResult> done;
  static constexpr std::string_view kChunk = "partial-bytes";
  std::unique_ptr<NetworkFetcher> fetcher = factory_->Create();
  base::OnceClosure cancel = fetcher->DownloadToFileResumable(
      GURL(kTestUrl), PartPath(), /*initial_offset=*/0, base::DoNothing(),
      base::BindLambdaForTesting([&progress_loop](int64_t current) {
        if (current >= static_cast<int64_t>(kChunk.size())) {
          progress_loop.Quit();
        }
      }),
      done.GetCallback());

  mojo::ScopedDataPipeProducerHandle producer;
  ASSERT_NO_FATAL_FAILURE(SendStreamingHeaders(
      "HTTP/1.1 200 OK\r\n", /*content_length=*/64, producer));
  ASSERT_EQ(producer->WriteAllData(base::as_byte_span(kChunk)), MOJO_RESULT_OK);
  progress_loop.Run();

  std::move(cancel).Run();
  const NetworkFetcher::ResumableDownloadResult result = done.Take();
  EXPECT_EQ(net::ERR_ABORTED, result.net_error);
  EXPECT_EQ(static_cast<int64_t>(kChunk.size()), result.content_size);
  EXPECT_FALSE(result.invalidate_partial_file);

  std::string on_disk;
  ASSERT_TRUE(base::ReadFileToString(PartPath(), &on_disk));
  EXPECT_EQ(kChunk, on_disk);
}

TEST_F(NetworkFetcherImplResumableTest, NoRangeHeaderWhenInitialOffsetIsZero) {
  std::optional<std::string> range_header = "unexpected";
  test_url_loader_factory_.SetInterceptor(base::BindLambdaForTesting(
      [&range_header](const network::ResourceRequest& request) {
        range_header =
            request.headers.GetHeader(net::HttpRequestHeaders::kRange);
      }));
  AddResponse(test_url_loader_factory_, "HTTP/1.1 200 OK\r\n", "payload");

  std::unique_ptr<NetworkFetcher> fetcher = factory_->Create();
  base::test::TestFuture<NetworkFetcher::ResumableDownloadResult> done;
  fetcher->DownloadToFileResumable(GURL(kTestUrl), PartPath(),
                                   /*initial_offset=*/0, base::DoNothing(),
                                   base::DoNothing(), done.GetCallback());
  EXPECT_EQ(net::OK, done.Take().net_error);
  EXPECT_EQ(std::nullopt, range_header);
}

TEST_F(NetworkFetcherImplResumableTest, AppendsOn206) {
  ASSERT_TRUE(base::WriteFile(PartPath(), "prefix-"));

  std::optional<std::string> range_header;
  test_url_loader_factory_.SetInterceptor(base::BindLambdaForTesting(
      [&range_header](const network::ResourceRequest& request) {
        range_header =
            request.headers.GetHeader(net::HttpRequestHeaders::kRange);
      }));
  AddResponse(
      test_url_loader_factory_,
      "HTTP/1.1 206 Partial Content\r\nContent-Range: bytes 7-11/12\r\n",
      "world");

  std::unique_ptr<NetworkFetcher> fetcher = factory_->Create();
  base::test::TestFuture<NetworkFetcher::ResumableDownloadResult> done;
  fetcher->DownloadToFileResumable(GURL(kTestUrl), PartPath(),
                                   /*initial_offset=*/7, base::DoNothing(),
                                   base::DoNothing(), done.GetCallback());
  const NetworkFetcher::ResumableDownloadResult result = done.Take();
  EXPECT_EQ("bytes=7-", range_header);
  EXPECT_EQ(net::OK, result.net_error);
  EXPECT_EQ(5, result.content_size);
  std::string contents;
  ASSERT_TRUE(base::ReadFileToString(PartPath(), &contents));
  EXPECT_EQ("prefix-world", contents);
}

TEST_F(NetworkFetcherImplResumableTest, TruncatesOn200) {
  ASSERT_TRUE(base::WriteFile(PartPath(), "stale-prefix"));
  AddResponse(test_url_loader_factory_, "HTTP/1.1 200 OK\r\n", "fresh");

  std::unique_ptr<NetworkFetcher> fetcher = factory_->Create();
  base::test::TestFuture<NetworkFetcher::ResumableDownloadResult> done;
  fetcher->DownloadToFileResumable(GURL(kTestUrl), PartPath(),
                                   /*initial_offset=*/12, base::DoNothing(),
                                   base::DoNothing(), done.GetCallback());
  const NetworkFetcher::ResumableDownloadResult result = done.Take();
  EXPECT_EQ(net::OK, result.net_error);
  EXPECT_EQ(5, result.content_size);
  std::string contents;
  ASSERT_TRUE(base::ReadFileToString(PartPath(), &contents));
  EXPECT_EQ("fresh", contents);
}

TEST_F(NetworkFetcherImplResumableTest, KeepsFileOnHttpError) {
  ASSERT_TRUE(base::WriteFile(PartPath(), "prefix"));
  AddResponse(test_url_loader_factory_, "HTTP/1.1 503 Service Unavailable\r\n",
              "");

  std::unique_ptr<NetworkFetcher> fetcher = factory_->Create();
  base::test::TestFuture<NetworkFetcher::ResumableDownloadResult> done;
  fetcher->DownloadToFileResumable(GURL(kTestUrl), PartPath(),
                                   /*initial_offset=*/6, base::DoNothing(),
                                   base::DoNothing(), done.GetCallback());
  const NetworkFetcher::ResumableDownloadResult result = done.Take();
  EXPECT_EQ(net::ERR_HTTP_RESPONSE_CODE_FAILURE, result.net_error);
  EXPECT_FALSE(result.invalidate_partial_file);
  std::string contents;
  ASSERT_TRUE(base::ReadFileToString(PartPath(), &contents));
  EXPECT_EQ("prefix", contents);
}

TEST_F(NetworkFetcherImplResumableTest, KeepsFileOnUnexpected2xx) {
  ASSERT_TRUE(base::WriteFile(PartPath(), "prefix"));
  AddResponse(test_url_loader_factory_,
              "HTTP/1.1 203 Non-Authoritative Information\r\n", "portal");

  std::unique_ptr<NetworkFetcher> fetcher = factory_->Create();
  base::test::TestFuture<NetworkFetcher::ResumableDownloadResult> done;
  fetcher->DownloadToFileResumable(GURL(kTestUrl), PartPath(),
                                   /*initial_offset=*/6, base::DoNothing(),
                                   base::DoNothing(), done.GetCallback());
  const NetworkFetcher::ResumableDownloadResult result = done.Take();
  EXPECT_EQ(net::ERR_HTTP_RESPONSE_CODE_FAILURE, result.net_error);
  EXPECT_FALSE(result.invalidate_partial_file);
  std::string contents;
  ASSERT_TRUE(base::ReadFileToString(PartPath(), &contents));
  EXPECT_EQ("prefix", contents);
}

TEST_F(NetworkFetcherImplResumableTest, KeepsFileOnHeaderlessResponse) {
  ASSERT_TRUE(base::WriteFile(PartPath(), "prefix"));
  std::unique_ptr<NetworkFetcher> fetcher = factory_->Create();
  base::test::TestFuture<NetworkFetcher::ResumableDownloadResult> done;
  fetcher->DownloadToFileResumable(GURL(kTestUrl), PartPath(),
                                   /*initial_offset=*/6, base::DoNothing(),
                                   base::DoNothing(), done.GetCallback());

  mojo::ScopedDataPipeProducerHandle producer;
  ASSERT_NO_FATAL_FAILURE(SendStreamingHeaders(
      /*raw_headers=*/std::nullopt, /*content_length=*/-1, producer));
  const NetworkFetcher::ResumableDownloadResult result = done.Take();
  EXPECT_EQ(net::ERR_HTTP_RESPONSE_CODE_FAILURE, result.net_error);
  EXPECT_FALSE(result.invalidate_partial_file);
  std::string contents;
  ASSERT_TRUE(base::ReadFileToString(PartPath(), &contents));
  EXPECT_EQ("prefix", contents);
}

TEST_F(NetworkFetcherImplResumableTest, InvalidatesOnContentRangeMismatch) {
  ASSERT_TRUE(base::WriteFile(PartPath(), "prefix"));
  AddResponse(test_url_loader_factory_,
              "HTTP/1.1 206 Partial Content\r\nContent-Range: bytes 2-5/10\r\n",
              "bad");

  std::unique_ptr<NetworkFetcher> fetcher = factory_->Create();
  base::test::TestFuture<NetworkFetcher::ResumableDownloadResult> done;
  fetcher->DownloadToFileResumable(GURL(kTestUrl), PartPath(),
                                   /*initial_offset=*/6, base::DoNothing(),
                                   base::DoNothing(), done.GetCallback());
  const NetworkFetcher::ResumableDownloadResult result = done.Take();
  EXPECT_EQ(net::ERR_INVALID_RESPONSE, result.net_error);
  EXPECT_TRUE(result.invalidate_partial_file);
}

TEST_F(NetworkFetcherImplResumableTest,
       InvalidatesOn206WithUnknownInstanceLength) {
  ASSERT_TRUE(base::WriteFile(PartPath(), "prefix-"));
  AddResponse(test_url_loader_factory_,
              "HTTP/1.1 206 Partial Content\r\nContent-Range: bytes 7-11/*\r\n",
              "world");

  std::unique_ptr<NetworkFetcher> fetcher = factory_->Create();
  base::test::TestFuture<NetworkFetcher::ResumableDownloadResult> done;
  fetcher->DownloadToFileResumable(GURL(kTestUrl), PartPath(),
                                   /*initial_offset=*/7, base::DoNothing(),
                                   base::DoNothing(), done.GetCallback());
  const NetworkFetcher::ResumableDownloadResult result = done.Take();
  EXPECT_EQ(net::ERR_INVALID_RESPONSE, result.net_error);
  EXPECT_TRUE(result.invalidate_partial_file);
}

TEST_F(NetworkFetcherImplResumableTest,
       InvalidatesOn206WhenInitialOffsetIsZero) {
  AddResponse(test_url_loader_factory_,
              "HTTP/1.1 206 Partial Content\r\nContent-Range: bytes 0-3/10\r\n",
              "data");

  std::unique_ptr<NetworkFetcher> fetcher = factory_->Create();
  base::test::TestFuture<NetworkFetcher::ResumableDownloadResult> done;
  fetcher->DownloadToFileResumable(GURL(kTestUrl), PartPath(),
                                   /*initial_offset=*/0, base::DoNothing(),
                                   base::DoNothing(), done.GetCallback());
  const NetworkFetcher::ResumableDownloadResult result = done.Take();
  EXPECT_EQ(net::ERR_INVALID_RESPONSE, result.net_error);
  EXPECT_TRUE(result.invalidate_partial_file);
}

TEST_F(NetworkFetcherImplResumableTest, Short206FailsAndKeepsPartialFile) {
  ASSERT_TRUE(base::WriteFile(PartPath(), "prefix-"));
  AddResponse(test_url_loader_factory_,
              "HTTP/1.1 206 Partial Content\r\nContent-Range: bytes 7-9/12\r\n",
              "wor");

  std::unique_ptr<NetworkFetcher> fetcher = factory_->Create();
  base::test::TestFuture<NetworkFetcher::ResumableDownloadResult> done;
  fetcher->DownloadToFileResumable(GURL(kTestUrl), PartPath(),
                                   /*initial_offset=*/7, base::DoNothing(),
                                   base::DoNothing(), done.GetCallback());
  const NetworkFetcher::ResumableDownloadResult result = done.Take();
  EXPECT_EQ(net::ERR_CONTENT_LENGTH_MISMATCH, result.net_error);
  EXPECT_EQ(3, result.content_size);
  EXPECT_FALSE(result.invalidate_partial_file);
  std::string contents;
  ASSERT_TRUE(base::ReadFileToString(PartPath(), &contents));
  EXPECT_EQ("prefix-wor", contents);
}

TEST_F(NetworkFetcherImplResumableTest, Long206FailsAndInvalidates) {
  ASSERT_TRUE(base::WriteFile(PartPath(), "prefix-"));
  AddResponse(test_url_loader_factory_,
              "HTTP/1.1 206 Partial Content\r\nContent-Range: bytes 7-9/10\r\n",
              "world");

  std::unique_ptr<NetworkFetcher> fetcher = factory_->Create();
  base::test::TestFuture<NetworkFetcher::ResumableDownloadResult> done;
  fetcher->DownloadToFileResumable(GURL(kTestUrl), PartPath(),
                                   /*initial_offset=*/7, base::DoNothing(),
                                   base::DoNothing(), done.GetCallback());
  const NetworkFetcher::ResumableDownloadResult result = done.Take();
  EXPECT_EQ(net::ERR_INVALID_RESPONSE, result.net_error);
  EXPECT_TRUE(result.invalidate_partial_file);
}

TEST_F(NetworkFetcherImplResumableTest,
       Range416WithMatchingContentRangeSucceeds) {
  ASSERT_TRUE(base::WriteFile(PartPath(), "prefix"));
  AddResponse(test_url_loader_factory_,
              "HTTP/1.1 416 Range Not Satisfiable\r\n"
              "Content-Range: bytes */6\r\n",
              "");

  std::unique_ptr<NetworkFetcher> fetcher = factory_->Create();
  base::test::TestFuture<NetworkFetcher::ResumableDownloadResult> done;
  fetcher->DownloadToFileResumable(GURL(kTestUrl), PartPath(),
                                   /*initial_offset=*/6, base::DoNothing(),
                                   base::DoNothing(), done.GetCallback());
  const NetworkFetcher::ResumableDownloadResult result = done.Take();
  EXPECT_EQ(net::OK, result.net_error);
  EXPECT_EQ(0, result.content_size);
  EXPECT_FALSE(result.invalidate_partial_file);
  std::string contents;
  ASSERT_TRUE(base::ReadFileToString(PartPath(), &contents));
  EXPECT_EQ("prefix", contents);
}

TEST_F(NetworkFetcherImplResumableTest,
       Range416WithMismatchedContentRangeInvalidates) {
  ASSERT_TRUE(base::WriteFile(PartPath(), "prefix"));
  std::unique_ptr<NetworkFetcher> fetcher = factory_->Create();

  AddResponse(test_url_loader_factory_,
              "HTTP/1.1 416 Range Not Satisfiable\r\n"
              "Content-Range: bytes */4\r\n",
              "");
  base::test::TestFuture<NetworkFetcher::ResumableDownloadResult> done;
  fetcher->DownloadToFileResumable(GURL(kTestUrl), PartPath(),
                                   /*initial_offset=*/6, base::DoNothing(),
                                   base::DoNothing(), done.GetCallback());
  const NetworkFetcher::ResumableDownloadResult result = done.Take();
  EXPECT_EQ(net::ERR_HTTP_RESPONSE_CODE_FAILURE, result.net_error);
  EXPECT_TRUE(result.invalidate_partial_file);
}

TEST_F(NetworkFetcherImplResumableTest,
       Range416WithMissingContentRangeInvalidates) {
  ASSERT_TRUE(base::WriteFile(PartPath(), "prefix"));
  std::unique_ptr<NetworkFetcher> fetcher = factory_->Create();

  AddResponse(test_url_loader_factory_,
              "HTTP/1.1 416 Range Not Satisfiable\r\n", "");
  base::test::TestFuture<NetworkFetcher::ResumableDownloadResult> done;
  fetcher->DownloadToFileResumable(GURL(kTestUrl), PartPath(),
                                   /*initial_offset=*/6, base::DoNothing(),
                                   base::DoNothing(), done.GetCallback());
  const NetworkFetcher::ResumableDownloadResult result = done.Take();
  EXPECT_EQ(net::ERR_HTTP_RESPONSE_CODE_FAILURE, result.net_error);
  EXPECT_TRUE(result.invalidate_partial_file);
}

TEST_F(NetworkFetcherImplResumableTest, NetworkErrorMidBodyKeepsPartialFile) {
  base::RunLoop progress_loop;
  base::test::TestFuture<NetworkFetcher::ResumableDownloadResult> done;
  static constexpr std::string_view kPartialBody = "partial-body";
  std::unique_ptr<NetworkFetcher> fetcher = factory_->Create();
  fetcher->DownloadToFileResumable(
      GURL(kTestUrl), PartPath(), /*initial_offset=*/0, base::DoNothing(),
      base::BindLambdaForTesting([&progress_loop](int64_t current) {
        if (current >= static_cast<int64_t>(kPartialBody.size())) {
          progress_loop.Quit();
        }
      }),
      done.GetCallback());

  mojo::ScopedDataPipeProducerHandle producer;
  ASSERT_NO_FATAL_FAILURE(SendStreamingHeaders(
      "HTTP/1.1 200 OK\r\n", /*content_length=*/64, producer));
  ASSERT_EQ(producer->WriteAllData(base::as_byte_span(kPartialBody)),
            MOJO_RESULT_OK);
  progress_loop.Run();

  producer.reset();
  network::TestURLLoaderFactory::PendingRequest* pending =
      test_url_loader_factory_.GetPendingRequest(0);
  ASSERT_TRUE(pending);
  pending->client->OnComplete(
      network::URLLoaderCompletionStatus(net::ERR_CONNECTION_RESET));

  const NetworkFetcher::ResumableDownloadResult result = done.Take();
  EXPECT_EQ(net::ERR_CONNECTION_RESET, result.net_error);
  EXPECT_EQ(static_cast<int64_t>(kPartialBody.size()), result.content_size);
  EXPECT_FALSE(result.invalidate_partial_file);
  std::string contents;
  ASSERT_TRUE(base::ReadFileToString(PartPath(), &contents));
  EXPECT_EQ(kPartialBody, contents);
}

TEST_F(NetworkFetcherImplResumableTest, OpenForAppendMissingFileInvalidates) {
  std::unique_ptr<NetworkFetcher> fetcher = factory_->Create();
  AddResponse(
      test_url_loader_factory_,
      "HTTP/1.1 206 Partial Content\r\nContent-Range: bytes 6-10/11\r\n",
      "world");
  base::test::TestFuture<NetworkFetcher::ResumableDownloadResult> done;
  fetcher->DownloadToFileResumable(GURL(kTestUrl), PartPath(),
                                   /*initial_offset=*/6, base::DoNothing(),
                                   base::DoNothing(), done.GetCallback());
  const NetworkFetcher::ResumableDownloadResult result = done.Take();
  EXPECT_EQ(net::ERR_FILE_NOT_FOUND, result.net_error);
  EXPECT_TRUE(result.invalidate_partial_file);
}

TEST_F(NetworkFetcherImplResumableTest, OpenForAppendWrongLengthInvalidates) {
  ASSERT_TRUE(base::WriteFile(PartPath(), "abc"));
  std::unique_ptr<NetworkFetcher> fetcher = factory_->Create();
  AddResponse(
      test_url_loader_factory_,
      "HTTP/1.1 206 Partial Content\r\nContent-Range: bytes 6-10/11\r\n",
      "world");
  base::test::TestFuture<NetworkFetcher::ResumableDownloadResult> done;
  fetcher->DownloadToFileResumable(GURL(kTestUrl), PartPath(),
                                   /*initial_offset=*/6, base::DoNothing(),
                                   base::DoNothing(), done.GetCallback());
  const NetworkFetcher::ResumableDownloadResult result = done.Take();
  EXPECT_EQ(net::ERR_INVALID_RESPONSE, result.net_error);
  EXPECT_TRUE(result.invalidate_partial_file);
}

TEST_F(NetworkFetcherImplResumableTest, CancelBeforeDataDeletesEmptyFile) {
  std::unique_ptr<NetworkFetcher> fetcher = factory_->Create();
  base::test::TestFuture<int, int64_t> response_started;
  base::test::TestFuture<NetworkFetcher::ResumableDownloadResult> done;
  base::OnceClosure cancel = fetcher->DownloadToFileResumable(
      GURL(kTestUrl), PartPath(), /*initial_offset=*/0,
      response_started.GetRepeatingCallback(), base::DoNothing(),
      done.GetCallback());

  mojo::ScopedDataPipeProducerHandle producer;
  ASSERT_NO_FATAL_FAILURE(SendStreamingHeaders(
      "HTTP/1.1 200 OK\r\n", /*content_length=*/-1, producer));
  EXPECT_EQ(200, response_started.Get<0>());

  std::move(cancel).Run();
  const NetworkFetcher::ResumableDownloadResult result = done.Take();
  EXPECT_EQ(net::ERR_ABORTED, result.net_error);
  EXPECT_EQ(0, result.content_size);
  EXPECT_FALSE(base::PathExists(PartPath()));
}

TEST_F(NetworkFetcherImplResumableTest,
       CancelBeforeDataOn200ResumeDeletesFile) {
  ASSERT_TRUE(base::WriteFile(PartPath(), "prefix"));
  std::unique_ptr<NetworkFetcher> fetcher = factory_->Create();
  base::test::TestFuture<int, int64_t> response_started;
  base::test::TestFuture<NetworkFetcher::ResumableDownloadResult> done;
  base::OnceClosure cancel = fetcher->DownloadToFileResumable(
      GURL(kTestUrl), PartPath(), /*initial_offset=*/6,
      response_started.GetRepeatingCallback(), base::DoNothing(),
      done.GetCallback());

  mojo::ScopedDataPipeProducerHandle producer;
  ASSERT_NO_FATAL_FAILURE(SendStreamingHeaders(
      "HTTP/1.1 200 OK\r\n", /*content_length=*/-1, producer));
  EXPECT_EQ(200, response_started.Get<0>());

  std::move(cancel).Run();
  const NetworkFetcher::ResumableDownloadResult result = done.Take();
  EXPECT_EQ(net::ERR_ABORTED, result.net_error);
  EXPECT_EQ(0, result.content_size);
  EXPECT_FALSE(base::PathExists(PartPath()));
}

TEST_F(NetworkFetcherImplResumableTest, AllowsEmpty200Response) {
  std::unique_ptr<NetworkFetcher> fetcher = factory_->Create();
  AddResponse(test_url_loader_factory_, "HTTP/1.1 200 OK\r\n", "");
  base::test::TestFuture<NetworkFetcher::ResumableDownloadResult> done;
  fetcher->DownloadToFileResumable(GURL(kTestUrl), PartPath(),
                                   /*initial_offset=*/0, base::DoNothing(),
                                   base::DoNothing(), done.GetCallback());

  const NetworkFetcher::ResumableDownloadResult result = done.Take();
  EXPECT_EQ(net::OK, result.net_error);
  EXPECT_EQ(0, result.content_size);
  EXPECT_TRUE(base::PathExists(PartPath()));
  std::string contents;
  ASSERT_TRUE(base::ReadFileToString(PartPath(), &contents));
  EXPECT_TRUE(contents.empty());
}

TEST_F(NetworkFetcherImplResumableTest, DestroyFetcherMidDownload) {
  base::RunLoop progress_loop;
  bool completed = false;
  std::unique_ptr<NetworkFetcher> fetcher = factory_->Create();
  fetcher->DownloadToFileResumable(
      GURL(kTestUrl), PartPath(), /*initial_offset=*/0, base::DoNothing(),
      base::BindLambdaForTesting([&progress_loop](int64_t current) {
        if (current >= 5) {
          progress_loop.Quit();
        }
      }),
      base::BindLambdaForTesting(
          [&completed](NetworkFetcher::ResumableDownloadResult) {
            completed = true;
          }));

  mojo::ScopedDataPipeProducerHandle producer;
  ASSERT_NO_FATAL_FAILURE(SendStreamingHeaders(
      "HTTP/1.1 200 OK\r\n", /*content_length=*/64, producer));
  ASSERT_EQ(
      producer->WriteAllData(base::as_byte_span(std::string_view("hello"))),
      MOJO_RESULT_OK);
  progress_loop.Run();

  fetcher.reset();
  task_environment_.RunUntilIdle();
  EXPECT_FALSE(completed);
  std::string contents;
  ASSERT_TRUE(base::ReadFileToString(PartPath(), &contents));
  EXPECT_EQ("hello", contents);
}

TEST_F(NetworkFetcherImplResumableTest,
       DestroyFetcherBeforeDataDeletesEmptyFile) {
  base::test::TestFuture<int, int64_t> response_started;
  bool completed = false;
  std::unique_ptr<NetworkFetcher> fetcher = factory_->Create();
  fetcher->DownloadToFileResumable(
      GURL(kTestUrl), PartPath(), /*initial_offset=*/0,
      response_started.GetRepeatingCallback(), base::DoNothing(),
      base::BindLambdaForTesting(
          [&completed](NetworkFetcher::ResumableDownloadResult) {
            completed = true;
          }));

  mojo::ScopedDataPipeProducerHandle producer;
  ASSERT_NO_FATAL_FAILURE(SendStreamingHeaders(
      "HTTP/1.1 200 OK\r\n", /*content_length=*/64, producer));
  EXPECT_EQ(200, response_started.Get<0>());

  fetcher.reset();
  task_environment_.RunUntilIdle();
  EXPECT_FALSE(completed);
  EXPECT_FALSE(base::PathExists(PartPath()));
}

TEST_F(NetworkFetcherImplResumableTest, CancelFromResponseStartedCallback) {
  AddResponse(test_url_loader_factory_, "HTTP/1.1 200 OK\r\n", "payload");
  base::test::TestFuture<NetworkFetcher::ResumableDownloadResult> done;
  base::OnceClosure cancel;
  std::unique_ptr<NetworkFetcher> fetcher = factory_->Create();
  cancel = fetcher->DownloadToFileResumable(
      GURL(kTestUrl), PartPath(), /*initial_offset=*/0,
      base::BindLambdaForTesting(
          [&cancel](int /*response_code*/, int64_t /*content_length*/) {
            if (cancel) {
              std::move(cancel).Run();
            }
          }),
      base::DoNothing(), done.GetCallback());

  EXPECT_EQ(net::ERR_ABORTED, done.Take().net_error);
}

TEST_F(NetworkFetcherImplResumableTest, CancelFromProgressCallback) {
  AddResponse(test_url_loader_factory_, "HTTP/1.1 200 OK\r\n", "payload");
  base::test::TestFuture<NetworkFetcher::ResumableDownloadResult> done;
  base::OnceClosure cancel;
  std::unique_ptr<NetworkFetcher> fetcher = factory_->Create();
  cancel = fetcher->DownloadToFileResumable(
      GURL(kTestUrl), PartPath(), /*initial_offset=*/0, base::DoNothing(),
      base::BindLambdaForTesting([&cancel](int64_t /*current*/) {
        if (cancel) {
          std::move(cancel).Run();
        }
      }),
      done.GetCallback());

  EXPECT_EQ(net::ERR_ABORTED, done.Take().net_error);
}

TEST_F(NetworkFetcherImplResumableTest,
       StaleCancelClosureDoesNotCancelNextDownload) {
  AddResponse(test_url_loader_factory_, "HTTP/1.1 200 OK\r\n", "first");
  std::unique_ptr<NetworkFetcher> fetcher = factory_->Create();
  base::test::TestFuture<NetworkFetcher::ResumableDownloadResult> first_done;
  base::OnceClosure first_cancel = fetcher->DownloadToFileResumable(
      GURL(kTestUrl), PartPath(), /*initial_offset=*/0, base::DoNothing(),
      base::DoNothing(), first_done.GetCallback());
  EXPECT_EQ(net::OK, first_done.Take().net_error);

  test_url_loader_factory_.ClearResponses();
  base::test::TestFuture<NetworkFetcher::ResumableDownloadResult> second_done;
  fetcher->DownloadToFileResumable(GURL(kTestUrl), PartPath(),
                                   /*initial_offset=*/0, base::DoNothing(),
                                   base::DoNothing(),
                                   second_done.GetCallback());
  std::move(first_cancel).Run();

  AddResponse(test_url_loader_factory_, "HTTP/1.1 200 OK\r\n", "second");
  const NetworkFetcher::ResumableDownloadResult second_result =
      second_done.Take();
  EXPECT_EQ(net::OK, second_result.net_error);
  std::string contents;
  ASSERT_TRUE(base::ReadFileToString(PartPath(), &contents));
  EXPECT_EQ("second", contents);
}

TEST_F(NetworkFetcherImplResumableTest,
       ResumableDownloadTimesOutWithoutResponse) {
  std::unique_ptr<NetworkFetcher> fetcher = factory_->Create();
  base::test::TestFuture<NetworkFetcher::ResumableDownloadResult> done;
  fetcher->DownloadToFileResumable(GURL(kTestUrl), PartPath(),
                                   /*initial_offset=*/0, base::DoNothing(),
                                   base::DoNothing(), done.GetCallback());
  test_url_loader_factory_.WaitForRequest(GURL(kTestUrl));

  task_environment_.FastForwardBy(
      NetworkFetcherImpl::kDownloadNoProgressTimeout - base::Seconds(1));
  EXPECT_FALSE(done.IsReady());

  task_environment_.FastForwardBy(base::Seconds(1));
  const NetworkFetcher::ResumableDownloadResult result = done.Take();
  EXPECT_EQ(net::ERR_TIMED_OUT, result.net_error);
  EXPECT_EQ(0, result.content_size);
  EXPECT_FALSE(result.invalidate_partial_file);
}

TEST_F(NetworkFetcherImplResumableTest,
       ResumableDownloadTimesOutAfterHeadersDeletesEmptyFile) {
  std::unique_ptr<NetworkFetcher> fetcher = factory_->Create();
  base::test::TestFuture<int, int64_t> response_started;
  base::test::TestFuture<NetworkFetcher::ResumableDownloadResult> done;
  fetcher->DownloadToFileResumable(GURL(kTestUrl), PartPath(),
                                   /*initial_offset=*/0,
                                   response_started.GetRepeatingCallback(),
                                   base::DoNothing(), done.GetCallback());

  task_environment_.FastForwardBy(base::Minutes(10));
  EXPECT_FALSE(done.IsReady());

  mojo::ScopedDataPipeProducerHandle producer;
  ASSERT_NO_FATAL_FAILURE(SendStreamingHeaders(
      "HTTP/1.1 200 OK\r\n", /*content_length=*/64, producer));
  EXPECT_EQ(200, response_started.Get<0>());

  task_environment_.FastForwardBy(
      NetworkFetcherImpl::kDownloadNoProgressTimeout - base::Seconds(1));
  EXPECT_FALSE(done.IsReady());

  task_environment_.FastForwardBy(base::Seconds(1));
  const NetworkFetcher::ResumableDownloadResult result = done.Take();
  EXPECT_EQ(net::ERR_TIMED_OUT, result.net_error);
  EXPECT_EQ(0, result.content_size);
  EXPECT_FALSE(base::PathExists(PartPath()));
}

TEST_F(NetworkFetcherImplResumableTest,
       ResumableDownloadTimesOutMidBodyKeepsPartialFile) {
  base::RunLoop progress_loop;
  base::test::TestFuture<NetworkFetcher::ResumableDownloadResult> done;
  static constexpr std::string_view kPartialBody = "partial-body";
  std::unique_ptr<NetworkFetcher> fetcher = factory_->Create();
  fetcher->DownloadToFileResumable(
      GURL(kTestUrl), PartPath(), /*initial_offset=*/0, base::DoNothing(),
      base::BindLambdaForTesting([&progress_loop](int64_t current) {
        if (current >= static_cast<int64_t>(kPartialBody.size())) {
          progress_loop.Quit();
        }
      }),
      done.GetCallback());

  mojo::ScopedDataPipeProducerHandle producer;
  ASSERT_NO_FATAL_FAILURE(SendStreamingHeaders(
      "HTTP/1.1 200 OK\r\n", /*content_length=*/64, producer));

  task_environment_.FastForwardBy(base::Minutes(10));
  EXPECT_FALSE(done.IsReady());

  ASSERT_EQ(producer->WriteAllData(base::as_byte_span(kPartialBody)),
            MOJO_RESULT_OK);
  progress_loop.Run();

  task_environment_.FastForwardBy(
      NetworkFetcherImpl::kDownloadNoProgressTimeout - base::Seconds(1));
  EXPECT_FALSE(done.IsReady());

  task_environment_.FastForwardBy(base::Seconds(1));
  const NetworkFetcher::ResumableDownloadResult result = done.Take();
  EXPECT_EQ(net::ERR_TIMED_OUT, result.net_error);
  EXPECT_EQ(static_cast<int64_t>(kPartialBody.size()), result.content_size);
  EXPECT_FALSE(result.invalidate_partial_file);

  std::string contents;
  ASSERT_TRUE(base::ReadFileToString(PartPath(), &contents));
  EXPECT_EQ(kPartialBody, contents);
}

TEST_F(NetworkFetcherImplResumableTest, Range416WithMissingFileInvalidates) {
  AddResponse(test_url_loader_factory_,
              "HTTP/1.1 416 Range Not Satisfiable\r\n"
              "Content-Range: bytes */6\r\n",
              "");

  std::unique_ptr<NetworkFetcher> fetcher = factory_->Create();
  base::test::TestFuture<NetworkFetcher::ResumableDownloadResult> done;
  fetcher->DownloadToFileResumable(GURL(kTestUrl), PartPath(),
                                   /*initial_offset=*/6, base::DoNothing(),
                                   base::DoNothing(), done.GetCallback());
  const NetworkFetcher::ResumableDownloadResult result = done.Take();
  EXPECT_EQ(net::ERR_FILE_NOT_FOUND, result.net_error);
  EXPECT_TRUE(result.invalidate_partial_file);
}

TEST_F(NetworkFetcherImplResumableTest,
       Range416WithWrongFileLengthInvalidates) {
  ASSERT_TRUE(base::WriteFile(PartPath(), "abc"));
  AddResponse(test_url_loader_factory_,
              "HTTP/1.1 416 Range Not Satisfiable\r\n"
              "Content-Range: bytes */6\r\n",
              "");

  std::unique_ptr<NetworkFetcher> fetcher = factory_->Create();
  base::test::TestFuture<NetworkFetcher::ResumableDownloadResult> done;
  fetcher->DownloadToFileResumable(GURL(kTestUrl), PartPath(),
                                   /*initial_offset=*/6, base::DoNothing(),
                                   base::DoNothing(), done.GetCallback());
  const NetworkFetcher::ResumableDownloadResult result = done.Take();
  EXPECT_EQ(net::ERR_INVALID_RESPONSE, result.net_error);
  EXPECT_TRUE(result.invalidate_partial_file);
}

TEST_F(NetworkFetcherImplResumableTest,
       Range416WithNonEmptyErrorBodyReportsZeroContentLength) {
  ASSERT_TRUE(base::WriteFile(PartPath(), "prefix"));
  AddResponse(test_url_loader_factory_,
              "HTTP/1.1 416 Range Not Satisfiable\r\n"
              "Content-Range: bytes */6\r\n",
              "error body from server");

  base::test::TestFuture<int, int64_t> response_started;
  base::test::TestFuture<NetworkFetcher::ResumableDownloadResult> done;
  std::unique_ptr<NetworkFetcher> fetcher = factory_->Create();
  fetcher->DownloadToFileResumable(GURL(kTestUrl), PartPath(),
                                   /*initial_offset=*/6,
                                   response_started.GetRepeatingCallback(),
                                   base::DoNothing(), done.GetCallback());
  EXPECT_EQ(416, response_started.Get<0>());
  EXPECT_EQ(0, response_started.Get<1>());

  const NetworkFetcher::ResumableDownloadResult result = done.Take();
  EXPECT_EQ(net::OK, result.net_error);
  EXPECT_EQ(0, result.content_size);
  EXPECT_FALSE(result.invalidate_partial_file);
  std::string contents;
  ASSERT_TRUE(base::ReadFileToString(PartPath(), &contents));
  EXPECT_EQ("prefix", contents);
}

TEST_F(NetworkFetcherImplResumableTest,
       Range416WhenInitialOffsetIsZeroInvalidates) {
  AddResponse(test_url_loader_factory_,
              "HTTP/1.1 416 Range Not Satisfiable\r\n"
              "Content-Range: bytes */0\r\n",
              "");

  std::unique_ptr<NetworkFetcher> fetcher = factory_->Create();
  base::test::TestFuture<NetworkFetcher::ResumableDownloadResult> done;
  fetcher->DownloadToFileResumable(GURL(kTestUrl), PartPath(),
                                   /*initial_offset=*/0, base::DoNothing(),
                                   base::DoNothing(), done.GetCallback());
  const NetworkFetcher::ResumableDownloadResult result = done.Take();
  EXPECT_EQ(net::ERR_HTTP_RESPONSE_CODE_FAILURE, result.net_error);
  EXPECT_TRUE(result.invalidate_partial_file);
}

TEST_F(NetworkFetcherImplResumableTest, DuplicateContentRangeOn416Invalidates) {
  ASSERT_TRUE(base::WriteFile(PartPath(), "prefix"));
  AddResponse(test_url_loader_factory_,
              "HTTP/1.1 416 Range Not Satisfiable\r\n"
              "Content-Range: bytes */6\r\n"
              "Content-Range: bytes */10\r\n",
              "");

  std::unique_ptr<NetworkFetcher> fetcher = factory_->Create();
  base::test::TestFuture<NetworkFetcher::ResumableDownloadResult> done;
  fetcher->DownloadToFileResumable(GURL(kTestUrl), PartPath(),
                                   /*initial_offset=*/6, base::DoNothing(),
                                   base::DoNothing(), done.GetCallback());
  const NetworkFetcher::ResumableDownloadResult result = done.Take();
  EXPECT_EQ(net::ERR_HTTP_RESPONSE_CODE_FAILURE, result.net_error);
  EXPECT_TRUE(result.invalidate_partial_file);
}

TEST_F(NetworkFetcherImplResumableTest, DuplicateContentRangeOn206Invalidates) {
  ASSERT_TRUE(base::WriteFile(PartPath(), "prefix-"));
  AddResponse(test_url_loader_factory_,
              "HTTP/1.1 206 Partial Content\r\n"
              "Content-Range: bytes 7-11/12\r\n"
              "Content-Range: bytes 7-10/11\r\n",
              "world");

  std::unique_ptr<NetworkFetcher> fetcher = factory_->Create();
  base::test::TestFuture<NetworkFetcher::ResumableDownloadResult> done;
  fetcher->DownloadToFileResumable(GURL(kTestUrl), PartPath(),
                                   /*initial_offset=*/7, base::DoNothing(),
                                   base::DoNothing(), done.GetCallback());
  const NetworkFetcher::ResumableDownloadResult result = done.Take();
  EXPECT_EQ(net::ERR_INVALID_RESPONSE, result.net_error);
  EXPECT_TRUE(result.invalidate_partial_file);
}

TEST_F(NetworkFetcherImplResumableTest,
       Mismatched206RangeLengthAndBodyInvalidates) {
  ASSERT_TRUE(base::WriteFile(PartPath(), "prefix-"));
  AddResponse(test_url_loader_factory_,
              "HTTP/1.1 206 Partial Content\r\n"
              "Content-Range: bytes 7-9/12\r\n",
              "world");

  std::unique_ptr<NetworkFetcher> fetcher = factory_->Create();
  base::test::TestFuture<NetworkFetcher::ResumableDownloadResult> done;
  fetcher->DownloadToFileResumable(GURL(kTestUrl), PartPath(),
                                   /*initial_offset=*/7, base::DoNothing(),
                                   base::DoNothing(), done.GetCallback());
  const NetworkFetcher::ResumableDownloadResult result = done.Take();
  EXPECT_EQ(net::ERR_INVALID_RESPONSE, result.net_error);
  EXPECT_TRUE(result.invalidate_partial_file);
}

TEST_F(NetworkFetcherImplResumableTest,
       Oversized206StreamExceedingRangeLengthInvalidates) {
  ASSERT_TRUE(base::WriteFile(PartPath(), "prefix-"));
  base::test::TestFuture<NetworkFetcher::ResumableDownloadResult> done;
  std::unique_ptr<NetworkFetcher> fetcher = factory_->Create();
  fetcher->DownloadToFileResumable(GURL(kTestUrl), PartPath(),
                                   /*initial_offset=*/7, base::DoNothing(),
                                   base::DoNothing(), done.GetCallback());

  mojo::ScopedDataPipeProducerHandle producer;
  ASSERT_NO_FATAL_FAILURE(
      SendStreamingHeaders("HTTP/1.1 206 Partial Content\r\n"
                           "Content-Range: bytes 7-9/12\r\n",
                           /*content_length=*/-1, producer));
  ASSERT_EQ(
      producer->WriteAllData(base::as_byte_span(std::string_view("world"))),
      MOJO_RESULT_OK);

  const NetworkFetcher::ResumableDownloadResult result = done.Take();
  EXPECT_EQ(net::ERR_INVALID_RESPONSE, result.net_error);
  EXPECT_TRUE(result.invalidate_partial_file);
}

TEST_F(NetworkFetcherImplResumableTest,
       Partial206WithNonIdentityContentEncodingInvalidates) {
  ASSERT_TRUE(base::WriteFile(PartPath(), "prefix-"));
  AddResponse(test_url_loader_factory_,
              "HTTP/1.1 206 Partial Content\r\n"
              "Content-Range: bytes 7-11/12\r\n"
              "Content-Encoding: gzip\r\n",
              "world");

  std::unique_ptr<NetworkFetcher> fetcher = factory_->Create();
  base::test::TestFuture<NetworkFetcher::ResumableDownloadResult> done;
  fetcher->DownloadToFileResumable(GURL(kTestUrl), PartPath(),
                                   /*initial_offset=*/7, base::DoNothing(),
                                   base::DoNothing(), done.GetCallback());
  const NetworkFetcher::ResumableDownloadResult result = done.Take();
  EXPECT_EQ(net::ERR_INVALID_RESPONSE, result.net_error);
  EXPECT_TRUE(result.invalidate_partial_file);
}

TEST_F(NetworkFetcherImplResumableTest,
       DestroyFetcherInResponseStartedCallback) {
  AddResponse(test_url_loader_factory_, "HTTP/1.1 200 OK\r\n", "payload");
  base::RunLoop loop;
  bool completed = false;
  std::unique_ptr<NetworkFetcher> fetcher = factory_->Create();
  fetcher->DownloadToFileResumable(
      GURL(kTestUrl), PartPath(), /*initial_offset=*/0,
      base::BindLambdaForTesting(
          [&fetcher, &loop](int /*response_code*/, int64_t /*content_length*/) {
            fetcher.reset();
            loop.Quit();
          }),
      base::DoNothing(),
      base::BindLambdaForTesting(
          [&completed](NetworkFetcher::ResumableDownloadResult) {
            completed = true;
          }));

  loop.Run();
  task_environment_.RunUntilIdle();
  EXPECT_FALSE(fetcher);
  EXPECT_FALSE(completed);
  EXPECT_FALSE(base::PathExists(PartPath()));
}

TEST_F(NetworkFetcherImplResumableTest, DestroyFetcherInProgressCallback) {
  AddResponse(test_url_loader_factory_, "HTTP/1.1 200 OK\r\n", "payload");
  base::RunLoop loop;
  bool completed = false;
  std::unique_ptr<NetworkFetcher> fetcher = factory_->Create();
  fetcher->DownloadToFileResumable(
      GURL(kTestUrl), PartPath(), /*initial_offset=*/0, base::DoNothing(),
      base::BindLambdaForTesting([&fetcher, &loop](int64_t /*current*/) {
        fetcher.reset();
        loop.Quit();
      }),
      base::BindLambdaForTesting(
          [&completed](NetworkFetcher::ResumableDownloadResult) {
            completed = true;
          }));

  loop.Run();
  task_environment_.RunUntilIdle();
  EXPECT_FALSE(fetcher);
  EXPECT_FALSE(completed);
}

TEST_F(NetworkFetcherImplResumableTest,
       DestroyFetcherAndStartNextDownloadInCompleteCallback) {
  AddResponse(test_url_loader_factory_, "HTTP/1.1 200 OK\r\n", "first");
  base::test::TestFuture<NetworkFetcher::ResumableDownloadResult> second_done;
  std::unique_ptr<NetworkFetcher> fetcher = factory_->Create();
  fetcher->DownloadToFileResumable(
      GURL(kTestUrl), PartPath(), /*initial_offset=*/0, base::DoNothing(),
      base::DoNothing(),
      base::BindLambdaForTesting(
          [&fetcher, &second_done,
           this](NetworkFetcher::ResumableDownloadResult first_result) {
            EXPECT_EQ(net::OK, first_result.net_error);
            test_url_loader_factory_.ClearResponses();
            AddResponse(test_url_loader_factory_, "HTTP/1.1 200 OK\r\n",
                        "second");
            fetcher->DownloadToFileResumable(
                GURL(kTestUrl), PartPath(), /*initial_offset=*/0,
                base::DoNothing(), base::DoNothing(),
                second_done.GetCallback());
          }));

  EXPECT_EQ(net::OK, second_done.Take().net_error);
  std::string contents;
  ASSERT_TRUE(base::ReadFileToString(PartPath(), &contents));
  EXPECT_EQ("second", contents);

  // Also verify destroying `fetcher` directly from `complete_callback` is safe.
  base::RunLoop destroy_loop;
  fetcher->DownloadToFileResumable(
      GURL(kTestUrl), PartPath(), /*initial_offset=*/0, base::DoNothing(),
      base::DoNothing(),
      base::BindLambdaForTesting(
          [&fetcher,
           &destroy_loop](NetworkFetcher::ResumableDownloadResult result) {
            EXPECT_EQ(net::OK, result.net_error);
            fetcher.reset();
            destroy_loop.Quit();
          }));
  destroy_loop.Run();
  EXPECT_FALSE(fetcher);
}

}  // namespace
}  // namespace update_client
