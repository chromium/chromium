// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/platform/loader/fetch/response_body_loader.h"

#include <cstddef>
#include <memory>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>

#include "base/containers/span.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/location.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/scoped_refptr.h"
#include "base/run_loop.h"
#include "base/strings/string_number_conversions.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/bind.h"
#include "base/test/gtest_util.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/time/time.h"
#include "services/network/public/cpp/loading_params.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/features.h"
#include "third_party/blink/public/mojom/navigation/renderer_eviction_reason.mojom-blink.h"
#include "third_party/blink/public/platform/web_runtime_features.h"
#include "third_party/blink/renderer/platform/back_forward_cache_buffer_limit_tracker.h"
#include "third_party/blink/renderer/platform/heap/persistent.h"
#include "third_party/blink/renderer/platform/heap/thread_state.h"
#include "third_party/blink/renderer/platform/loader/fetch/back_forward_cache_loader_helper.h"
#include "third_party/blink/renderer/platform/loader/fetch/data_pipe_bytes_consumer.h"
#include "third_party/blink/renderer/platform/loader/fetch/drained_data_pipe_client.h"
#include "third_party/blink/renderer/platform/loader/testing/bytes_consumer_test_reader.h"
#include "third_party/blink/renderer/platform/loader/testing/replaying_bytes_consumer.h"
#include "third_party/blink/renderer/platform/scheduler/public/thread.h"
#include "third_party/blink/renderer/platform/scheduler/public/thread_scheduler.h"
#include "third_party/blink/renderer/platform/scheduler/test/fake_task_runner.h"
#include "third_party/blink/renderer/platform/testing/scoped_scheduler_overrider.h"
#include "third_party/blink/renderer/platform/wtf/text/string_builder.h"
#include "v8/include/v8-forward.h"

namespace blink {

namespace {

class TestBackForwardCacheLoaderHelper : public BackForwardCacheLoaderHelper {
 public:
  TestBackForwardCacheLoaderHelper() = default;

  void EvictFromBackForwardCache(
      mojom::blink::RendererEvictionReason reason) override {
    evicted_reason_ = reason;
  }

  void Detach() override {}

  std::optional<mojom::blink::RendererEvictionReason> evicted_reason() const {
    return evicted_reason_;
  }

 private:
  std::optional<mojom::blink::RendererEvictionReason> evicted_reason_;
};

class MockBytesConsumerClient final
    : public GarbageCollected<MockBytesConsumerClient>,
      public BytesConsumer::Client {
 public:
  MOCK_METHOD(void, OnStateChange, (), (override));
  String DebugName() const override { return "MockBytesConsumerClient"; }
};

class ResponseBodyLoaderTest : public testing::Test {
 protected:
  using Command = ReplayingBytesConsumer::Command;
  using PublicState = BytesConsumer::PublicState;
  using Result = BytesConsumer::Result;

  class TestClient final : public GarbageCollected<TestClient>,
                           public ResponseBodyLoaderClient {
   public:
    enum class Option {
      kNone,
      kAbortOnDidReceiveData,
      kSuspendOnDidReceiveData,
    };

    TestClient() : TestClient(Option::kNone) {}
    TestClient(Option option) : option_(option) {}
    ~TestClient() override {}

    String GetData() { return data_.ToString(); }
    bool LoadingIsFinished() const { return finished_; }
    bool LoadingIsFailed() const { return failed_; }
    bool LoadingIsCancelled() const { return cancelled_; }
    int WillCreateBlobCount() const { return will_create_blob_count_; }
    int DidCreateBlobCount() const { return did_create_blob_count_; }

    void DidReceiveData(base::span<const char> data) override {
      DCHECK(!finished_);
      DCHECK(!failed_);
      data_.Append(base::as_bytes(data));
      switch (option_) {
        case Option::kNone:
          break;
        case Option::kAbortOnDidReceiveData:
          loader_->Abort();
          break;
        case Option::kSuspendOnDidReceiveData:
          loader_->Suspend(LoaderFreezeMode::kStrict);
          break;
      }
    }
    void DidReceiveDecodedData(
        const String& data,
        std::unique_ptr<SecureStringDigest> digest) override {}
    void DidFinishLoadingBody() override {
      DCHECK(!finished_);
      DCHECK(!failed_);
      finished_ = true;
    }
    void DidFailLoadingBody() override {
      DCHECK(!finished_);
      DCHECK(!failed_);
      failed_ = true;
    }
    void DidCancelLoadingBody() override {
      DCHECK(!finished_);
      DCHECK(!failed_);
      cancelled_ = true;
    }
    void WillCreateBlobFromDrainedDataPipe() override {
      ++will_create_blob_count_;
    }
    void DidCreateBlobFromDrainedDataPipe(
        const scoped_refptr<BlobDataHandle>&) override {
      ++did_create_blob_count_;
    }

    void SetLoader(ResponseBodyLoader& loader) { loader_ = loader; }
    void Trace(Visitor* visitor) const override { visitor->Trace(loader_); }

   private:
    const Option option_;
    Member<ResponseBodyLoader> loader_;
    StringBuilder data_;
    bool finished_ = false;
    bool failed_ = false;
    int will_create_blob_count_ = 0;
    int did_create_blob_count_ = 0;
    bool cancelled_ = false;
  };

  class ReadingClient final : public GarbageCollected<ReadingClient>,
                              public BytesConsumer::Client {
   public:
    ReadingClient(BytesConsumer& bytes_consumer,
                  TestClient& test_response_body_loader_client,
                  bool cancel_when_closed_or_errored = false)
        : bytes_consumer_(bytes_consumer),
          test_response_body_loader_client_(test_response_body_loader_client),
          cancel_when_closed_or_errored_(cancel_when_closed_or_errored) {}

    void OnStateChangeInternal() {
      while (true) {
        base::span<const char> buffer;
        Result result = bytes_consumer_->BeginRead(buffer);
        if (result == Result::kShouldWait)
          return;
        if (result == Result::kOk) {
          result = bytes_consumer_->EndRead(buffer.size());
        }
        if (result != Result::kOk)
          return;
      }
    }

    // BytesConsumer::Client implementation
    void OnStateChange() override {
      on_state_change_called_ = true;
      // Like BodyStreamBuffer, cancel without reading once the body is closed
      // or errored.
      if (cancel_when_closed_or_errored_ &&
          bytes_consumer_->GetPublicState() !=
              PublicState::kReadableOrWaiting) {
        bytes_consumer_->Cancel();
      } else {
        OnStateChangeInternal();
      }
      // Notification is done asynchronously.
      EXPECT_FALSE(test_response_body_loader_client_->LoadingIsCancelled());
      EXPECT_FALSE(test_response_body_loader_client_->LoadingIsFinished());
      EXPECT_FALSE(test_response_body_loader_client_->LoadingIsFailed());
    }
    String DebugName() const override { return "ReadingClient"; }
    void Trace(Visitor* visitor) const override {
      visitor->Trace(bytes_consumer_);
      visitor->Trace(test_response_body_loader_client_);
      BytesConsumer::Client::Trace(visitor);
    }

    bool IsOnStateChangeCalled() const { return on_state_change_called_; }

   private:
    bool on_state_change_called_ = false;
    const Member<BytesConsumer> bytes_consumer_;
    const Member<TestClient> test_response_body_loader_client_;
    const bool cancel_when_closed_or_errored_;
  };

  ResponseBodyLoader* MakeResponseBodyLoader(
      BytesConsumer& bytes_consumer,
      ResponseBodyLoaderClient& client,
      scoped_refptr<base::SingleThreadTaskRunner> task_runner) {
    return MakeResponseBodyLoader(
        bytes_consumer, client, std::move(task_runner),
        MakeGarbageCollected<TestBackForwardCacheLoaderHelper>());
  }

  ResponseBodyLoader* MakeResponseBodyLoader(
      BytesConsumer& bytes_consumer,
      ResponseBodyLoaderClient& client,
      scoped_refptr<base::SingleThreadTaskRunner> task_runner,
      BackForwardCacheLoaderHelper* back_forward_cache_loader_helper) {
    return MakeGarbageCollected<ResponseBodyLoader>(
        bytes_consumer, client, std::move(task_runner),
        back_forward_cache_loader_helper);
  }

  void TearDown() override {
    BackForwardCacheBufferLimitTracker::Get().ResetForTesting();
    if (previous_max_buffered_bytes_per_process_.has_value()) {
      BackForwardCacheBufferLimitTracker::Get()
          .SetMaxBufferedBytesPerProcessForTesting(
              *previous_max_buffered_bytes_per_process_);
      previous_max_buffered_bytes_per_process_.reset();
    }
    if (previous_back_forward_cache_enabled_.has_value()) {
      WebRuntimeFeatures::EnableBackForwardCache(
          *previous_back_forward_cache_enabled_);
      previous_back_forward_cache_enabled_.reset();
    }
  }

  void EnableBackForwardCacheSupport() {
    scoped_feature_list_.InitAndEnableFeature(
        blink::features::kLoadingTasksUnfreezable);
    previous_back_forward_cache_enabled_ =
        WebRuntimeFeatures::IsBackForwardCacheEnabled();
    WebRuntimeFeatures::EnableBackForwardCache(true);
  }

