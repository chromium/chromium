// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/platform/scheduler/main_thread/performance_helper.h"

#include "base/task/common/lazy_now.h"
#include "base/test/mock_callback.h"
#include "base/test/simple_test_tick_clock.h"
#include "base/time/time.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace blink::scheduler {

namespace {

using State = PerformanceHelper::State;
using testing::Return;

base::TimeTicks T(int ms) {
  return base::TimeTicks() + base::Milliseconds(ms);
}

void AddAt(PerformanceHelper& helper,
           PerformanceHelper::BoostType type,
           int ms) {
  base::LazyNow now(T(ms));
  helper.Add(type, &now);
}

void UpdateAt(PerformanceHelper& helper, int ms) {
  base::LazyNow now(T(ms));
  helper.MaybeUpdateStateAndInvokeCallback(&now);
}

void SetHighPerformanceAllowedAt(PerformanceHelper& helper,
                                 bool allowed,
                                 int ms) {
  base::LazyNow now(T(ms));
  helper.SetHighPerformanceAllowed(allowed, &now);
}

}  // namespace

class PerformanceHelperTest : public testing::Test {
 protected:
  void SetUp() override {
    PerformanceHelper::Params params;
    params.enable_efficiency_mode = true;
    params.input_boost = base::Milliseconds(100);
    params.loading_boost = base::Milliseconds(1000);
    params.scrolling_boost = base::Milliseconds(500);
    params.callback = mock_callback_.Get();

    helper_.Configure(std::move(params));
  }

  base::MockCallback<PerformanceHelper::UpdateStateCallback> mock_callback_;
  PerformanceHelper helper_;
};

TEST_F(PerformanceHelperTest, AddAndExpires) {
  {
    testing::InSequence s;
    // First time we call, without adding anything, we should be efficient.
    EXPECT_CALL(mock_callback_, Run(State::kEfficient)).WillOnce(Return(true));
    // Multiple updates during the boosted period should be de-bounced.
    EXPECT_CALL(mock_callback_, Run(State::kNormal)).WillOnce(Return(true));
    // After the tap boost expires at T(1100), should return to efficient.
    EXPECT_CALL(mock_callback_, Run(State::kEfficient)).WillOnce(Return(true));
    // Upon destruction of the helper_ object, should restore normal.
    EXPECT_CALL(mock_callback_, Run(State::kNormal)).WillOnce(Return(true));
  }

  // First time we call, without adding anything, we should be efficient.
  UpdateAt(helper_, 0);

  // Add a long boost; callback should be called immediately with kNormal.
  AddAt(helper_, PerformanceHelper::BoostType::kPageLoad, 1);
  UpdateAt(helper_, 2);  // Should be de-bounced.
  UpdateAt(helper_, 3);  // Should be de-bounced.

  // Add a secondary boost, deadline should not be extended.
  AddAt(helper_, PerformanceHelper::BoostType::kScroll, 100);
  UpdateAt(helper_, 700);  // Should be de-bounced.

  // Add another boost, deadline should be extended to T(1100).
  AddAt(helper_, PerformanceHelper::BoostType::kTapOrTyping, 1000);
  UpdateAt(helper_, 1050);  // Should be de-bounced.

  // Check the expiry of that boost.
  UpdateAt(helper_, 1500);  // Back to efficiency.
}

TEST(PerformanceHelperThreeStateTest,
     StepsThroughThreeStatesAndRespectsAllowedGuard) {
  base::MockCallback<PerformanceHelper::UpdateStateCallback> callback;
  {
    testing::InSequence s;
    EXPECT_CALL(callback, Run(State::kEfficient)).WillOnce(Return(true));
    // High-performance boost overrides efficiency directly without intermediate
    // kNormal transition.
    EXPECT_CALL(callback, Run(State::kHighPerformance)).WillOnce(Return(true));
    // Disallowing high performance drops to kNormal while standard load boost
    // is active, then re-allowing restores kHighPerformance.
    EXPECT_CALL(callback, Run(State::kNormal)).WillOnce(Return(true));
    EXPECT_CALL(callback, Run(State::kHighPerformance)).WillOnce(Return(true));
    // Expiry of high-performance window steps down to kNormal, then efficiency
    // expiry steps down to kEfficient.
    EXPECT_CALL(callback, Run(State::kNormal)).WillOnce(Return(true));
    EXPECT_CALL(callback, Run(State::kEfficient)).WillOnce(Return(true));
    // Final high-performance boost is restored to kNormal on destruction.
    EXPECT_CALL(callback, Run(State::kHighPerformance)).WillOnce(Return(true));
    EXPECT_CALL(callback, Run(State::kNormal)).WillOnce(Return(true));
  }

  PerformanceHelper helper;
  PerformanceHelper::Params params;
  params.enable_efficiency_mode = true;
  params.loading_boost = base::Milliseconds(3000);
  params.high_performance_loading_boost = base::Milliseconds(1000);
  params.callback = callback.Get();
  helper.Configure(std::move(params));

  // Allowing high performance while no window is armed must not sample the
  // clock or trigger an unrelated efficiency transition.
  base::SimpleTestTickClock clock;
  clock.SetNowTicks(T(0));
  base::LazyNow initial_now(&clock);
  helper.SetHighPerformanceAllowed(true, &initial_now);
  EXPECT_FALSE(initial_now.has_value());

  UpdateAt(helper, 0);
  EXPECT_EQ(helper.current_state(), State::kEfficient);

  AddAt(helper, PerformanceHelper::BoostType::kHighPerformancePageLoad, 100);
  AddAt(helper, PerformanceHelper::BoostType::kPageLoad, 100);
  EXPECT_EQ(helper.current_state(), State::kHighPerformance);

  SetHighPerformanceAllowedAt(helper, false, 200);
  EXPECT_EQ(helper.current_state(), State::kNormal);

  SetHighPerformanceAllowedAt(helper, true, 300);
  EXPECT_EQ(helper.current_state(), State::kHighPerformance);

  UpdateAt(helper, 1200);
  EXPECT_EQ(helper.current_state(), State::kNormal);

  UpdateAt(helper, 3200);
  EXPECT_EQ(helper.current_state(), State::kEfficient);

  // Leave in kHighPerformance so destructor verifies restore to kNormal.
  AddAt(helper, PerformanceHelper::BoostType::kHighPerformancePageLoad, 4000);
  EXPECT_EQ(helper.current_state(), State::kHighPerformance);
}

