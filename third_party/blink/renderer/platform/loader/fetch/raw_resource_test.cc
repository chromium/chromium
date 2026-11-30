/*
 * Copyright (c) 2013, Google Inc. All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions are
 * met:
 *
 *     * Redistributions of source code must retain the above copyright
 * notice, this list of conditions and the following disclaimer.
 *     * Redistributions in binary form must reproduce the above
 * copyright notice, this list of conditions and the following disclaimer
 * in the documentation and/or other materials provided with the
 * distribution.
 *     * Neither the name of Google Inc. nor the names of its
 * contributors may be used to endorse or promote products derived from
 * this software without specific prior written permission.
 *
 * THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS
 * "AS IS" AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT
 * LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR
 * A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT
 * OWNER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL,
 * SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT
 * LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE,
 * DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY
 * THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 * (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
 * OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 */

#include "third_party/blink/renderer/platform/loader/fetch/raw_resource.h"

#include <memory>

#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/numerics/safe_conversions.h"
#include "base/test/run_until.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/platform/platform.h"
#include "third_party/blink/public/platform/web_url.h"
#include "third_party/blink/public/platform/web_url_response.h"
#include "third_party/blink/renderer/platform/heap/garbage_collected.h"
#include "third_party/blink/renderer/platform/loader/fetch/data_pipe_bytes_consumer.h"
#include "third_party/blink/renderer/platform/loader/fetch/memory_cache.h"
#include "third_party/blink/renderer/platform/loader/fetch/resource_fetcher.h"
#include "third_party/blink/renderer/platform/loader/fetch/response_body_loader.h"
#include "third_party/blink/renderer/platform/loader/fetch/response_body_loader_client.h"
#include "third_party/blink/renderer/platform/loader/testing/replaying_bytes_consumer.h"
#include "third_party/blink/renderer/platform/scheduler/main_thread/main_thread_scheduler_impl.h"
#include "third_party/blink/renderer/platform/scheduler/public/thread.h"
#include "third_party/blink/renderer/platform/scheduler/public/thread_scheduler.h"
#include "third_party/blink/renderer/platform/scheduler/test/task_environment.h"
#include "third_party/blink/renderer/platform/testing/testing_platform_support.h"
#include "third_party/blink/renderer/platform/testing/unit_test_helpers.h"
#include "third_party/blink/renderer/platform/weborigin/security_origin.h"
#include "third_party/blink/renderer/platform/wtf/shared_buffer.h"

namespace blink {

class RawResourceTest : public testing::Test {
 public:
  RawResourceTest() = default;
  RawResourceTest(const RawResourceTest&) = delete;
  RawResourceTest& operator=(const RawResourceTest&) = delete;
  ~RawResourceTest() override = default;

 protected:
  class NoopResponseBodyLoaderClient
      : public GarbageCollected<NoopResponseBodyLoaderClient>,
        public ResponseBodyLoaderClient {
   public:
    ~NoopResponseBodyLoaderClient() override {}
    void DidReceiveData(base::span<const char>) override {}
    void DidReceiveDecodedData(
        const String& data,
        std::unique_ptr<SecureStringDigest> digest) override {}
    void DidFinishLoadingBody() override {}
    void DidFailLoadingBody() override {}
    void DidCancelLoadingBody() override {}
    void WillCreateBlobFromDrainedDataPipe() override {}
    void DidCreateBlobFromDrainedDataPipe(
        const scoped_refptr<BlobDataHandle>&) override {}
  };