  void SetMaxBufferedBytesPerProcess(size_t max_bytes) {
    size_t previous = BackForwardCacheBufferLimitTracker::Get()
                          .SetMaxBufferedBytesPerProcessForTesting(max_bytes);
    if (!previous_max_buffered_bytes_per_process_.has_value()) {
      previous_max_buffered_bytes_per_process_ = previous;
    }
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
  std::optional<size_t> previous_max_buffered_bytes_per_process_;
  std::optional<bool> previous_back_forward_cache_enabled_;
};

class ResponseBodyLoaderDrainedBytesConsumerNotificationOutOfOnStateChangeTest
    : public ResponseBodyLoaderTest {};

class ResponseBodyLoaderDrainedBytesConsumerNotificationInOnStateChangeTest
    : public ResponseBodyLoaderTest {};

TEST_F(ResponseBodyLoaderTest, Load) {
  auto task_runner = base::MakeRefCounted<scheduler::FakeTaskRunner>();
  auto* consumer = MakeGarbageCollected<ReplayingBytesConsumer>(task_runner);
  consumer->Add(Command(Command::kData, "he"));
  consumer->Add(Command(Command::kWait));
  consumer->Add(Command(Command::kData, "llo"));
  consumer->Add(Command(Command::kDone));

  auto* client = MakeGarbageCollected<TestClient>();
  auto* body_loader = MakeResponseBodyLoader(*consumer, *client, task_runner);

  EXPECT_FALSE(client->LoadingIsFinished());
  EXPECT_FALSE(client->LoadingIsFailed());
  EXPECT_TRUE(client->GetData().empty());

  body_loader->Start();

  EXPECT_FALSE(client->LoadingIsFinished());
  EXPECT_FALSE(client->LoadingIsFailed());
  EXPECT_EQ("he", client->GetData());

  task_runner->RunUntilIdle();

  EXPECT_TRUE(client->LoadingIsFinished());
  EXPECT_FALSE(client->LoadingIsFailed());
  EXPECT_EQ("hello", client->GetData());
}

TEST_F(ResponseBodyLoaderTest, LoadFailure) {
  auto task_runner = base::MakeRefCounted<scheduler::FakeTaskRunner>();
  auto* consumer = MakeGarbageCollected<ReplayingBytesConsumer>(task_runner);
  consumer->Add(Command(Command::kData, "he"));
  consumer->Add(Command(Command::kWait));
  consumer->Add(Command(Command::kData, "llo"));
  consumer->Add(Command(Command::kError));

  auto* client = MakeGarbageCollected<TestClient>();
  auto* body_loader = MakeResponseBodyLoader(*consumer, *client, task_runner);

  EXPECT_FALSE(client->LoadingIsFinished());
  EXPECT_FALSE(client->LoadingIsFailed());
  EXPECT_TRUE(client->GetData().empty());

  body_loader->Start();

  EXPECT_FALSE(client->LoadingIsFinished());
  EXPECT_FALSE(client->LoadingIsFailed());
  EXPECT_EQ("he", client->GetData());

  task_runner->RunUntilIdle();

  EXPECT_FALSE(client->LoadingIsFinished());
  EXPECT_TRUE(client->LoadingIsFailed());
  EXPECT_EQ("hello", client->GetData());
}

TEST_F(ResponseBodyLoaderTest, LoadWithDataAndDone) {
  auto task_runner = base::MakeRefCounted<scheduler::FakeTaskRunner>();
  auto* consumer = MakeGarbageCollected<ReplayingBytesConsumer>(task_runner);
  consumer->Add(Command(Command::kData, "he"));
  consumer->Add(Command(Command::kWait));
  consumer->Add(Command(Command::kDataAndDone, "llo"));

  auto* client = MakeGarbageCollected<TestClient>();
  auto* body_loader = MakeResponseBodyLoader(*consumer, *client, task_runner);

  EXPECT_FALSE(client->LoadingIsFinished());
  EXPECT_FALSE(client->LoadingIsFailed());
  EXPECT_TRUE(client->GetData().empty());

  body_loader->Start();

  EXPECT_FALSE(client->LoadingIsFinished());
  EXPECT_FALSE(client->LoadingIsFailed());
  EXPECT_EQ("he", client->GetData());

  task_runner->RunUntilIdle();

  EXPECT_TRUE(client->LoadingIsFinished());
  EXPECT_FALSE(client->LoadingIsFailed());
  EXPECT_EQ("hello", client->GetData());
}

TEST_F(ResponseBodyLoaderTest, Abort) {
  auto task_runner = base::MakeRefCounted<scheduler::FakeTaskRunner>();
  auto* consumer = MakeGarbageCollected<ReplayingBytesConsumer>(task_runner);
  consumer->Add(Command(Command::kData, "he"));
  consumer->Add(Command(Command::kWait));
  consumer->Add(Command(Command::kData, "llo"));
  consumer->Add(Command(Command::kDone));

  auto* client = MakeGarbageCollected<TestClient>(
      TestClient::Option::kAbortOnDidReceiveData);
  auto* body_loader = MakeResponseBodyLoader(*consumer, *client, task_runner);
  client->SetLoader(*body_loader);

  EXPECT_FALSE(client->LoadingIsFinished());
  EXPECT_FALSE(client->LoadingIsFailed());
  EXPECT_TRUE(client->GetData().empty());
  EXPECT_FALSE(body_loader->IsAborted());

  body_loader->Start();

  EXPECT_FALSE(client->LoadingIsFinished());
  EXPECT_FALSE(client->LoadingIsFailed());
  EXPECT_EQ("he", client->GetData());
  EXPECT_TRUE(body_loader->IsAborted());

  task_runner->RunUntilIdle();

  EXPECT_FALSE(client->LoadingIsFinished());
  EXPECT_FALSE(client->LoadingIsFailed());
  EXPECT_EQ("he", client->GetData());
  EXPECT_TRUE(body_loader->IsAborted());
}

TEST_F(ResponseBodyLoaderTest, Suspend) {
  auto task_runner = base::MakeRefCounted<scheduler::FakeTaskRunner>();
  auto* consumer = MakeGarbageCollected<ReplayingBytesConsumer>(task_runner);
  consumer->Add(Command(Command::kData, "h"));
  consumer->Add(Command(Command::kDataAndDone, "ello"));

  auto* client = MakeGarbageCollected<TestClient>(
      TestClient::Option::kSuspendOnDidReceiveData);
  auto* body_loader = MakeResponseBodyLoader(*consumer, *client, task_runner);
  client->SetLoader(*body_loader);

  EXPECT_FALSE(client->LoadingIsFinished());
  EXPECT_FALSE(client->LoadingIsFailed());
  EXPECT_TRUE(client->GetData().empty());
  EXPECT_FALSE(body_loader->IsSuspended());

  body_loader->Start();

  EXPECT_FALSE(client->LoadingIsFinished());
  EXPECT_FALSE(client->LoadingIsFailed());
  EXPECT_EQ("h", client->GetData());
  EXPECT_TRUE(body_loader->IsSuspended());

  task_runner->RunUntilIdle();

  EXPECT_FALSE(client->LoadingIsFinished());
  EXPECT_FALSE(client->LoadingIsFailed());
  EXPECT_EQ("h", client->GetData());
  EXPECT_TRUE(body_loader->IsSuspended());

  body_loader->Resume();

  EXPECT_FALSE(client->LoadingIsFinished());
  EXPECT_FALSE(client->LoadingIsFailed());
  EXPECT_EQ("h", client->GetData());
  EXPECT_FALSE(body_loader->IsSuspended());

  task_runner->RunUntilIdle();

  EXPECT_FALSE(client->LoadingIsFinished());
  EXPECT_FALSE(client->LoadingIsFailed());
  EXPECT_EQ("hello", client->GetData());
  EXPECT_TRUE(body_loader->IsSuspended());

  body_loader->Resume();

  EXPECT_FALSE(client->LoadingIsFinished());
  EXPECT_FALSE(client->LoadingIsFailed());
  EXPECT_EQ("hello", client->GetData());
  EXPECT_FALSE(body_loader->IsSuspended());

  task_runner->RunUntilIdle();

  EXPECT_TRUE(client->LoadingIsFinished());
  EXPECT_FALSE(client->LoadingIsFailed());
  EXPECT_EQ("hello", client->GetData());
  EXPECT_FALSE(body_loader->IsSuspended());
}

TEST_F(ResponseBodyLoaderTest, ReadTooBigBuffer) {
  auto task_runner = base::MakeRefCounted<scheduler::FakeTaskRunner>();
  auto* consumer = MakeGarbageCollected<ReplayingBytesConsumer>(task_runner);
  const size_t kMax = network::kMaxNumConsumedBytesInTask;

  consumer->Add(Command(Command::kData, std::string(kMax - 1, 'a')));
  consumer->Add(Command(Command::kData, std::string(2, 'b')));
  consumer->Add(Command(Command::kWait));
  consumer->Add(Command(Command::kData, std::string(kMax, 'c')));
  consumer->Add(Command(Command::kData, std::string(kMax + 3, 'd')));
  consumer->Add(Command(Command::kDone));

  auto* client = MakeGarbageCollected<TestClient>();
  auto* body_loader = MakeResponseBodyLoader(*consumer, *client, task_runner);

  EXPECT_FALSE(client->LoadingIsFinished());
  EXPECT_FALSE(client->LoadingIsFailed());
  EXPECT_TRUE(client->GetData().empty());

  body_loader->Start();

  EXPECT_FALSE(client->LoadingIsFinished());
  EXPECT_FALSE(client->LoadingIsFailed());
  EXPECT_EQ((std::string(kMax - 1, 'a') + 'b').data(), client->GetData());

  task_runner->RunUntilIdle();

  EXPECT_TRUE(client->LoadingIsFinished());
  EXPECT_FALSE(client->LoadingIsFailed());
  EXPECT_EQ((std::string(kMax - 1, 'a') + "bb" + std::string(kMax, 'c') +
             std::string(kMax + 3, 'd'))
                .data(),
            client->GetData());
}

TEST_F(ResponseBodyLoaderTest, NotDrainable) {
  auto task_runner = base::MakeRefCounted<scheduler::FakeTaskRunner>();
  auto* consumer = MakeGarbageCollected<ReplayingBytesConsumer>(task_runner);
  consumer->Add(Command(Command::kData, "he"));
  consumer->Add(Command(Command::kWait));
  consumer->Add(Command(Command::kData, "llo"));
  consumer->Add(Command(Command::kDone));

  auto* client = MakeGarbageCollected<TestClient>();
  auto* body_loader = MakeResponseBodyLoader(*consumer, *client, task_runner);

  ResponseBodyLoaderClient* intermediate_client = nullptr;
  auto data_pipe = body_loader->DrainAsDataPipe(&intermediate_client);

  ASSERT_FALSE(data_pipe);
  EXPECT_FALSE(intermediate_client);
  EXPECT_FALSE(body_loader->IsDrained());

  // We can start loading.

  EXPECT_FALSE(client->LoadingIsFinished());
  EXPECT_FALSE(client->LoadingIsFailed());
  EXPECT_TRUE(client->GetData().empty());

  body_loader->Start();

  EXPECT_FALSE(client->LoadingIsFinished());
  EXPECT_FALSE(client->LoadingIsFailed());
  EXPECT_EQ("he", client->GetData());

  task_runner->RunUntilIdle();

  EXPECT_TRUE(client->LoadingIsFinished());
  EXPECT_FALSE(client->LoadingIsFailed());
  EXPECT_EQ("hello", client->GetData());
}

TEST_F(ResponseBodyLoaderTest, DrainAsDataPipe) {
  mojo::ScopedDataPipeConsumerHandle consumer_end;
  mojo::ScopedDataPipeProducerHandle producer_end;
  auto result = mojo::CreateDataPipe(nullptr, producer_end, consumer_end);

  ASSERT_EQ(result, MOJO_RESULT_OK);

  DataPipeBytesConsumer::CompletionNotifier* completion_notifier = nullptr;

  auto task_runner = base::MakeRefCounted<scheduler::FakeTaskRunner>();
  auto* consumer = MakeGarbageCollected<DataPipeBytesConsumer>(
      task_runner, std::move(consumer_end), &completion_notifier);
  auto* client = MakeGarbageCollected<TestClient>();

  auto* body_loader = MakeResponseBodyLoader(*consumer, *client, task_runner);

  ResponseBodyLoaderClient* client_for_draining = nullptr;
  auto data_pipe = body_loader->DrainAsDataPipe(&client_for_draining);

  ASSERT_TRUE(data_pipe);
  ASSERT_TRUE(client);
  EXPECT_TRUE(body_loader->IsDrained());

  client_for_draining->DidReceiveData(base::span_from_cstring("xyz"));
  client_for_draining->DidReceiveData(base::span_from_cstring("abc"));

  EXPECT_FALSE(client->LoadingIsFinished());
  EXPECT_FALSE(client->LoadingIsFailed());
  EXPECT_EQ("xyzabc", client->GetData());

  client_for_draining->DidFinishLoadingBody();

  EXPECT_TRUE(client->LoadingIsFinished());
  EXPECT_FALSE(client->LoadingIsFailed());
  EXPECT_EQ("xyzabc", client->GetData());
}

class ResponseBodyLoaderLoadingTasksUnfreezableTest
    : public ResponseBodyLoaderTest,
      public ::testing::WithParamInterface<bool> {
 protected:
  ResponseBodyLoaderLoadingTasksUnfreezableTest() {
    if (DeferWithBackForwardCacheEnabled()) {
      scoped_feature_list_.InitAndEnableFeature(
          features::kLoadingTasksUnfreezable);
    }
    WebRuntimeFeatures::EnableBackForwardCache(
        DeferWithBackForwardCacheEnabled());
  }

  bool DeferWithBackForwardCacheEnabled() { return GetParam(); }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

TEST_P(ResponseBodyLoaderLoadingTasksUnfreezableTest,
       SuspendedThenSuspendedForBackForwardCacheThenResume) {
  if (!DeferWithBackForwardCacheEnabled())
    return;
  auto task_runner = base::MakeRefCounted<scheduler::FakeTaskRunner>();
  auto* consumer = MakeGarbageCollected<ReplayingBytesConsumer>(task_runner);
  auto* client = MakeGarbageCollected<TestClient>();
  auto* body_loader = MakeResponseBodyLoader(*consumer, *client, task_runner);
  consumer->Add(Command(Command::kData, "he"));
  body_loader->Start();
  task_runner->RunUntilIdle();
  EXPECT_EQ("he", client->GetData());
  EXPECT_FALSE(client->LoadingIsFinished());
  EXPECT_FALSE(client->LoadingIsFailed());

  // Suspend (not for back-forward cache), then add some data to |consumer|.
  body_loader->Suspend(LoaderFreezeMode::kStrict);
  consumer->Add(Command(Command::kData, "llo"));
  EXPECT_FALSE(consumer->IsCommandsEmpty());
  // Simulate the "readable again" signal.
  consumer->TriggerOnStateChange();
  task_runner->RunUntilIdle();

  // When suspended not for back-forward cache, ResponseBodyLoader won't consume
  // the data.
  EXPECT_FALSE(consumer->IsCommandsEmpty());
  EXPECT_EQ("he", client->GetData());
  EXPECT_FALSE(client->LoadingIsFinished());
  EXPECT_FALSE(client->LoadingIsFailed());

  // Suspend for back-forward cache, then add some more data to |consumer|.
  body_loader->Suspend(LoaderFreezeMode::kBufferIncoming);
  consumer->Add(Command(Command::kData, "w"));
  consumer->Add(Command(Command::kWait));
  consumer->Add(Command(Command::kData, "o"));

  // ResponseBodyLoader will buffer data when deferred for back-forward cache,
  // but won't notify the client until it's resumed.
  EXPECT_FALSE(consumer->IsCommandsEmpty());
  task_runner->RunUntilIdle();
  EXPECT_TRUE(consumer->IsCommandsEmpty());

  EXPECT_EQ("he", client->GetData());
  EXPECT_FALSE(client->LoadingIsFinished());
  EXPECT_FALSE(client->LoadingIsFailed());

  // The data received while suspended will be processed after resuming, before
  // processing newer data.
  body_loader->Resume();
  consumer->Add(Command(Command::kData, "rld"));
  consumer->Add(Command(Command::kDone));

  task_runner->RunUntilIdle();
  EXPECT_EQ("helloworld", client->GetData());
  EXPECT_TRUE(client->LoadingIsFinished());
  EXPECT_FALSE(client->LoadingIsFailed());
}

TEST_P(ResponseBodyLoaderLoadingTasksUnfreezableTest,
       FinishedWhileSuspendedThenSuspendedForBackForwardCacheThenResume) {
  if (!DeferWithBackForwardCacheEnabled())
    return;
  auto task_runner = base::MakeRefCounted<scheduler::FakeTaskRunner>();
  auto* consumer = MakeGarbageCollected<ReplayingBytesConsumer>(task_runner);
  auto* client = MakeGarbageCollected<TestClient>();
  auto* body_loader = MakeResponseBodyLoader(*consumer, *client, task_runner);
  consumer->Add(Command(Command::kData, "he"));
  body_loader->Start();
  task_runner->RunUntilIdle();
  EXPECT_EQ("he", client->GetData());
  EXPECT_FALSE(client->LoadingIsFinished());
  EXPECT_FALSE(client->LoadingIsFailed());

  // Suspend (not for back-forward cache), then add some data to |consumer| with
  // the finish signal at the end.
  body_loader->Suspend(LoaderFreezeMode::kStrict);
  consumer->Add(Command(Command::kData, "llo"));
  consumer->Add(Command(Command::kDone));
  // Simulate the "readable again" signal.
  consumer->TriggerOnStateChange();
  EXPECT_FALSE(consumer->IsCommandsEmpty());
  task_runner->RunUntilIdle();

  // When suspended not for back-forward cache, ResponseBodyLoader won't consume
  // the data, including the finish signal.
  EXPECT_FALSE(consumer->IsCommandsEmpty());
  EXPECT_EQ("he", client->GetData());
  EXPECT_FALSE(client->LoadingIsFinished());
  EXPECT_FALSE(client->LoadingIsFailed());

  // Suspend for back-forward cache.
  body_loader->Suspend(LoaderFreezeMode::kBufferIncoming);
  // ResponseBodyLoader will buffer data when deferred for back-forward cache,
  // but won't notify the client until it's resumed.
  EXPECT_FALSE(consumer->IsCommandsEmpty());
  task_runner->RunUntilIdle();
  EXPECT_TRUE(consumer->IsCommandsEmpty());

  EXPECT_EQ("he", client->GetData());
  EXPECT_FALSE(client->LoadingIsFinished());
  EXPECT_FALSE(client->LoadingIsFailed());

  // The data received while suspended will be processed after resuming,
  // including the finish signal.
  body_loader->Resume();
  task_runner->RunUntilIdle();
  EXPECT_EQ("hello", client->GetData());
  EXPECT_TRUE(client->LoadingIsFinished());
  EXPECT_FALSE(client->LoadingIsFailed());
}

TEST_P(ResponseBodyLoaderLoadingTasksUnfreezableTest,
       SuspendedForBackForwardCacheThenSuspendedThenResume) {
  if (!DeferWithBackForwardCacheEnabled())
    return;
  auto task_runner = base::MakeRefCounted<scheduler::FakeTaskRunner>();
  auto* consumer = MakeGarbageCollected<ReplayingBytesConsumer>(task_runner);
  auto* client = MakeGarbageCollected<TestClient>();
  auto* body_loader = MakeResponseBodyLoader(*consumer, *client, task_runner);
  consumer->Add(Command(Command::kData, "he"));
  body_loader->Start();
  task_runner->RunUntilIdle();

  EXPECT_EQ("he", client->GetData());
  EXPECT_FALSE(client->LoadingIsFinished());
  EXPECT_FALSE(client->LoadingIsFailed());

  // Suspend for back-forward cache, then add some more data to |consumer|.
  body_loader->Suspend(LoaderFreezeMode::kBufferIncoming);
  consumer->Add(Command(Command::kData, "llo"));
  EXPECT_FALSE(consumer->IsCommandsEmpty());
  // Simulate the "readable again" signal.
  consumer->TriggerOnStateChange();

  // ResponseBodyLoader will buffer data  when deferred for back-forward cache,
  // but won't notify the client until it's resumed.
  while (!consumer->IsCommandsEmpty()) {
    task_runner->RunUntilIdle();
  }

  EXPECT_EQ("he", client->GetData());
  EXPECT_FALSE(client->LoadingIsFinished());
  EXPECT_FALSE(client->LoadingIsFailed());

  // Suspend (not for back-forward cache), then add some data to |consumer|.
  body_loader->Suspend(LoaderFreezeMode::kStrict);
  consumer->Add(Command(Command::kData, "w"));
  consumer->Add(Command(Command::kWait));
  consumer->Add(Command(Command::kData, "o"));

  // When suspended not for back-forward cache, ResponseBodyLoader won't consume
  // the data, even with OnStateChange triggered.
  for (int i = 0; i < 3; ++i) {
    consumer->TriggerOnStateChange();
    task_runner->RunUntilIdle();
  }
  EXPECT_FALSE(consumer->IsCommandsEmpty());
  EXPECT_EQ("he", client->GetData());
  EXPECT_FALSE(client->LoadingIsFinished());
  EXPECT_FALSE(client->LoadingIsFailed());

  // The data received while suspended will be processed after resuming, before
  // processing newer data.
  body_loader->Resume();
  consumer->Add(Command(Command::kData, "rld"));
  consumer->Add(Command(Command::kDone));

  task_runner->RunUntilIdle();
  EXPECT_EQ("helloworld", client->GetData());
  EXPECT_TRUE(client->LoadingIsFinished());
  EXPECT_FALSE(client->LoadingIsFailed());
}

TEST_P(ResponseBodyLoaderLoadingTasksUnfreezableTest,
       ReadDataFromConsumerWhileSuspendedForBackForwardCacheLong) {
  if (!DeferWithBackForwardCacheEnabled())
    return;
  auto task_runner = base::MakeRefCounted<scheduler::FakeTaskRunner>();
  auto* consumer = MakeGarbageCollected<ReplayingBytesConsumer>(task_runner);
  auto* client = MakeGarbageCollected<TestClient>();
  auto* body_loader = MakeResponseBodyLoader(*consumer, *client, task_runner);
  body_loader->Start();
  task_runner->RunUntilIdle();
  EXPECT_EQ("", client->GetData());
  EXPECT_FALSE(client->LoadingIsFinished());
  EXPECT_FALSE(client->LoadingIsFailed());

  // Suspend, then add a long response body to |consumer|.
  body_loader->Suspend(LoaderFreezeMode::kBufferIncoming);
  std::string body(70000, '*');
  consumer->Add(Command(Command::kDataAndDone, body));

  // ResponseBodyLoader will buffer data when deferred, and won't notify the
  // client until it's resumed.
  EXPECT_FALSE(consumer->IsCommandsEmpty());
  // Simulate the "readable" signal.
  consumer->TriggerOnStateChange();
  while (!consumer->IsCommandsEmpty()) {
    task_runner->RunUntilIdle();
  }

  EXPECT_EQ("", client->GetData());
  EXPECT_FALSE(client->LoadingIsFinished());
  EXPECT_FALSE(client->LoadingIsFailed());

  // The data received while suspended will be processed after resuming.
  body_loader->Resume();
  task_runner->RunUntilIdle();
  EXPECT_EQ(AtomicString(body.c_str()), client->GetData());
  EXPECT_TRUE(client->LoadingIsFinished());
  EXPECT_FALSE(client->LoadingIsFailed());
}

INSTANTIATE_TEST_SUITE_P(All,
                         ResponseBodyLoaderLoadingTasksUnfreezableTest,
                         ::testing::Bool());

TEST_F(ResponseBodyLoaderTest, DrainAsDataPipeAndReportError) {
  mojo::ScopedDataPipeConsumerHandle consumer_end;
  mojo::ScopedDataPipeProducerHandle producer_end;
  auto result = mojo::CreateDataPipe(nullptr, producer_end, consumer_end);

  ASSERT_EQ(result, MOJO_RESULT_OK);

  DataPipeBytesConsumer::CompletionNotifier* completion_notifier = nullptr;

  auto task_runner = base::MakeRefCounted<scheduler::FakeTaskRunner>();
  auto* consumer = MakeGarbageCollected<DataPipeBytesConsumer>(
      task_runner, std::move(consumer_end), &completion_notifier);
  auto* client = MakeGarbageCollected<TestClient>();

  auto* body_loader = MakeResponseBodyLoader(*consumer, *client, task_runner);

  ResponseBodyLoaderClient* client_for_draining = nullptr;
  auto data_pipe = body_loader->DrainAsDataPipe(&client_for_draining);

  ASSERT_TRUE(data_pipe);
  ASSERT_TRUE(client);
  EXPECT_TRUE(body_loader->IsDrained());

  client_for_draining->DidReceiveData(base::span_from_cstring("xyz"));
  client_for_draining->DidReceiveData(base::span_from_cstring("abc"));

  EXPECT_FALSE(client->LoadingIsFinished());
  EXPECT_FALSE(client->LoadingIsFailed());
  EXPECT_EQ("xyzabc", client->GetData());

  client_for_draining->DidFailLoadingBody();

  EXPECT_FALSE(client->LoadingIsFinished());
  EXPECT_TRUE(client->LoadingIsFailed());
  EXPECT_EQ("xyzabc", client->GetData());
}

TEST_F(ResponseBodyLoaderTest, DrainAsBytesConsumer) {
  auto task_runner = base::MakeRefCounted<scheduler::FakeTaskRunner>();
  auto* original_consumer =
      MakeGarbageCollected<ReplayingBytesConsumer>(task_runner);
  original_consumer->Add(Command(Command::kData, "he"));
  original_consumer->Add(Command(Command::kWait));
  original_consumer->Add(Command(Command::kData, "l"));
  original_consumer->Add(Command(Command::kData, "lo"));
  original_consumer->Add(Command(Command::kDone));

  auto* client = MakeGarbageCollected<TestClient>();

  auto* body_loader =
      MakeResponseBodyLoader(*original_consumer, *client, task_runner);

  BytesConsumer& consumer = body_loader->DrainAsBytesConsumer();

  EXPECT_TRUE(body_loader->IsDrained());
  EXPECT_NE(&consumer, original_consumer);

  auto* reader = MakeGarbageCollected<BytesConsumerTestReader>(&consumer);

  auto result = reader->Run(task_runner.get());
  EXPECT_EQ(result.first, BytesConsumer::Result::kDone);
  EXPECT_EQ(String(result.second), "hello");
  EXPECT_FALSE(client->LoadingIsCancelled());
  EXPECT_TRUE(client->LoadingIsFinished());
  EXPECT_FALSE(client->LoadingIsFailed());
  EXPECT_EQ("hello", client->GetData());
}

TEST_F(ResponseBodyLoaderTest, QueuedResumeDoesNotReenterDrainedBytesConsumer) {
  base::test::SingleThreadTaskEnvironment task_environment;
  auto task_runner = task_environment.GetMainThreadTaskRunner();
  auto* original_consumer =
      MakeGarbageCollected<ReplayingBytesConsumer>(task_runner);
  // Leave the response open without scheduling another readable notification.
  original_consumer->Add(Command(Command::kData, "hello"));
  original_consumer->Add(Command(Command::kData, "world"));
  auto* client = MakeGarbageCollected<TestClient>();
  auto* body_loader =
      MakeResponseBodyLoader(*original_consumer, *client, task_runner);
  BytesConsumer& consumer = body_loader->DrainAsBytesConsumer();
  auto* reader = MakeGarbageCollected<ReadingClient>(consumer, *client);
  auto* notifying_client = MakeGarbageCollected<MockBytesConsumerClient>();
  consumer.SetClient(notifying_client);

  EXPECT_CALL(*notifying_client, OnStateChange())
      .WillOnce([&] {
        // Run the already queued resume task inside the notification callback.
        base::RunLoop nested_loop(base::RunLoop::Type::kNestableTasksAllowed);
        task_runner->PostTask(FROM_HERE, nested_loop.QuitClosure());
        nested_loop.Run();
        EXPECT_FALSE(reader->IsOnStateChangeCalled());
        EXPECT_EQ("hello", client->GetData());
      })
      .WillRepeatedly([&] { reader->OnStateChange(); });

  body_loader->Suspend(LoaderFreezeMode::kStrict);
  body_loader->Resume();
  original_consumer->TriggerOnStateChange();
  EXPECT_FALSE(reader->IsOnStateChangeCalled());
  EXPECT_FALSE(original_consumer->IsCommandsEmpty());

  const bool consumed_all_commands = base::test::RunUntil(
      [&] { return original_consumer->IsCommandsEmpty(); });
  testing::Mock::VerifyAndClearExpectations(notifying_client);
  ASSERT_TRUE(consumed_all_commands);
  EXPECT_TRUE(reader->IsOnStateChangeCalled());
  EXPECT_EQ("helloworld", client->GetData());
  EXPECT_EQ(PublicState::kReadableOrWaiting, consumer.GetPublicState());
  EXPECT_FALSE(client->LoadingIsFinished());
  EXPECT_FALSE(client->LoadingIsFailed());
  EXPECT_FALSE(client->LoadingIsCancelled());
}

TEST_F(ResponseBodyLoaderTest, CancelDrainedBytesConsumer) {
  auto task_runner = base::MakeRefCounted<scheduler::FakeTaskRunner>();
  auto* original_consumer =
      MakeGarbageCollected<ReplayingBytesConsumer>(task_runner);
  original_consumer->Add(Command(Command::kData, "he"));
  original_consumer->Add(Command(Command::kWait));
  original_consumer->Add(Command(Command::kData, "llo"));
  original_consumer->Add(Command(Command::kDone));

  auto* client = MakeGarbageCollected<TestClient>();

  auto* body_loader =
      MakeResponseBodyLoader(*original_consumer, *client, task_runner);

  BytesConsumer& consumer = body_loader->DrainAsBytesConsumer();

  EXPECT_TRUE(body_loader->IsDrained());
  EXPECT_NE(&consumer, original_consumer);
  consumer.Cancel();

  auto* reader = MakeGarbageCollected<BytesConsumerTestReader>(&consumer);

  auto result = reader->Run(task_runner.get());
  EXPECT_EQ(result.first, BytesConsumer::Result::kDone);
  EXPECT_EQ(String(result.second), String());

  EXPECT_FALSE(client->LoadingIsCancelled());
  EXPECT_FALSE(client->LoadingIsFinished());
  EXPECT_FALSE(client->LoadingIsFailed());

  task_runner->RunUntilIdle();

  EXPECT_TRUE(client->LoadingIsCancelled());
  EXPECT_FALSE(client->LoadingIsFinished());
  EXPECT_FALSE(client->LoadingIsFailed());
}

TEST_F(ResponseBodyLoaderTest, AbortDrainAsBytesConsumerWhileLoading) {
  auto task_runner = base::MakeRefCounted<scheduler::FakeTaskRunner>();
  auto* original_consumer =
      MakeGarbageCollected<ReplayingBytesConsumer>(task_runner);
  original_consumer->Add(Command(Command::kData, "hello"));
  original_consumer->Add(Command(Command::kDone));

  auto* client = MakeGarbageCollected<TestClient>();
  auto* body_loader =
      MakeResponseBodyLoader(*original_consumer, *client, task_runner);
  BytesConsumer& consumer = body_loader->DrainAsBytesConsumer();

  EXPECT_EQ(PublicState::kReadableOrWaiting, consumer.GetPublicState());

  body_loader->Abort();
  EXPECT_EQ(PublicState::kErrored, consumer.GetPublicState());
  EXPECT_EQ("Response body loading was aborted", consumer.GetError().Message());
}

TEST_F(ResponseBodyLoaderTest, DrainAsBytesConsumerWithError) {
  auto task_runner = base::MakeRefCounted<scheduler::FakeTaskRunner>();
  auto* original_consumer =
      MakeGarbageCollected<ReplayingBytesConsumer>(task_runner);
  original_consumer->Add(Command(Command::kData, "he"));
  original_consumer->Add(Command(Command::kWait));
  original_consumer->Add(Command(Command::kData, "llo"));
  original_consumer->Add(Command(Command::kError));

  auto* client = MakeGarbageCollected<TestClient>();

  auto* body_loader =
      MakeResponseBodyLoader(*original_consumer, *client, task_runner);

  BytesConsumer& consumer = body_loader->DrainAsBytesConsumer();

  EXPECT_TRUE(body_loader->IsDrained());
  EXPECT_NE(&consumer, original_consumer);

  auto* reader = MakeGarbageCollected<BytesConsumerTestReader>(&consumer);

  auto result = reader->Run(task_runner.get());
  EXPECT_EQ(result.first, BytesConsumer::Result::kError);
  EXPECT_EQ(String(result.second), "hello");
  EXPECT_FALSE(client->LoadingIsCancelled());
  EXPECT_FALSE(client->LoadingIsFinished());
  EXPECT_TRUE(client->LoadingIsFailed());
}

TEST_F(ResponseBodyLoaderTest, AbortAfterBytesConsumerIsDrained) {
  auto task_runner = base::MakeRefCounted<scheduler::FakeTaskRunner>();
  auto* original_consumer =
      MakeGarbageCollected<ReplayingBytesConsumer>(task_runner);
  original_consumer->Add(Command(Command::kData, "he"));
  original_consumer->Add(Command(Command::kWait));
  original_consumer->Add(Command(Command::kData, "llo"));
  original_consumer->Add(Command(Command::kDone));

  auto* client = MakeGarbageCollected<TestClient>();

  auto* body_loader =
      MakeResponseBodyLoader(*original_consumer, *client, task_runner);

  BytesConsumer& consumer = body_loader->DrainAsBytesConsumer();
  auto* bytes_consumer_client =
      MakeGarbageCollected<ReadingClient>(consumer, *client);
  consumer.SetClient(bytes_consumer_client);

  EXPECT_TRUE(body_loader->IsDrained());
  EXPECT_NE(&consumer, original_consumer);

  EXPECT_EQ(PublicState::kReadableOrWaiting, consumer.GetPublicState());
  EXPECT_FALSE(bytes_consumer_client->IsOnStateChangeCalled());
  body_loader->Abort();
  EXPECT_EQ(PublicState::kErrored, consumer.GetPublicState());
  EXPECT_TRUE(bytes_consumer_client->IsOnStateChangeCalled());

  task_runner->RunUntilIdle();

  EXPECT_FALSE(client->LoadingIsCancelled());
  EXPECT_FALSE(client->LoadingIsFinished());
  EXPECT_FALSE(client->LoadingIsFailed());
}

TEST_F(ResponseBodyLoaderTest, AbortAfterBytesConsumerIsDrainedIsNotified) {
  auto task_runner = base::MakeRefCounted<scheduler::FakeTaskRunner>();
  auto* original_consumer =
      MakeGarbageCollected<ReplayingBytesConsumer>(task_runner);

  auto* client = MakeGarbageCollected<TestClient>();

  auto* body_loader =
      MakeResponseBodyLoader(*original_consumer, *client, task_runner);

  BytesConsumer& consumer = body_loader->DrainAsBytesConsumer();

  EXPECT_TRUE(body_loader->IsDrained());
  EXPECT_NE(&consumer, original_consumer);

  EXPECT_EQ(PublicState::kReadableOrWaiting, consumer.GetPublicState());
  body_loader->Abort();
  EXPECT_EQ(PublicState::kErrored, consumer.GetPublicState());

  task_runner->RunUntilIdle();

  EXPECT_FALSE(client->LoadingIsCancelled());
  EXPECT_FALSE(client->LoadingIsFinished());
  EXPECT_FALSE(client->LoadingIsFailed());
}

TEST_F(ResponseBodyLoaderDrainedBytesConsumerNotificationOutOfOnStateChangeTest,
       BeginReadAndDone) {
  auto task_runner = base::MakeRefCounted<scheduler::FakeTaskRunner>();
  auto* original_consumer =
      MakeGarbageCollected<ReplayingBytesConsumer>(task_runner);
  original_consumer->Add(Command(Command::kWait));
  original_consumer->Add(Command(Command::kDataAndDone, "hello"));
  original_consumer->Add(Command(Command::kDone));

  auto* client = MakeGarbageCollected<TestClient>();

  auto* body_loader =
      MakeResponseBodyLoader(*original_consumer, *client, task_runner);
  BytesConsumer& consumer = body_loader->DrainAsBytesConsumer();

  base::span<const char> buffer;
  Result result = consumer.BeginRead(buffer);

  EXPECT_EQ(result, Result::kShouldWait);
  EXPECT_FALSE(client->LoadingIsCancelled());
  EXPECT_FALSE(client->LoadingIsFinished());
  EXPECT_FALSE(client->LoadingIsFailed());

  task_runner->RunUntilIdle();
  EXPECT_FALSE(client->LoadingIsCancelled());
  EXPECT_FALSE(client->LoadingIsFinished());
  EXPECT_FALSE(client->LoadingIsFailed());

  result = consumer.BeginRead(buffer);
  EXPECT_EQ(result, Result::kOk);
  ASSERT_EQ(buffer.size(), 5u);
  EXPECT_FALSE(client->LoadingIsCancelled());
  EXPECT_FALSE(client->LoadingIsFinished());
  EXPECT_FALSE(client->LoadingIsFailed());

  result = consumer.EndRead(buffer.size());
  EXPECT_EQ(result, Result::kDone);
  EXPECT_FALSE(client->LoadingIsCancelled());
  EXPECT_FALSE(client->LoadingIsFinished());
  EXPECT_FALSE(client->LoadingIsFailed());

  task_runner->RunUntilIdle();
  EXPECT_FALSE(client->LoadingIsCancelled());
  EXPECT_TRUE(client->LoadingIsFinished());
  EXPECT_FALSE(client->LoadingIsFailed());
}

TEST_F(ResponseBodyLoaderDrainedBytesConsumerNotificationOutOfOnStateChangeTest,
       BeginReadAndError) {
  auto task_runner = base::MakeRefCounted<scheduler::FakeTaskRunner>();
  auto* original_consumer =
      MakeGarbageCollected<ReplayingBytesConsumer>(task_runner);
  original_consumer->Add(Command(Command::kWait));
  original_consumer->Add(Command(Command::kData, "hello"));
  original_consumer->Add(Command(Command::kError));

  auto* client = MakeGarbageCollected<TestClient>();

  auto* body_loader =
      MakeResponseBodyLoader(*original_consumer, *client, task_runner);
  BytesConsumer& consumer = body_loader->DrainAsBytesConsumer();

  base::span<const char> buffer;
  Result result = consumer.BeginRead(buffer);

  EXPECT_EQ(result, Result::kShouldWait);
  EXPECT_FALSE(client->LoadingIsCancelled());
  EXPECT_FALSE(client->LoadingIsFinished());
  EXPECT_FALSE(client->LoadingIsFailed());

  task_runner->RunUntilIdle();
  EXPECT_FALSE(client->LoadingIsCancelled());
  EXPECT_FALSE(client->LoadingIsFinished());
  EXPECT_FALSE(client->LoadingIsFailed());

  result = consumer.BeginRead(buffer);
  EXPECT_EQ(result, Result::kOk);
  ASSERT_EQ(buffer.size(), 5u);
  EXPECT_FALSE(client->LoadingIsCancelled());
  EXPECT_FALSE(client->LoadingIsFinished());
  EXPECT_FALSE(client->LoadingIsFailed());

  result = consumer.EndRead(buffer.size());
  EXPECT_EQ(result, Result::kOk);
  EXPECT_FALSE(client->LoadingIsCancelled());
  EXPECT_FALSE(client->LoadingIsFinished());
  EXPECT_FALSE(client->LoadingIsFailed());

  result = consumer.BeginRead(buffer);
  EXPECT_EQ(result, Result::kError);
  EXPECT_FALSE(client->LoadingIsCancelled());
  EXPECT_FALSE(client->LoadingIsFinished());
  EXPECT_FALSE(client->LoadingIsFailed());

  task_runner->RunUntilIdle();
  EXPECT_FALSE(client->LoadingIsCancelled());
  EXPECT_FALSE(client->LoadingIsFinished());
  EXPECT_TRUE(client->LoadingIsFailed());
}

TEST_F(ResponseBodyLoaderDrainedBytesConsumerNotificationOutOfOnStateChangeTest,
       EndReadAndDone) {
  auto task_runner = base::MakeRefCounted<scheduler::FakeTaskRunner>();
  auto* original_consumer =
      MakeGarbageCollected<ReplayingBytesConsumer>(task_runner);
  original_consumer->Add(Command(Command::kWait));
  original_consumer->Add(Command(Command::kDataAndDone, "hello"));

  auto* client = MakeGarbageCollected<TestClient>();

  auto* body_loader =
      MakeResponseBodyLoader(*original_consumer, *client, task_runner);
  BytesConsumer& consumer = body_loader->DrainAsBytesConsumer();

  base::span<const char> buffer;
  Result result = consumer.BeginRead(buffer);

  EXPECT_EQ(result, Result::kShouldWait);
  EXPECT_FALSE(client->LoadingIsCancelled());
  EXPECT_FALSE(client->LoadingIsFinished());
  EXPECT_FALSE(client->LoadingIsFailed());

  task_runner->RunUntilIdle();
  EXPECT_FALSE(client->LoadingIsCancelled());
  EXPECT_FALSE(client->LoadingIsFinished());
  EXPECT_FALSE(client->LoadingIsFailed());

  result = consumer.BeginRead(buffer);
  EXPECT_EQ(result, Result::kOk);
  EXPECT_FALSE(client->LoadingIsCancelled());
  EXPECT_FALSE(client->LoadingIsFinished());
  EXPECT_FALSE(client->LoadingIsFailed());
  ASSERT_EQ(5u, buffer.size());
  EXPECT_EQ(String(base::as_bytes(buffer)), "hello");

  task_runner->RunUntilIdle();
  EXPECT_FALSE(client->LoadingIsCancelled());
  EXPECT_FALSE(client->LoadingIsFinished());
  EXPECT_FALSE(client->LoadingIsFailed());

  result = consumer.EndRead(buffer.size());
  EXPECT_EQ(result, Result::kDone);
  EXPECT_FALSE(client->LoadingIsCancelled());
  EXPECT_FALSE(client->LoadingIsFinished());
  EXPECT_FALSE(client->LoadingIsFailed());

  task_runner->RunUntilIdle();
  EXPECT_FALSE(client->LoadingIsCancelled());
  EXPECT_TRUE(client->LoadingIsFinished());
  EXPECT_FALSE(client->LoadingIsFailed());
}

TEST_F(ResponseBodyLoaderDrainedBytesConsumerNotificationOutOfOnStateChangeTest,
       DrainAsDataPipeHandsOutClient) {
  mojo::ScopedDataPipeConsumerHandle consumer_end;
  mojo::ScopedDataPipeProducerHandle producer_end;
  ASSERT_EQ(mojo::CreateDataPipe(nullptr, producer_end, consumer_end),
            MOJO_RESULT_OK);

  DataPipeBytesConsumer::CompletionNotifier* completion_notifier = nullptr;
  auto task_runner = base::MakeRefCounted<scheduler::FakeTaskRunner>();
  auto* original_consumer = MakeGarbageCollected<DataPipeBytesConsumer>(
      task_runner, std::move(consumer_end), &completion_notifier);
  auto* client = MakeGarbageCollected<TestClient>();
  auto* body_loader =
      MakeResponseBodyLoader(*original_consumer, *client, task_runner);

  DrainedDataPipeClient* drained_client = nullptr;
  EXPECT_TRUE(
      body_loader->DrainAsBytesConsumer().DrainAsDataPipe(&drained_client));
  ASSERT_TRUE(drained_client);

  drained_client->WillCreateBlobFromDrainedDataPipe();
  EXPECT_EQ(1, client->WillCreateBlobCount());
  drained_client->DidCreateBlobFromDrainedDataPipe(nullptr);
  EXPECT_EQ(1, client->DidCreateBlobCount());
}

TEST_F(ResponseBodyLoaderDrainedBytesConsumerNotificationOutOfOnStateChangeTest,
       BlobFromDrainedDataPipeIsDroppedAfterAbort) {
  mojo::ScopedDataPipeConsumerHandle consumer_end;
  mojo::ScopedDataPipeProducerHandle producer_end;
  ASSERT_EQ(mojo::CreateDataPipe(nullptr, producer_end, consumer_end),
            MOJO_RESULT_OK);

  DataPipeBytesConsumer::CompletionNotifier* completion_notifier = nullptr;
  auto task_runner = base::MakeRefCounted<scheduler::FakeTaskRunner>();
  auto* original_consumer = MakeGarbageCollected<DataPipeBytesConsumer>(
      task_runner, std::move(consumer_end), &completion_notifier);
  auto* client = MakeGarbageCollected<TestClient>();
  auto* body_loader =
      MakeResponseBodyLoader(*original_consumer, *client, task_runner);

  DrainedDataPipeClient* drained_client = nullptr;
  EXPECT_TRUE(
      body_loader->DrainAsBytesConsumer().DrainAsDataPipe(&drained_client));
  ASSERT_TRUE(drained_client);
  drained_client->WillCreateBlobFromDrainedDataPipe();
  EXPECT_EQ(1, client->WillCreateBlobCount());

  body_loader->Abort();

  drained_client->DidCreateBlobFromDrainedDataPipe(nullptr);
  EXPECT_EQ(0, client->DidCreateBlobCount());
}

TEST_F(ResponseBodyLoaderDrainedBytesConsumerNotificationOutOfOnStateChangeTest,
       DrainAsDataPipe) {
  mojo::ScopedDataPipeConsumerHandle consumer_end;
  mojo::ScopedDataPipeProducerHandle producer_end;
  auto result = mojo::CreateDataPipe(nullptr, producer_end, consumer_end);

  ASSERT_EQ(result, MOJO_RESULT_OK);

  DataPipeBytesConsumer::CompletionNotifier* completion_notifier = nullptr;

  auto task_runner = base::MakeRefCounted<scheduler::FakeTaskRunner>();
  auto* original_consumer = MakeGarbageCollected<DataPipeBytesConsumer>(
      task_runner, std::move(consumer_end), &completion_notifier);
  auto* client = MakeGarbageCollected<TestClient>();

  auto* body_loader =
      MakeResponseBodyLoader(*original_consumer, *client, task_runner);

  BytesConsumer& consumer = body_loader->DrainAsBytesConsumer();

  EXPECT_TRUE(consumer.DrainAsDataPipe(nullptr));

  task_runner->RunUntilIdle();

  EXPECT_FALSE(client->LoadingIsCancelled());
  EXPECT_FALSE(client->LoadingIsFinished());
  EXPECT_FALSE(client->LoadingIsFailed());

  completion_notifier->SignalComplete();

  EXPECT_FALSE(client->LoadingIsCancelled());
  EXPECT_TRUE(client->LoadingIsFinished());
  EXPECT_FALSE(client->LoadingIsFailed());
}

TEST_F(ResponseBodyLoaderDrainedBytesConsumerNotificationOutOfOnStateChangeTest,
       Cancel) {
  auto task_runner = base::MakeRefCounted<scheduler::FakeTaskRunner>();
  auto* original_consumer =
      MakeGarbageCollected<ReplayingBytesConsumer>(task_runner);
  original_consumer->Add(Command(Command::kWait));

  auto* client = MakeGarbageCollected<TestClient>();

  auto* body_loader =
      MakeResponseBodyLoader(*original_consumer, *client, task_runner);
  BytesConsumer& consumer = body_loader->DrainAsBytesConsumer();

  task_runner->RunUntilIdle();
  EXPECT_FALSE(client->LoadingIsCancelled());
  EXPECT_FALSE(client->LoadingIsFinished());
  EXPECT_FALSE(client->LoadingIsFailed());

  consumer.Cancel();
  EXPECT_FALSE(client->LoadingIsCancelled());
  EXPECT_FALSE(client->LoadingIsFinished());
  EXPECT_FALSE(client->LoadingIsFailed());

  task_runner->RunUntilIdle();
  EXPECT_TRUE(client->LoadingIsCancelled());
  EXPECT_FALSE(client->LoadingIsFinished());
  EXPECT_FALSE(client->LoadingIsFailed());
}

TEST_F(ResponseBodyLoaderDrainedBytesConsumerNotificationInOnStateChangeTest,
       BeginReadAndDone) {
  auto task_runner = base::MakeRefCounted<scheduler::FakeTaskRunner>();
  auto* original_consumer =
      MakeGarbageCollected<ReplayingBytesConsumer>(task_runner);
  original_consumer->Add(Command(Command::kWait));
  original_consumer->Add(Command(Command::kDone));

  auto* client = MakeGarbageCollected<TestClient>();

  auto* body_loader =
      MakeResponseBodyLoader(*original_consumer, *client, task_runner);

  BytesConsumer& consumer = body_loader->DrainAsBytesConsumer();
  auto* reading_client = MakeGarbageCollected<ReadingClient>(consumer, *client);
  consumer.SetClient(reading_client);

  base::span<const char> buffer;
  // This BeginRead posts a task which calls OnStateChange.
  Result result = consumer.BeginRead(buffer);
  EXPECT_EQ(result, Result::kShouldWait);

  // We'll see the change without waiting for another task.
  task_runner->PostTask(FROM_HERE,
                        base::BindOnce(
                            [](TestClient* client) {
                              EXPECT_FALSE(client->LoadingIsCancelled());
                              EXPECT_TRUE(client->LoadingIsFinished());
                              EXPECT_FALSE(client->LoadingIsFailed());
                            },
                            WrapPersistent(client)));

  task_runner->RunUntilIdle();

  EXPECT_TRUE(reading_client->IsOnStateChangeCalled());
  EXPECT_FALSE(client->LoadingIsCancelled());
  EXPECT_TRUE(client->LoadingIsFinished());
  EXPECT_FALSE(client->LoadingIsFailed());
}

TEST_F(ResponseBodyLoaderDrainedBytesConsumerNotificationInOnStateChangeTest,
       BeginReadAndError) {
  auto task_runner = base::MakeRefCounted<scheduler::FakeTaskRunner>();
  auto* original_consumer =
      MakeGarbageCollected<ReplayingBytesConsumer>(task_runner);
  original_consumer->Add(Command(Command::kWait));
  original_consumer->Add(Command(Command::kError));

  auto* client = MakeGarbageCollected<TestClient>();

  auto* body_loader =
      MakeResponseBodyLoader(*original_consumer, *client, task_runner);

  BytesConsumer& consumer = body_loader->DrainAsBytesConsumer();
  auto* reading_client = MakeGarbageCollected<ReadingClient>(consumer, *client);
  consumer.SetClient(reading_client);

  base::span<const char> buffer;
  // This BeginRead posts a task which calls OnStateChange.
  Result result = consumer.BeginRead(buffer);
  EXPECT_EQ(result, Result::kShouldWait);

  // We'll see the change without waiting for another task.
  task_runner->PostTask(FROM_HERE,
                        base::BindOnce(
                            [](TestClient* client) {
                              EXPECT_FALSE(client->LoadingIsCancelled());
                              EXPECT_FALSE(client->LoadingIsFinished());
                              EXPECT_TRUE(client->LoadingIsFailed());
                            },
                            WrapPersistent(client)));

  task_runner->RunUntilIdle();

  EXPECT_TRUE(reading_client->IsOnStateChangeCalled());
  EXPECT_FALSE(client->LoadingIsCancelled());
  EXPECT_FALSE(client->LoadingIsFinished());
  EXPECT_TRUE(client->LoadingIsFailed());
}

TEST_F(ResponseBodyLoaderDrainedBytesConsumerNotificationInOnStateChangeTest,
       EndReadAndDone) {
  auto task_runner = base::MakeRefCounted<scheduler::FakeTaskRunner>();
  auto* original_consumer =
      MakeGarbageCollected<ReplayingBytesConsumer>(task_runner);
  original_consumer->Add(Command(Command::kWait));
  original_consumer->Add(Command(Command::kDataAndDone, "hahaha"));

  auto* client = MakeGarbageCollected<TestClient>();

  auto* body_loader =
      MakeResponseBodyLoader(*original_consumer, *client, task_runner);

  BytesConsumer& consumer = body_loader->DrainAsBytesConsumer();
  auto* reading_client = MakeGarbageCollected<ReadingClient>(consumer, *client);
  consumer.SetClient(reading_client);

  base::span<const char> buffer;
  // This BeginRead posts a task which calls OnStateChange.
  Result result = consumer.BeginRead(buffer);
  EXPECT_EQ(result, Result::kShouldWait);

  // We'll see the change without waiting for another task.
  task_runner->PostTask(FROM_HERE,
                        base::BindOnce(
                            [](TestClient* client) {
                              EXPECT_FALSE(client->LoadingIsCancelled());
                              EXPECT_TRUE(client->LoadingIsFinished());
                              EXPECT_FALSE(client->LoadingIsFailed());
                            },
                            WrapPersistent(client)));

  task_runner->RunUntilIdle();

  EXPECT_TRUE(reading_client->IsOnStateChangeCalled());
  EXPECT_FALSE(client->LoadingIsCancelled());
  EXPECT_TRUE(client->LoadingIsFinished());
  EXPECT_FALSE(client->LoadingIsFailed());
}

TEST_F(ResponseBodyLoaderDrainedBytesConsumerNotificationInOnStateChangeTest,
       CancelAfterDone) {
  auto task_runner = base::MakeRefCounted<scheduler::FakeTaskRunner>();
  auto* original_consumer =
      MakeGarbageCollected<ReplayingBytesConsumer>(task_runner);
  original_consumer->Add(Command(Command::kWait));
  original_consumer->Add(Command(Command::kDone));

  auto* client = MakeGarbageCollected<TestClient>();

  auto* body_loader =
      MakeResponseBodyLoader(*original_consumer, *client, task_runner);

  BytesConsumer& consumer = body_loader->DrainAsBytesConsumer();
  auto* reading_client = MakeGarbageCollected<ReadingClient>(
      consumer, *client, /*cancel_when_closed_or_errored=*/true);
  consumer.SetClient(reading_client);

  base::span<const char> buffer;
  // This BeginRead posts a task which calls OnStateChange.
  Result result = consumer.BeginRead(buffer);
  EXPECT_EQ(result, Result::kShouldWait);

  task_runner->RunUntilIdle();

  EXPECT_TRUE(reading_client->IsOnStateChangeCalled());
  EXPECT_FALSE(client->LoadingIsCancelled());
  EXPECT_TRUE(client->LoadingIsFinished());
  EXPECT_FALSE(client->LoadingIsFailed());
}

TEST_F(ResponseBodyLoaderDrainedBytesConsumerNotificationInOnStateChangeTest,
       CancelAfterError) {
  auto task_runner = base::MakeRefCounted<scheduler::FakeTaskRunner>();
  auto* original_consumer =
      MakeGarbageCollected<ReplayingBytesConsumer>(task_runner);
  original_consumer->Add(Command(Command::kWait));
  original_consumer->Add(Command(Command::kError));

  auto* client = MakeGarbageCollected<TestClient>();

  auto* body_loader =
      MakeResponseBodyLoader(*original_consumer, *client, task_runner);

  BytesConsumer& consumer = body_loader->DrainAsBytesConsumer();
  auto* reading_client = MakeGarbageCollected<ReadingClient>(
      consumer, *client, /*cancel_when_closed_or_errored=*/true);
  consumer.SetClient(reading_client);

  base::span<const char> buffer;
  // This BeginRead posts a task which calls OnStateChange.
  Result result = consumer.BeginRead(buffer);
  EXPECT_EQ(result, Result::kShouldWait);

  task_runner->RunUntilIdle();

  EXPECT_TRUE(reading_client->IsOnStateChangeCalled());
  EXPECT_FALSE(client->LoadingIsCancelled());
  EXPECT_FALSE(client->LoadingIsFinished());
  EXPECT_TRUE(client->LoadingIsFailed());
}

class ResponseBodyLoaderTestAllowDrainAsBytesConsumerInBFCache
    : public ResponseBodyLoaderTest {
 protected:
  ResponseBodyLoaderTestAllowDrainAsBytesConsumerInBFCache() {
    scoped_feature_list_.InitWithFeatures(
        {features::kAllowDatapipeDrainedAsBytesConsumerInBFCache,
         features::kLoadingTasksUnfreezable},
        {});
    WebRuntimeFeatures::EnableBackForwardCache(true);
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

// Test that when response loader is suspended for back/forward cache and the
// datapipe is drained as bytes consumer, the data keeps processing without
// firing `DidFinishLoadingBody()`, which will be dispatched after resume.
TEST_F(ResponseBodyLoaderTestAllowDrainAsBytesConsumerInBFCache,
       DrainAsBytesConsumer) {
  auto task_runner = base::MakeRefCounted<scheduler::FakeTaskRunner>();
  auto* original_consumer =
      MakeGarbageCollected<ReplayingBytesConsumer>(task_runner);
  original_consumer->Add(Command(Command::kData, "he"));
  original_consumer->Add(Command(Command::kWait));
  original_consumer->Add(Command(Command::kData, "l"));
  original_consumer->Add(Command(Command::kData, "lo"));

  auto* client = MakeGarbageCollected<TestClient>();

  auto* body_loader =
      MakeResponseBodyLoader(*original_consumer, *client, task_runner);

  BytesConsumer& consumer = body_loader->DrainAsBytesConsumer();

  EXPECT_TRUE(body_loader->IsDrained());
  EXPECT_NE(&consumer, original_consumer);

  // Suspend for back-forward cache, then add some more data to |consumer|.
  body_loader->Suspend(LoaderFreezeMode::kBufferIncoming);
  original_consumer->Add(Command(Command::kData, "world"));
  original_consumer->Add(Command(Command::kDone));

  auto* reader = MakeGarbageCollected<BytesConsumerTestReader>(&consumer);

  auto result = reader->Run(task_runner.get());
  EXPECT_EQ(result.first, BytesConsumer::Result::kDone);
  EXPECT_EQ(String(result.second), "helloworld");
  // Check that `DidFinishLoadingBody()` has not been called.
  EXPECT_FALSE(client->LoadingIsCancelled());
  EXPECT_FALSE(client->LoadingIsFinished());
  EXPECT_FALSE(client->LoadingIsFailed());
  EXPECT_EQ("helloworld", client->GetData());

  // Resume the body loader.
  body_loader->Resume();
  task_runner->RunUntilIdle();
  // Check that `DidFinishLoadingBody()` has now been called.
  EXPECT_FALSE(client->LoadingIsCancelled());
  EXPECT_TRUE(client->LoadingIsFinished());
  EXPECT_FALSE(client->LoadingIsFailed());
}

// Regression test for b/564248014:
// Once a drained `DelegatingBytesConsumer` reaches `State::kDone`
// (`PublicState::kClosed`), aborting the `ResponseBodyLoader` before
// `DidFinishLoadingBody` runs must not retroactively flip `GetPublicState()`
// from `PublicState::kClosed` to `PublicState::kErrored`.
TEST_F(ResponseBodyLoaderTest,
       AbortAfterDrainedBytesConsumerDoneDoesNotFlipStateToErrored) {
  auto task_runner = base::MakeRefCounted<scheduler::FakeTaskRunner>();
  auto* original_consumer =
      MakeGarbageCollected<ReplayingBytesConsumer>(task_runner);
  original_consumer->Add(Command(Command::kData, "hello"));
  original_consumer->Add(Command(Command::kDone));

  auto* client = MakeGarbageCollected<TestClient>();
  auto* body_loader =
      MakeResponseBodyLoader(*original_consumer, *client, task_runner);

  BytesConsumer& consumer = body_loader->DrainAsBytesConsumer();
  auto* reader = MakeGarbageCollected<BytesConsumerTestReader>(&consumer);
  auto result = reader->Run(task_runner.get());
  EXPECT_EQ(result.first, Result::kDone);
  EXPECT_EQ(String(result.second), "hello");
  EXPECT_EQ(PublicState::kClosed, consumer.GetPublicState());

  // Abort the loader after the drained consumer has already reached kClosed.
  body_loader->Abort();

  // Terminal state kClosed must be preserved.
  EXPECT_EQ(PublicState::kClosed, consumer.GetPublicState());
  base::span<const char> buffer;
  EXPECT_EQ(Result::kDone, consumer.BeginRead(buffer));
}

// Verifies that when the underlying BytesConsumer is already kClosed while
// DelegatingBytesConsumer is still in State::kLoading, aborting the loader
// keeps both GetPublicState() as kClosed and BeginRead() returning kDone.
TEST_F(ResponseBodyLoaderTest,
       AbortWhenUnderlyingConsumerAlreadyClosedPreservesClosedState) {
  auto task_runner = base::MakeRefCounted<scheduler::FakeTaskRunner>();
  auto* closed_underlying = BytesConsumer::CreateClosed();
  auto* client = MakeGarbageCollected<TestClient>();
  auto* body_loader =
      MakeResponseBodyLoader(*closed_underlying, *client, task_runner);
  BytesConsumer& consumer = body_loader->DrainAsBytesConsumer();
  EXPECT_EQ(PublicState::kClosed, consumer.GetPublicState());

  body_loader->Abort();
  EXPECT_EQ(PublicState::kClosed, consumer.GetPublicState());
  base::span<const char> buffer;
  EXPECT_EQ(Result::kDone, consumer.BeginRead(buffer));
}

// Verifies that when the underlying BytesConsumer is kReadableOrWaiting when
// Abort() is called, closing the underlying consumer or cancelling later does
// not retroactively flip PublicState::kErrored to PublicState::kClosed.
TEST_F(ResponseBodyLoaderTest,
       AbortWhenUnderlyingConsumerReadablePreservesErroredState) {
  auto task_runner = base::MakeRefCounted<scheduler::FakeTaskRunner>();
  auto* replaying_underlying =
      MakeGarbageCollected<ReplayingBytesConsumer>(task_runner);
  replaying_underlying->Add(Command(Command::kDone));
  auto* client = MakeGarbageCollected<TestClient>();
  auto* body_loader =
      MakeResponseBodyLoader(*replaying_underlying, *client, task_runner);
  BytesConsumer& consumer = body_loader->DrainAsBytesConsumer();
  EXPECT_EQ(PublicState::kReadableOrWaiting, consumer.GetPublicState());

  body_loader->Abort();
  EXPECT_EQ(PublicState::kErrored, consumer.GetPublicState());

  // Advance underlying consumer to kClosed and attempt Cancel().
  base::span<const char> buffer;
  EXPECT_EQ(Result::kDone, replaying_underlying->BeginRead(buffer));
  EXPECT_EQ(PublicState::kClosed, replaying_underlying->GetPublicState());
  consumer.Cancel();

  EXPECT_EQ(PublicState::kErrored, consumer.GetPublicState());
  EXPECT_EQ(Result::kError, consumer.BeginRead(buffer));
}

// Verifies that calling Cancel() after the underlying BytesConsumer has already
// errored (while DelegatingBytesConsumer is still in State::kLoading) preserves
// PublicState::kErrored instead of flipping it to PublicState::kClosed.
TEST_F(ResponseBodyLoaderTest,
       CancelWhenUnderlyingConsumerAlreadyErroredPreservesErroredState) {
  auto task_runner = base::MakeRefCounted<scheduler::FakeTaskRunner>();
  auto* errored_underlying =
      BytesConsumer::CreateErrored(BytesConsumer::Error("error"));
  auto* client = MakeGarbageCollected<TestClient>();
  auto* body_loader =
      MakeResponseBodyLoader(*errored_underlying, *client, task_runner);
  BytesConsumer& consumer = body_loader->DrainAsBytesConsumer();
  EXPECT_EQ(PublicState::kErrored, consumer.GetPublicState());

  consumer.Cancel();

  EXPECT_EQ(PublicState::kErrored, consumer.GetPublicState());
  base::span<const char> buffer;
  EXPECT_EQ(Result::kError, consumer.BeginRead(buffer));
}

// Regression test for https://issues.chromium.org/issues/571671613:
// a readable notification delivered while the loader is suspended (page freeze,
// LoaderFreezeMode::kStrict) is swallowed by the drained
// DelegatingBytesConsumer. Resume() must re-notify it, otherwise the body
// stream stalls forever.
TEST_F(ResponseBodyLoaderTest,
       DrainedBytesConsumerIsNotifiedOnResumeAfterNotificationWhileSuspended) {
  auto task_runner = base::MakeRefCounted<scheduler::FakeTaskRunner>();
  auto* original_consumer =
      MakeGarbageCollected<ReplayingBytesConsumer>(task_runner);
  original_consumer->Add(Command(Command::kWait));
  original_consumer->Add(Command(Command::kData, "hello"));
  original_consumer->Add(Command(Command::kDone));

  auto* client = MakeGarbageCollected<TestClient>();
  auto* body_loader =
      MakeResponseBodyLoader(*original_consumer, *client, task_runner);
  BytesConsumer& consumer = body_loader->DrainAsBytesConsumer();
  auto* reading_client = MakeGarbageCollected<ReadingClient>(consumer, *client);
  consumer.SetClient(reading_client);

  // Nothing to read yet; the underlying consumer schedules a readable
  // notification.
  base::span<const char> buffer;
  EXPECT_EQ(Result::kShouldWait, consumer.BeginRead(buffer));

  // The page freezes before the notification is delivered.
  body_loader->Suspend(LoaderFreezeMode::kStrict);
  task_runner->RunUntilIdle();
  EXPECT_FALSE(reading_client->IsOnStateChangeCalled());

  body_loader->Resume();
  task_runner->RunUntilIdle();

  EXPECT_TRUE(reading_client->IsOnStateChangeCalled());
  EXPECT_EQ("hello", client->GetData());
  EXPECT_TRUE(client->LoadingIsFinished());
  EXPECT_FALSE(client->LoadingIsFailed());
  EXPECT_FALSE(client->LoadingIsCancelled());
}

TEST_F(ResponseBodyLoaderTest, AbortDuringDrainedBytesConsumerTwoPhaseRead) {
  base::test::SingleThreadTaskEnvironment task_environment;
  auto task_runner = task_environment.GetMainThreadTaskRunner();
  MojoCreateDataPipeOptions options{sizeof(MojoCreateDataPipeOptions),
                                    MOJO_CREATE_DATA_PIPE_FLAG_NONE, 1, 65536};
  mojo::ScopedDataPipeProducerHandle producer;
  mojo::ScopedDataPipeConsumerHandle consumer_handle;
  ASSERT_EQ(MOJO_RESULT_OK,
            mojo::CreateDataPipe(&options, producer, consumer_handle));

  DataPipeBytesConsumer::CompletionNotifier* notifier = nullptr;
  auto* data_pipe_consumer = MakeGarbageCollected<DataPipeBytesConsumer>(
      task_runner, std::move(consumer_handle), &notifier);
  ASSERT_TRUE(notifier);

  auto* client = MakeGarbageCollected<TestClient>();
  auto* body_loader =
      MakeResponseBodyLoader(*data_pipe_consumer, *client, task_runner);
  BytesConsumer& drained = body_loader->DrainAsBytesConsumer();

  class AbortInReadClient final : public GarbageCollected<AbortInReadClient>,
                                  public BytesConsumer::Client {
   public:
    AbortInReadClient(BytesConsumer& consumer,
                      ResponseBodyLoader& loader,
                      DataPipeBytesConsumer::CompletionNotifier& notifier)
        : consumer_(consumer), loader_(loader), notifier_(notifier) {}

    void OnStateChange() override {
      ++on_state_change_count_;
      if (in_read_) {
        reentered_during_read_ = true;
        return;
      }
      base::span<const char> buffer;
      Result result = consumer_->BeginRead(buffer);
      if (result != Result::kOk) {
        return;
      }
      in_read_ = true;
      loader_->Abort();
      notifier_->SignalError(BytesConsumer::Error("aborted"));
      read_data_.Append(base::as_bytes(buffer));
      end_read_result_ = consumer_->EndRead(buffer.size());
      in_read_ = false;
    }

    String DebugName() const override { return "AbortInReadClient"; }
    void Trace(Visitor* visitor) const override {
      visitor->Trace(consumer_);
      visitor->Trace(loader_);
      visitor->Trace(notifier_);
      BytesConsumer::Client::Trace(visitor);
    }

    int OnStateChangeCount() const { return on_state_change_count_; }
    bool ReenteredDuringRead() const { return reentered_during_read_; }
    String ReadData() { return read_data_.ToString(); }
    Result EndReadResult() const { return end_read_result_; }

   private:
    Member<BytesConsumer> consumer_;
    Member<ResponseBodyLoader> loader_;
    Member<DataPipeBytesConsumer::CompletionNotifier> notifier_;
    int on_state_change_count_ = 0;
    bool in_read_ = false;
    bool reentered_during_read_ = false;
    StringBuilder read_data_;
    Result end_read_result_ = Result::kOk;
  };

  auto* abort_client =
      MakeGarbageCollected<AbortInReadClient>(drained, *body_loader, *notifier);
  drained.SetClient(abort_client);

  base::span<const char> initial_buffer;
  EXPECT_EQ(Result::kShouldWait, drained.BeginRead(initial_buffer));

  size_t written = 0;
  ASSERT_EQ(MOJO_RESULT_OK,
            producer->WriteData(base::byte_span_from_cstring("chunk"),
                                MOJO_WRITE_DATA_FLAG_ALL_OR_NONE, written));
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return abort_client->OnStateChangeCount() == 1; }));

  EXPECT_EQ(1, abort_client->OnStateChangeCount());
  EXPECT_FALSE(abort_client->ReenteredDuringRead());
  EXPECT_EQ("chunk", abort_client->ReadData());
  EXPECT_EQ(Result::kError, abort_client->EndReadResult());
  EXPECT_EQ(PublicState::kErrored, drained.GetPublicState());
}

TEST_F(ResponseBodyLoaderTest,
       SignalErrorWithoutAbortDuringDrainedBytesConsumerTwoPhaseRead) {
  base::test::SingleThreadTaskEnvironment task_environment;
  auto task_runner = task_environment.GetMainThreadTaskRunner();
  MojoCreateDataPipeOptions options{sizeof(MojoCreateDataPipeOptions),
                                    MOJO_CREATE_DATA_PIPE_FLAG_NONE, 1, 65536};
  mojo::ScopedDataPipeProducerHandle producer;
  mojo::ScopedDataPipeConsumerHandle consumer_handle;
  ASSERT_EQ(MOJO_RESULT_OK,
            mojo::CreateDataPipe(&options, producer, consumer_handle));

  DataPipeBytesConsumer::CompletionNotifier* notifier = nullptr;
  auto* data_pipe_consumer = MakeGarbageCollected<DataPipeBytesConsumer>(
      task_runner, std::move(consumer_handle), &notifier);
  ASSERT_TRUE(notifier);

  auto* client = MakeGarbageCollected<TestClient>();
  auto* body_loader =
      MakeResponseBodyLoader(*data_pipe_consumer, *client, task_runner);
  BytesConsumer& drained = body_loader->DrainAsBytesConsumer();

  class ErrorInReadClient final : public GarbageCollected<ErrorInReadClient>,
                                  public BytesConsumer::Client {
   public:
    ErrorInReadClient(BytesConsumer& consumer,
                      DataPipeBytesConsumer::CompletionNotifier& notifier)
        : consumer_(consumer), notifier_(notifier) {}

    void OnStateChange() override {
      ++on_state_change_count_;
      if (in_read_) {
        reentered_during_read_ = true;
        return;
      }
      base::span<const char> buffer;
      Result result = consumer_->BeginRead(buffer);
      if (result != Result::kOk) {
        return;
      }
      in_read_ = true;
      notifier_->SignalError(BytesConsumer::Error("network error"));
      read_data_.Append(base::as_bytes(buffer));
      end_read_result_ = consumer_->EndRead(buffer.size());
      in_read_ = false;
    }

    String DebugName() const override { return "ErrorInReadClient"; }
    void Trace(Visitor* visitor) const override {
      visitor->Trace(consumer_);
      visitor->Trace(notifier_);
      BytesConsumer::Client::Trace(visitor);
    }

    int OnStateChangeCount() const { return on_state_change_count_; }
    bool ReenteredDuringRead() const { return reentered_during_read_; }
    String ReadData() { return read_data_.ToString(); }
    Result EndReadResult() const { return end_read_result_; }

   private:
    Member<BytesConsumer> consumer_;
    Member<DataPipeBytesConsumer::CompletionNotifier> notifier_;
    int on_state_change_count_ = 0;
    bool in_read_ = false;
    bool reentered_during_read_ = false;
    StringBuilder read_data_;
    Result end_read_result_ = Result::kOk;
  };

  auto* error_client =
      MakeGarbageCollected<ErrorInReadClient>(drained, *notifier);
  drained.SetClient(error_client);

  base::span<const char> initial_buffer;
  EXPECT_EQ(Result::kShouldWait, drained.BeginRead(initial_buffer));

  size_t written = 0;
  ASSERT_EQ(MOJO_RESULT_OK,
            producer->WriteData(base::byte_span_from_cstring("chunk"),
                                MOJO_WRITE_DATA_FLAG_ALL_OR_NONE, written));
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return error_client->OnStateChangeCount() == 1; }));

