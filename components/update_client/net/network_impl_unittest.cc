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
#include "base/memory/scoped_refptr.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "base/time/time.h"
#include "mojo/public/cpp/system/data_pipe.h"
#include "net/base/net_errors.h"
#include "net/http/http_status_code.h"
#include "services/network/public/cpp/weak_wrapper_shared_url_loader_factory.h"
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

}  // namespace
}  // namespace update_client
