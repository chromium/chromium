// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/common/service_worker/race_network_request_url_loader_client.h"

#include "base/containers/span.h"
#include "base/functional/callback_helpers.h"
#include "base/location.h"
#include "base/run_loop.h"
#include "base/strings/string_view_util.h"
#include "base/task/sequenced_task_runner.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "content/common/features.h"
#include "content/common/service_worker/race_network_request_write_buffer_manager.h"
#include "content/public/common/content_features.h"
#include "mojo/public/cpp/system/data_pipe.h"
#include "mojo/public/cpp/system/simple_watcher.h"
#include "net/base/load_timing_internal_info.h"
#include "net/base/net_errors.h"
#include "net/ssl/ssl_info.h"
#include "net/url_request/redirect_info.h"
#include "services/network/public/cpp/loading_params.h"
#include "services/network/public/cpp/resource_request.h"
#include "services/network/public/mojom/load_timing_internal_info.mojom.h"
#include "services/network/public/mojom/ssl_info.mojom.h"
#include "services/network/public/mojom/url_loader.mojom.h"
#include "services/network/test/test_utils.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace content {
namespace {
MojoResult CreateDataPipe(mojo::ScopedDataPipeProducerHandle& producer_handle,
                          mojo::ScopedDataPipeConsumerHandle& consumer_handle) {
  MojoCreateDataPipeOptions options;

  options.struct_size = sizeof(MojoCreateDataPipeOptions);
  options.flags = MOJO_CREATE_DATA_PIPE_FLAG_NONE;
  options.element_num_bytes = 1;
  options.capacity_num_bytes = network::GetDataPipeDefaultAllocationSize();

  return mojo::CreateDataPipe(&options, producer_handle, consumer_handle);
}

std::unique_ptr<network::ResourceRequest> CreateRequest() {
  std::unique_ptr<network::ResourceRequest> request =
      std::make_unique<network::ResourceRequest>();
  request->url = GURL("https://example.com/");
  request->method = "GET";
  request->mode = network::mojom::RequestMode::kNavigate;
  request->credentials_mode = network::mojom::CredentialsMode::kInclude;
  request->redirect_mode = network::mojom::RedirectMode::kManual;
  request->destination = network::mojom::RequestDestination::kDocument;
  return request;
}

enum class State {
  kWaiting,
  kChunkReceived,
  kAllChunkReceived,
};

}  // namespace

using OnCommitResponseCallback = base::OnceCallback<void(
    const network::mojom::URLResponseHeadPtr& response_head,
    mojo::ScopedDataPipeConsumerHandle body)>;
using OnCompletedCallback =
    base::OnceCallback<void(int error_code, const char* reason)>;

class MockServiceWorkerResourceLoader : public ServiceWorkerResourceLoader {
 public:
  bool IsMainResourceLoader() override { return true; }
  void CommitResponseBody(
      const network::mojom::URLResponseHeadPtr& response_head,
      mojo::ScopedDataPipeConsumerHandle response_body,
      std::optional<mojo_base::BigBuffer> cached_metadata) override {
    committed_response_head_ = response_head->Clone();
    if (on_commit_response_) {
      std::move(on_commit_response_)
          .Run(response_head, std::move(response_body));
    }
  }
  void CommitEmptyResponseAndComplete() override {}
  using ServiceWorkerResourceLoader::CommitCompleted;
  void CommitCompleted(int error_code,
                       const char* reason,
                       std::optional<network::mojom::BlockedByResponseReason>
                           blocked_by_response_reason) override {
    std::move(on_commit_completed_).Run(error_code, reason);
  }
  void HandleRedirect(
      const net::RedirectInfo& redirect_info,
      const network::mojom::URLResponseHeadPtr& response_head) override {
    received_redirect_info_ = redirect_info;
    received_redirect_head_ = response_head.Clone();
  }

  const std::optional<net::RedirectInfo>& received_redirect_info() const {
    return received_redirect_info_;
  }

  const network::mojom::URLResponseHeadPtr& received_redirect_head() const {
    return received_redirect_head_;
  }

  const network::mojom::URLResponseHeadPtr& committed_response_head() const {
    return committed_response_head_;
  }

  base::WeakPtr<MockServiceWorkerResourceLoader> GetWeakPtr() {
    return weak_factory_.GetWeakPtr();
  }

  void SetOnCommitResponseCallback(OnCommitResponseCallback callback) {
    on_commit_response_ = std::move(callback);
  }

  void SetOnCompletedCallback(OnCompletedCallback callback) {
    on_commit_completed_ = std::move(callback);
  }