  test::TaskEnvironmentWithMainThreadScheduler task_environment_;
  ScopedTestingPlatformSupport<TestingPlatformSupport> platform_;
};

class DummyClient final : public GarbageCollected<DummyClient>,
                          public RawResourceClient {
 public:
  DummyClient() : called_(false), number_of_redirects_received_(0) {}
  ~DummyClient() override = default;

  // ResourceClient implementation.
  void NotifyFinished(Resource* resource) override { called_ = true; }
  String DebugName() const override { return "DummyClient"; }

  void DataReceived(Resource*, base::span<const char> data) override {
    data_.append_range(data);
  }

  bool RedirectReceived(Resource*,
                        const ResourceRequest&,
                        const ResourceResponse&) override {
    ++number_of_redirects_received_;
    return true;
  }

  bool Called() { return called_; }
  int NumberOfRedirectsReceived() const {
    return number_of_redirects_received_;
  }
  const Vector<char>& Data() { return data_; }
  void Trace(Visitor* visitor) const override {
    RawResourceClient::Trace(visitor);
  }

 private:
  bool called_;
  int number_of_redirects_received_;
  Vector<char> data_;
};

// This client adds another client when notified.
class AddingClient final : public GarbageCollected<AddingClient>,
                           public RawResourceClient {
 public:
  AddingClient(DummyClient* client,
               Resource* resource,
               scoped_refptr<base::SingleThreadTaskRunner> task_runner)
      : dummy_client_(client),
        resource_(resource),
        task_runner_(std::move(task_runner)) {}

  ~AddingClient() override = default;

  // ResourceClient implementation.
  void NotifyFinished(Resource* resource) override {
    // First schedule an asynchronous task to remove the client.
    // We do not expect a client to be called if the client is removed before
    // a callback invocation task queued inside addClient() is scheduled.
    task_runner_->PostTask(
        FROM_HERE, BindOnce(&AddingClient::RemoveClient, WrapPersistent(this)));
    resource->AddClient(dummy_client_, task_runner_.get());
  }
  String DebugName() const override { return "AddingClient"; }

  void RemoveClient() { resource_->RemoveClient(dummy_client_); }

  void Trace(Visitor* visitor) const override {
    visitor->Trace(dummy_client_);
    visitor->Trace(resource_);
    RawResourceClient::Trace(visitor);
  }

 private:
  Member<DummyClient> dummy_client_;
  Member<Resource> resource_;
  scoped_refptr<base::SingleThreadTaskRunner> task_runner_;
};

TEST_F(RawResourceTest, AddClientDuringCallback) {
  Resource* raw = RawResource::CreateForTest(
      KURL("data:text/html,"), SecurityOrigin::CreateUniqueOpaque(),
      ResourceType::kRaw);
  raw->SetResponse(ResourceResponse(KURL("http://600.613/")));
  raw->FinishForTest();
  EXPECT_FALSE(raw->GetResponse().IsNull());

  Persistent<DummyClient> dummy_client = MakeGarbageCollected<DummyClient>();
  Persistent<AddingClient> adding_client = MakeGarbageCollected<AddingClient>(
      dummy_client.Get(), raw, task_environment_.GetMainThreadTaskRunner());
  raw->AddClient(adding_client,
                 task_environment_.GetMainThreadTaskRunner().get());
  platform_->RunUntilIdle();
  raw->RemoveClient(adding_client);
  EXPECT_FALSE(dummy_client->Called());
  EXPECT_FALSE(raw->IsAlive());
}

// This client removes another client when notified.
class RemovingClient : public GarbageCollected<RemovingClient>,
                       public RawResourceClient {
 public:
  explicit RemovingClient(DummyClient* client) : dummy_client_(client) {}

  ~RemovingClient() override = default;

  // ResourceClient implementation.
  void NotifyFinished(Resource* resource) override {
    resource->RemoveClient(dummy_client_);
    resource->RemoveClient(this);
  }
  String DebugName() const override { return "RemovingClient"; }
  void Trace(Visitor* visitor) const override {
    visitor->Trace(dummy_client_);
    RawResourceClient::Trace(visitor);
  }

 private:
  Member<DummyClient> dummy_client_;
};

TEST_F(RawResourceTest, RemoveClientDuringCallback) {
  Resource* raw = RawResource::CreateForTest(
      KURL("data:text/html,"), SecurityOrigin::CreateUniqueOpaque(),
      ResourceType::kRaw);
  raw->SetResponse(ResourceResponse(KURL("http://600.613/")));
  raw->FinishForTest();
  EXPECT_FALSE(raw->GetResponse().IsNull());

  Persistent<DummyClient> dummy_client = MakeGarbageCollected<DummyClient>();
  Persistent<RemovingClient> removing_client =
      MakeGarbageCollected<RemovingClient>(dummy_client.Get());
  raw->AddClient(dummy_client,
                 task_environment_.GetMainThreadTaskRunner().get());
  raw->AddClient(removing_client,
                 task_environment_.GetMainThreadTaskRunner().get());
  platform_->RunUntilIdle();
  EXPECT_FALSE(raw->IsAlive());
}

TEST_F(RawResourceTest, PreloadWithAsynchronousAddClient) {
  ResourceRequest request(KURL("data:text/html,"));
  request.SetRequestorOrigin(SecurityOrigin::CreateUniqueOpaque());
  request.SetUseStreamOnResponse(true);

  Resource* raw = RawResource::CreateForTest(request, ResourceType::kRaw);
  raw->MarkAsPreload();

  auto* bytes_consumer = MakeGarbageCollected<ReplayingBytesConsumer>(
      task_environment_.GetMainThreadTaskRunner());
  bytes_consumer->Add(ReplayingBytesConsumer::Command(
      ReplayingBytesConsumer::Command::kData, "hello"));
  bytes_consumer->Add(
      ReplayingBytesConsumer::Command(ReplayingBytesConsumer::Command::kDone));
  ResponseBodyLoader* body_loader = MakeGarbageCollected<ResponseBodyLoader>(
      *bytes_consumer, *MakeGarbageCollected<NoopResponseBodyLoaderClient>(),
      task_environment_.GetMainThreadTaskRunner().get(), nullptr);
  Persistent<DummyClient> dummy_client = MakeGarbageCollected<DummyClient>();

  // Set the response first to make ResourceClient addition asynchronous.
  raw->SetResponse(ResourceResponse(KURL("http://600.613/")));

  FetchParameters params = FetchParameters::CreateForTest(std::move(request));
  params.MutableResourceRequest().SetUseStreamOnResponse(false);
  raw->MatchPreload(params);
  EXPECT_FALSE(raw->IsUnusedPreload());
  raw->AddClient(dummy_client,
                 task_environment_.GetMainThreadTaskRunner().get());

  raw->ResponseBodyReceived(*body_loader,
                            task_environment_.GetMainThreadTaskRunner());
  raw->FinishForTest();
  EXPECT_FALSE(dummy_client->Called());

  platform_->RunUntilIdle();

  EXPECT_TRUE(dummy_client->Called());
  EXPECT_EQ("hello", String(dummy_client->Data()));
}

namespace {

class AbortingPreloadClient final
    : public GarbageCollected<AbortingPreloadClient>,
      public RawResourceClient {
 public:
  explicit AbortingPreloadClient(base::OnceClosure on_first_data)
      : on_first_data_(std::move(on_first_data)) {}
  ~AbortingPreloadClient() override = default;

  void NotifyFinished(Resource*) override { finished_ = true; }
  String DebugName() const override { return "AbortingPreloadClient"; }

  void DataReceived(Resource* resource, base::span<const char> data) override {
    ++data_received_count_;
    if (on_first_data_) {
      std::move(on_first_data_).Run();
      resource->RemoveClient(this);
    }
    received_data_.append_range(data);
  }

  int DataReceivedCount() const { return data_received_count_; }
  const Vector<char>& ReceivedData() const { return received_data_; }
  bool Finished() const { return finished_; }

 private:
  base::OnceClosure on_first_data_;
  int data_received_count_ = 0;
  Vector<char> received_data_;
  bool finished_ = false;
};

}  // namespace

TEST_F(RawResourceTest, PreloadBufferedAbortDuringDataReceived) {
  ResourceRequest request(KURL("http://example.test/resource"));
  request.SetRequestorOrigin(SecurityOrigin::CreateUniqueOpaque());
  request.SetUseStreamOnResponse(true);

  Resource* raw = RawResource::CreateForTest(request, ResourceType::kRaw);
  raw->MarkAsPreload();

  const Vector<char> expected_chunk(4096, 'M');
  MojoCreateDataPipeOptions options{
      sizeof(MojoCreateDataPipeOptions), MOJO_CREATE_DATA_PIPE_FLAG_NONE, 1,
      base::checked_cast<uint32_t>(expected_chunk.size())};
  mojo::ScopedDataPipeProducerHandle producer;
  mojo::ScopedDataPipeConsumerHandle consumer;
  ASSERT_EQ(MOJO_RESULT_OK, mojo::CreateDataPipe(&options, producer, consumer));

  DataPipeBytesConsumer::CompletionNotifier* completion_notifier = nullptr;
  auto* data_pipe_consumer = MakeGarbageCollected<DataPipeBytesConsumer>(
      task_environment_.GetMainThreadTaskRunner(), std::move(consumer),
      &completion_notifier);
  ASSERT_TRUE(completion_notifier);

  ResponseBodyLoader* body_loader = MakeGarbageCollected<ResponseBodyLoader>(
      *data_pipe_consumer,
      *MakeGarbageCollected<NoopResponseBodyLoaderClient>(),
      task_environment_.GetMainThreadTaskRunner(), nullptr);

  raw->SetResponse(ResourceResponse(KURL("http://example.test/resource")));
  raw->ResponseBodyReceived(*body_loader,
                            task_environment_.GetMainThreadTaskRunner());

  size_t actually_written = 0;
  ASSERT_EQ(
      MOJO_RESULT_OK,
      producer->WriteData(base::as_byte_span(expected_chunk),
                          MOJO_WRITE_DATA_FLAG_ALL_OR_NONE, actually_written));
  ASSERT_EQ(expected_chunk.size(), actually_written);
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return producer->QuerySignalsState().writable(); }));

  FetchParameters params = FetchParameters::CreateForTest(std::move(request));
  params.MutableResourceRequest().SetUseStreamOnResponse(false);
  raw->MatchPreload(params);

  Persistent<AbortingPreloadClient> client =
      MakeGarbageCollected<AbortingPreloadClient>(base::BindOnce(
          [](ResponseBodyLoader* loader,
             DataPipeBytesConsumer::CompletionNotifier* notifier) {
            loader->Abort();
            notifier->SignalError(BytesConsumer::Error("cancelled"));
          },
          WrapPersistent(body_loader), WrapPersistent(completion_notifier)));

  raw->AddClient(client, task_environment_.GetMainThreadTaskRunner().get());
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return client->DataReceivedCount() == 1; }));

  EXPECT_EQ(1, client->DataReceivedCount());
  EXPECT_EQ(expected_chunk, client->ReceivedData());
  EXPECT_FALSE(client->Finished());
}

