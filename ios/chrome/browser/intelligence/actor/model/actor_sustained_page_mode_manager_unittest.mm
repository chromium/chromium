// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/intelligence/actor/model/actor_sustained_page_mode_manager.h"

#import <memory>
#import <optional>
#import <utility>
#import <vector>

#import "base/feature_list.h"
#import "base/functional/function_ref.h"
#import "base/memory/weak_ptr.h"
#import "base/metrics/field_trial.h"
#import "base/test/bind.h"
#import "base/test/scoped_feature_list.h"
#import "ios/chrome/browser/intelligence/actor/public/actor_types.h"
#import "ios/chrome/browser/intelligence/actor/util/actor_test_utils.h"
#import "ios/chrome/browser/intelligence/features/features.h"
#import "ios/web/common/features.h"
#import "ios/web/public/navigation/navigation_item.h"
#import "ios/web/public/sustained_page_mode.h"
#import "ios/web/public/test/fakes/fake_navigation_manager.h"
#import "ios/web/public/web_state.h"
#import "ios/web/public/web_state_id.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"
#import "url/gurl.h"

namespace actor {

namespace {

// Records reloads for a fake task that controls all tabs except the one
// identified by `released_tab_id_`.
class ActorSustainedPageModeManagerTest
    : public PlatformTest,
      public ActorSustainedPageModeManager::Delegate {
 protected:
  void SetUp() override {
    PlatformTest::SetUp();
    scoped_feature_list_.InitWithFeatures(
        {web::features::kSustainedPageMode, kActorTools,
         kActorSustainedPageMode},
        {});
    tab_.SetSustainedPageModeChangeReloads(true);
  }

  // Handles one background transition for the fake task's ordered tabs.
  void EnterBackground(const std::vector<base::WeakPtr<web::WebState>>& tabs) {
    manager_.OnProfileEnteredBackground(tabs, [this] { return status_; });
  }

  // ActorSustainedPageModeManager::Delegate:
  ActorTaskState GetTaskState() const override { return state_; }

  bool IsControllingWebState(web::WebState* web_state) const override {
    return web_state->GetUniqueIdentifier() != released_tab_id_;
  }

  void OnControlledWebStateReloaded(web::WebState* web_state) override {
    reloaded_web_state_ids_.push_back(web_state->GetUniqueIdentifier());
  }

  base::test::ScopedFeatureList scoped_feature_list_;
  ActorFakeWebState tab_;
  std::vector<web::WebStateID> reloaded_web_state_ids_;
  web::WebStateID released_tab_id_;
  ActorTaskState state_ = ActorTaskState::kActing;
  TaskBackgroundStatus status_ = TaskBackgroundStatus::kBackground;
  ActorSustainedPageModeManager manager_{*this};
};

// Tests that entering background does not reload or notify for a tab whose
// `WebState` is already in `kActive`.
TEST_F(ActorSustainedPageModeManagerTest, BackgroundSkipsAlreadyActive) {
  tab_.SetSustainedPageMode(web::SustainedPageMode::kActive);
  tab_.SetLoading(false);

  EnterBackground({tab_.GetWeakPtr()});

  EXPECT_EQ(tab_.sustained_page_mode(), web::SustainedPageMode::kActive);
  EXPECT_FALSE(tab_.IsLoading());
  EXPECT_TRUE(reloaded_web_state_ids_.empty());
}

// Tests that the default entry timing reloads an idle GET tab into `kActive`
// and notifies the owning task synchronously.
TEST_F(ActorSustainedPageModeManagerTest,
       BackgroundReloadsIdleGetTabAndNotifiesReload) {
  std::unique_ptr<web::NavigationItem> item = web::NavigationItem::Create();
  auto navigation_manager = std::make_unique<web::FakeNavigationManager>();
  navigation_manager->SetLastCommittedItem(item.get());
  ActorFakeWebState tab;
  tab.SetSustainedPageModeChangeReloads(true);
  tab.SetNavigationManager(std::move(navigation_manager));

  EnterBackground({tab.GetWeakPtr()});

  EXPECT_EQ(tab.sustained_page_mode(), web::SustainedPageMode::kActive);
  EXPECT_TRUE(tab.IsLoading());
  ASSERT_EQ(reloaded_web_state_ids_.size(), 1u);
  EXPECT_EQ(reloaded_web_state_ids_[0], tab.GetUniqueIdentifier());
}

// Tests that entering background skips reloading when `entry_timing` is set to
// `never`.
TEST_F(ActorSustainedPageModeManagerTest,
       BackgroundSkipsWhenEntryTimingIsNever) {
  base::test::ScopedFeatureList never_entry_feature;
  never_entry_feature.InitAndEnableFeatureWithParameters(
      kActorSustainedPageMode, {{kActorSustainedPageModeEntryTimingParam,
                                 kActorSustainedPageModeEntryTimingNever}});

  EnterBackground({tab_.GetWeakPtr()});

  EXPECT_FALSE(tab_.IsLoading());
  EXPECT_EQ(tab_.sustained_page_mode(), web::SustainedPageMode::kDefault);
  EXPECT_TRUE(reloaded_web_state_ids_.empty());
}

// Tests that entering background does not reload a tab whose controlling task
// is paused by the user.
TEST_F(ActorSustainedPageModeManagerTest,
       BackgroundSkipsPausedByUserTabWithoutReloading) {
  state_ = ActorTaskState::kPausedByUser;

  EnterBackground({tab_.GetWeakPtr()});

  EXPECT_FALSE(tab_.IsLoading());
  EXPECT_EQ(tab_.sustained_page_mode(), web::SustainedPageMode::kDefault);
  EXPECT_TRUE(reloaded_web_state_ids_.empty());
}

// Tests that entering background does not reload a tab whose controlling task
// is waiting on the user.
TEST_F(ActorSustainedPageModeManagerTest,
       BackgroundSkipsWaitingOnUserTabWithoutReloading) {
  state_ = ActorTaskState::kWaitingOnUser;

  EnterBackground({tab_.GetWeakPtr()});

  EXPECT_FALSE(tab_.IsLoading());
  EXPECT_EQ(tab_.sustained_page_mode(), web::SustainedPageMode::kDefault);
  EXPECT_TRUE(reloaded_web_state_ids_.empty());
}

// Tests that background entry leaves tabs of terminal tasks untouched.
TEST_F(ActorSustainedPageModeManagerTest, BackgroundSkipsTerminalTasks) {
  for (ActorTaskState state :
       {ActorTaskState::kCancelled, ActorTaskState::kFinished,
        ActorTaskState::kFailed}) {
    SCOPED_TRACE(testing::PrintToString(state));
    state_ = state;

    EnterBackground({tab_.GetWeakPtr()});

    EXPECT_EQ(tab_.sustained_page_mode(), web::SustainedPageMode::kDefault);
    EXPECT_FALSE(tab_.IsLoading());
    EXPECT_TRUE(reloaded_web_state_ids_.empty());
  }
}

// Tests that entering background does not reload or change the mode of a tab
// that has a DOM opener.
TEST_F(ActorSustainedPageModeManagerTest,
       BackgroundSkipsTabWithOpenerWithoutReloading) {
  tab_.SetHasOpener(true);

  EnterBackground({tab_.GetWeakPtr()});

  EXPECT_FALSE(tab_.IsLoading());
  EXPECT_EQ(tab_.sustained_page_mode(), web::SustainedPageMode::kDefault);
  EXPECT_TRUE(reloaded_web_state_ids_.empty());
}

// Tests that entering background skips a tab that is currently loading or has
// a pending navigation item without reloading or changing its mode.
TEST_F(ActorSustainedPageModeManagerTest,
       BackgroundSkipsLoadingTabWithoutReloading) {
  tab_.SetLoading(true);
  std::unique_ptr<web::NavigationItem> pending_item =
      web::NavigationItem::Create();
  auto navigation_manager = std::make_unique<web::FakeNavigationManager>();
  navigation_manager->SetPendingItem(pending_item.get());
  ActorFakeWebState pending_tab;
  pending_tab.SetSustainedPageModeChangeReloads(true);
  pending_tab.SetNavigationManager(std::move(navigation_manager));

  EnterBackground({tab_.GetWeakPtr(), pending_tab.GetWeakPtr()});

  EXPECT_EQ(tab_.sustained_page_mode(), web::SustainedPageMode::kDefault);
  EXPECT_FALSE(pending_tab.IsLoading());
  EXPECT_EQ(pending_tab.sustained_page_mode(),
            web::SustainedPageMode::kDefault);
  EXPECT_TRUE(reloaded_web_state_ids_.empty());
}

// Tests that entering background does not reload or change the mode of a tab
// whose last committed item is a form POST.
TEST_F(ActorSustainedPageModeManagerTest,
       BackgroundSkipsPostPageWithoutReloading) {
  TestNavigationItem post_item(GURL("https://example.com/submit"),
                               /*has_post_data=*/true);
  auto navigation_manager = std::make_unique<web::FakeNavigationManager>();
  navigation_manager->SetLastCommittedItem(&post_item);
  ActorFakeWebState tab;
  tab.SetSustainedPageModeChangeReloads(true);
  tab.SetNavigationManager(std::move(navigation_manager));

  EnterBackground({tab.GetWeakPtr()});

  EXPECT_FALSE(tab.IsLoading());
  EXPECT_EQ(tab.sustained_page_mode(), web::SustainedPageMode::kDefault);
  EXPECT_TRUE(reloaded_web_state_ids_.empty());
}

// Tests that entering background does not notify callers when setting `kActive`
// did not trigger a reload.
TEST_F(ActorSustainedPageModeManagerTest,
       BackgroundDoesNotNotifyWhenSetDoesNotReload) {
  tab_.SetSustainedPageModeChangeReloads(false);

  EnterBackground({tab_.GetWeakPtr()});

  EXPECT_EQ(tab_.sustained_page_mode(), web::SustainedPageMode::kActive);
  EXPECT_FALSE(tab_.IsLoading());
  EXPECT_TRUE(reloaded_web_state_ids_.empty());
}

// Tests that background entry neither realizes an existing tab nor stores
// `kActive` for a later visit.
TEST_F(ActorSustainedPageModeManagerTest,
       BackgroundSkipsUnrealizedTabWithoutRealizing) {
  tab_.SetIsRealized(false);

  EnterBackground({tab_.GetWeakPtr()});

  EXPECT_FALSE(tab_.IsRealized());
  EXPECT_EQ(tab_.sustained_page_mode(), web::SustainedPageMode::kDefault);
  EXPECT_TRUE(reloaded_web_state_ids_.empty());
}

// Tests that stopping the task suppresses the reload notice even while the
// tab remains controlled until asynchronous teardown.
TEST_F(ActorSustainedPageModeManagerTest, StopDuringReloadSuppressesNotice) {
  tab_.SetOnSetSustainedPageMode(base::BindLambdaForTesting(
      [this] { status_ = TaskBackgroundStatus::kInactive; }));

  EnterBackground({tab_.GetWeakPtr()});

  EXPECT_TRUE(tab_.IsLoading());
  EXPECT_TRUE(reloaded_web_state_ids_.empty());
}

// Tests that returning to the foreground cannot undo a reload that started
// while the task was active.
TEST_F(ActorSustainedPageModeManagerTest, ForegroundDuringReloadKeepsNotice) {
  tab_.SetOnSetSustainedPageMode(base::BindLambdaForTesting(
      [this] { status_ = TaskBackgroundStatus::kForeground; }));

  EnterBackground({tab_.GetWeakPtr()});

  EXPECT_TRUE(tab_.IsLoading());
  ASSERT_EQ(reloaded_web_state_ids_.size(), 1u);
  EXPECT_EQ(reloaded_web_state_ids_[0], tab_.GetUniqueIdentifier());
}

// Tests that a tab destroyed by the first replacement is skipped safely.
TEST_F(ActorSustainedPageModeManagerTest,
       BackgroundReloadDestroyingSecondTabSkipsDeadTab) {
  std::optional<ActorFakeWebState> second(std::in_place);
  second->SetSustainedPageModeChangeReloads(true);
  tab_.SetOnSetSustainedPageMode(
      base::BindLambdaForTesting([&] { second.reset(); }));

  EnterBackground({tab_.GetWeakPtr(), second->GetWeakPtr()});

  EXPECT_FALSE(second.has_value());
  ASSERT_EQ(reloaded_web_state_ids_.size(), 1u);
  EXPECT_EQ(reloaded_web_state_ids_[0], tab_.GetUniqueIdentifier());
}

// Tests that a surviving tab released during the first replacement stays in
// its original mode even though its weak pointer remains valid.
TEST_F(ActorSustainedPageModeManagerTest, BackgroundSkipsReleasedTab) {
  ActorFakeWebState second;
  second.SetSustainedPageModeChangeReloads(true);
  tab_.SetOnSetSustainedPageMode(base::BindLambdaForTesting(
      [&] { released_tab_id_ = second.GetUniqueIdentifier(); }));

  EnterBackground({tab_.GetWeakPtr(), second.GetWeakPtr()});

  EXPECT_TRUE(tab_.IsLoading());
  EXPECT_EQ(second.sustained_page_mode(), web::SustainedPageMode::kDefault);
  EXPECT_EQ(reloaded_web_state_ids_.size(), 1u);
}

// Tests that entering background with Chrome's feature disabled does not
// change any tab's mode, reload it, or notify the task.
TEST_F(ActorSustainedPageModeManagerTest, BackgroundSkipsWhenFeatureDisabled) {
  base::test::ScopedFeatureList disabled_feature_list;
  disabled_feature_list.InitWithFeatures(
      {web::features::kSustainedPageMode, kActorTools},
      {kActorSustainedPageMode});

  EnterBackground({tab_.GetWeakPtr()});

  EXPECT_FALSE(tab_.IsLoading());
  EXPECT_EQ(tab_.sustained_page_mode(), web::SustainedPageMode::kDefault);
  EXPECT_TRUE(reloaded_web_state_ids_.empty());
}

// Tests that entering background with the web feature disabled does not change
// any tab's mode or reload it.
TEST_F(ActorSustainedPageModeManagerTest, BackgroundSkipsWhenWebFlagDisabled) {
  base::test::ScopedFeatureList disabled_feature_list;
  disabled_feature_list.InitWithFeatures({kActorTools, kActorSustainedPageMode},
                                         {web::features::kSustainedPageMode});

  EnterBackground({tab_.GetWeakPtr()});

  EXPECT_FALSE(tab_.IsLoading());
  EXPECT_EQ(tab_.sustained_page_mode(), web::SustainedPageMode::kDefault);
  EXPECT_TRUE(reloaded_web_state_ids_.empty());
}

// Tests that empty snapshots and those containing only destroyed tabs leave
// the field trial inactive.
TEST_F(ActorSustainedPageModeManagerTest, NoTrialWithoutLiveTabs) {
  base::test::ScopedFeatureList features;
  features.InitAndEnableFeatureWithParameters(kActorSustainedPageMode, {});
  base::FieldTrial* trial =
      base::FeatureList::GetFieldTrial(kActorSustainedPageMode);
  ASSERT_NE(trial, nullptr);

  EnterBackground({});
  EXPECT_FALSE(base::FieldTrialList::IsTrialActive(trial->trial_name()));

  std::optional<ActorFakeWebState> tab(std::in_place);
  const base::WeakPtr<web::WebState> weak_tab = tab->GetWeakPtr();
  tab.reset();

  EnterBackground({weak_tab});

  EXPECT_FALSE(base::FieldTrialList::IsTrialActive(trial->trial_name()));
  EXPECT_TRUE(reloaded_web_state_ids_.empty());
}

// Tests that a tab destroyed during replacement cannot notify the task.
TEST_F(ActorSustainedPageModeManagerTest,
       BackgroundEntrySkipsReloadCallbackWhenWebStateDestroyedDuringSetMode) {
  std::optional<ActorFakeWebState> tab(std::in_place);
  tab->SetSustainedPageModeChangeReloads(true);
  tab->SetOnSetSustainedPageMode(
      base::BindLambdaForTesting([&] { tab.reset(); }));

  EnterBackground({tab->GetWeakPtr()});

  EXPECT_FALSE(tab.has_value());
  EXPECT_TRUE(reloaded_web_state_ids_.empty());
}

}  // namespace

}  // namespace actor