 private:
  network::mojom::URLResponseHeadPtr committed_response_head_;
  network::mojom::URLResponseHeadPtr received_redirect_head_;
  OnCommitResponseCallback on_commit_response_;
  OnCompletedCallback on_commit_completed_;
  std::optional<net::RedirectInfo> received_redirect_info_;
  base::WeakPtrFactory<MockServiceWorkerResourceLoader> weak_factory_{this};
};

// This class acts as end points of data pipe consumers, for both
// RaceNetworkRequest and the fetch handler.
// Watches body data as a data pipe consumer handle from the test response. If
// the data pipe is readable, read the chunk of data which is currently in the
// data pipe, and store it into |chunk_| to confirm if the actual received data
// is expected one.
// This class also manages the data transfer status in |state_|, which indicates
// the current progress during the data transfer process.
class ResponseBodyDataPipeReader {
 public:
  void WatchResponseBody(
      const network::mojom::URLResponseHeadPtr& response_head,
      mojo::ScopedDataPipeConsumerHandle body) {
    body_watcher_ = std::make_unique<mojo::SimpleWatcher>(
        FROM_HERE, mojo::SimpleWatcher::ArmingPolicy::MANUAL,
        base::SequencedTaskRunner::GetCurrentDefault());
    body_ = std::move(body);
    body_watcher_->Watch(
        body_.get(),
        MOJO_HANDLE_SIGNAL_READABLE | MOJO_HANDLE_SIGNAL_PEER_CLOSED,
        base::BindRepeating(&ResponseBodyDataPipeReader::OnReadlable,
                            base::Unretained(this)));
    body_watcher_->ArmOrNotify();
  }

  void OnReadlable(MojoResult) {
    // If the current |state_| is not the status waiting for new chunk, recall
    // the function until |state_| has changed.
    if (state_ != State::kWaiting) {
      body_watcher_->ArmOrNotify();
      return;
    }
    base::span<const uint8_t> buffer;
    MojoResult result =
        body_->BeginReadData(MOJO_BEGIN_READ_DATA_FLAG_NONE, buffer);
    switch (result) {
      case MOJO_RESULT_OK:
        chunk_ = std::string(base::as_string_view(buffer));
        state_ = State::kChunkReceived;
        break;
      case MOJO_RESULT_FAILED_PRECONDITION:
        // Signal for data transfer completion.
        state_ = State::kAllChunkReceived;
        body_watcher_->Cancel();
        break;
      default:
        break;
    }
    if (quit_closure_) {
      std::move(quit_closure_).Run();
    }
  }

  std::string ConsumeChunk() {
    const std::string chunk = chunk_;
    EXPECT_EQ(body_->EndReadData(chunk_.size()), MOJO_RESULT_OK);
    chunk_ = "";

    return chunk;
  }

  State state() { return state_; }

  void RunUntilStateChange(bool resume_state) {
    if (resume_state) {
      state_ = State::kWaiting;
      body_watcher_->ArmOrNotify();
    }
    if (state_ != State::kWaiting) {
      return;
    }
    base::RunLoop run_loop;
    quit_closure_ = run_loop.QuitClosure();
    run_loop.Run();
  }

  void AbortBodyConsumerHandle() { body_.reset(); }

  bool IsDisconnected() {
    return body_->EndReadData(chunk_.size()) == MOJO_RESULT_FAILED_PRECONDITION;
  }

 private:
  std::unique_ptr<mojo::SimpleWatcher> body_watcher_;
  mojo::ScopedDataPipeConsumerHandle body_;
  std::string chunk_;
  State state_ = State::kWaiting;
  base::OnceClosure quit_closure_;
};