TEST(PerformanceHelperThreeStateTest, DropsWindowOnFailureAndPeriodicReapply) {
  base::MockCallback<PerformanceHelper::UpdateStateCallback> callback;
  {
    testing::InSequence s;
    // Initial transient failure drops the current load window without retrying
    // on subsequent updates.
    EXPECT_CALL(callback, Run(State::kHighPerformance)).WillOnce(Return(false));
    // A new load window arms cleanly and succeeds.
    EXPECT_CALL(callback, Run(State::kHighPerformance)).WillOnce(Return(true));
    // Periodic re-apply fires once 50ms elapses and succeeds; a subsequent
    // failure drops the rest of the window, and the next update explicitly
    // restores kNormal rather than retrying.
    EXPECT_CALL(callback, Run(State::kHighPerformance)).WillOnce(Return(true));
    EXPECT_CALL(callback, Run(State::kHighPerformance)).WillOnce(Return(false));
    EXPECT_CALL(callback, Run(State::kNormal)).WillOnce(Return(true));
  }

  PerformanceHelper helper;
  PerformanceHelper::Params params;
  params.high_performance_loading_boost = base::Milliseconds(1000);
  params.high_performance_reapply_interval = base::Milliseconds(50);
  params.callback = callback.Get();
  helper.Configure(std::move(params));
  SetHighPerformanceAllowedAt(helper, true, 0);

  // Efficiency boosts are ignored without sampling the clock when
  // `enable_efficiency_mode` is false and no high-performance window is armed.
  base::SimpleTestTickClock clock;
  clock.SetNowTicks(T(50));
  base::LazyNow settled_now(&clock);
  helper.Add(PerformanceHelper::BoostType::kPageLoad, &settled_now);
  EXPECT_FALSE(settled_now.has_value());
  EXPECT_EQ(helper.current_state(), State::kNormal);

  // Initial failure drops the current window so subsequent updates do not
  // sample the clock or retry.
  AddAt(helper, PerformanceHelper::BoostType::kHighPerformancePageLoad, 100);
  EXPECT_EQ(helper.current_state(), State::kNormal);
  clock.SetNowTicks(T(110));
  base::LazyNow after_initial_failure(&clock);
  helper.MaybeUpdateStateAndInvokeCallback(&after_initial_failure);
  EXPECT_FALSE(after_initial_failure.has_value());
  EXPECT_EQ(helper.current_state(), State::kNormal);

  // Next navigation arms a fresh window and succeeds.
  AddAt(helper, PerformanceHelper::BoostType::kHighPerformancePageLoad, 200);
  EXPECT_EQ(helper.current_state(), State::kHighPerformance);

  // Before 50ms elapses, no re-apply runs.
  UpdateAt(helper, 230);
  // At +50ms (T(250)), periodic re-apply succeeds.
  UpdateAt(helper, 250);
  EXPECT_EQ(helper.current_state(), State::kHighPerformance);
  // At +50ms (T(300)), periodic re-apply fails -> drops the rest of the window
  // while keeping `state_` at kHighPerformance so the next update explicitly
  // restores kNormal instead of retrying.
  UpdateAt(helper, 300);
  EXPECT_EQ(helper.current_state(), State::kHighPerformance);
  UpdateAt(helper, 310);
  EXPECT_EQ(helper.current_state(), State::kNormal);
  // Once restored to kNormal, subsequent updates do not sample the clock.
  clock.SetNowTicks(T(400));
  base::LazyNow after_reapply_failure(&clock);
  helper.MaybeUpdateStateAndInvokeCallback(&after_reapply_failure);
  EXPECT_FALSE(after_reapply_failure.has_value());
  EXPECT_EQ(helper.current_state(), State::kNormal);

  // With zero `high_performance_reapply_interval`, no periodic re-apply fires.
  base::MockCallback<PerformanceHelper::UpdateStateCallback> no_reapply_cb;
  {
    testing::InSequence s;
    EXPECT_CALL(no_reapply_cb, Run(State::kHighPerformance))
        .WillOnce(Return(true));
    EXPECT_CALL(no_reapply_cb, Run(State::kNormal)).WillOnce(Return(true));
  }
  PerformanceHelper no_reapply;
  PerformanceHelper::Params no_reapply_params;
  no_reapply_params.high_performance_loading_boost = base::Milliseconds(1000);
  no_reapply_params.callback = no_reapply_cb.Get();
  no_reapply.Configure(std::move(no_reapply_params));
  SetHighPerformanceAllowedAt(no_reapply, true, 500);
  AddAt(no_reapply, PerformanceHelper::BoostType::kHighPerformancePageLoad,
        500);
  UpdateAt(no_reapply, 700);
  UpdateAt(no_reapply, 1500);
  EXPECT_EQ(no_reapply.current_state(), State::kNormal);
}

}  // namespace blink::scheduler
