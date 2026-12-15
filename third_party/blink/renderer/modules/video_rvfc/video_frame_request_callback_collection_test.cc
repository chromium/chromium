// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/modules/video_rvfc/video_frame_request_callback_collection.h"

#include <utility>

#include "base/memory/stack_allocated.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/renderer/core/testing/null_execution_context.h"
#include "third_party/blink/renderer/core/testing/page_test_base.h"
#include "third_party/blink/renderer/platform/heap/garbage_collected.h"
#include "third_party/blink/renderer/platform/heap/process_heap.h"
#include "third_party/blink/renderer/platform/wtf/vector.h"

using testing::_;

namespace blink {

constexpr double kDefaultTimestamp = 12345.0;

class MockVideoFrameCallback
    : public VideoFrameRequestCallbackCollection::VideoFrameCallback {
 public:
  MOCK_METHOD2(Invoke, void(double, const VideoFrameCallbackMetadata*));
};

class VideoFrameRequestCallbackCollectionTest : public PageTestBase {
 public:
  using CallbackId = int;

  VideoFrameRequestCallbackCollectionTest()
      : execution_context_(MakeGarbageCollected<NullExecutionContext>()),
        collection_(MakeGarbageCollected<VideoFrameRequestCallbackCollection>(
            execution_context_.Get())) {}
  ~VideoFrameRequestCallbackCollectionTest() override {
    execution_context_->NotifyContextDestroyed();
  }

  VideoFrameRequestCallbackCollection* collection() {
    return collection_.Get();
  }

  Persistent<MockVideoFrameCallback> CreateCallback() {
    return MakeGarbageCollected<MockVideoFrameCallback>();
  }

 private:
  Persistent<ExecutionContext> execution_context_;
  Persistent<VideoFrameRequestCallbackCollection> collection_;
};

TEST_F(VideoFrameRequestCallbackCollectionTest, AddSingleCallback) {
  EXPECT_TRUE(collection()->IsEmpty());

  auto callback = CreateCallback();
  CallbackId id = collection()->RegisterFrameCallback(callback.Get());

  EXPECT_EQ(id, callback->Id());
  EXPECT_FALSE(collection()->IsEmpty());
}

TEST_F(VideoFrameRequestCallbackCollectionTest, InvokeSingleCallback) {
  auto* metadata = VideoFrameCallbackMetadata::Create();
  auto callback = CreateCallback();
  collection()->RegisterFrameCallback(callback.Get());

  EXPECT_CALL(*callback, Invoke(kDefaultTimestamp, metadata));
  collection()->ExecuteFrameCallbacks(kDefaultTimestamp, metadata);

  EXPECT_TRUE(collection()->IsEmpty());
}

TEST_F(VideoFrameRequestCallbackCollectionTest, CancelSingleCallback) {
  auto callback = CreateCallback();
  CallbackId id = collection()->RegisterFrameCallback(callback.Get());
  EXPECT_FALSE(callback->IsCancelled());
  // The callback should not be invoked.
  EXPECT_CALL(*callback, Invoke(_, _)).Times(0);

  // Cancelling an non existent ID should do nothing.
  collection()->CancelFrameCallback(id + 100);
  EXPECT_FALSE(collection()->IsEmpty());
  EXPECT_FALSE(callback->IsCancelled());

  // Cancel the callback this time.
  collection()->CancelFrameCallback(id);
  EXPECT_TRUE(collection()->IsEmpty());

  collection()->ExecuteFrameCallbacks(kDefaultTimestamp,
                                      VideoFrameCallbackMetadata::Create());
  EXPECT_TRUE(collection()->IsEmpty());
}

TEST_F(VideoFrameRequestCallbackCollectionTest, ExecuteMultipleCallbacks) {
  auto callback_1 = CreateCallback();
  collection()->RegisterFrameCallback(callback_1.Get());

  auto callback_2 = CreateCallback();
  collection()->RegisterFrameCallback(callback_2.Get());

  EXPECT_CALL(*callback_1, Invoke(_, _));
  EXPECT_CALL(*callback_2, Invoke(_, _));
  collection()->ExecuteFrameCallbacks(kDefaultTimestamp,
                                      VideoFrameCallbackMetadata::Create());

  // All callbacks should have been executed and removed.
  EXPECT_TRUE(collection()->IsEmpty());
}

TEST_F(VideoFrameRequestCallbackCollectionTest, CreateCallbackDuringExecution) {
  Persistent<MockVideoFrameCallback> created_callback;
  CallbackId created_id = 0;

  auto callback = CreateCallback();
  EXPECT_CALL(*callback, Invoke(_, _)).WillOnce(testing::WithoutArgs([&]() {
    created_callback = CreateCallback();
    created_id = collection()->RegisterFrameCallback(created_callback.Get());
    EXPECT_CALL(*created_callback, Invoke(_, _)).Times(0);
  }));

  collection()->RegisterFrameCallback(callback.Get());
  collection()->ExecuteFrameCallbacks(kDefaultTimestamp,
                                      VideoFrameCallbackMetadata::Create());

  EXPECT_NE(created_id, 0);
  EXPECT_FALSE(collection()->IsEmpty());

  // The created callback should be executed the second time around.
  EXPECT_CALL(*created_callback, Invoke(_, _)).Times(1);
  collection()->ExecuteFrameCallbacks(kDefaultTimestamp,
                                      VideoFrameCallbackMetadata::Create());
  EXPECT_TRUE(collection()->IsEmpty());
}

TEST_F(VideoFrameRequestCallbackCollectionTest, CancelCallbackDuringExecution) {
  auto dummy_callback = CreateCallback();
  CallbackId dummy_callback_id =
      collection()->RegisterFrameCallback(dummy_callback.Get());

  // This is a hacky way of simulating a callback being cancelled mid-execution.
  // We guess the ID of the 3rd callback, since (as an implementation detail)
  // CallbackIds are distributed sequentially.
  int expected_target_id = dummy_callback_id + 2;

  auto cancelling_callback = CreateCallback();
  EXPECT_CALL(*cancelling_callback, Invoke(_, _))
      .WillOnce(testing::WithoutArgs(
          [&]() { collection()->CancelFrameCallback(expected_target_id); }));
  collection()->RegisterFrameCallback(cancelling_callback.Get());

  auto target_callback = CreateCallback();
  CallbackId target_callback_id =
      collection()->RegisterFrameCallback(target_callback.Get());

  EXPECT_CALL(*target_callback, Invoke(_, _)).Times(0);
  EXPECT_EQ(expected_target_id, target_callback_id);

  collection()->ExecuteFrameCallbacks(kDefaultTimestamp,
                                      VideoFrameCallbackMetadata::Create());

  // Everything should have been cleared
  EXPECT_TRUE(collection()->IsEmpty());
}

namespace {

// Enables `HeapVectorPromptlyFree` for the current scope so reallocation UAFs
// fail deterministically in tests.
class ScopedHeapVectorPromptlyFreeForTesting {
  STACK_ALLOCATED();