class URLLoaderClientForFetchHandler : public network::mojom::URLLoaderClient,
                                       public ResponseBodyDataPipeReader {
 public:
  void Bind(mojo::PendingRemote<network::mojom::URLLoaderClient>* remote) {
    receiver_.Bind(remote->InitWithNewPipeAndPassReceiver());
  }

  // network::mojom::URLLoaderClient overrides:
  void OnReceiveEarlyHints(network::mojom::EarlyHintsPtr early_hints) override {
  }
  void OnReceiveResponse(
      network::mojom::URLResponseHeadPtr head,
      mojo::ScopedDataPipeConsumerHandle body,
      std::optional<mojo_base::BigBuffer> cached_metadata) override {
    received_response_head_ = head->Clone();
    if (on_receive_response_callback_) {
      std::move(on_receive_response_callback_).Run();
    }
    WatchResponseBody(head, std::move(body));
  }
  void OnReceiveRedirect(const net::RedirectInfo& redirect_info,
                         network::mojom::URLResponseHeadPtr head) override {
    received_redirect_info_ = redirect_info;
    received_redirect_head_ = head->Clone();
    if (on_receive_redirect_callback_) {
      std::move(on_receive_redirect_callback_).Run();
    }
  }
  void OnUploadProgress(int64_t current_position,
                        int64_t total_size,
                        base::OnceCallback<void()> callback) override {}
  void OnTransferSizeUpdated(int32_t transfer_size_diff) override {}
  void OnComplete(const network::URLLoaderCompletionStatus& status) override {}

  void SetOnReceiveResponseCallback(base::OnceClosure callback) {
    on_receive_response_callback_ = std::move(callback);
  }

  void SetOnReceiveRedirectCallback(base::OnceClosure callback) {
    on_receive_redirect_callback_ = std::move(callback);
  }

  const std::optional<net::RedirectInfo>& received_redirect_info() const {
    return received_redirect_info_;
  }

  const network::mojom::URLResponseHeadPtr& received_response_head() const {
    return received_response_head_;
  }

  const network::mojom::URLResponseHeadPtr& received_redirect_head() const {
    return received_redirect_head_;
  }

 private:
  mojo::Receiver<network::mojom::URLLoaderClient> receiver_{this};
  std::optional<net::RedirectInfo> received_redirect_info_;
  network::mojom::URLResponseHeadPtr received_response_head_;
  network::mojom::URLResponseHeadPtr received_redirect_head_;
  base::OnceClosure on_receive_response_callback_;
  base::OnceClosure on_receive_redirect_callback_;
};

class ServiceWorkerRaceNetworkRequestURLLoaderClientTest
    : public testing::Test,
      public ResponseBodyDataPipeReader {
 public:
  ServiceWorkerRaceNetworkRequestURLLoaderClientTest()
      : owner_(std::make_unique<MockServiceWorkerResourceLoader>()),
        client_for_fetch_handler_(
            std::make_unique<URLLoaderClientForFetchHandler>()) {}

  // Write test data into the data pipe as a mock response. And this method
  // calls |client_|'s OnReceiveResponse(), which will trigger the relay of data
  // chunks in ServiceWorkerRaceNetworkRequestURLLoaderClient.
  void WriteData(const std::string& expected_body) {
    size_t actually_written_bytes = 0;
    MojoResult result =
        producer_->WriteData(base::as_byte_span(expected_body),
                             MOJO_WRITE_DATA_FLAG_NONE, actually_written_bytes);
    ASSERT_EQ(result, MOJO_RESULT_OK);
    network::mojom::URLResponseHeadPtr head(
        network::CreateURLResponseHead(net::HTTP_OK));
    client_->OnReceiveResponse(std::move(head), std::move(consumer_),
                               std::nullopt);
    producer_.reset();
  }

  // Tells |clients_| to the completion of the response.
  void CompleteResponse(const net::Error& error_code) {
    const network::URLLoaderCompletionStatus status(error_code);
    client_->OnComplete(status);
  }

  MockServiceWorkerResourceLoader* owner() { return owner_.get(); }

  void CloseConnection() { producer_.reset(); }

  URLLoaderClientForFetchHandler* client_for_fetch_handler() {
    return client_for_fetch_handler_.get();
  }

  ServiceWorkerRaceNetworkRequestURLLoaderClient* client() {
    return client_.get();
  }

  mojo::ScopedDataPipeConsumerHandle ReleaseConsumerHandle() {
    return std::move(consumer_);
  }

 protected:
  void SetUp() override {
    ASSERT_EQ(CreateDataPipe(producer_, consumer_), MOJO_RESULT_OK);
  }

  void SetUpURLLoaderClient(uint32_t data_pipe_capacity_num_bytes) {
    RaceNetworkRequestWriteBufferManager::SetDataPipeCapacityBytesForTesting(
        data_pipe_capacity_num_bytes);
    mojo::PendingRemote<network::mojom::URLLoaderClient> forwarding_client;
    client_for_fetch_handler_->Bind(&forwarding_client);
    client_ = std::make_unique<ServiceWorkerRaceNetworkRequestURLLoaderClient>(
        CreateRequest()->url, owner_->GetWeakPtr(),
        std::move(forwarding_client), base::DoNothing());
    EXPECT_EQ(
        client_->state(),
        ServiceWorkerRaceNetworkRequestURLLoaderClient::State::kWaitForBody);
    mojo::PendingRemote<network::mojom::URLLoaderClient> client_to_pass;
    client_->Bind(&client_to_pass);
  }

  void SetOnCommitResponseCallback(OnCommitResponseCallback callback) {
    owner_->SetOnCommitResponseCallback(std::move(callback));
  }

  void SetOnCompletedCallback(OnCompletedCallback callback) {
    owner_->SetOnCompletedCallback(std::move(callback));
  }

  ServiceWorkerRaceNetworkRequestURLLoaderClient::State client_state() {
    return client_->state();
  }

 private:
  base::test::SingleThreadTaskEnvironment task_environment_;
  mojo::ScopedDataPipeProducerHandle producer_;
  mojo::ScopedDataPipeConsumerHandle consumer_;
  std::unique_ptr<MockServiceWorkerResourceLoader> owner_;
  std::unique_ptr<ServiceWorkerRaceNetworkRequestURLLoaderClient> client_;
  std::unique_ptr<URLLoaderClientForFetchHandler> client_for_fetch_handler_;
};

