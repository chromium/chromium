// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/actor/android/ui/actor_ui_tab_controller_android.h"

#include <memory>

#include "base/functional/bind.h"
#include "base/run_loop.h"
#include "base/test/bind.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "chrome/browser/actor/actor_keyed_service.h"
#include "chrome/browser/actor/actor_keyed_service_factory.h"
#include "chrome/browser/actor/actor_keyed_service_fake.h"
#include "chrome/browser/actor/actor_surface_registry.h"
#include "chrome/browser/actor/actor_task.h"
#include "chrome/browser/actor/ui/actor_ui_tab_controller_interface.h"
#include "chrome/common/actor/action_result.h"
#include "chrome/common/chrome_features.h"
#include "chrome/test/base/chrome_render_view_host_test_harness.h"
#include "chrome/test/base/testing_profile.h"
#include "components/actor/core/actor_surface_handle.h"
#include "components/actor/core/task_id.h"
#include "components/keyed_service/core/keyed_service.h"
#include "components/tabs/public/mock_tab_interface.h"
#include "content/public/browser/web_contents.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/unowned_user_data/unowned_user_data_host.h"

namespace actor::ui {
namespace {

using ::tabs::MockTabInterface;
using ::testing::Return;
using ::testing::ReturnRef;

class ActorUiTabControllerAndroidTest : public ChromeRenderViewHostTestHarness {
 public:
  ActorUiTabControllerAndroidTest() {
    scoped_feature_list_.InitWithFeatures(
        {features::kGlicActor, features::kGlicActorUi}, {});
  }
  ~ActorUiTabControllerAndroidTest() override = default;

  void SetUp() override {
    ChromeRenderViewHostTestHarness::SetUp();

    ON_CALL(mock_tab_, GetProfile).WillByDefault(Return(profile()));
    ON_CALL(mock_tab_, GetContents).WillByDefault(Return(web_contents()));
    ON_CALL(mock_tab_, GetUnownedUserDataHost())
        .WillByDefault(ReturnRef(user_data_host_));

    controller_ = std::make_unique<ActorUiTabControllerAndroid>(mock_tab_);

    GetActorKeyedService()->GetSurfaceRegistry().OnTabCreated(mock_tab_);
    task_id_ = GetActorKeyedService()->CreateTaskForTesting();
    base::RunLoop loop;
    GetActorKeyedService()->GetTask(task_id_)->AddActorSurface(
        ActorSurfaceHandle::From(mock_tab_.GetHandle()),
        /*stop_task_on_detach=*/true,
        base::BindLambdaForTesting([&](::actor::mojom::ActionResultPtr result) {
          EXPECT_TRUE(IsOk(*result));
          loop.Quit();
        }));
    loop.Run();
  }

  void TearDown() override {
    controller_.reset();
    GetActorKeyedService()->GetSurfaceRegistry().OnTabWillBeDestroyed(
        mock_tab_.GetHandle());
    testing::Mock::VerifyAndClear(&mock_tab_);
    ChromeRenderViewHostTestHarness::TearDown();
  }

  TestingProfile::TestingFactories GetTestingFactories() const override {
    return {TestingProfile::TestingFactory{
        ActorKeyedServiceFactory::GetInstance(),
        base::BindOnce([](content::BrowserContext* context)
                           -> std::unique_ptr<KeyedService> {
          return std::make_unique<ActorKeyedServiceFake>(
              static_cast<Profile*>(context));
        })}};
  }

  ActorKeyedServiceFake* GetActorKeyedService() {
    return static_cast<ActorKeyedServiceFake*>(
        ActorKeyedService::Get(profile()));
  }

  bool DispatchUiTabStateChange(const UiTabState& state) {
    base::test::TestFuture<bool> future;
    controller_->OnUiTabStateChange(state, future.GetCallback());
    return future.Get();
  }

  void InstallDispatchRecorder() {
    dispatch_count_ = 0;
    last_dispatched_state_ = UiTabState();
    last_dispatched_is_paused_ = false;
    controller_->SetUiTabStateDispatchCallbackForTesting(
        base::BindLambdaForTesting(
            [&](const UiTabState& state, bool is_paused) {
              ++dispatch_count_;
              last_dispatched_state_ = state;
              last_dispatched_is_paused_ = is_paused;
              return true;
            }));
  }

