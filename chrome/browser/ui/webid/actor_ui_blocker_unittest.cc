// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webid/actor_ui_blocker.h"

#include <memory>

#include "base/functional/bind.h"
#include "base/test/mock_callback.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "chrome/browser/actor/actor_keyed_service_factory.h"
#include "chrome/browser/actor/actor_keyed_service_fake.h"
#include "chrome/browser/actor/actor_task.h"
#include "chrome/browser/actor/actor_test_util.h"
#include "chrome/common/actor/action_result.h"
#include "chrome/common/chrome_features.h"
#include "chrome/test/base/chrome_render_view_host_test_harness.h"
#include "components/actor/core/actor_surface_handle.h"
#include "components/actor/core/task_id.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/web_contents.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace webid {
namespace {

using ::testing::StrictMock;

class ActorUiBlockerTest : public ChromeRenderViewHostTestHarness {
 public:
  void SetUp() override {
    feature_list_.InitAndEnableFeature(features::kGlicActor);
    ChromeRenderViewHostTestHarness::SetUp();
    actor_service_ = static_cast<actor::ActorKeyedServiceFake*>(
        actor::ActorKeyedServiceFactory::GetInstance()->SetTestingFactoryAndUse(
            profile(),
            base::BindRepeating([](content::BrowserContext* context)
                                    -> std::unique_ptr<KeyedService> {
              return std::make_unique<actor::ActorKeyedServiceFake>(
                  Profile::FromBrowserContext(context));
            })));
    tab_state_ = std::make_unique<actor::TestTabState>(web_contents());
    tabs::TabLookupFromWebContents::CreateForWebContents(web_contents(),
                                                         &tab_state_->tab);
  }

  void TearDown() override {
    actor_service_ = nullptr;
    web_contents()->RemoveUserData(
        tabs::TabLookupFromWebContents::UserDataKey());
    tab_state_.reset();
    ChromeRenderViewHostTestHarness::TearDown();
  }

  actor::ActorTask* CreateTaskActingOnTab(actor::TestTabState& tab_state) {
    actor::TaskId task_id = actor_service_->CreateTaskForTesting();
    actor::ActorTask* task = actor_service_->GetTask(task_id);
    CHECK(task);
    base::test::TestFuture<actor::mojom::ActionResultPtr> future;
    task->AddActorSurface(
        actor::ActorSurfaceHandle::From(tab_state.tab.GetHandle()),
        /*stop_task_on_detach=*/false, future.GetCallback());
    EXPECT_TRUE(actor::IsOk(*future.Get()));
    task->SetState(actor::ActorTask::State::kActing);
    return task;
  }