TEST_F(ServiceWorkerRaceNetworkRequestURLLoaderClientTest, Basic) {
  SetUpURLLoaderClient(network::GetDataPipeDefaultAllocationSize());

  const std::string kExpectedBody = "abc";

  base::RunLoop run_loop;
  SetOnCommitResponseCallback(base::BindOnce(
      [](std::string expected_body,
         const network::mojom::URLResponseHeadPtr& response_head,
         mojo::ScopedDataPipeConsumerHandle body) {
        base::span<const uint8_t> buffer;
        base::RunLoop().RunUntilIdle();
        MojoResult result =
            body->BeginReadData(MOJO_BEGIN_READ_DATA_FLAG_NONE, buffer);
        ASSERT_EQ(result, MOJO_RESULT_OK);
        EXPECT_EQ(base::as_string_view(buffer), expected_body);
        result = body->EndReadData(buffer.size());
        ASSERT_EQ(result, MOJO_RESULT_OK);
      },
      kExpectedBody));
  SetOnCompletedCallback(base::BindOnce(
      [](base::OnceClosure done,
         scoped_refptr<base::SequencedTaskRunner> task_runner, int error_code,
         const char* reason) {
        EXPECT_EQ(error_code, net::OK);
        task_runner->PostTask(FROM_HERE, std::move(done));
      },
      run_loop.QuitClosure(), base::SequencedTaskRunner::GetCurrentDefault()));

  WriteData(kExpectedBody);
  CompleteResponse(net::OK);
  run_loop.Run();

  // Check the response for fetch handler
  client_for_fetch_handler()->RunUntilStateChange(/*resume_state=*/false);
  EXPECT_EQ(client_for_fetch_handler()->ConsumeChunk(), kExpectedBody);
}

TEST_F(ServiceWorkerRaceNetworkRequestURLLoaderClientTest,
       LargeDataOverBufferSize) {
  const uint32_t data_pipe_capacity_num_bytes = 8;
  SetUpURLLoaderClient(data_pipe_capacity_num_bytes);

  // Expected input size should be larger than the data pipe size.
  const std::string kExpectedBody = "abcdefghijklmnop";
  ASSERT_GT(kExpectedBody.size(), data_pipe_capacity_num_bytes);

  // Set the callback for OnCommitResponse. This callback start watching the
  // response body data pipe.
  SetOnCommitResponseCallback(base::BindOnce(
      &ServiceWorkerRaceNetworkRequestURLLoaderClientTest::WatchResponseBody,
      base::Unretained(this)));

  // Set the callback for the commit completion.
  SetOnCompletedCallback(base::BindOnce([](int error_code, const char* reason) {
    EXPECT_EQ(error_code, net::OK);
  }));

  WriteData(kExpectedBody);
  CompleteResponse(net::OK);

  // Waiting for the first data chunk is received. The first chunk is the
  // fragment of the expected input, which is splitted per the data pipe size.
  const std::string first_chunk =
      kExpectedBody.substr(0, data_pipe_capacity_num_bytes);
  RunUntilStateChange(/*resume_state=*/false);
  EXPECT_EQ(state(), State::kChunkReceived);
  EXPECT_EQ(ConsumeChunk(), first_chunk);

  // Check the client for fetch handler side.
  client_for_fetch_handler()->RunUntilStateChange(/*resume_state=*/false);
  EXPECT_EQ(client_for_fetch_handler()->ConsumeChunk(), first_chunk);

  // Waiting for the second data chunk is received. The second chunk is the rest
  // of the expected input.
  const std::string second_chunk = kExpectedBody.substr(
      data_pipe_capacity_num_bytes, data_pipe_capacity_num_bytes);
  RunUntilStateChange(/*resume_state=*/true);
  EXPECT_EQ(state(), State::kChunkReceived);
  EXPECT_EQ(ConsumeChunk(), second_chunk);

  // Check the client for fetch handler side.
  client_for_fetch_handler()->RunUntilStateChange(/*resume_state=*/true);
  EXPECT_EQ(client_for_fetch_handler()->ConsumeChunk(), second_chunk);

  // Waiting for the data pipe to receive the completion signal.
  RunUntilStateChange(/*resume_state=*/true);
  EXPECT_EQ(state(), State::kAllChunkReceived);
  client_for_fetch_handler()->RunUntilStateChange(/*resume_state=*/true);
  EXPECT_EQ(client_for_fetch_handler()->state(), State::kAllChunkReceived);
}