  EXPECT_EQ(1, error_client->OnStateChangeCount());
  EXPECT_FALSE(error_client->ReenteredDuringRead());
  EXPECT_EQ("chunk", error_client->ReadData());
  EXPECT_EQ(Result::kError, error_client->EndReadResult());
  EXPECT_EQ(PublicState::kErrored, drained.GetPublicState());
  EXPECT_TRUE(client->LoadingIsFailed());
}

TEST_F(ResponseBodyLoaderTest,
       DrainedBytesConsumerBeginReadDuringActiveTwoPhaseReadCrashes) {
  base::test::SingleThreadTaskEnvironment task_environment;
  auto task_runner = task_environment.GetMainThreadTaskRunner();
  auto* original_consumer =
      MakeGarbageCollected<ReplayingBytesConsumer>(task_runner);
  original_consumer->Add(Command(Command::kData, "chunk"));
  original_consumer->Add(Command(Command::kDone));

  auto* client = MakeGarbageCollected<TestClient>();
  auto* body_loader =
      MakeResponseBodyLoader(*original_consumer, *client, task_runner);
  BytesConsumer& drained = body_loader->DrainAsBytesConsumer();

  base::span<const char> buffer;
  ASSERT_EQ(Result::kShouldWait, drained.BeginRead(buffer));
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return drained.BeginRead(buffer) == Result::kOk; }));

  base::span<const char> nested_buffer;
  EXPECT_CHECK_DEATH(std::ignore = drained.BeginRead(nested_buffer));

  EXPECT_EQ(Result::kOk, drained.EndRead(buffer.size()));
}