TEST_F(RawResourceTest,
       PreloadMatchedBeforeResponseBodyAbortedDuringDataReceived) {
  ResourceRequest request(KURL("http://example.test/stream"));
  request.SetRequestorOrigin(SecurityOrigin::CreateUniqueOpaque());
  request.SetUseStreamOnResponse(true);

  Resource* raw = RawResource::CreateForTest(request, ResourceType::kRaw);
  raw->MarkAsPreload();

  MojoCreateDataPipeOptions options{sizeof(MojoCreateDataPipeOptions),
                                    MOJO_CREATE_DATA_PIPE_FLAG_NONE, 1, 65536};
  mojo::ScopedDataPipeProducerHandle producer;
  mojo::ScopedDataPipeConsumerHandle consumer;
  ASSERT_EQ(MOJO_RESULT_OK, mojo::CreateDataPipe(&options, producer, consumer));

  DataPipeBytesConsumer::CompletionNotifier* completion_notifier = nullptr;
  auto* data_pipe_consumer = MakeGarbageCollected<DataPipeBytesConsumer>(
      task_environment_.GetMainThreadTaskRunner(), std::move(consumer),
      &completion_notifier);
  ASSERT_TRUE(completion_notifier);

  ResponseBodyLoader* body_loader = MakeGarbageCollected<ResponseBodyLoader>(
      *data_pipe_consumer,
      *MakeGarbageCollected<NoopResponseBodyLoaderClient>(),
      task_environment_.GetMainThreadTaskRunner(), nullptr);

  FetchParameters params = FetchParameters::CreateForTest(std::move(request));
  params.MutableResourceRequest().SetUseStreamOnResponse(false);
  raw->MatchPreload(params);

  Persistent<AbortingPreloadClient> client =
      MakeGarbageCollected<AbortingPreloadClient>(base::BindOnce(
          [](ResponseBodyLoader* loader,
             DataPipeBytesConsumer::CompletionNotifier* notifier) {
            loader->Abort();
            notifier->SignalError(BytesConsumer::Error("cancelled"));
          },
          WrapPersistent(body_loader), WrapPersistent(completion_notifier)));

  raw->AddClient(client, task_environment_.GetMainThreadTaskRunner().get());
  raw->SetResponse(ResourceResponse(KURL("http://example.test/stream")));
  raw->ResponseBodyReceived(*body_loader,
                            task_environment_.GetMainThreadTaskRunner());

  const Vector<char> expected_chunk(4096, 'K');
  size_t actually_written = 0;
  ASSERT_EQ(
      MOJO_RESULT_OK,
      producer->WriteData(base::as_byte_span(expected_chunk),
                          MOJO_WRITE_DATA_FLAG_ALL_OR_NONE, actually_written));
  ASSERT_EQ(expected_chunk.size(), actually_written);
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return client->DataReceivedCount() == 1; }));

  EXPECT_EQ(1, client->DataReceivedCount());
  EXPECT_EQ(expected_chunk, client->ReceivedData());
  EXPECT_FALSE(client->Finished());
}