TEST_F(ServiceWorkerRaceNetworkRequestURLLoaderClientTest,
       LargeDataOverBufferSize_SlowConsuming) {
  const uint32_t data_pipe_capacity_num_bytes = 8;
  SetUpURLLoaderClient(data_pipe_capacity_num_bytes);

  // Expected input size should be larger than the data pipe size.
  const std::string kExpectedBody = "abcdefghijklmnop";
  ASSERT_GT(kExpectedBody.size(), data_pipe_capacity_num_bytes);

  // Set the callback for OnCommitResponse. This callback start watching the
  // response body data pipe.
  SetOnCommitResponseCallback(base::BindOnce(
      &ServiceWorkerRaceNetworkRequestURLLoaderClientTest::WatchResponseBody,
      base::Unretained(this)));

  // Set the callback for the commit completion.
  SetOnCompletedCallback(base::BindOnce([](int error_code, const char* reason) {
    EXPECT_EQ(error_code, net::OK);
  }));

  WriteData(kExpectedBody);
  CompleteResponse(net::OK);

  // Waiting for the first data chunk is received. The first chunk is the
  // fragment of the expected input, which is splitted per the data pipe size.
  const std::string first_chunk =
      kExpectedBody.substr(0, data_pipe_capacity_num_bytes);
  RunUntilStateChange(/*resume_state=*/false);
  EXPECT_EQ(state(), State::kChunkReceived);
  EXPECT_EQ(ConsumeChunk(), first_chunk);

  // The response body processing is sequential, starting from the network
  // request side. So the client for fetch handler is not notified for the data
  // chunk reception yet.
  EXPECT_EQ(client_for_fetch_handler()->state(), State::kWaiting);

  // Consume all data for the network request side.
  const std::string second_chunk = kExpectedBody.substr(
      data_pipe_capacity_num_bytes, data_pipe_capacity_num_bytes);
  RunUntilStateChange(/*resume_state=*/true);
  EXPECT_EQ(state(), State::kChunkReceived);
  EXPECT_EQ(ConsumeChunk(), second_chunk);
  RunUntilStateChange(/*resume_state=*/true);
  EXPECT_EQ(state(), State::kAllChunkReceived);

  // Once all data is consumed for the network request side, the fetch handler
  // side is notified for the data chunk reception.
  client_for_fetch_handler()->RunUntilStateChange(/*resume_state=*/false);
  EXPECT_EQ(client_for_fetch_handler()->state(), State::kChunkReceived);
  EXPECT_EQ(client_for_fetch_handler()->ConsumeChunk(), first_chunk);
  client_for_fetch_handler()->RunUntilStateChange(/*resume_state=*/true);
  EXPECT_EQ(client_for_fetch_handler()->ConsumeChunk(), second_chunk);
  client_for_fetch_handler()->RunUntilStateChange(/*resume_state=*/true);
  EXPECT_EQ(client_for_fetch_handler()->state(), State::kAllChunkReceived);
}

TEST_F(ServiceWorkerRaceNetworkRequestURLLoaderClientTest,
       DataPipeDisconnected) {
  const uint32_t data_pipe_capacity_num_bytes = 8;
  SetUpURLLoaderClient(data_pipe_capacity_num_bytes);

  // Expected input size should be larger than the data pipe size.
  const std::string kExpectedBody = "abcdefghijklmnopqrstu";
  ASSERT_GT(kExpectedBody.size(), data_pipe_capacity_num_bytes);

  // Set the callback for OnCommitResponse. This callback start watching the
  // response body data pipe.
  SetOnCommitResponseCallback(base::BindOnce(
      &ServiceWorkerRaceNetworkRequestURLLoaderClientTest::WatchResponseBody,
      base::Unretained(this)));

  // Set the callback for the commit completion.
  SetOnCompletedCallback(base::BindOnce([](int error_code, const char* reason) {
    EXPECT_EQ(error_code, net::OK);
  }));

  WriteData(kExpectedBody);
  CompleteResponse(net::OK);

  // Waiting for the first data chunk is received.
  RunUntilStateChange(/*resume_state=*/false);
  EXPECT_EQ(state(), State::kChunkReceived);

  // Abort the consumer handle after the first data chunk has arrived.
  AbortBodyConsumerHandle();

  // Once the data pipe for RaceNetworkRequest is closed, the clone for the
  // network request finishes, allowing the second clone for the fetch handler
  // to proceed and receive the response data.
  client_for_fetch_handler()->RunUntilStateChange(/*resume_state=*/false);
  EXPECT_EQ(client_for_fetch_handler()->state(), State::kChunkReceived);
}