TEST_F(ResponseBodyLoaderTest, ResumeDrainedBytesConsumerDuringTwoPhaseRead) {
  for (bool read_before_resume : {false, true}) {
    SCOPED_TRACE(read_before_resume);
    base::test::SingleThreadTaskEnvironment task_environment;
    auto task_runner = task_environment.GetMainThreadTaskRunner();
    auto* original_consumer =
        MakeGarbageCollected<ReplayingBytesConsumer>(task_runner);
    original_consumer->Add(Command(Command::kData, "hello"));
    original_consumer->Add(Command(Command::kData, "world"));
    auto* client = MakeGarbageCollected<TestClient>();
    auto* body_loader =
        MakeResponseBodyLoader(*original_consumer, *client, task_runner);
    BytesConsumer& consumer = body_loader->DrainAsBytesConsumer();
    original_consumer->TriggerOnStateChange();
    EXPECT_EQ("hello", client->GetData());
    auto* reader = MakeGarbageCollected<ReadingClient>(consumer, *client);
    consumer.SetClient(reader);

    base::span<const char> buffer;
    if (read_before_resume) {
      ASSERT_EQ(Result::kOk, consumer.BeginRead(buffer));
    }
    body_loader->Suspend(LoaderFreezeMode::kStrict);
    body_loader->Resume();
    if (!read_before_resume) {
      ASSERT_EQ(Result::kOk, consumer.BeginRead(buffer));
    }
    ASSERT_EQ(5u, buffer.size());

    // Flush the queued resume task while the two-phase read is still active.
    // It must not begin another underlying two-phase read or notify the client.
    base::RunLoop flush_resume_task;
    task_runner->PostTask(FROM_HERE, flush_resume_task.QuitClosure());
    flush_resume_task.Run();
    EXPECT_FALSE(reader->IsOnStateChangeCalled());
    EXPECT_EQ("hello", String(base::as_bytes(buffer)));

    // EndRead() must not synchronously notify the client; the deferred
    // OnStateChange() should run asynchronously afterwards and deliver "world".
    EXPECT_EQ(Result::kOk, consumer.EndRead(buffer.size()));
    EXPECT_FALSE(reader->IsOnStateChangeCalled());

    ASSERT_TRUE(base::test::RunUntil(
        [&]() { return client->GetData() == "helloworld"; }));
    EXPECT_TRUE(reader->IsOnStateChangeCalled());
    EXPECT_TRUE(original_consumer->IsCommandsEmpty());
    EXPECT_FALSE(client->LoadingIsFinished());
    EXPECT_FALSE(client->LoadingIsFailed());
    EXPECT_FALSE(client->LoadingIsCancelled());
  }
}

