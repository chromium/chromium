// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/glic/actor/glic_actor_flow_delegate.h"

#include <memory>

#include "base/memory/weak_ptr.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace glic {
namespace {

TEST(GlicActorFlowDelegateTest, ShowsBrowserUi) {
  GlicActorFlowDelegate flow_delegate;
  EXPECT_TRUE(flow_delegate.GetUiOptions().show_browser_ui);
}

TEST(GlicActorFlowDelegateTest, ShowsInTaskActivityUi) {
  GlicActorFlowDelegate flow_delegate;
  EXPECT_TRUE(flow_delegate.GetUiOptions().show_in_task_activity_ui);
}

TEST(GlicActorFlowDelegateTest, GetWeakPtrInvalidatedOnDestruction) {
  auto flow_delegate = std::make_unique<GlicActorFlowDelegate>();
  base::WeakPtr<actor::ActorFlowDelegate> weak_ptr =
      flow_delegate->GetWeakPtr();
  EXPECT_EQ(weak_ptr.get(), flow_delegate.get());

  flow_delegate.reset();
  EXPECT_FALSE(weak_ptr);
}

}  // namespace
}  // namespace glic