TEST_F(ServiceWorkerRaceNetworkRequestURLLoaderClientTest,
       DataPipeDisconnected_FetchHandler) {
  const uint32_t data_pipe_capacity_num_bytes = 8;
  SetUpURLLoaderClient(data_pipe_capacity_num_bytes);

  // Expected input size should be larger than the data pipe size.
  const std::string kExpectedBody = "abcdefghijklmnop";
  ASSERT_GT(kExpectedBody.size(), data_pipe_capacity_num_bytes);

  // Set the callback for OnCommitResponse. This callback start watching the
  // response body data pipe.
  SetOnCommitResponseCallback(base::BindOnce(
      &ServiceWorkerRaceNetworkRequestURLLoaderClientTest::WatchResponseBody,
      base::Unretained(this)));

  // Set the callback for the commit completion.
  SetOnCompletedCallback(base::BindOnce([](int error_code, const char* reason) {
    EXPECT_EQ(error_code, net::OK);
  }));

  WriteData(kExpectedBody);
  CompleteResponse(net::OK);

  // In the sequential case, the network side must be processed first.
  RunUntilStateChange(/*resume_state=*/false);
  EXPECT_EQ(state(), State::kChunkReceived);
  ConsumeChunk();
  RunUntilStateChange(/*resume_state=*/true);
  EXPECT_EQ(state(), State::kChunkReceived);
  ConsumeChunk();
  RunUntilStateChange(/*resume_state=*/true);
  EXPECT_EQ(state(), State::kAllChunkReceived);

  // Now the fetch handler side should receive the data.
  client_for_fetch_handler()->RunUntilStateChange(/*resume_state=*/false);
  EXPECT_EQ(client_for_fetch_handler()->state(), State::kChunkReceived);

  // Abort the consumer handle after the first data chunk has arrived.
  client_for_fetch_handler()->AbortBodyConsumerHandle();

  // Once the data pipe for fetch handler is closed, the network side
  // is already finished.
  EXPECT_EQ(state(), State::kAllChunkReceived);
}

TEST_F(ServiceWorkerRaceNetworkRequestURLLoaderClientTest,
       NetworkError_AfterInitialResponse) {
  const uint32_t data_pipe_capacity_num_bytes = 8;
  SetUpURLLoaderClient(data_pipe_capacity_num_bytes);

  const std::string kExpectedBody = "abcdefghijklmnopqrstu";
  ASSERT_GT(kExpectedBody.size(), data_pipe_capacity_num_bytes);

  // Set the callback for the commit completion.
  SetOnCompletedCallback(base::BindOnce([](int error_code, const char* reason) {
    EXPECT_EQ(error_code, net::ERR_FAILED);
  }));

  // Set a dummy callback for OnCommitResponse as it's triggered by
  // OnReceiveResponse in the performance improvement mode.
  SetOnCommitResponseCallback(base::BindOnce(
      [](const network::mojom::URLResponseHeadPtr& response_head,
         mojo::ScopedDataPipeConsumerHandle body) {}));

  // |client_| receives the response.
  WriteData(kExpectedBody);

  // In the performance improvement mode, the client state moves to
  // kResponseCommitted (or kDataTransferStarted depending on the flow)
  // because CommitResponse() is called within OnReceiveResponse().
  EXPECT_EQ(client_state(), ServiceWorkerRaceNetworkRequestURLLoaderClient::
                                State::kResponseCommitted);

  // |client_| suddenly receives the network error, and expect |state_| is
  // changed to kCompleted.
  CompleteResponse(net::ERR_FAILED);
  EXPECT_EQ(client_state(),
            ServiceWorkerRaceNetworkRequestURLLoaderClient::State::kCompleted);
}

TEST_F(ServiceWorkerRaceNetworkRequestURLLoaderClientTest,
       RedirectForwardedToFetchHandlerForNonHttpScheme) {
  const uint32_t data_pipe_capacity_num_bytes = 8;
  SetUpURLLoaderClient(data_pipe_capacity_num_bytes);

  base::RunLoop run_loop;
  client_for_fetch_handler()->SetOnReceiveRedirectCallback(
      run_loop.QuitClosure());

  net::RedirectInfo redirect_info;
  redirect_info.new_url = GURL("filesystem:http://example.com/temporary/test");
  redirect_info.status_code = 302;
  redirect_info.new_method = "GET";

  network::mojom::URLResponseHeadPtr head(
      network::CreateURLResponseHead(net::HTTP_FOUND));

  client()->OnReceiveRedirect(redirect_info, std::move(head));
  run_loop.Run();

  ASSERT_TRUE(client_for_fetch_handler()->received_redirect_info().has_value());
  EXPECT_EQ(client_for_fetch_handler()->received_redirect_info()->new_url,
            GURL("data:,"));
}