void WriteAllToPipe(mojo::DataPipeProducerHandle producer,
                    std::string_view data) {
  size_t actually_written_bytes = 0;
  ASSERT_EQ(MOJO_RESULT_OK, producer.WriteData(base::as_byte_span(data),
                                               MOJO_WRITE_DATA_FLAG_ALL_OR_NONE,
                                               actually_written_bytes));
  ASSERT_EQ(data.size(), actually_written_bytes);
}

class CallbackResponseBodyLoaderClient final
    : public GarbageCollected<CallbackResponseBodyLoaderClient>,
      public ResponseBodyLoaderClient {
 public:
  using ReceiveHook = base::RepeatingCallback<void(base::span<const char>)>;

  explicit CallbackResponseBodyLoaderClient(ReceiveHook on_receive_data)
      : on_receive_data_(std::move(on_receive_data)) {}

  void DidReceiveData(base::span<const char> data) override {
    EXPECT_EQ(0, finish_count_);
    EXPECT_EQ(0, fail_count_);
    const std::string before(data.begin(), data.end());
    if (on_receive_data_) {
      on_receive_data_.Run(data);
    }
    const std::string after(data.begin(), data.end());
    EXPECT_EQ(before, after);
    received_data_.append(after);
  }
  void DidReceiveDecodedData(
      const String& data,
      std::unique_ptr<SecureStringDigest> digest) override {}
  void DidFinishLoadingBody() override {
    ++finish_count_;
    on_receive_data_.Reset();
  }
  void DidFailLoadingBody() override {
    ++fail_count_;
    on_receive_data_.Reset();
  }
  void DidCancelLoadingBody() override {
    ++cancel_count_;
    on_receive_data_.Reset();
  }
  void WillCreateBlobFromDrainedDataPipe() override {}
  void DidCreateBlobFromDrainedDataPipe(
      const scoped_refptr<BlobDataHandle>&) override {}

  const std::string& GetReceivedData() const { return received_data_; }
  int FinishCount() const { return finish_count_; }
  int FailCount() const { return fail_count_; }
  int CancelCount() const { return cancel_count_; }

 private:
  ReceiveHook on_receive_data_;
  std::string received_data_;
  int finish_count_ = 0;
  int fail_count_ = 0;
  int cancel_count_ = 0;
};

class ReentrantDrainedClient final
    : public GarbageCollected<ReentrantDrainedClient>,
      public BytesConsumer::Client {
 public:
  ReentrantDrainedClient(
      BytesConsumer& consumer,
      ResponseBodyLoader& body_loader,
      scoped_refptr<scheduler::FakeTaskRunner> task_runner,
      mojo::ScopedDataPipeProducerHandle* producer_end,
      DataPipeBytesConsumer::CompletionNotifier* completion_notifier,
      std::string trailing_data,
      bool trigger_during_two_phase_read = false)
      : consumer_(consumer),
        body_loader_(body_loader),
        task_runner_(std::move(task_runner)),
        producer_end_(producer_end),
        completion_notifier_(completion_notifier),
        trailing_data_(std::move(trailing_data)),
        trigger_during_two_phase_read_(trigger_during_two_phase_read) {}

  void OnStateChange() override {
    while (true) {
      base::span<const char> buffer;
      auto result = consumer_->BeginRead(buffer);
      if (result == BytesConsumer::Result::kShouldWait) {
        return;
      }
      if (result == BytesConsumer::Result::kDone) {
        saw_done_ = true;
        return;
      }
      if (result != BytesConsumer::Result::kOk) {
        saw_error_ = true;
        return;
      }
      read_data_.append(buffer.begin(), buffer.end());
      if (trigger_during_two_phase_read_) {
        MaybeTriggerNestedLoop();
      }
      ASSERT_EQ(BytesConsumer::Result::kOk, consumer_->EndRead(buffer.size()));
      if (!trigger_during_two_phase_read_) {
        MaybeTriggerNestedLoop();
      }
    }
  }

  String DebugName() const override { return "ReentrantDrainedClient"; }

  void Trace(Visitor* visitor) const override {
    visitor->Trace(consumer_);
    visitor->Trace(body_loader_);
    visitor->Trace(completion_notifier_);
    BytesConsumer::Client::Trace(visitor);
  }

  const std::string& GetReadData() const { return read_data_; }
  bool SawDone() const { return saw_done_; }
  bool SawError() const { return saw_error_; }

 private:
  void MaybeTriggerNestedLoop() {
    if (triggered_nested_loop_) {
      return;
    }
    triggered_nested_loop_ = true;
    body_loader_->Suspend(LoaderFreezeMode::kBufferIncoming);
    body_loader_->Resume();
    if (!trailing_data_.empty()) {
      WriteAllToPipe(producer_end_->get(), trailing_data_);
    }
    producer_end_->reset();
    completion_notifier_->SignalComplete();
    task_runner_->RunUntilIdle();
  }

  const Member<BytesConsumer> consumer_;
  const Member<ResponseBodyLoader> body_loader_;
  const scoped_refptr<scheduler::FakeTaskRunner> task_runner_;
  raw_ptr<mojo::ScopedDataPipeProducerHandle> producer_end_;
  const Member<DataPipeBytesConsumer::CompletionNotifier> completion_notifier_;
  const std::string trailing_data_;
  const bool trigger_during_two_phase_read_;
  bool triggered_nested_loop_ = false;
  std::string read_data_;
  bool saw_done_ = false;
  bool saw_error_ = false;
};

TEST_F(ResponseBodyLoaderTestAllowDrainAsBytesConsumerInBFCache,
       ReentrantOnStateChangeDuringActiveRead) {
  mojo::ScopedDataPipeConsumerHandle consumer_end;
  mojo::ScopedDataPipeProducerHandle producer_end;
  ASSERT_EQ(MOJO_RESULT_OK,
            mojo::CreateDataPipe(nullptr, producer_end, consumer_end));

  auto task_runner = base::MakeRefCounted<scheduler::FakeTaskRunner>();
  DataPipeBytesConsumer::CompletionNotifier* completion_notifier = nullptr;
  auto* consumer = MakeGarbageCollected<DataPipeBytesConsumer>(
      task_runner, std::move(consumer_end), &completion_notifier);

  ResponseBodyLoader* body_loader = nullptr;
  bool triggered = false;
  auto* client = MakeGarbageCollected<CallbackResponseBodyLoaderClient>(
      base::BindLambdaForTesting([&](base::span<const char>) {
        if (triggered) {
          return;
        }
        triggered = true;
        body_loader->Suspend(LoaderFreezeMode::kBufferIncoming);
        body_loader->Resume();
        body_loader->Suspend(LoaderFreezeMode::kBufferIncoming);
        task_runner->RunUntilIdle();
        body_loader->Resume();
        WriteAllToPipe(producer_end.get(), " world");
        producer_end.reset();
        completion_notifier->SignalComplete();
      }));

  body_loader = MakeResponseBodyLoader(*consumer, *client, task_runner);
  WriteAllToPipe(producer_end.get(), "hello");
  body_loader->Start();
  task_runner->RunUntilIdle();

  EXPECT_EQ("hello world", client->GetReceivedData());
  EXPECT_EQ(1, client->FinishCount());
  EXPECT_EQ(0, client->FailCount());
  EXPECT_EQ(0, client->CancelCount());
}

TEST_F(ResponseBodyLoaderTestAllowDrainAsBytesConsumerInBFCache,
       ReentrantOnStateChangeDuringBufferedDispatch) {
  mojo::ScopedDataPipeConsumerHandle consumer_end;
  mojo::ScopedDataPipeProducerHandle producer_end;
  ASSERT_EQ(MOJO_RESULT_OK,
            mojo::CreateDataPipe(nullptr, producer_end, consumer_end));

  auto task_runner = base::MakeRefCounted<scheduler::FakeTaskRunner>();
  DataPipeBytesConsumer::CompletionNotifier* completion_notifier = nullptr;
  auto* consumer = MakeGarbageCollected<DataPipeBytesConsumer>(
      task_runner, std::move(consumer_end), &completion_notifier);

  ResponseBodyLoader* body_loader = nullptr;
  bool triggered = false;
  std::string expected = "first";
  auto* client = MakeGarbageCollected<CallbackResponseBodyLoaderClient>(
      base::BindLambdaForTesting([&](base::span<const char>) {
        if (triggered) {
          return;
        }
        triggered = true;
        body_loader->Suspend(LoaderFreezeMode::kBufferIncoming);
        for (int i = 0; i < 20; ++i) {
          std::string chunk = "c" + base::NumberToString(i);
          expected.append(chunk);
          WriteAllToPipe(producer_end.get(), chunk);
          task_runner->RunUntilIdle();
        }
        producer_end.reset();
        completion_notifier->SignalComplete();
        body_loader->Resume();
      }));

  body_loader = MakeResponseBodyLoader(*consumer, *client, task_runner);
  body_loader->Suspend(LoaderFreezeMode::kBufferIncoming);
  body_loader->Start();
  WriteAllToPipe(producer_end.get(), "first");
  task_runner->RunUntilIdle();

  body_loader->Resume();
  task_runner->RunUntilIdle();

  EXPECT_EQ(expected, client->GetReceivedData());
  EXPECT_EQ(1, client->FinishCount());
  EXPECT_EQ(0, client->FailCount());
  EXPECT_EQ(0, client->CancelCount());
}