TEST_F(RawResourceTest, PreloadReplayStreamsSubsequentLiveChunks) {
  ResourceRequest request(KURL("http://example.test/live"));
  request.SetRequestorOrigin(SecurityOrigin::CreateUniqueOpaque());
  request.SetUseStreamOnResponse(true);

  Resource* raw = RawResource::CreateForTest(request, ResourceType::kRaw);
  raw->MarkAsPreload();

  const auto kFirstChunk = base::byte_span_from_cstring("sample_");
  MojoCreateDataPipeOptions options{
      sizeof(MojoCreateDataPipeOptions), MOJO_CREATE_DATA_PIPE_FLAG_NONE, 1,
      base::checked_cast<uint32_t>(kFirstChunk.size())};
  mojo::ScopedDataPipeProducerHandle producer;
  mojo::ScopedDataPipeConsumerHandle consumer;
  ASSERT_EQ(MOJO_RESULT_OK, mojo::CreateDataPipe(&options, producer, consumer));

  DataPipeBytesConsumer::CompletionNotifier* completion_notifier = nullptr;
  auto* data_pipe_consumer = MakeGarbageCollected<DataPipeBytesConsumer>(
      task_environment_.GetMainThreadTaskRunner(), std::move(consumer),
      &completion_notifier);
  ASSERT_TRUE(completion_notifier);

  ResponseBodyLoader* body_loader = MakeGarbageCollected<ResponseBodyLoader>(
      *data_pipe_consumer,
      *MakeGarbageCollected<NoopResponseBodyLoaderClient>(),
      task_environment_.GetMainThreadTaskRunner(), nullptr);

  raw->SetResponse(ResourceResponse(KURL("http://example.test/live")));
  raw->ResponseBodyReceived(*body_loader,
                            task_environment_.GetMainThreadTaskRunner());

  size_t actually_written = 0;
  ASSERT_EQ(MOJO_RESULT_OK,
            producer->WriteData(kFirstChunk, MOJO_WRITE_DATA_FLAG_ALL_OR_NONE,
                                actually_written));
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return producer->QuerySignalsState().writable(); }));

  FetchParameters params = FetchParameters::CreateForTest(std::move(request));
  params.MutableResourceRequest().SetUseStreamOnResponse(false);
  raw->MatchPreload(params);

  Persistent<DummyClient> dummy_client = MakeGarbageCollected<DummyClient>();
  raw->AddClient(dummy_client,
                 task_environment_.GetMainThreadTaskRunner().get());
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return String(dummy_client->Data()) == "sample_"; }));
  EXPECT_EQ("sample_", String(dummy_client->Data()));
  EXPECT_FALSE(dummy_client->Called());

  ASSERT_EQ(
      MOJO_RESULT_OK,
      producer->WriteData(base::byte_span_from_cstring("data"),
                          MOJO_WRITE_DATA_FLAG_ALL_OR_NONE, actually_written));
  producer.reset();
  completion_notifier->SignalComplete();
  raw->FinishForTest();
  ASSERT_TRUE(base::test::RunUntil([&]() { return dummy_client->Called(); }));

  EXPECT_TRUE(dummy_client->Called());
  EXPECT_EQ("sample_data", String(dummy_client->Data()));
}

}  // namespace blink