TEST_F(ServiceWorkerRaceNetworkRequestURLLoaderClientTest,
       RedirectForwardedToFetchHandlerForHttpScheme) {
  const uint32_t data_pipe_capacity_num_bytes = 8;
  SetUpURLLoaderClient(data_pipe_capacity_num_bytes);

  base::RunLoop run_loop;
  client_for_fetch_handler()->SetOnReceiveRedirectCallback(
      run_loop.QuitClosure());

  net::RedirectInfo redirect_info;
  redirect_info.new_url = GURL("https://example.com/redirected");
  redirect_info.status_code = 302;
  redirect_info.new_method = "GET";

  network::mojom::URLResponseHeadPtr head(
      network::CreateURLResponseHead(net::HTTP_FOUND));

  client()->OnReceiveRedirect(redirect_info, std::move(head));
  run_loop.Run();

  ASSERT_TRUE(client_for_fetch_handler()->received_redirect_info().has_value());
  EXPECT_EQ(client_for_fetch_handler()->received_redirect_info()->new_url,
            GURL("https://example.com/redirected"));
}

TEST_F(ServiceWorkerRaceNetworkRequestURLLoaderClientTest,
       RedirectHandledByOwnerForNonHttpScheme) {
  const uint32_t data_pipe_capacity_num_bytes = 8;
  SetUpURLLoaderClient(data_pipe_capacity_num_bytes);

  owner()->SetCommitResponsibility(
      ServiceWorkerResourceLoader::FetchResponseFrom::kWithoutServiceWorker);

  net::RedirectInfo redirect_info;
  redirect_info.new_url = GURL("filesystem:http://example.com/temporary/test");
  redirect_info.status_code = 302;
  redirect_info.new_method = "GET";

  network::mojom::URLResponseHeadPtr head(
      network::CreateURLResponseHead(net::HTTP_FOUND));

  client()->OnReceiveRedirect(redirect_info, std::move(head));

  ASSERT_TRUE(owner()->received_redirect_info().has_value());
  EXPECT_EQ(owner()->received_redirect_info()->new_url,
            GURL("filesystem:http://example.com/temporary/test"));
}
TEST_F(ServiceWorkerRaceNetworkRequestURLLoaderClientTest,
       ForwardedResponseHeadOmitsNavigationOnlyFields) {
  SetUpURLLoaderClient(network::GetDataPipeDefaultAllocationSize());

  network::mojom::URLResponseHeadPtr head(
      network::CreateURLResponseHead(net::HTTP_OK));
  head->load_timing_internal_info.emplace();
  head->ssl_info.emplace();
  head->request_cookies.emplace_back("cookie_name", "cookie_value");

  base::RunLoop run_loop;
  client_for_fetch_handler()->SetOnReceiveResponseCallback(
      run_loop.QuitClosure());

  client()->OnReceiveResponse(std::move(head), ReleaseConsumerHandle(),
                              std::nullopt);
  CloseConnection();
  run_loop.Run();

  ASSERT_TRUE(owner()->committed_response_head());
  EXPECT_TRUE(owner()
                  ->committed_response_head()
                  ->load_timing_internal_info.has_value());
  EXPECT_TRUE(owner()->committed_response_head()->ssl_info.has_value());
  EXPECT_EQ(owner()->committed_response_head()->request_cookies.size(), 1u);

  ASSERT_TRUE(client_for_fetch_handler()->received_response_head());
  EXPECT_FALSE(client_for_fetch_handler()
                   ->received_response_head()
                   ->load_timing_internal_info.has_value());
  EXPECT_FALSE(client_for_fetch_handler()
                   ->received_response_head()
                   ->ssl_info.has_value());
  EXPECT_TRUE(client_for_fetch_handler()
                  ->received_response_head()
                  ->request_cookies.empty());
}