TEST_F(ResponseBodyLoaderTestAllowDrainAsBytesConsumerInBFCache,
       ReentrantOnStateChangeOnDrainedBytesConsumer) {
  mojo::ScopedDataPipeConsumerHandle consumer_end;
  mojo::ScopedDataPipeProducerHandle producer_end;
  ASSERT_EQ(MOJO_RESULT_OK,
            mojo::CreateDataPipe(nullptr, producer_end, consumer_end));

  auto task_runner = base::MakeRefCounted<scheduler::FakeTaskRunner>();
  DataPipeBytesConsumer::CompletionNotifier* completion_notifier = nullptr;
  auto* original_consumer = MakeGarbageCollected<DataPipeBytesConsumer>(
      task_runner, std::move(consumer_end), &completion_notifier);

  auto* client = MakeGarbageCollected<TestClient>();
  auto* body_loader =
      MakeResponseBodyLoader(*original_consumer, *client, task_runner);
  BytesConsumer& drained_consumer = body_loader->DrainAsBytesConsumer();

  auto* reading_client = MakeGarbageCollected<ReentrantDrainedClient>(
      drained_consumer, *body_loader, task_runner, &producer_end,
      completion_notifier, "_world");
  drained_consumer.SetClient(reading_client);

  base::span<const char> initial_buffer;
  EXPECT_EQ(Result::kShouldWait, drained_consumer.BeginRead(initial_buffer));

  WriteAllToPipe(producer_end.get(), "hello");
  task_runner->RunUntilIdle();

  EXPECT_EQ("hello_world", reading_client->GetReadData());
  EXPECT_TRUE(reading_client->SawDone());
  EXPECT_FALSE(reading_client->SawError());
  EXPECT_EQ("hello_world", client->GetData());
  EXPECT_TRUE(client->LoadingIsFinished());
  EXPECT_FALSE(client->LoadingIsFailed());
  EXPECT_FALSE(client->LoadingIsCancelled());
}

TEST_F(ResponseBodyLoaderTestAllowDrainAsBytesConsumerInBFCache,
       ReentrantOnStateChangeOnDrainedBytesConsumerCloseWithoutTrailingBytes) {
  mojo::ScopedDataPipeConsumerHandle consumer_end;
  mojo::ScopedDataPipeProducerHandle producer_end;
  ASSERT_EQ(MOJO_RESULT_OK,
            mojo::CreateDataPipe(nullptr, producer_end, consumer_end));

  auto task_runner = base::MakeRefCounted<scheduler::FakeTaskRunner>();
  DataPipeBytesConsumer::CompletionNotifier* completion_notifier = nullptr;
  auto* original_consumer = MakeGarbageCollected<DataPipeBytesConsumer>(
      task_runner, std::move(consumer_end), &completion_notifier);

  auto* client = MakeGarbageCollected<TestClient>();
  auto* body_loader =
      MakeResponseBodyLoader(*original_consumer, *client, task_runner);
  BytesConsumer& drained_consumer = body_loader->DrainAsBytesConsumer();

  auto* reading_client = MakeGarbageCollected<ReentrantDrainedClient>(
      drained_consumer, *body_loader, task_runner, &producer_end,
      completion_notifier, "");
  drained_consumer.SetClient(reading_client);

  base::span<const char> initial_buffer;
  EXPECT_EQ(Result::kShouldWait, drained_consumer.BeginRead(initial_buffer));

  WriteAllToPipe(producer_end.get(), "hello");
  task_runner->RunUntilIdle();

  EXPECT_EQ("hello", reading_client->GetReadData());
  EXPECT_TRUE(reading_client->SawDone());
  EXPECT_FALSE(reading_client->SawError());
  EXPECT_EQ("hello", client->GetData());
  EXPECT_TRUE(client->LoadingIsFinished());
  EXPECT_FALSE(client->LoadingIsFailed());
  EXPECT_FALSE(client->LoadingIsCancelled());
}

TEST_F(
    ResponseBodyLoaderTestAllowDrainAsBytesConsumerInBFCache,
    ReentrantOnStateChangeDuringTwoPhaseReadOnDrainedBytesConsumerCloseWithoutTrailingBytes) {
  mojo::ScopedDataPipeConsumerHandle consumer_end;
  mojo::ScopedDataPipeProducerHandle producer_end;
  ASSERT_EQ(MOJO_RESULT_OK,
            mojo::CreateDataPipe(nullptr, producer_end, consumer_end));

  auto task_runner = base::MakeRefCounted<scheduler::FakeTaskRunner>();
  DataPipeBytesConsumer::CompletionNotifier* completion_notifier = nullptr;
  auto* original_consumer = MakeGarbageCollected<DataPipeBytesConsumer>(
      task_runner, std::move(consumer_end), &completion_notifier);

  auto* client = MakeGarbageCollected<TestClient>();
  auto* body_loader =
      MakeResponseBodyLoader(*original_consumer, *client, task_runner);
  BytesConsumer& drained_consumer = body_loader->DrainAsBytesConsumer();

  auto* reading_client = MakeGarbageCollected<ReentrantDrainedClient>(
      drained_consumer, *body_loader, task_runner, &producer_end,
      completion_notifier, "", /*trigger_during_two_phase_read=*/true);
  drained_consumer.SetClient(reading_client);

  base::span<const char> initial_buffer;
  EXPECT_EQ(Result::kShouldWait, drained_consumer.BeginRead(initial_buffer));

  WriteAllToPipe(producer_end.get(), "hello");
  task_runner->RunUntilIdle();

  EXPECT_EQ("hello", reading_client->GetReadData());
  EXPECT_TRUE(reading_client->SawDone());
  EXPECT_FALSE(reading_client->SawError());
  EXPECT_EQ("hello", client->GetData());
  EXPECT_TRUE(client->LoadingIsFinished());
  EXPECT_FALSE(client->LoadingIsFailed());
  EXPECT_FALSE(client->LoadingIsCancelled());
}

TEST_P(ResponseBodyLoaderLoadingTasksUnfreezableTest,
       ReentrantBufferingDuringDispatchChunkExpandsDeque) {
  if (!DeferWithBackForwardCacheEnabled()) {
    return;
  }
  for (bool prevent_reentrant_state_change : {false, true}) {
    SCOPED_TRACE(prevent_reentrant_state_change);
    base::test::ScopedFeatureList scoped_feature_list;
    if (!prevent_reentrant_state_change) {
      scoped_feature_list.InitFromCommandLine(
          /*enable_features=*/"",
          /*disable_features=*/"PreventReentrantResponseBodyLoaderStateChange");
    }

    auto task_runner = base::MakeRefCounted<scheduler::FakeTaskRunner>();
    auto* consumer = MakeGarbageCollected<ReplayingBytesConsumer>(task_runner);
    std::string expected = "chunk0|chunk1|";
    bool reentered = false;
    ResponseBodyLoader* body_loader = nullptr;
    CallbackResponseBodyLoaderClient* client = nullptr;
    client = MakeGarbageCollected<CallbackResponseBodyLoaderClient>(
        base::BindLambdaForTesting([&](base::span<const char> data) {
          if (reentered) {
            return;
          }
          reentered = true;
          EXPECT_EQ("chunk0|", std::string_view(data.data(), data.size()));

          // Re-suspend for back-forward cache and buffer enough chunks inside
          // a nested loop to reallocate the internal deque backing buffer.
          body_loader->Suspend(LoaderFreezeMode::kBufferIncoming);
          for (int i = 2; i < 66; ++i) {
            std::string chunk = "chunk" + base::NumberToString(i) + "|";
            expected += chunk;
            consumer->Add(Command(Command::kData, chunk));
          }
          consumer->Add(Command(Command::kDone));
          consumer->TriggerOnStateChange();
          task_runner->RunUntilIdle();

          EXPECT_EQ(!prevent_reentrant_state_change,
                    consumer->IsCommandsEmpty());
          EXPECT_EQ(0, client->FinishCount());
          // The dispatched span must stay intact across deque reallocation.
          EXPECT_EQ("chunk0|", std::string_view(data.data(), data.size()));
        }));
    body_loader = MakeResponseBodyLoader(*consumer, *client, task_runner);

    body_loader->Start();
    body_loader->Suspend(LoaderFreezeMode::kBufferIncoming);
    consumer->Add(Command(Command::kData, "chunk0|"));
    consumer->Add(Command(Command::kData, "chunk1|"));
    consumer->TriggerOnStateChange();
    task_runner->RunUntilIdle();
    ASSERT_TRUE(consumer->IsCommandsEmpty());
    ASSERT_EQ("", client->GetReceivedData());

    body_loader->Resume();
    task_runner->RunUntilIdle();
    body_loader->Resume();
    task_runner->RunUntilIdle();

    EXPECT_TRUE(reentered);
    EXPECT_EQ(expected, client->GetReceivedData());
    EXPECT_EQ(1, client->FinishCount());
    EXPECT_EQ(0, client->FailCount());
  }
}

TEST_P(ResponseBodyLoaderLoadingTasksUnfreezableTest,
       ReentrantBufferingDuringPartialDispatchChunk) {
  if (!DeferWithBackForwardCacheEnabled()) {
    return;
  }
  const size_t kMax = network::kMaxNumConsumedBytesInTask;
  SetMaxBufferedBytesPerProcess(2 * kMax);
  for (bool prevent_reentrant_state_change : {false, true}) {
    SCOPED_TRACE(prevent_reentrant_state_change);
    base::test::ScopedFeatureList scoped_feature_list;
    if (!prevent_reentrant_state_change) {
      scoped_feature_list.InitFromCommandLine(
          /*enable_features=*/"",
          /*disable_features=*/"PreventReentrantResponseBodyLoaderStateChange");
    }

    auto task_runner = base::MakeRefCounted<scheduler::FakeTaskRunner>();
    auto* consumer = MakeGarbageCollected<ReplayingBytesConsumer>(task_runner);
    const std::string first_chunk(kMax - 4, 'a');
    const std::string straddling_chunk = "bcdefghij";
    std::string expected = first_chunk + straddling_chunk;
    int callback_count = 0;
    bool verified_tail = false;
    ResponseBodyLoader* body_loader = nullptr;
    CallbackResponseBodyLoaderClient* client = nullptr;
    client = MakeGarbageCollected<CallbackResponseBodyLoaderClient>(
        base::BindLambdaForTesting([&](base::span<const char> data) {
          ++callback_count;
          if (callback_count == 3) {
            EXPECT_EQ("fghij", std::string_view(data.data(), data.size()));
            verified_tail = true;
            return;
          }
          if (callback_count != 2) {
            return;
          }
          EXPECT_EQ("bcde", std::string_view(data.data(), data.size()));
          body_loader->Suspend(LoaderFreezeMode::kBufferIncoming);
          for (int i = 0; i < 64; ++i) {
            std::string chunk = "tail" + base::NumberToString(i) + "|";
            expected += chunk;
            consumer->Add(Command(Command::kData, chunk));
          }
          consumer->Add(Command(Command::kDone));
          consumer->TriggerOnStateChange();
          task_runner->RunUntilIdle();

          EXPECT_EQ(!prevent_reentrant_state_change,
                    consumer->IsCommandsEmpty());
          EXPECT_EQ(0, client->FinishCount());
          EXPECT_EQ("bcde", std::string_view(data.data(), data.size()));
        }));
    body_loader = MakeResponseBodyLoader(*consumer, *client, task_runner);

    body_loader->Start();
    body_loader->Suspend(LoaderFreezeMode::kBufferIncoming);
    consumer->Add(Command(Command::kData, first_chunk));
    consumer->Add(Command(Command::kWait));
    consumer->Add(Command(Command::kData, straddling_chunk));
    consumer->TriggerOnStateChange();
    task_runner->RunUntilIdle();
    ASSERT_TRUE(consumer->IsCommandsEmpty());

    body_loader->Resume();
    task_runner->RunUntilIdle();
    body_loader->Resume();
    task_runner->RunUntilIdle();

    EXPECT_TRUE(verified_tail);
    EXPECT_EQ(expected, client->GetReceivedData());
    EXPECT_EQ(1, client->FinishCount());
    EXPECT_EQ(0, client->FailCount());
  }
}

TEST_P(ResponseBodyLoaderLoadingTasksUnfreezableTest,
       AbortDuringBufferedDispatchKeepsSpanValidAndStopsDraining) {
  if (!DeferWithBackForwardCacheEnabled()) {
    return;
  }
  auto task_runner = base::MakeRefCounted<scheduler::FakeTaskRunner>();
  auto* consumer = MakeGarbageCollected<ReplayingBytesConsumer>(task_runner);
  bool aborted_in_callback = false;
  ResponseBodyLoader* body_loader = nullptr;
  auto* client = MakeGarbageCollected<CallbackResponseBodyLoaderClient>(
      base::BindLambdaForTesting([&](base::span<const char> data) {
        aborted_in_callback = true;
        body_loader->Abort();
        // Span must stay valid for the remainder of DidReceiveData().
        EXPECT_EQ("first_chunk", std::string_view(data.data(), data.size()));
      }));
  body_loader = MakeResponseBodyLoader(*consumer, *client, task_runner);

  body_loader->Start();
  body_loader->Suspend(LoaderFreezeMode::kBufferIncoming);
  consumer->Add(Command(Command::kData, "first_chunk"));
  consumer->Add(Command(Command::kData, "second_chunk"));
  consumer->Add(Command(Command::kDone));
  consumer->TriggerOnStateChange();
  task_runner->RunUntilIdle();
  ASSERT_TRUE(consumer->IsCommandsEmpty());

  body_loader->Resume();
  task_runner->RunUntilIdle();

  EXPECT_TRUE(aborted_in_callback);
  EXPECT_TRUE(body_loader->IsAborted());
  EXPECT_TRUE(consumer->IsCancelled());
  EXPECT_EQ("first_chunk", client->GetReceivedData());
  EXPECT_EQ(0, client->FinishCount());
  EXPECT_EQ(0, client->FailCount());
}

TEST_F(ResponseBodyLoaderTest,
       BackForwardCacheBufferedBytesTrackedAndReleasedOnResume) {
  EnableBackForwardCacheSupport();
  auto task_runner = base::MakeRefCounted<scheduler::FakeTaskRunner>();
  auto* consumer = MakeGarbageCollected<ReplayingBytesConsumer>(task_runner);
  consumer->Add(Command(Command::kWait));
  consumer->Add(Command(Command::kData, "hello"));
  consumer->Add(Command(Command::kWait));
  consumer->Add(Command(Command::kData, " world"));
  consumer->Add(Command(Command::kDone));

  auto* client = MakeGarbageCollected<TestClient>();
  auto* helper = MakeGarbageCollected<TestBackForwardCacheLoaderHelper>();
  auto* body_loader =
      MakeResponseBodyLoader(*consumer, *client, task_runner, helper);

  body_loader->Start();
  body_loader->Suspend(LoaderFreezeMode::kBufferIncoming);
  task_runner->RunUntilIdle();

  EXPECT_EQ(11u, BackForwardCacheBufferLimitTracker::Get()
                     .total_bytes_buffered_for_testing());
  EXPECT_FALSE(helper->evicted_reason());
  EXPECT_TRUE(client->GetData().empty());

  body_loader->Resume();
  EXPECT_EQ(0u, BackForwardCacheBufferLimitTracker::Get()
                    .total_bytes_buffered_for_testing());
  task_runner->RunUntilIdle();
  EXPECT_EQ("hello world", client->GetData());
  EXPECT_TRUE(client->LoadingIsFinished());
}

TEST_F(ResponseBodyLoaderTest,
       BackForwardCacheBufferedBytesDrainedAndNullHelperReleasedOnAbort) {
  EnableBackForwardCacheSupport();
  auto task_runner = base::MakeRefCounted<scheduler::FakeTaskRunner>();
  auto* original_consumer =
      MakeGarbageCollected<ReplayingBytesConsumer>(task_runner);
  original_consumer->Add(Command(Command::kWait));
  original_consumer->Add(Command(Command::kData, "hello"));
  original_consumer->Add(Command(Command::kDone));

  auto* client = MakeGarbageCollected<TestClient>();
  auto* body_loader = MakeResponseBodyLoader(
      *original_consumer, *client, task_runner,
      /*back_forward_cache_loader_helper=*/nullptr);
  BytesConsumer& drained_consumer = body_loader->DrainAsBytesConsumer();
  auto* reading_client =
      MakeGarbageCollected<ReadingClient>(drained_consumer, *client);
  drained_consumer.SetClient(reading_client);

  // Trigger the initial kWait in ReplayingBytesConsumer before suspending.
  base::span<const char> buffer;
  EXPECT_EQ(Result::kShouldWait, drained_consumer.BeginRead(buffer));

  body_loader->Suspend(LoaderFreezeMode::kBufferIncoming);
  task_runner->RunUntilIdle();

  EXPECT_EQ(5u, BackForwardCacheBufferLimitTracker::Get()
                    .total_bytes_buffered_for_testing());
  EXPECT_EQ("hello", client->GetData());

  body_loader->Abort();
  EXPECT_EQ(0u, BackForwardCacheBufferLimitTracker::Get()
                    .total_bytes_buffered_for_testing());
}

TEST_F(ResponseBodyLoaderTest,
       BackForwardCacheBufferedBytesReleasedOnStrictSuspend) {
  EnableBackForwardCacheSupport();
  auto task_runner = base::MakeRefCounted<scheduler::FakeTaskRunner>();
  auto* consumer = MakeGarbageCollected<ReplayingBytesConsumer>(task_runner);
  consumer->Add(Command(Command::kWait));
  consumer->Add(Command(Command::kData, "hello"));
  consumer->Add(Command(Command::kDone));

  auto* client = MakeGarbageCollected<TestClient>();
  auto* body_loader = MakeResponseBodyLoader(*consumer, *client, task_runner);

  body_loader->Start();
  body_loader->Suspend(LoaderFreezeMode::kBufferIncoming);
  task_runner->RunUntilIdle();
  EXPECT_EQ(5u, BackForwardCacheBufferLimitTracker::Get()
                    .total_bytes_buffered_for_testing());

  body_loader->Suspend(LoaderFreezeMode::kStrict);
  EXPECT_EQ(0u, BackForwardCacheBufferLimitTracker::Get()
                    .total_bytes_buffered_for_testing());
}

TEST_F(ResponseBodyLoaderTest,
       BackForwardCacheBufferedBytesReleasedOnGarbageCollection) {
  base::test::TaskEnvironment task_environment;
  EnableBackForwardCacheSupport();
  auto task_runner = base::MakeRefCounted<scheduler::FakeTaskRunner>();
  Persistent<ReplayingBytesConsumer> consumer =
      MakeGarbageCollected<ReplayingBytesConsumer>(task_runner);
  consumer->Add(Command(Command::kWait));
  consumer->Add(Command(Command::kData, "hello"));
  consumer->Add(Command(Command::kDone));

  Persistent<TestClient> client = MakeGarbageCollected<TestClient>();
  WeakPersistent<ResponseBodyLoader> body_loader =
      MakeResponseBodyLoader(*consumer, *client, task_runner);

  body_loader->Start();
  body_loader->Suspend(LoaderFreezeMode::kBufferIncoming);
  task_runner->RunUntilIdle();
  EXPECT_EQ(5u, BackForwardCacheBufferLimitTracker::Get()
                    .total_bytes_buffered_for_testing());

  consumer.Clear();
  client.Clear();
  ThreadState::Current()->CollectAllGarbageForTesting();
  EXPECT_FALSE(body_loader);
  EXPECT_EQ(0u, BackForwardCacheBufferLimitTracker::Get()
                    .total_bytes_buffered_for_testing());
}