 public:
  ScopedHeapVectorPromptlyFreeForTesting()
      : was_enabled_(ProcessHeap::IsHeapVectorPromptlyFreeEnabled()) {
    ProcessHeap::SetHeapVectorPromptlyFreeEnabledForTesting(/*enabled=*/true);
  }
  ScopedHeapVectorPromptlyFreeForTesting(
      const ScopedHeapVectorPromptlyFreeForTesting&) = delete;
  ScopedHeapVectorPromptlyFreeForTesting& operator=(
      const ScopedHeapVectorPromptlyFreeForTesting&) = delete;
  ~ScopedHeapVectorPromptlyFreeForTesting() {
    ProcessHeap::SetHeapVectorPromptlyFreeEnabledForTesting(was_enabled_);
  }

 private:
  // Prior prompt-free flag state restored on destruction.
  const bool was_enabled_;
};

// `VideoFrameCallback` test adapter that invokes an arbitrary callable.
template <typename Fn>
class LambdaVideoFrameCallback final
    : public VideoFrameRequestCallbackCollection::VideoFrameCallback {
 public:
  explicit LambdaVideoFrameCallback(Fn fn) : fn_(std::move(fn)) {}
  void Invoke(double, const VideoFrameCallbackMetadata*) override { fn_(); }

 private:
  // Test callable invoked when the video frame callback fires.
  Fn fn_;
};

// Creates a garbage-collected `VideoFrameCallback` wrapping `fn`.
template <typename Fn>
VideoFrameRequestCallbackCollection::VideoFrameCallback*
MakeLambdaVideoFrameCallback(Fn fn) {
  return MakeGarbageCollected<LambdaVideoFrameCallback<Fn>>(std::move(fn));
}

// Registers a callback that appends `id` to `order`.
VideoFrameRequestCallbackCollection::CallbackId RegisterOrderVideoCallback(
    VideoFrameRequestCallbackCollection* collection,
    Vector<int>* order,
    int id) {
  return collection->RegisterFrameCallback(
      MakeLambdaVideoFrameCallback([order, id] { order->push_back(id); }));
}

// Executes pending video frame callbacks with default test metadata.
void ExecuteVideoCallbacks(VideoFrameRequestCallbackCollection* collection) {
  collection->ExecuteFrameCallbacks(kDefaultTimestamp,
                                    VideoFrameCallbackMetadata::Create());
}

// Base callback ID used for deferred next-frame callbacks in re-entrancy tests.
constexpr int kFirstDeferredId = 10;

}  // namespace

TEST_F(VideoFrameRequestCallbackCollectionTest,
       ReentrantExecuteFrameCallbacksPreservesOuterIteration) {
  constexpr int kOuterCallbackCount = 4;
  // Register enough callbacks for the next frame to grow and reallocate
  // `frame_callbacks_` while outer iteration is still in progress.
  constexpr int kDeferredCallbackCount = 17;

  ScopedHeapVectorPromptlyFreeForTesting scoped_promptly_free;
  Vector<int> order;

  RegisterOrderVideoCallback(collection(), &order, /*id=*/1);

  bool reentered = false;
  collection()->RegisterFrameCallback(MakeLambdaVideoFrameCallback([&] {
    order.push_back(2);
    ASSERT_FALSE(reentered);
    reentered = true;
    RegisterOrderVideoCallback(collection(), &order, kFirstDeferredId);
    ExecuteVideoCallbacks(collection());
    for (int i = 1; i < kDeferredCallbackCount; ++i) {
      RegisterOrderVideoCallback(collection(), &order, kFirstDeferredId + i);
    }
  }));

  RegisterOrderVideoCallback(collection(), &order, /*id=*/3);
  RegisterOrderVideoCallback(collection(), &order, /*id=*/4);

  ExecuteVideoCallbacks(collection());
  EXPECT_FALSE(collection()->IsEmpty());
  // Nested re-entry is a no-op, so outer callbacks finish before any callbacks
  // registered during this frame run.
  EXPECT_THAT(order, testing::ElementsAre(1, 2, 3, 4));

  ExecuteVideoCallbacks(collection());
  EXPECT_TRUE(collection()->IsEmpty());
  ASSERT_EQ(
      static_cast<wtf_size_t>(kOuterCallbackCount + kDeferredCallbackCount),
      order.size());
  for (int i = 0; i < kDeferredCallbackCount; ++i) {
    EXPECT_EQ(kFirstDeferredId + i, order[kOuterCallbackCount + i]);
  }
}

TEST_F(VideoFrameRequestCallbackCollectionTest,
       ReentrantExecuteFrameCallbacksMultipleSequentialNestedCalls) {
  ScopedHeapVectorPromptlyFreeForTesting scoped_promptly_free;
  Vector<int> order;

  RegisterOrderVideoCallback(collection(), &order, /*id=*/1);

  bool reentered = false;
  collection()->RegisterFrameCallback(MakeLambdaVideoFrameCallback([&] {
    order.push_back(2);
    ASSERT_FALSE(reentered);
    reentered = true;
    RegisterOrderVideoCallback(collection(), &order, kFirstDeferredId);
    ExecuteVideoCallbacks(collection());
    RegisterOrderVideoCallback(collection(), &order, kFirstDeferredId + 1);
    RegisterOrderVideoCallback(collection(), &order, kFirstDeferredId + 2);
    ExecuteVideoCallbacks(collection());
  }));

  RegisterOrderVideoCallback(collection(), &order, /*id=*/3);

  ExecuteVideoCallbacks(collection());
  EXPECT_FALSE(collection()->IsEmpty());
  EXPECT_THAT(order, testing::ElementsAre(1, 2, 3));

  ExecuteVideoCallbacks(collection());
  EXPECT_TRUE(collection()->IsEmpty());
  EXPECT_THAT(order,
              testing::ElementsAre(1, 2, 3, kFirstDeferredId,
                                   kFirstDeferredId + 1, kFirstDeferredId + 2));
}

TEST_F(VideoFrameRequestCallbackCollectionTest,
       ReentrantExecuteFrameCallbacksPreservesCancellations) {
  ScopedHeapVectorPromptlyFreeForTesting scoped_promptly_free;
  Vector<int> order;

  RegisterOrderVideoCallback(collection(), &order, /*id=*/1);

  CallbackId cancel_outer_id = 0;

  collection()->RegisterFrameCallback(MakeLambdaVideoFrameCallback([&] {
    order.push_back(2);
    collection()->CancelFrameCallback(cancel_outer_id);
    CallbackId cancel_pending_id =
        RegisterOrderVideoCallback(collection(), &order, kFirstDeferredId);
    RegisterOrderVideoCallback(collection(), &order, kFirstDeferredId + 1);
    ExecuteVideoCallbacks(collection());
    collection()->CancelFrameCallback(cancel_pending_id);
  }));

  cancel_outer_id = RegisterOrderVideoCallback(collection(), &order, /*id=*/3);
  RegisterOrderVideoCallback(collection(), &order, /*id=*/4);

  ExecuteVideoCallbacks(collection());
  EXPECT_FALSE(collection()->IsEmpty());
  EXPECT_THAT(order, testing::ElementsAre(1, 2, 4));

  ExecuteVideoCallbacks(collection());
  EXPECT_TRUE(collection()->IsEmpty());
  EXPECT_THAT(order, testing::ElementsAre(1, 2, 4, kFirstDeferredId + 1));
}

}  // namespace blink
