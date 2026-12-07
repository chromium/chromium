// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/actor/ui/noop_actor_ui_state_manager.h"

#include "base/test/test_future.h"
#include "chrome/browser/actor/ui/ui_event.h"
#include "chrome/common/actor.mojom.h"
#include "chrome/common/actor/action_result.h"
#include "components/actor/core/task_id.h"
#include "components/tabs/public/tab_interface.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace actor::ui {

TEST(NoOpActorUiStateManagerTest, AsyncUiEventCompletesWithOk) {
  NoOpActorUiStateManager ui_state_manager;
  base::test::TestFuture<mojom::ActionResultPtr> result;
  ui_state_manager.OnUiEvent(
      StartingToActOnTab(tabs::TabInterface::Handle(), TaskId(1)),
      result.GetCallback());
  EXPECT_TRUE(IsOk(*result.Get()));
}

TEST(NoOpActorUiStateManagerTest, HasNoNavigationDelegate) {
  NoOpActorUiStateManager ui_state_manager;
  EXPECT_FALSE(ui_state_manager.GetNavigationDelegate());
}

}  // namespace actor::ui