TEST_F(ResponseBodyLoaderTest,
       BackForwardCacheBufferedBytesEvictsWhenExceedingLimit) {
  EnableBackForwardCacheSupport();
  SetMaxBufferedBytesPerProcess(4);
  auto task_runner = base::MakeRefCounted<scheduler::FakeTaskRunner>();
  auto* consumer = MakeGarbageCollected<ReplayingBytesConsumer>(task_runner);
  consumer->Add(Command(Command::kWait));
  consumer->Add(Command(Command::kData, "hello"));
  consumer->Add(Command(Command::kDone));

  auto* client = MakeGarbageCollected<TestClient>();
  auto* helper = MakeGarbageCollected<TestBackForwardCacheLoaderHelper>();
  auto* body_loader =
      MakeResponseBodyLoader(*consumer, *client, task_runner, helper);

  body_loader->Start();
  body_loader->Suspend(LoaderFreezeMode::kBufferIncoming);
  task_runner->RunUntilIdle();

  EXPECT_EQ(5u, BackForwardCacheBufferLimitTracker::Get()
                    .total_bytes_buffered_for_testing());
  EXPECT_EQ(mojom::blink::RendererEvictionReason::kNetworkExceedsBufferLimit,
            helper->evicted_reason());

  body_loader->Resume();
  EXPECT_EQ(0u, BackForwardCacheBufferLimitTracker::Get()
                    .total_bytes_buffered_for_testing());
}

// The tests below cover `kSynchronousPipeReadyFetchLookahead`: once the first
// bytes of a drained body were reported from `OnStateChange()`, `BeginRead()`
// synchronously reports readable bytes to the loader instead of making the
// reader wait for a task.

TEST_F(ResponseBodyLoaderTest, DrainedBytesConsumerReportsInBeginRead) {
  for (const bool enabled : {false, true}) {
    SCOPED_TRACE(enabled);
    base::test::ScopedFeatureList feature_list;
    feature_list.InitWithFeatureState(kSynchronousPipeReadyFetchLookahead,
                                      enabled);
    auto task_runner = base::MakeRefCounted<scheduler::FakeTaskRunner>();
    auto* underlying =
        MakeGarbageCollected<ReplayingBytesConsumer>(task_runner);
    auto* client = MakeGarbageCollected<TestClient>();
    auto* body_loader =
        MakeResponseBodyLoader(*underlying, *client, task_runner);
    BytesConsumer& consumer = body_loader->DrainAsBytesConsumer();

    // A notification that finds no bytes reports nothing, so it must not count
    // as the first report.
    underlying->TriggerOnStateChange();
    underlying->Add(Command(Command::kData, "first"));
    underlying->Add(Command(Command::kData, "second"));

    // The first bytes wait for a task even though they are readable.
    base::span<const char> buffer;
    ASSERT_EQ(Result::kShouldWait, consumer.BeginRead(buffer));
    EXPECT_EQ("", client->GetData());
    task_runner->RunUntilIdle();
    EXPECT_EQ("first", client->GetData());
    ASSERT_EQ(Result::kOk, consumer.BeginRead(buffer));
    EXPECT_EQ("first", String(base::as_bytes(buffer)));
    EXPECT_EQ(Result::kOk, consumer.EndRead(buffer.size()));

    // Only with the feature does `BeginRead()` synchronously report the bytes
    // that follow.
    if (enabled) {
      ASSERT_EQ(Result::kOk, consumer.BeginRead(buffer));
    } else {
      ASSERT_EQ(Result::kShouldWait, consumer.BeginRead(buffer));
      EXPECT_EQ("first", client->GetData());
      task_runner->RunUntilIdle();
      ASSERT_EQ(Result::kOk, consumer.BeginRead(buffer));
    }
    EXPECT_EQ("firstsecond", client->GetData());
    EXPECT_EQ("second", String(base::as_bytes(buffer)));
    EXPECT_EQ(Result::kOk, consumer.EndRead(buffer.size()));
  }
}

// Every byte is reported once and in order when reports from `BeginRead()`,
// reports from tasks and partial reads interleave on a data pipe that keeps
// receiving bytes.
TEST_F(ResponseBodyLoaderTest,
       DrainedBytesConsumerReportsInBeginReadWithoutOverlap) {
  base::test::ScopedFeatureList feature_list(
      kSynchronousPipeReadyFetchLookahead);
  mojo::ScopedDataPipeConsumerHandle consumer_end;
  mojo::ScopedDataPipeProducerHandle producer_end;
  ASSERT_EQ(MOJO_RESULT_OK,
            mojo::CreateDataPipe(nullptr, producer_end, consumer_end));
  auto task_runner = base::MakeRefCounted<scheduler::FakeTaskRunner>();
  DataPipeBytesConsumer::CompletionNotifier* completion_notifier = nullptr;
  auto* underlying = MakeGarbageCollected<DataPipeBytesConsumer>(
      task_runner, std::move(consumer_end), &completion_notifier);
  auto* client = MakeGarbageCollected<TestClient>();
  auto* body_loader = MakeResponseBodyLoader(*underlying, *client, task_runner);
  BytesConsumer& consumer = body_loader->DrainAsBytesConsumer();

  // A task reports "hello". The reader leaves "llo" unread.
  WriteAllToPipe(producer_end.get(), "hello");
  base::span<const char> buffer;
  ASSERT_EQ(Result::kShouldWait, consumer.BeginRead(buffer));
  task_runner->RunUntilIdle();
  ASSERT_EQ(Result::kOk, consumer.BeginRead(buffer));
  ASSERT_EQ("hello", String(base::as_bytes(buffer)));
  EXPECT_EQ(Result::kOk, consumer.EndRead(2));

  // While reported bytes are left, the reader gets those and nothing new is
  // reported.
  WriteAllToPipe(producer_end.get(), "world");
  ASSERT_EQ(Result::kOk, consumer.BeginRead(buffer));
  ASSERT_EQ("llo", String(base::as_bytes(buffer)));
  EXPECT_EQ("hello", client->GetData());
  EXPECT_EQ(Result::kOk, consumer.EndRead(3));

  // `BeginRead()` reports "world". The reader leaves "d" unread.
  ASSERT_EQ(Result::kOk, consumer.BeginRead(buffer));
  ASSERT_EQ("world", String(base::as_bytes(buffer)));
  EXPECT_EQ("helloworld", client->GetData());
  EXPECT_EQ(Result::kOk, consumer.EndRead(4));

  // A task reports only "!!", the part that `BeginRead()` has not reported.
  WriteAllToPipe(producer_end.get(), "!!");
  producer_end.reset();
  completion_notifier->SignalComplete();
  task_runner->RunUntilIdle();
  EXPECT_EQ("helloworld!!", client->GetData());
  ASSERT_EQ(Result::kOk, consumer.BeginRead(buffer));
  EXPECT_EQ("d!!", String(base::as_bytes(buffer)));
  EXPECT_EQ(Result::kOk, consumer.EndRead(buffer.size()));
  EXPECT_EQ(Result::kDone, consumer.BeginRead(buffer));
  task_runner->RunUntilIdle();
  EXPECT_TRUE(client->LoadingIsFinished());
  EXPECT_EQ("helloworld!!", client->GetData());
}

class NotificationCountingClient final
    : public GarbageCollected<NotificationCountingClient>,
      public BytesConsumer::Client {
 public:
  void OnStateChange() override { ++on_state_change_count_; }
  String DebugName() const override { return "NotificationCountingClient"; }

  int OnStateChangeCount() const { return on_state_change_count_; }

 private:
  int on_state_change_count_ = 0;
};

class DrainingReaderClient final
    : public GarbageCollected<DrainingReaderClient>,
      public BytesConsumer::Client {
 public:
  explicit DrainingReaderClient(BytesConsumer& consumer)
      : consumer_(consumer) {}

  void OnStateChange() override {
    ++on_state_change_count_;
    while (true) {
      base::span<const char> buffer;
      const BytesConsumer::Result result = consumer_->BeginRead(buffer);
      if (result == BytesConsumer::Result::kOk) {
        read_data_.Append(base::as_bytes(buffer));
        EXPECT_EQ(BytesConsumer::Result::kOk,
                  consumer_->EndRead(buffer.size()));
        continue;
      }
      if (result == BytesConsumer::Result::kShouldWait) {
        ++should_wait_count_;
      }
      break;
    }
  }
  String DebugName() const override { return "DrainingReaderClient"; }

  String ReadData() { return read_data_.ToString(); }
  int OnStateChangeCount() const { return on_state_change_count_; }
  int ShouldWaitCount() const { return should_wait_count_; }

  void Trace(Visitor* visitor) const override {
    visitor->Trace(consumer_);
    BytesConsumer::Client::Trace(visitor);
  }

 private:
  const Member<BytesConsumer> consumer_;
  StringBuilder read_data_;
  int on_state_change_count_ = 0;
  int should_wait_count_ = 0;
};

// Provides a drained body whose `BeginRead()` synchronously reports the next
// bytes to the loader: the feature is enabled, and the first chunk was reported
// from a task and has been read. Tests add the chunks that follow to the
// underlying consumer and can run code inside the loader client's next
// `DidReceiveData()`.
class ResponseBodyLoaderSynchronousReportTest
    : public ResponseBodyLoaderTestAllowDrainAsBytesConsumerInBFCache {
 protected:
  // Uses a new `underlying_`.
  void DrainAndReadFirstChunk() {
    task_runner_ = base::MakeRefCounted<scheduler::FakeTaskRunner>();
    underlying_ = MakeGarbageCollected<ReplayingBytesConsumer>(task_runner_);
    underlying_->Add(Command(Command::kData, "first"));
    DrainAndReadFirstChunk(*underlying_);
  }

  // Uses `underlying`, which runs on `task_runner_` and has "first" readable.
  void DrainAndReadFirstChunk(BytesConsumer& underlying) {
    on_next_receive_data_.Reset();
    client_ = MakeGarbageCollected<CallbackResponseBodyLoaderClient>(
        base::BindLambdaForTesting([this](base::span<const char>) {
          if (on_next_receive_data_) {
            std::move(on_next_receive_data_).Run();
          }
        }));
    body_loader_ = MakeResponseBodyLoader(underlying, *client_, task_runner_);
    consumer_ = &body_loader_->DrainAsBytesConsumer();
    reader_ = MakeGarbageCollected<NotificationCountingClient>();
    consumer_->SetClient(reader_);

    base::span<const char> buffer;
    ASSERT_EQ(Result::kShouldWait, consumer_->BeginRead(buffer));
    task_runner_->RunUntilIdle();
    ASSERT_EQ(1, reader_->OnStateChangeCount());
    ASSERT_EQ(Result::kOk, consumer_->BeginRead(buffer));
    ASSERT_EQ(Result::kOk, consumer_->EndRead(buffer.size()));
    ASSERT_EQ("first", client_->GetReceivedData());
  }

  base::test::ScopedFeatureList feature_list_{
      kSynchronousPipeReadyFetchLookahead};
  scoped_refptr<scheduler::FakeTaskRunner> task_runner_;
  Persistent<ReplayingBytesConsumer> underlying_;
  Persistent<CallbackResponseBodyLoaderClient> client_;
  Persistent<ResponseBodyLoader> body_loader_;
  Persistent<BytesConsumer> consumer_;
  Persistent<NotificationCountingClient> reader_;
  base::OnceClosure on_next_receive_data_;
};

// A reader that keeps reading while bytes keep arriving gets at most
// `network::kMaxNumConsumedBytesInTask` bytes reported by `BeginRead()` before
// it has to wait for a task again.
TEST_F(ResponseBodyLoaderSynchronousReportTest, ReportedBytesAreBounded) {
  const size_t kMax = network::kMaxNumConsumedBytesInTask;
  ASSERT_NO_FATAL_FAILURE(DrainAndReadFirstChunk());
  underlying_->Add(Command(Command::kData, std::string(kMax - 1, 'a')));
  underlying_->Add(Command(Command::kData, "bbb"));
  underlying_->Add(Command(Command::kData, "c"));
  const size_t first_size = client_->GetReceivedData().size();

  base::span<const char> buffer;
  ASSERT_EQ(Result::kOk, consumer_->BeginRead(buffer));
  EXPECT_EQ(kMax - 1, buffer.size());
  EXPECT_EQ(Result::kOk, consumer_->EndRead(buffer.size()));

  // One byte is left of the bound, so only "b" is reported and handed out.
  ASSERT_EQ(Result::kOk, consumer_->BeginRead(buffer));
  EXPECT_EQ("b", String(base::as_bytes(buffer)));
  EXPECT_EQ(first_size + kMax, client_->GetReceivedData().size());
  EXPECT_EQ(Result::kOk, consumer_->EndRead(buffer.size()));

  // "bb" has to wait for a task...
  ASSERT_EQ(Result::kShouldWait, consumer_->BeginRead(buffer));
  EXPECT_EQ(first_size + kMax, client_->GetReceivedData().size());
  task_runner_->RunUntilIdle();
  ASSERT_EQ(Result::kOk, consumer_->BeginRead(buffer));
  EXPECT_EQ("bb", String(base::as_bytes(buffer)));
  EXPECT_EQ(Result::kOk, consumer_->EndRead(buffer.size()));

  // ...whose report lets `BeginRead()` report again.
  ASSERT_EQ(Result::kOk, consumer_->BeginRead(buffer));
  EXPECT_EQ("c", String(base::as_bytes(buffer)));
  EXPECT_EQ(Result::kOk, consumer_->EndRead(buffer.size()));
  const std::string expected = "first" + std::string(kMax - 1, 'a') + "bbbc";
  EXPECT_EQ(expected.size(), client_->GetReceivedData().size());
  EXPECT_EQ(expected, client_->GetReceivedData());
}

// `BeginRead()` does not report while the loader is strictly suspended, keeps
// `OnStateChange()` silent until `Resume()`, and resumes synchronous reporting
// afterwards.
TEST_F(ResponseBodyLoaderSynchronousReportTest,
       NoReportWhileStrictlySuspended) {
  ASSERT_NO_FATAL_FAILURE(DrainAndReadFirstChunk());
  underlying_->Add(Command(Command::kData, "second"));
  underlying_->Add(Command(Command::kData, "third"));
  body_loader_->Suspend(LoaderFreezeMode::kStrict);

  base::span<const char> buffer;
  ASSERT_EQ(Result::kShouldWait, consumer_->BeginRead(buffer));
  EXPECT_THAT(buffer, testing::IsEmpty());
  task_runner_->RunUntilIdle();
  EXPECT_EQ("first", client_->GetReceivedData());
  EXPECT_EQ(1, reader_->OnStateChangeCount());

  // "second" is reported from a task posted by `Resume()`, as without the
  // feature.
  body_loader_->Resume();
  task_runner_->RunUntilIdle();
  EXPECT_EQ("firstsecond", client_->GetReceivedData());
  EXPECT_EQ(2, reader_->OnStateChangeCount());
  ASSERT_EQ(Result::kOk, consumer_->BeginRead(buffer));
  EXPECT_EQ("second", String(base::as_bytes(buffer)));
  EXPECT_EQ(Result::kOk, consumer_->EndRead(buffer.size()));

  ASSERT_EQ(Result::kOk, consumer_->BeginRead(buffer));
  EXPECT_EQ("third", String(base::as_bytes(buffer)));
  EXPECT_EQ("firstsecondthird", client_->GetReceivedData());
  EXPECT_EQ(Result::kOk, consumer_->EndRead(buffer.size()));
}

// `BeginRead()` does not report synchronously while suspended for back/forward
// cache, leaving buffer-limit accounting to the posted `OnStateChange()` task.
TEST_F(ResponseBodyLoaderSynchronousReportTest,
       NoReportWhileSuspendedForBFCache) {
  ASSERT_NO_FATAL_FAILURE(DrainAndReadFirstChunk());
  underlying_->Add(Command(Command::kData, "second"));
  body_loader_->Suspend(LoaderFreezeMode::kBufferIncoming);

  base::span<const char> buffer;
  ASSERT_EQ(Result::kShouldWait, consumer_->BeginRead(buffer));
  EXPECT_THAT(buffer, testing::IsEmpty());
  EXPECT_EQ("first", client_->GetReceivedData());

  // The `OnStateChange()` task posted by `BeginRead()` reports "second" even
  // while still suspended for back/forward cache.
  task_runner_->RunUntilIdle();
  EXPECT_EQ("firstsecond", client_->GetReceivedData());
  EXPECT_EQ(2, reader_->OnStateChangeCount());
  ASSERT_EQ(Result::kOk, consumer_->BeginRead(buffer));
  EXPECT_EQ("second", String(base::as_bytes(buffer)));
  EXPECT_EQ(Result::kOk, consumer_->EndRead(buffer.size()));

  // After resuming, `BeginRead()` reports subsequent chunks synchronously
  // again.
  body_loader_->Resume();
  task_runner_->RunUntilIdle();
  underlying_->Add(Command(Command::kData, "third"));
  ASSERT_EQ(Result::kOk, consumer_->BeginRead(buffer));
  EXPECT_EQ("third", String(base::as_bytes(buffer)));
  EXPECT_EQ("firstsecondthird", client_->GetReceivedData());
  EXPECT_EQ(Result::kOk, consumer_->EndRead(buffer.size()));
}

// A read or drain from inside `DidReceiveData()` would use the underlying
// consumer in the middle of the two-phase read that `BeginRead()` holds.
TEST_F(ResponseBodyLoaderSynchronousReportTest, NestedReadOrDrainCrashes) {
  ASSERT_NO_FATAL_FAILURE(DrainAndReadFirstChunk());
  underlying_->Add(Command(Command::kData, "second"));
  const struct {
    const char* name;
    base::RepeatingClosure call;
  } nested_calls[] = {
      {"BeginRead", base::BindLambdaForTesting([&] {
         base::span<const char> nested_buffer;
         std::ignore = consumer_->BeginRead(nested_buffer);
       })},
      {"EndRead", base::BindLambdaForTesting(
                      [&] { std::ignore = consumer_->EndRead(0); })},
      {"DrainAsBlobDataHandle", base::BindLambdaForTesting([&] {
         std::ignore = consumer_->DrainAsBlobDataHandle();
       })},
      {"DrainAsFormData", base::BindLambdaForTesting([&] {
         std::ignore = consumer_->DrainAsFormData();
       })},
      {"DrainAsDataPipe", base::BindLambdaForTesting([&] {
         std::ignore = consumer_->DrainAsDataPipe(nullptr);
       })},
  };

  base::span<const char> buffer;
  for (const auto& nested_call : nested_calls) {
    SCOPED_TRACE(nested_call.name);
    on_next_receive_data_ = nested_call.call;
    EXPECT_CHECK_DEATH_WITH(std::ignore = consumer_->BeginRead(buffer),
                            "!in_synchronous_report_");
  }

  // The same read succeeds without a nested call.
  on_next_receive_data_.Reset();
  ASSERT_EQ(Result::kOk, consumer_->BeginRead(buffer));
  EXPECT_EQ(Result::kOk, consumer_->EndRead(buffer.size()));
}