 protected:
  base::test::ScopedFeatureList feature_list_;
  raw_ptr<actor::ActorKeyedServiceFake> actor_service_ = nullptr;
  std::unique_ptr<actor::TestTabState> tab_state_;
};

TEST_F(ActorUiBlockerTest, AllowsUiWhenActorServiceUnavailable) {
  actor_service_ = nullptr;
  actor::ActorKeyedServiceFactory::GetInstance()->SetTestingFactory(
      profile(),
      base::BindRepeating(
          [](content::BrowserContext*) -> std::unique_ptr<KeyedService> {
            return nullptr;
          }));

  StrictMock<base::MockCallback<ActorUiBlocker::CanShowUiChangedCallback>>
      callback;
  ActorUiBlocker blocker(web_contents(), callback.Get());
  EXPECT_TRUE(blocker.ShouldShowUi());
}

TEST_F(ActorUiBlockerTest, BlocksUiInitiallyWhenTaskAlreadyActingOnTab) {
  CreateTaskActingOnTab(*tab_state_);

  StrictMock<base::MockCallback<ActorUiBlocker::CanShowUiChangedCallback>>
      callback;
  ActorUiBlocker blocker(web_contents(), callback.Get());
  EXPECT_FALSE(blocker.ShouldShowUi());
}

TEST_F(ActorUiBlockerTest, BlocksAndUnblocksUiOnActorTaskStateChanges) {
  StrictMock<base::MockCallback<ActorUiBlocker::CanShowUiChangedCallback>>
      callback;
  ActorUiBlocker blocker(web_contents(), callback.Get());
  EXPECT_TRUE(blocker.ShouldShowUi());

  EXPECT_CALL(callback, Run(false));
  actor::ActorTask* task = CreateTaskActingOnTab(*tab_state_);
  EXPECT_FALSE(blocker.ShouldShowUi());

  EXPECT_CALL(callback, Run(true));
  task->Pause(/*from_actor=*/true);
  EXPECT_TRUE(blocker.ShouldShowUi());

  EXPECT_CALL(callback, Run(false));
  task->Resume();
  EXPECT_FALSE(blocker.ShouldShowUi());

  EXPECT_CALL(callback, Run(true));
  actor_service_->StopTaskForTesting(
      task->id(), actor::ActorTask::StoppedReason::kTaskComplete);
  EXPECT_TRUE(blocker.ShouldShowUi());
}

TEST_F(ActorUiBlockerTest, IgnoresTaskActingOnDifferentTab) {
  std::unique_ptr<content::WebContents> other_web_contents =
      CreateTestWebContents();
  actor::TestTabState other_tab_state(other_web_contents.get());
  tabs::TabLookupFromWebContents::CreateForWebContents(other_web_contents.get(),
                                                       &other_tab_state.tab);

  StrictMock<base::MockCallback<ActorUiBlocker::CanShowUiChangedCallback>>
      callback;
  ActorUiBlocker blocker(web_contents(), callback.Get());

  // Starting a task on another tab while this tab is unblocked is ignored.
  EXPECT_CALL(callback, Run).Times(0);
  actor::ActorTask* other_task = CreateTaskActingOnTab(other_tab_state);
  EXPECT_TRUE(blocker.ShouldShowUi());

  // Block this tab with its own task, then pause and stop the unrelated task.
  // Neither state change on the unrelated task should unblock this tab.
  EXPECT_CALL(callback, Run(false));
  CreateTaskActingOnTab(*tab_state_);
  EXPECT_FALSE(blocker.ShouldShowUi());

  EXPECT_CALL(callback, Run).Times(0);
  other_task->Pause(/*from_actor=*/true);
  EXPECT_FALSE(blocker.ShouldShowUi());

  actor_service_->StopTaskForTesting(
      other_task->id(), actor::ActorTask::StoppedReason::kTaskComplete);
  EXPECT_FALSE(blocker.ShouldShowUi());

  other_web_contents->RemoveUserData(
      tabs::TabLookupFromWebContents::UserDataKey());
}

TEST_F(ActorUiBlockerTest, UnblocksWhenTaskStopsActingOnTab) {
  StrictMock<base::MockCallback<ActorUiBlocker::CanShowUiChangedCallback>>
      callback;
  ActorUiBlocker blocker(web_contents(), callback.Get());

  EXPECT_CALL(callback, Run(false));
  actor::ActorTask* task = CreateTaskActingOnTab(*tab_state_);
  EXPECT_FALSE(blocker.ShouldShowUi());

  task->RemoveActorSurface(
      actor::ActorSurfaceHandle::From(tab_state_->tab.GetHandle()));
  EXPECT_CALL(callback, Run(true));
  task->SetState(actor::ActorTask::State::kReflecting);
  EXPECT_TRUE(blocker.ShouldShowUi());
}

TEST_F(ActorUiBlockerTest, SafeToDestroyBlockerInsideCallback) {
  std::unique_ptr<ActorUiBlocker> blocker;
  bool callback_called = false;
  blocker = std::make_unique<ActorUiBlocker>(
      web_contents(), base::BindRepeating(
                          [](std::unique_ptr<ActorUiBlocker>* blocker_ptr,
                             bool* called, bool can_show_ui) {
                            *called = true;
                            EXPECT_FALSE(can_show_ui);
                            blocker_ptr->reset();
                          },
                          &blocker, &callback_called));

  blocker->SetActingTaskIdForTesting(actor::TaskId::FromUnsafeValue(1));
  EXPECT_TRUE(callback_called);
  EXPECT_EQ(blocker, nullptr);
}

TEST_F(ActorUiBlockerTest, UnsubscribesOnDestruction) {
  StrictMock<base::MockCallback<ActorUiBlocker::CanShowUiChangedCallback>>
      callback;
  auto blocker =
      std::make_unique<ActorUiBlocker>(web_contents(), callback.Get());
  blocker.reset();

  EXPECT_CALL(callback, Run).Times(0);
  CreateTaskActingOnTab(*tab_state_);
}

}  // namespace
}  // namespace webid