TEST_F(ServiceWorkerRaceNetworkRequestURLLoaderClientTest,
       ForwardedRedirectHeadOmitsNavigationOnlyFields) {
  SetUpURLLoaderClient(network::GetDataPipeDefaultAllocationSize());

  net::RedirectInfo redirect_info;
  redirect_info.new_url = GURL("https://example.com/redirected");
  redirect_info.new_method = "GET";

  network::mojom::URLResponseHeadPtr head(
      network::CreateURLResponseHead(net::HTTP_MOVED_PERMANENTLY));
  head->load_timing_internal_info.emplace();
  head->ssl_info.emplace();
  head->request_cookies.emplace_back("cookie_name", "cookie_value");

  base::RunLoop run_loop;
  client_for_fetch_handler()->SetOnReceiveRedirectCallback(
      run_loop.QuitClosure());

  client()->OnReceiveRedirect(redirect_info, std::move(head));
  run_loop.Run();

  ASSERT_TRUE(client_for_fetch_handler()->received_redirect_head());
  EXPECT_FALSE(client_for_fetch_handler()
                   ->received_redirect_head()
                   ->load_timing_internal_info.has_value());
  EXPECT_FALSE(client_for_fetch_handler()
                   ->received_redirect_head()
                   ->ssl_info.has_value());
  EXPECT_TRUE(client_for_fetch_handler()
                  ->received_redirect_head()
                  ->request_cookies.empty());

  client()->CommitAndCompleteResponseIfDataTransferFinished();
  ASSERT_TRUE(owner()->received_redirect_head());
  EXPECT_TRUE(
      owner()->received_redirect_head()->load_timing_internal_info.has_value());
  EXPECT_TRUE(owner()->received_redirect_head()->ssl_info.has_value());
  // Redirect-hop request cookies are stripped immediately on arrival so they
  // are not buffered in `head_` or forwarded to `owner_`.
  EXPECT_THAT(owner()->received_redirect_head()->request_cookies,
              testing::IsEmpty());
}

TEST_F(ServiceWorkerRaceNetworkRequestURLLoaderClientTest,
       RaceNetworkRequest_FetchHandlerWins) {
  SetUpURLLoaderClient(network::GetDataPipeDefaultAllocationSize());

  owner()->SetDispatchedPreloadType(
      ServiceWorkerResourceLoader::DispatchedPreloadType::kRaceNetworkRequest);

  // Set commit responsibility to kServiceWorker beforehand (Fetch Handler
  // responds first).
  owner()->SetCommitResponsibility(
      ServiceWorkerResourceLoader::FetchResponseFrom::kServiceWorker);

  const std::string kExpectedBody = "test response body for fetch handler";

  base::RunLoop run_loop;
  client_for_fetch_handler()->SetOnReceiveResponseCallback(
      run_loop.QuitClosure());

  WriteData(kExpectedBody);
  CompleteResponse(net::OK);
  run_loop.Run();

  // Ensure the fetch handler client receives the response.
  client_for_fetch_handler()->RunUntilStateChange(/*resume_state=*/false);
  EXPECT_EQ(client_for_fetch_handler()->ConsumeChunk(), kExpectedBody);

  // Owner should NOT have received/committed the race network response.
  EXPECT_FALSE(owner()->committed_response_head());
}

TEST_F(ServiceWorkerRaceNetworkRequestURLLoaderClientTest,
       AutoPreload_RedirectReceivedFirst_FetchHandlerFallback) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(features::kServiceWorkerAutoPreload);

  const uint32_t data_pipe_capacity_num_bytes = 8;
  SetUpURLLoaderClient(data_pipe_capacity_num_bytes);

  // When AutoPreload is enabled, the commit responsibility is initially set to
  // kServiceWorker.
  owner()->SetCommitResponsibility(
      ServiceWorkerResourceLoader::FetchResponseFrom::kServiceWorker);

  net::RedirectInfo redirect_info;
  redirect_info.new_url = GURL("https://example.com/redirected");
  redirect_info.status_code = 302;
  redirect_info.new_method = "GET";

  network::mojom::URLResponseHeadPtr head(
      network::CreateURLResponseHead(net::HTTP_FOUND));

  client()->OnReceiveRedirect(redirect_info, std::move(head));

  // Since commit responsibility was kServiceWorker, the redirect was forwarded
  // to the fetch handler and not yet handled by the owner.
  EXPECT_EQ(client()->state(),
            ServiceWorkerRaceNetworkRequestURLLoaderClient::State::kRedirect);
  EXPECT_FALSE(owner()->received_redirect_info().has_value());

  // When the fetch handler completes with a fallback, commit responsibility is
  // transitioned through kAutoPreloadHandlingFallback to
  // kWithoutServiceWorker, and
  // CommitAndCompleteResponseIfDataTransferFinished() is invoked.
  owner()->SetCommitResponsibility(
      ServiceWorkerResourceLoader::FetchResponseFrom::
          kAutoPreloadHandlingFallback);
  owner()->SetCommitResponsibility(
      ServiceWorkerResourceLoader::FetchResponseFrom::kWithoutServiceWorker);
  client()->CommitAndCompleteResponseIfDataTransferFinished();

  // The owner should now receive the redirect information.
  ASSERT_TRUE(owner()->received_redirect_info().has_value());
  EXPECT_EQ(owner()->received_redirect_info()->new_url,
            GURL("https://example.com/redirected"));
}
}  // namespace content