TEST_F(ResponseBodyLoaderSynchronousReportTest, AbortDuringReport) {
  ASSERT_NO_FATAL_FAILURE(DrainAndReadFirstChunk());
  underlying_->Add(Command(Command::kData, "second"));
  on_next_receive_data_ =
      base::BindLambdaForTesting([&] { body_loader_->Abort(); });

  // The reader gets the error from `BeginRead()` and is not notified on top of
  // that, which would re-enter it from its own call.
  base::span<const char> buffer;
  ASSERT_EQ(Result::kError, consumer_->BeginRead(buffer));
  EXPECT_THAT(buffer, testing::IsEmpty());
  EXPECT_EQ(PublicState::kErrored, consumer_->GetPublicState());
  task_runner_->RunUntilIdle();
  EXPECT_EQ(1, reader_->OnStateChangeCount());

  // An aborted loader sends no terminal signal.
  EXPECT_EQ(0, client_->FinishCount());
  EXPECT_EQ(0, client_->FailCount());
  EXPECT_EQ(0, client_->CancelCount());

  // The two-phase read on the underlying consumer has ended.
  EXPECT_EQ(Result::kOk, underlying_->BeginRead(buffer));
}

TEST_F(ResponseBodyLoaderSynchronousReportTest, CancelDuringReport) {
  ASSERT_NO_FATAL_FAILURE(DrainAndReadFirstChunk());
  underlying_->Add(Command(Command::kData, "second"));
  on_next_receive_data_ = base::BindLambdaForTesting([&] {
    consumer_->Cancel();
    // The underlying consumer must not be cancelled in its two-phase read,
    // not even by a task that a nested run loop runs.
    task_runner_->RunUntilIdle();
    EXPECT_FALSE(underlying_->IsCancelled());
    EXPECT_EQ(0, client_->CancelCount());
  });

  base::span<const char> buffer;
  ASSERT_EQ(Result::kDone, consumer_->BeginRead(buffer));
  EXPECT_THAT(buffer, testing::IsEmpty());
  EXPECT_EQ(PublicState::kClosed, consumer_->GetPublicState());

  // Cancellation runs asynchronously after `BeginRead()` has ended the
  // underlying two-phase read.
  EXPECT_FALSE(underlying_->IsCancelled());
  EXPECT_EQ(0, client_->CancelCount());
  ASSERT_EQ(Result::kOk, underlying_->BeginRead(buffer));
  EXPECT_EQ(Result::kOk, underlying_->EndRead(0));

  // The cancellation is carried out once, after the read.
  task_runner_->RunUntilIdle();
  EXPECT_EQ(1, reader_->OnStateChangeCount());
  EXPECT_TRUE(underlying_->IsCancelled());
  EXPECT_EQ(1, client_->CancelCount());
  EXPECT_EQ(0, client_->FinishCount());
  EXPECT_EQ(0, client_->FailCount());
}

// A loader strictly suspended inside `DidReceiveData()` makes the reader wait
// until `Resume()`, and reports the bytes only once.
TEST_F(ResponseBodyLoaderSynchronousReportTest, StrictSuspendDuringReport) {
  ASSERT_NO_FATAL_FAILURE(DrainAndReadFirstChunk());
  underlying_->Add(Command(Command::kData, "second"));
  on_next_receive_data_ = base::BindLambdaForTesting(
      [&] { body_loader_->Suspend(LoaderFreezeMode::kStrict); });

  base::span<const char> buffer;
  ASSERT_EQ(Result::kShouldWait, consumer_->BeginRead(buffer));
  EXPECT_THAT(buffer, testing::IsEmpty());
  EXPECT_EQ("firstsecond", client_->GetReceivedData());
  task_runner_->RunUntilIdle();
  EXPECT_EQ(1, reader_->OnStateChangeCount());

  body_loader_->Resume();
  task_runner_->RunUntilIdle();
  EXPECT_EQ(2, reader_->OnStateChangeCount());
  ASSERT_EQ(Result::kOk, consumer_->BeginRead(buffer));
  EXPECT_EQ("second", String(base::as_bytes(buffer)));
  EXPECT_EQ(Result::kOk, consumer_->EndRead(buffer.size()));
  task_runner_->RunUntilIdle();
  EXPECT_EQ("firstsecond", client_->GetReceivedData());
}

// Exhausting the synchronous report budget while `DidReceiveData()` strictly
// suspends the loader still replenishes the budget when `Resume()` runs
// `OnStateChange()` for those already-reported bytes.
TEST_F(ResponseBodyLoaderSynchronousReportTest,
       BudgetReplenishedAfterStrictSuspendAndResume) {
  const size_t kMax = network::kMaxNumConsumedBytesInTask;
  ASSERT_NO_FATAL_FAILURE(DrainAndReadFirstChunk());
  underlying_->Add(Command(Command::kData, std::string(kMax, 'a')));
  underlying_->Add(Command(Command::kData, "after"));
  on_next_receive_data_ = base::BindLambdaForTesting(
      [&] { body_loader_->Suspend(LoaderFreezeMode::kStrict); });

  base::span<const char> buffer;
  ASSERT_EQ(Result::kShouldWait, consumer_->BeginRead(buffer));
  EXPECT_THAT(buffer, testing::IsEmpty());

  // `Resume()` posts `OnStateChange()`, where the underlying consumer has only
  // the already-reported bytes readable (`buffer.size() == lookahead_bytes_`).
  body_loader_->Resume();
  task_runner_->RunUntilIdle();
  ASSERT_EQ(Result::kOk, consumer_->BeginRead(buffer));
  EXPECT_EQ(kMax, buffer.size());
  EXPECT_EQ(Result::kOk, consumer_->EndRead(buffer.size()));

  // The task hop in `Resume()` replenished the budget, so the next chunk is
  // reported synchronously instead of waiting for another task.
  ASSERT_EQ(Result::kOk, consumer_->BeginRead(buffer));
  EXPECT_EQ("after", String(base::as_bytes(buffer)));
  EXPECT_EQ(Result::kOk, consumer_->EndRead(buffer.size()));
  EXPECT_EQ("first" + std::string(kMax, 'a') + "after",
            client_->GetReceivedData());
}

// A loader suspended for back/forward cache inside `DidReceiveData()` still
// returns the already-reported bytes immediately and reports them only once.
TEST_F(ResponseBodyLoaderSynchronousReportTest, BFCacheSuspendDuringReport) {
  ASSERT_NO_FATAL_FAILURE(DrainAndReadFirstChunk());
  underlying_->Add(Command(Command::kData, "second"));
  on_next_receive_data_ = base::BindLambdaForTesting(
      [&] { body_loader_->Suspend(LoaderFreezeMode::kBufferIncoming); });

  base::span<const char> buffer;
  ASSERT_EQ(Result::kOk, consumer_->BeginRead(buffer));
  EXPECT_EQ("second", String(base::as_bytes(buffer)));
  EXPECT_EQ(Result::kOk, consumer_->EndRead(buffer.size()));
  task_runner_->RunUntilIdle();
  EXPECT_EQ("firstsecond", client_->GetReceivedData());
}

// When `OnStateChange()` arrives and `DidReceiveData()` also strictly suspends
// the loader, `BeginRead()` ends the two-phase read itself and discards the
// deferred notification so resuming does not trigger a duplicate reader
// `OnStateChange()`.
TEST_F(ResponseBodyLoaderSynchronousReportTest,
       StateChangeAndStrictSuspendDuringReport) {
  ASSERT_NO_FATAL_FAILURE(DrainAndReadFirstChunk());
  underlying_->Add(Command(Command::kData, "second"));
  on_next_receive_data_ = base::BindLambdaForTesting([&] {
    underlying_->TriggerOnStateChange();
    body_loader_->Suspend(LoaderFreezeMode::kStrict);
  });

  base::span<const char> buffer;
  ASSERT_EQ(Result::kShouldWait, consumer_->BeginRead(buffer));
  EXPECT_THAT(buffer, testing::IsEmpty());
  EXPECT_EQ("firstsecond", client_->GetReceivedData());
  task_runner_->RunUntilIdle();
  EXPECT_EQ(1, reader_->OnStateChangeCount());

  body_loader_->Resume();
  task_runner_->RunUntilIdle();
  EXPECT_EQ(2, reader_->OnStateChangeCount());
  ASSERT_EQ(Result::kOk, consumer_->BeginRead(buffer));
  EXPECT_EQ("second", String(base::as_bytes(buffer)));
  EXPECT_EQ(Result::kOk, consumer_->EndRead(buffer.size()));
  task_runner_->RunUntilIdle();
  EXPECT_EQ(2, reader_->OnStateChangeCount());
  EXPECT_EQ("firstsecond", client_->GetReceivedData());
}

// A data pipe consumer holds an error that is signalled during a two-phase
// read back until that read ends, which for a loader that `DidReceiveData()`
// strictly suspends happens inside `BeginRead()`. The reader gets the error
// from there, and the suspended loader reports the failure once, after it
// resumes.
TEST_F(ResponseBodyLoaderSynchronousReportTest,
       StrictSuspendAndErrorDuringReport) {
  mojo::ScopedDataPipeConsumerHandle consumer_end;
  mojo::ScopedDataPipeProducerHandle producer_end;
  ASSERT_EQ(MOJO_RESULT_OK,
            mojo::CreateDataPipe(nullptr, producer_end, consumer_end));
  task_runner_ = base::MakeRefCounted<scheduler::FakeTaskRunner>();
  DataPipeBytesConsumer::CompletionNotifier* completion_notifier = nullptr;
  auto* underlying = MakeGarbageCollected<DataPipeBytesConsumer>(
      task_runner_, std::move(consumer_end), &completion_notifier);
  WriteAllToPipe(producer_end.get(), "first");
  ASSERT_NO_FATAL_FAILURE(DrainAndReadFirstChunk(*underlying));

  WriteAllToPipe(producer_end.get(), "second");
  on_next_receive_data_ = base::BindLambdaForTesting([&] {
    body_loader_->Suspend(LoaderFreezeMode::kStrict);
    completion_notifier->SignalError(BytesConsumer::Error("error"));
  });
  base::span<const char> buffer;
  EXPECT_EQ(Result::kError, consumer_->BeginRead(buffer));
  EXPECT_THAT(buffer, testing::IsEmpty());
  EXPECT_EQ("firstsecond", client_->GetReceivedData());
  EXPECT_EQ(1, reader_->OnStateChangeCount());

  task_runner_->RunUntilIdle();
  EXPECT_EQ(0, client_->FailCount());
  body_loader_->Resume();
  task_runner_->RunUntilIdle();
  EXPECT_EQ(1, reader_->OnStateChangeCount());
  EXPECT_EQ(1, client_->FailCount());
  EXPECT_EQ(0, client_->FinishCount());
  EXPECT_EQ(0, client_->CancelCount());
}

// A notification from the underlying consumer during the report must not make
// the drained consumer read. It is handled after the reader's `EndRead()`.
TEST_F(ResponseBodyLoaderSynchronousReportTest, StateChangeDuringReport) {
  ASSERT_NO_FATAL_FAILURE(DrainAndReadFirstChunk());
  underlying_->Add(Command(Command::kData, "second"));
  on_next_receive_data_ =
      base::BindLambdaForTesting([&] { underlying_->TriggerOnStateChange(); });

  base::span<const char> buffer;
  ASSERT_EQ(Result::kOk, consumer_->BeginRead(buffer));
  EXPECT_EQ("second", String(base::as_bytes(buffer)));
  EXPECT_EQ("firstsecond", client_->GetReceivedData());
  EXPECT_EQ(1, reader_->OnStateChangeCount());
  EXPECT_EQ(Result::kOk, consumer_->EndRead(buffer.size()));

  // The deferred notification runs as a task, which reports "third".
  underlying_->Add(Command(Command::kData, "third"));
  task_runner_->RunUntilIdle();
  EXPECT_EQ("firstsecondthird", client_->GetReceivedData());
  EXPECT_EQ(2, reader_->OnStateChangeCount());
}

// A reader looping `BeginRead()`/`EndRead()` inside `BytesConsumer::Client`'s
// `OnStateChange()` gets `kShouldWait` on the follow-up chunk instead of
// invoking `ReportSynchronously()`, so `OnStateChange()`'s own loop reports the
// next chunk.
TEST_F(ResponseBodyLoaderSynchronousReportTest,
       BeginReadInsideOnStateChangeDoesNotReportSynchronously) {
  ASSERT_NO_FATAL_FAILURE(DrainAndReadFirstChunk());
  consumer_->ClearClient();
  auto* draining_reader =
      MakeGarbageCollected<DrainingReaderClient>(*consumer_);
  consumer_->SetClient(draining_reader);

  underlying_->Add(Command(Command::kData, "second"));
  underlying_->Add(Command(Command::kData, "third"));
  underlying_->TriggerOnStateChange();

  // Each chunk is reported and delivered by a separate iteration of
  // `OnStateChange()`'s loop after `BeginRead()` returns `kShouldWait`.
  EXPECT_EQ(2, draining_reader->OnStateChangeCount());
  EXPECT_EQ(2, draining_reader->ShouldWaitCount());
  EXPECT_EQ("secondthird", draining_reader->ReadData());
  EXPECT_EQ("firstsecondthird", client_->GetReceivedData());
}

class YieldingThreadScheduler final : public ThreadScheduler {
 public:
  scoped_refptr<base::SingleThreadTaskRunner> V8TaskRunner() override {
    return nullptr;
  }
  scoped_refptr<base::SingleThreadTaskRunner> CleanupTaskRunner() override {
    return nullptr;
  }
  void Shutdown() override {}
  bool ShouldYieldForHighPriorityWork() override {
    ++should_yield_call_count_;
    return should_yield_;
  }
  void PostIdleTask(const base::Location&, Thread::IdleTask) override {}
  void PostDelayedIdleTask(const base::Location&,
                           base::TimeDelta,
                           Thread::IdleTask) override {}
  void RemoveCancelledIdleTasks() override {}
  base::TimeTicks MonotonicallyIncreasingVirtualTime() override {
    return base::TimeTicks();
  }
  void AddTaskObserver(Thread::TaskObserver*) override {}
  void RemoveTaskObserver(Thread::TaskObserver*) override {}
  void SetV8Isolate(v8::Isolate*) override {}

  void SetShouldYield(bool should_yield) { should_yield_ = should_yield; }
  int ShouldYieldCallCount() const { return should_yield_call_count_; }

 private:
  bool should_yield_ = false;
  int should_yield_call_count_ = 0;
};

// When high-priority work (such as user input or a gesture) is pending on the
// thread scheduler, `BeginRead()` yields via `OnStateChange()` instead of
// reporting synchronously.
TEST_F(ResponseBodyLoaderSynchronousReportTest, YieldsForHighPriorityWork) {
  ASSERT_NO_FATAL_FAILURE(DrainAndReadFirstChunk());
  YieldingThreadScheduler scheduler;
  ScopedSchedulerOverrider scheduler_overrider(&scheduler, task_runner_);
  underlying_->Add(Command(Command::kData, "second"));
  underlying_->Add(Command(Command::kData, "third"));

  // Pending high-priority work forces `BeginRead()` to wait for
  // `OnStateChange()`.
  scheduler.SetShouldYield(true);
  base::span<const char> buffer;
  ASSERT_EQ(Result::kShouldWait, consumer_->BeginRead(buffer));
  EXPECT_EQ(1, scheduler.ShouldYieldCallCount());
  EXPECT_EQ("first", client_->GetReceivedData());

  task_runner_->RunUntilIdle();
  ASSERT_EQ(Result::kOk, consumer_->BeginRead(buffer));
  EXPECT_EQ("second", String(base::as_bytes(buffer)));
  EXPECT_EQ(Result::kOk, consumer_->EndRead(buffer.size()));
  EXPECT_EQ("firstsecond", client_->GetReceivedData());

  // Once the scheduler no longer requests a yield, `BeginRead()` reports
  // synchronously again.
  scheduler.SetShouldYield(false);
  ASSERT_EQ(Result::kOk, consumer_->BeginRead(buffer));
  EXPECT_EQ(2, scheduler.ShouldYieldCallCount());
  EXPECT_EQ("third", String(base::as_bytes(buffer)));
  EXPECT_EQ(Result::kOk, consumer_->EndRead(buffer.size()));
  EXPECT_EQ("firstsecondthird", client_->GetReceivedData());
}

// When `kSynchronousPipeReadyFetchLookahead` is disabled, `BeginRead()` does
// not query the thread scheduler even when synchronous reporting would
// otherwise be eligible.
TEST_F(ResponseBodyLoaderTest, DoesNotQuerySchedulerWhenFeatureDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(kSynchronousPipeReadyFetchLookahead);
  auto task_runner = base::MakeRefCounted<scheduler::FakeTaskRunner>();
  YieldingThreadScheduler scheduler;
  ScopedSchedulerOverrider scheduler_overrider(&scheduler, task_runner);
  auto* underlying = MakeGarbageCollected<ReplayingBytesConsumer>(task_runner);
  underlying->Add(Command(Command::kData, "first"));
  underlying->Add(Command(Command::kData, "second"));
  auto* client = MakeGarbageCollected<TestClient>();
  auto* body_loader = MakeResponseBodyLoader(*underlying, *client, task_runner);
  BytesConsumer& consumer = body_loader->DrainAsBytesConsumer();

  base::span<const char> buffer;
  ASSERT_EQ(Result::kShouldWait, consumer.BeginRead(buffer));
  task_runner->RunUntilIdle();
  ASSERT_EQ(Result::kOk, consumer.BeginRead(buffer));
  EXPECT_EQ("first", String(base::as_bytes(buffer)));
  EXPECT_EQ(Result::kOk, consumer.EndRead(buffer.size()));

  ASSERT_EQ(Result::kShouldWait, consumer.BeginRead(buffer));
  EXPECT_THAT(buffer, testing::IsEmpty());
  EXPECT_EQ(0, scheduler.ShouldYieldCallCount());
  EXPECT_EQ("first", client->GetData());
}

// An empty readable chunk from the underlying consumer must not be reported
// synchronously as zero bytes to `DidReceiveData()`; `BeginRead()` waits for
// `OnStateChange()` instead.
TEST_F(ResponseBodyLoaderSynchronousReportTest, DoesNotReportEmptyChunk) {
  ASSERT_NO_FATAL_FAILURE(DrainAndReadFirstChunk());
  underlying_->Add(Command(Command::kData, ""));
  underlying_->Add(Command(Command::kData, "second"));
  bool did_receive_data = false;
  on_next_receive_data_ =
      base::BindLambdaForTesting([&] { did_receive_data = true; });

  base::span<const char> buffer;
  ASSERT_EQ(Result::kShouldWait, consumer_->BeginRead(buffer));
  EXPECT_THAT(buffer, testing::IsEmpty());
  EXPECT_FALSE(did_receive_data);

  task_runner_->RunUntilIdle();
  EXPECT_TRUE(did_receive_data);
  ASSERT_EQ(Result::kOk, consumer_->BeginRead(buffer));
  EXPECT_EQ("second", String(base::as_bytes(buffer)));
  EXPECT_EQ(Result::kOk, consumer_->EndRead(buffer.size()));
  EXPECT_EQ("firstsecond", client_->GetReceivedData());
}

}  // namespace

}  // namespace blink
