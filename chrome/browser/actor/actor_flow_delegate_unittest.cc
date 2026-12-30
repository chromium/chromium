// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/actor/actor_flow_delegate.h"

#include <memory>

#include "base/memory/weak_ptr.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace actor {
namespace {

class TestActorFlowDelegate final : public ActorFlowDelegate {
 public:
  // ActorFlowDelegate:
  base::WeakPtr<ActorFlowDelegate> GetWeakPtr() override {
    return weak_ptr_factory_.GetWeakPtr();
  }

 private:
  base::WeakPtrFactory<TestActorFlowDelegate> weak_ptr_factory_{this};
};

TEST(ActorFlowDelegateTest, ShowsBrowserUiByDefault) {
  TestActorFlowDelegate flow_delegate;
  EXPECT_TRUE(flow_delegate.GetUiOptions().show_browser_ui);
}

TEST(ActorFlowDelegateTest, HidesFromTaskActivityUiByDefault) {
  TestActorFlowDelegate flow_delegate;
  EXPECT_FALSE(flow_delegate.GetUiOptions().show_in_task_activity_ui);
}

TEST(ActorFlowDelegateTest, HidesBackgroundUiByDefault) {
  TestActorFlowDelegate flow_delegate;
  EXPECT_FALSE(flow_delegate.GetUiOptions().show_background_ui);
}

TEST(ActorFlowDelegateTest, DisabledUiDelegateHidesBrowserUi) {
  DisabledUiActorFlowDelegate flow_delegate;
  EXPECT_FALSE(flow_delegate.GetUiOptions().show_browser_ui);
}

TEST(ActorFlowDelegateTest, DisabledUiDelegateHidesFromTaskActivityUi) {
  DisabledUiActorFlowDelegate flow_delegate;
  EXPECT_FALSE(flow_delegate.GetUiOptions().show_in_task_activity_ui);
}

TEST(ActorFlowDelegateTest, DisabledUiDelegateHidesBackgroundUi) {
  DisabledUiActorFlowDelegate flow_delegate;
  EXPECT_FALSE(flow_delegate.GetUiOptions().show_background_ui);
}

TEST(ActorFlowDelegateTest,
     DisabledUiDelegateGetWeakPtrInvalidatedOnDestruction) {
  auto flow_delegate = std::make_unique<DisabledUiActorFlowDelegate>();
  base::WeakPtr<ActorFlowDelegate> weak_ptr = flow_delegate->GetWeakPtr();
  EXPECT_EQ(weak_ptr.get(), flow_delegate.get());

  flow_delegate.reset();
  EXPECT_FALSE(weak_ptr);
}

}  // namespace
}  // namespace actor
