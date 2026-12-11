// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "cc/trees/swap_promise_manager.h"

#include <memory>
#include <utility>
#include <vector>

#include "base/time/time.h"
#include "cc/test/mock_latency_info_swap_promise_monitor.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

using ::testing::_;
using ::testing::Return;
using ::testing::StrictMock;

namespace cc {
namespace {

class MockSwapPromise : public SwapPromise {
 public:
  MockSwapPromise() = default;
  ~MockSwapPromise() override = default;

  void DidActivate() override {}
  void WillSwap(viz::CompositorFrameMetadata* metadata) override {}
  void DidSwap() override {}
  MOCK_METHOD(DidNotSwapAction,
              DidNotSwap,
              (DidNotSwapReason, base::TimeTicks),
              (override));
  MOCK_METHOD0(OnCommit, void());
  int64_t GetTraceId() const override { return 0; }
};

TEST(SwapPromiseManagerTest, SwapPromiseMonitors) {
  SwapPromiseManager manager;
  StrictMock<MockLatencyInfoSwapPromiseMonitor> monitor(&manager);

  EXPECT_CALL(monitor, OnSetNeedsCommitOnMain()).Times(2);

  manager.NotifyLatencyInfoSwapPromiseMonitors();
  manager.NotifyLatencyInfoSwapPromiseMonitors();
}

TEST(SwapPromiseManagerTest, SwapPromises) {
  SwapPromiseManager manager;
  std::unique_ptr<StrictMock<MockSwapPromise>> swap_promise =
      std::make_unique<StrictMock<MockSwapPromise>>();
  MockSwapPromise* mock_promise = swap_promise.get();

  manager.QueueSwapPromise(std::move(swap_promise));

  EXPECT_CALL(*mock_promise, OnCommit()).Times(1);
  manager.WillCommit();

  std::vector<std::unique_ptr<SwapPromise>> swap_promise_list =
      manager.TakeSwapPromises();
  // Now that we've taken the promises, this shouldn't trigger a call.
  manager.WillCommit();

  EXPECT_EQ(1u, swap_promise_list.size());
}

TEST(SwapPromiseManagerTest, BreakSwapPromisesWithReentrantQueue) {
  SwapPromiseManager manager;
  auto promise1 = std::make_unique<StrictMock<MockSwapPromise>>();
  auto promise2 = std::make_unique<StrictMock<MockSwapPromise>>();
  auto queued_during_break = std::make_unique<StrictMock<MockSwapPromise>>();
  MockSwapPromise* promise2_ptr = promise2.get();
  MockSwapPromise* queued_ptr = queued_during_break.get();

  EXPECT_CALL(*promise1, DidNotSwap(SwapPromise::COMMIT_NO_UPDATE, _))
      .WillOnce([&](SwapPromise::DidNotSwapReason, base::TimeTicks) {
        manager.QueueSwapPromise(std::move(queued_during_break));
        return SwapPromise::DidNotSwapAction::BREAK_PROMISE;
      });
  EXPECT_CALL(*promise2, DidNotSwap(SwapPromise::COMMIT_NO_UPDATE, _))
      .WillOnce(Return(SwapPromise::DidNotSwapAction::KEEP_ACTIVE));

  manager.QueueSwapPromise(std::move(promise1));
  manager.QueueSwapPromise(std::move(promise2));
  manager.BreakSwapPromises(SwapPromise::COMMIT_NO_UPDATE);

  EXPECT_CALL(*promise2_ptr, OnCommit()).Times(1);
  EXPECT_CALL(*queued_ptr, OnCommit()).Times(1);
  manager.WillCommit();

  std::vector<std::unique_ptr<SwapPromise>> remaining_promises =
      manager.TakeSwapPromises();
  EXPECT_EQ(2u, remaining_promises.size());
}

}  // namespace
}  // namespace cc