 protected:
  base::test::ScopedFeatureList scoped_feature_list_;
  ::ui::UnownedUserDataHost user_data_host_;
  MockTabInterface mock_tab_;
  std::unique_ptr<ActorUiTabControllerAndroid> controller_;
  TaskId task_id_;
  int dispatch_count_ = 0;
  UiTabState last_dispatched_state_;
  bool last_dispatched_is_paused_ = false;
};

TEST_F(ActorUiTabControllerAndroidTest,
       OnUiTabStateChange_DoesNotCommitStateWhenTabAndroidIsNull) {
  GetActorKeyedService()->GetTask(task_id_)->Pause(/*from_actor=*/false);
  UiTabState empty_state;

  // Without TabAndroid attached to WebContents, dispatch fails and neither
  // current_ui_tab_state_ nor is_paused_ is committed, so a subsequent retry
  // still attempts to sync Java.
  EXPECT_FALSE(DispatchUiTabStateChange(empty_state));
  EXPECT_FALSE(controller_->is_paused_for_testing());

  InstallDispatchRecorder();
  EXPECT_TRUE(DispatchUiTabStateChange(empty_state));
  EXPECT_EQ(dispatch_count_, 1);
  EXPECT_TRUE(last_dispatched_is_paused_);
  EXPECT_TRUE(controller_->is_paused_for_testing());
}

TEST_F(ActorUiTabControllerAndroidTest,
       OnUiTabStateChange_PausedToStopped_NotifiesWhenUiTabStateMatches) {
  InstallDispatchRecorder();
  UiTabState active_state;
  active_state.actor_overlay.is_active = true;
  active_state.handoff_button.is_active = true;
  active_state.tab_indicator = TabIndicatorStatus::kDynamic;
  active_state.border_glow_visible = true;

  EXPECT_TRUE(DispatchUiTabStateChange(active_state));
  EXPECT_EQ(dispatch_count_, 1);
  EXPECT_EQ(last_dispatched_state_, active_state);
  EXPECT_FALSE(last_dispatched_is_paused_);
  EXPECT_EQ(controller_->GetCurrentUiTabState(), active_state);
  EXPECT_FALSE(controller_->is_paused_for_testing());

  // Pause the task directly and dispatch empty UiTabState, clearing the active
  // fields and setting is_paused_ = true.
  GetActorKeyedService()->GetTask(task_id_)->Pause(/*from_actor=*/false);
  UiTabState empty_state;
  EXPECT_TRUE(DispatchUiTabStateChange(empty_state));
  EXPECT_EQ(dispatch_count_, 2);
  EXPECT_EQ(last_dispatched_state_, empty_state);
  EXPECT_TRUE(last_dispatched_is_paused_);
  EXPECT_EQ(controller_->GetCurrentUiTabState(), empty_state);
  EXPECT_TRUE(controller_->is_paused_for_testing());

  // Redundant paused update with matching state is a no-op.
  EXPECT_TRUE(DispatchUiTabStateChange(empty_state));
  EXPECT_EQ(dispatch_count_, 2);

  // Stop the task; kCompletedUiTabState has identical UiTabState fields to
  // kPausedUiTabState, so OnUiTabStateChange must still dispatch because
  // is_paused_ transitions from true to false.
  GetActorKeyedService()->GetTask(task_id_)->Stop(
      ActorTask::StoppedReason::kTaskComplete);
  EXPECT_TRUE(DispatchUiTabStateChange(empty_state));
  EXPECT_EQ(dispatch_count_, 3);
  EXPECT_FALSE(last_dispatched_is_paused_);
  EXPECT_EQ(controller_->GetCurrentUiTabState(), empty_state);
  EXPECT_FALSE(controller_->is_paused_for_testing());

  // Subsequent redundant stopped update is a no-op.
  EXPECT_TRUE(DispatchUiTabStateChange(empty_state));
  EXPECT_EQ(dispatch_count_, 3);
}

TEST_F(ActorUiTabControllerAndroidTest,
       OnUiTabStateChange_PauseAndResumeTransitions) {
  InstallDispatchRecorder();
  UiTabState active_state;
  active_state.actor_overlay.is_active = true;
  active_state.handoff_button.is_active = true;
  active_state.tab_indicator = TabIndicatorStatus::kDynamic;
  active_state.border_glow_visible = true;

  EXPECT_TRUE(DispatchUiTabStateChange(active_state));
  EXPECT_EQ(dispatch_count_, 1);
  EXPECT_FALSE(controller_->is_paused_for_testing());

  GetActorKeyedService()->GetTask(task_id_)->Pause(/*from_actor=*/false);
  UiTabState empty_state;
  EXPECT_TRUE(DispatchUiTabStateChange(empty_state));
  EXPECT_EQ(dispatch_count_, 2);
  EXPECT_TRUE(last_dispatched_is_paused_);
  EXPECT_TRUE(controller_->is_paused_for_testing());

  GetActorKeyedService()->GetTask(task_id_)->Resume();
  EXPECT_TRUE(DispatchUiTabStateChange(active_state));
  EXPECT_EQ(dispatch_count_, 3);
  EXPECT_FALSE(last_dispatched_is_paused_);
  EXPECT_EQ(controller_->GetCurrentUiTabState(), active_state);
  EXPECT_FALSE(controller_->is_paused_for_testing());
}

TEST_F(ActorUiTabControllerAndroidTest,
       OnUiTabStateChange_InterruptRetainUserControlTrueAndFalse) {
  InstallDispatchRecorder();
  UiTabState active_state;
  active_state.actor_overlay.is_active = true;
  active_state.handoff_button.is_active = true;
  active_state.tab_indicator = TabIndicatorStatus::kDynamic;
  active_state.border_glow_visible = true;

  EXPECT_TRUE(DispatchUiTabStateChange(active_state));
  EXPECT_EQ(dispatch_count_, 1);
  EXPECT_FALSE(controller_->is_paused_for_testing());

  // Interrupt with retain_user_control = true sets IsUnderUserControl() = true.
  GetActorKeyedService()->GetTask(task_id_)->Interrupt(
      /*retain_user_control=*/true);
  UiTabState empty_state;
  EXPECT_TRUE(DispatchUiTabStateChange(empty_state));
  EXPECT_EQ(dispatch_count_, 2);
  EXPECT_TRUE(last_dispatched_is_paused_);
  EXPECT_TRUE(controller_->is_paused_for_testing());

  GetActorKeyedService()->GetTask(task_id_)->Uninterrupt(std::nullopt);
  EXPECT_TRUE(DispatchUiTabStateChange(active_state));
  EXPECT_EQ(dispatch_count_, 3);
  EXPECT_FALSE(last_dispatched_is_paused_);
  EXPECT_FALSE(controller_->is_paused_for_testing());

  // Interrupt with retain_user_control = false keeps IsUnderUserControl() =
  // false.
  GetActorKeyedService()->GetTask(task_id_)->Interrupt(
      /*retain_user_control=*/false);
  EXPECT_TRUE(DispatchUiTabStateChange(empty_state));
  EXPECT_EQ(dispatch_count_, 4);
  EXPECT_FALSE(last_dispatched_is_paused_);
  EXPECT_FALSE(controller_->is_paused_for_testing());
}

TEST_F(ActorUiTabControllerAndroidTest,
       OnUiTabStateChange_IgnoresStaleActiveStateWhilePaused) {
  InstallDispatchRecorder();
  // A stale active update arriving while the task is already under user control
  // must be ignored even before empty_state has been synced.
  GetActorKeyedService()->GetTask(task_id_)->Pause(/*from_actor=*/false);

  int indicator_notifications = 0;
  auto subscription =
      controller_->RegisterActorTabIndicatorStateChangedCallback(
          base::BindLambdaForTesting(
              [&](TabIndicatorStatus) { ++indicator_notifications; }));

  UiTabState stale_active_state;
  stale_active_state.actor_overlay.is_active = true;
  stale_active_state.handoff_button.is_active = true;
  stale_active_state.tab_indicator = TabIndicatorStatus::kDynamic;
  stale_active_state.border_glow_visible = true;

  EXPECT_TRUE(DispatchUiTabStateChange(stale_active_state));
  EXPECT_EQ(dispatch_count_, 0);
  EXPECT_EQ(indicator_notifications, 0);

  UiTabState empty_state;
  EXPECT_TRUE(DispatchUiTabStateChange(empty_state));
  EXPECT_EQ(dispatch_count_, 1);
  EXPECT_EQ(controller_->GetCurrentUiTabState(), empty_state);
  EXPECT_TRUE(controller_->is_paused_for_testing());

  EXPECT_TRUE(DispatchUiTabStateChange(stale_active_state));
  EXPECT_EQ(dispatch_count_, 1);
  EXPECT_EQ(controller_->GetCurrentUiTabState(), empty_state);
  EXPECT_TRUE(controller_->is_paused_for_testing());
  EXPECT_EQ(indicator_notifications, 0);
}

}  // namespace
}  // namespace actor::ui
