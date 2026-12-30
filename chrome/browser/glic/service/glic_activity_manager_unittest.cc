// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// clang-format off
#include "chrome/browser/glic/service/glic_activity_manager_impl.h"

// clang-format on
#include <optional>
#include <string>
#include <variant>

#include "base/functional/bind.h"
#include "base/strings/string_number_conversions.h"
#include "base/test/bind.h"
#include "base/test/scoped_feature_list.h"
#include "chrome/browser/actor/actor_keyed_service_factory.h"
#include "chrome/browser/actor/actor_keyed_service_fake.h"
#include "chrome/browser/actor/actor_task.h"
#include "chrome/browser/actor/actor_task_options.h"
#include "chrome/browser/actor/actor_test_util.h"
#include "chrome/browser/actor/ui/actor_ui_state_manager.h"
#include "chrome/browser/glic/glic_profile_manager.h"
#include "chrome/browser/glic/host/glic.mojom.h"
#include "chrome/browser/glic/public/features.h"
#include "chrome/browser/glic/public/glic_enabling.h"
#include "chrome/browser/glic/public/glic_keyed_service.h"
#include "chrome/browser/glic/public/glic_keyed_service_factory.h"
#include "chrome/browser/glic/public/glic_provider.h"
#include "chrome/browser/glic/public/provider_features.h"
#include "chrome/browser/glic/test_support/mock_glic_instance.h"
#include "chrome/browser/glic/test_support/mock_glic_keyed_service.h"
#include "chrome/browser/glic/test_support/scoped_glic_provider_override.h"
#include "chrome/browser/notifications/notification_display_service_tester.h"
#include "chrome/browser/notifications/notification_handler.h"
#include "chrome/common/chrome_features.h"
#include "chrome/grit/generated_resources.h"
#include "chrome/test/base/testing_browser_process.h"
#include "chrome/test/base/testing_profile.h"
#include "chrome/test/base/testing_profile_manager.h"
#include "components/actor/core/task_source_info.h"
#include "components/signin/public/identity_manager/identity_test_environment.h"
#include "content/public/test/browser_task_environment.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/message_center/public/cpp/notification.h"

namespace glic {
using actor::ActorKeyedServiceFake;
using actor::TaskId;
using testing::_;
using testing::AllOf;
using testing::Field;

class MockTaskNudgeStateChangeSubscriber {
 public:
  MOCK_METHOD(void,
              OnStateChanged,
              (bool show_bubble, GlicActivityNudgeState activity_nudge_state));
};

// TODO(crbug.com/502262218): Test suite has many missing expectations for this
// mock.
class MockTaskListBubbleChangeSubscriber {
 public:
  MOCK_METHOD(void, OnStateChanged, (ActivityInterruptionLevel level));
};

class GlicActivityManagerTest : public testing::Test {
 public:
  explicit GlicActivityManagerTest(
      const std::vector<base::test::FeatureRefAndParams>& additional_features =
          {})
      : task_environment_(base::test::TaskEnvironment::TimeSource::MOCK_TIME) {
    std::vector<base::test::FeatureRefAndParams> enabled_features = {
        {features::kGlicActor, {}},
        {features::kGlicActorPolicyControlExemption, {}},
        {features::kGlicActivityHub, {}}};
    for (const auto& feat : additional_features) {
      enabled_features.push_back(feat);
    }
    feature_list_.InitWithFeaturesAndParameters(std::move(enabled_features),
                                                {});
  }

  // testing::Test:
  void SetUp() override {
    ASSERT_TRUE(testing_profile_manager_.SetUp());
    scoped_glic_bypass_.emplace();

    TestingProfile::TestingFactories factories;
    factories.emplace_back(
        actor::ActorKeyedServiceFactory::GetInstance(),
        base::BindRepeating([](content::BrowserContext* context)
                                -> std::unique_ptr<KeyedService> {
          return std::make_unique<actor::ActorKeyedServiceFake>(
              Profile::FromBrowserContext(context));
        }));
    factories.emplace_back(
        glic::GlicKeyedServiceFactory::GetInstance(),
        base::BindRepeating(&GlicActivityManagerTest::BuildMockGlicKeyedService,
                            base::Unretained(this)));

    profile_ = testing_profile_manager_.CreateTestingProfile(
        "profile", std::move(factories));

#if !BUILDFLAG(IS_ANDROID)
    display_service_tester_ =
        std::make_unique<NotificationDisplayServiceTester>(profile_);
#endif
    actor_service_ = static_cast<actor::ActorKeyedServiceFake*>(
        actor::ActorKeyedServiceFactory::GetActorKeyedService(profile_));

    ASSERT_TRUE(mock_glic_service_);
    manager_ = &mock_glic_service_->activity_manager_impl();

    nudge_subscription_ = manager()->RegisterActivityNudgeStateChange(
        base::BindRepeating(&MockTaskNudgeStateChangeSubscriber::OnStateChanged,
                            base::Unretained(&mock_nudge_subscriber_)));

    bubble_subscription_ = manager()->RegisterActivityAlertCallback(
        base::BindRepeating(&MockTaskListBubbleChangeSubscriber::OnStateChanged,
                            base::Unretained(&mock_bubble_subscriber_)));
  }

  std::unique_ptr<KeyedService> BuildMockGlicKeyedService(
      content::BrowserContext* context) {
    Profile* profile = Profile::FromBrowserContext(context);
    auto service = std::make_unique<testing::NiceMock<MockGlicKeyedService>>(
        profile, identity_test_env_.identity_manager(),
        testing_profile_manager_.profile_manager(), &glic_profile_manager_,
        /*contextual_cueing_service=*/nullptr,
        actor::ActorKeyedServiceFactory::GetActorKeyedService(profile));
    mock_glic_service_ = service.get();
    return service;
  }

  void TearDown() override {
    nudge_subscription_ = {};
    bubble_subscription_ = {};
    manager_ = nullptr;
    mock_glic_service_ = nullptr;
    actor_service_ = nullptr;
#if !BUILDFLAG(IS_ANDROID)
    display_service_tester_.reset();
#endif
    profile_ = nullptr;
    testing_profile_manager_.DeleteAllTestingProfiles();
    scoped_glic_bypass_.reset();
    testing::Test::TearDown();
  }

  ActorKeyedServiceFake* actor_service() { return actor_service_; }

  GlicActivityManagerImpl* manager() { return manager_; }
  void OnActorTaskStateUpdate(actor::TaskId task_id) {
    if (actor::ActorTask* task = actor_service_->GetTask(task_id)) {
      auto* ui_state_manager = actor::ui::ActorUiStateManager::Get(profile_);
      if (task->GetState() == actor::ActorTask::State::kCreated) {
        ui_state_manager->OnUiEvent(actor::ui::StartTask(task_id));
      } else {
        ui_state_manager->OnUiEvent(
            actor::ui::TaskStateChanged(task_id, task->GetState()));
      }
      task_environment_.FastForwardBy(
          actor::ui::kProfileScopedUiUpdateDebounceDelay);
    }
  }
  MockGlicKeyedService* mock_glic_service() { return mock_glic_service_; }
  MockGlicInstanceCoordinator& mock_coordinator() {
    return mock_glic_service_->mock_coordinator();
  }

  content::BrowserTaskEnvironment& task_environment() {
    return task_environment_;
  }

#if !BUILDFLAG(IS_ANDROID)
  NotificationDisplayServiceTester* display_service_tester() {
    return display_service_tester_.get();
  }
#endif

 protected:
  content::BrowserTaskEnvironment task_environment_;
  TestingProfileManager testing_profile_manager_{
      TestingBrowserProcess::GetGlobal()};
  std::optional<glic::GlicEnabling::ScopedBypassEnablementChecksForTesting>
      scoped_glic_bypass_;
  signin::IdentityTestEnvironment identity_test_env_;
  glic::GlicProfileManager glic_profile_manager_;
  raw_ptr<TestingProfile> profile_;
#if !BUILDFLAG(IS_ANDROID)
  std::unique_ptr<NotificationDisplayServiceTester> display_service_tester_;
#endif
  raw_ptr<actor::ActorKeyedServiceFake> actor_service_;
  raw_ptr<GlicActivityManagerImpl> manager_;
  raw_ptr<MockGlicKeyedService> mock_glic_service_ = nullptr;
  base::CallbackListSubscription nudge_subscription_;
  base::CallbackListSubscription bubble_subscription_;
  MockTaskNudgeStateChangeSubscriber mock_nudge_subscriber_;
  MockTaskListBubbleChangeSubscriber mock_bubble_subscriber_;
  base::test::ScopedFeatureList feature_list_;
};

TEST_F(GlicActivityManagerTest, DefaultState) {
  EXPECT_EQ(manager()->GetCurrentActivityNudgeState().text,
            GlicActivityNudgeState::Text::kDefault);
}

TEST_F(GlicActivityManagerTest, PausedTaskUpdatesNudgeAndBubbleSubscribers) {
  EXPECT_CALL(
      mock_nudge_subscriber_,
      OnStateChanged(/*show_bubble=*/true,
                     Field(&GlicActivityNudgeState::text,
                           GlicActivityNudgeState::Text::kNeedsAttention)));
  EXPECT_CALL(mock_bubble_subscriber_,
              OnStateChanged(ActivityInterruptionLevel::kPassiveNudge));

  TaskId task_id_1 = actor_service()->CreateTaskForTesting();
  actor_service()->PauseTaskForTesting(task_id_1, /*from_actor=*/true);

  OnActorTaskStateUpdate(task_id_1);
  EXPECT_EQ(manager()->GetCurrentActivityNudgeState().text,
            GlicActivityNudgeState::Text::kNeedsAttention);
  EXPECT_EQ(manager()->activities().size(), 1u);
  EXPECT_EQ(manager()->GetNumUnseenActivities(), 1u);
}

TEST_F(GlicActivityManagerTest, ProcessingTaskInBubbleAlsoUpdatesTaskNudge) {
  EXPECT_CALL(
      mock_nudge_subscriber_,
      OnStateChanged(/*show_bubble=*/true,
                     Field(&GlicActivityNudgeState::text,
                           GlicActivityNudgeState::Text::kNeedsAttention)));
  EXPECT_CALL(mock_bubble_subscriber_,
              OnStateChanged(ActivityInterruptionLevel::kPassiveNudge));
  EXPECT_CALL(mock_bubble_subscriber_,
              OnStateChanged(ActivityInterruptionLevel::kSilent));
  EXPECT_CALL(mock_nudge_subscriber_,
              OnStateChanged(/*show_bubble=*/false,
                             Field(&GlicActivityNudgeState::text,
                                   GlicActivityNudgeState::Text::kDefault)));

  TaskId task_id_1 = actor_service()->CreateTaskForTesting();
  actor_service()->PauseTaskForTesting(task_id_1, /*from_actor=*/true);

  OnActorTaskStateUpdate(task_id_1);
  EXPECT_EQ(manager()->GetCurrentActivityNudgeState().text,
            GlicActivityNudgeState::Text::kNeedsAttention);
  EXPECT_EQ(manager()->activities().size(), 1u);

  manager()->MarkActivitySeen(task_id_1);
  EXPECT_EQ(manager()->GetCurrentActivityNudgeState().text,
            GlicActivityNudgeState::Text::kDefault);
  EXPECT_EQ(manager()->activities().size(), 1u);
}

TEST_F(GlicActivityManagerTest, MultipleTasksNeedAttention) {
  TaskId task_id_1 = actor_service()->CreateTaskForTesting();
  TaskId task_id_2 = actor_service()->CreateTaskForTesting();
  actor_service()->PauseTaskForTesting(task_id_1, /*from_actor=*/true);
  OnActorTaskStateUpdate(task_id_1);
  actor_service()->PauseTaskForTesting(task_id_2, /*from_actor=*/true);
  OnActorTaskStateUpdate(task_id_2);

  EXPECT_EQ(manager()->GetCurrentActivityNudgeState().text,
            GlicActivityNudgeState::Text::kNeedsAttention);
  EXPECT_EQ(manager()->activities().size(), 2u);
  EXPECT_EQ(manager()->GetNumUnseenActivities(), 2u);

  manager()->MarkActivitySeen(task_id_1);
  EXPECT_EQ(manager()->GetCurrentActivityNudgeState().text,
            GlicActivityNudgeState::Text::kNeedsAttention);
  EXPECT_EQ(manager()->GetNumUnseenActivities(), 1u);

  manager()->MarkActivitySeen(task_id_2);
  EXPECT_EQ(manager()->GetCurrentActivityNudgeState().text,
            GlicActivityNudgeState::Text::kDefault);
  EXPECT_EQ(manager()->GetNumUnseenActivities(), 0u);
}

TEST_F(GlicActivityManagerTest,
       NeedsAttentionNudgePrioritizesCompleteTasksNudge) {
  TaskId task_id_1 = actor_service()->CreateTaskForTesting();
  actor_service()->StopTaskForTesting(
      task_id_1, actor::ActorTask::StoppedReason::kTaskComplete);
  OnActorTaskStateUpdate(task_id_1);
  TaskId task_id_2 = actor_service()->CreateTaskForTesting();
  actor_service()->PauseTaskForTesting(task_id_2, /*from_actor=*/true);
  OnActorTaskStateUpdate(task_id_2);
  EXPECT_EQ(manager()->GetCurrentActivityNudgeState().text,
            GlicActivityNudgeState::Text::kNeedsAttention);
}

TEST_F(GlicActivityManagerTest, TransientTaskDoesNotShowBubble) {
  TaskId task_id = actor_service()->CreateTransientTaskForTesting();

  // Pausing a transient task should still show the bubble (standard behavior).
  EXPECT_CALL(
      mock_nudge_subscriber_,
      OnStateChanged(/*show_bubble=*/true,
                     Field(&GlicActivityNudgeState::text,
                           GlicActivityNudgeState::Text::kNeedsAttention)));
  EXPECT_CALL(mock_bubble_subscriber_,
              OnStateChanged(ActivityInterruptionLevel::kPassiveNudge));
  actor_service()->PauseTaskForTesting(task_id, /*from_actor=*/true);
  OnActorTaskStateUpdate(task_id);

  // Stopping a transient task should show the nudge text but NOT the bubble.
  EXPECT_CALL(
      mock_nudge_subscriber_,
      OnStateChanged(/*show_bubble=*/false,
                     Field(&GlicActivityNudgeState::text,
                           GlicActivityNudgeState::Text::kCompleteTasks)));
  EXPECT_CALL(mock_bubble_subscriber_, OnStateChanged(testing::_)).Times(0);
  actor_service()->StopTaskForTesting(
      task_id, actor::ActorTask::StoppedReason::kTaskComplete);
  OnActorTaskStateUpdate(task_id);
}

TEST_F(GlicActivityManagerTest, ShouldShowBubble_FeatureModeRules) {
  // 1. Experimental Triggering task in kCreated and kActing state should NOT
  // show the bubble via nudge (startup bubble triggers are handled separately).
  TaskId exp_task_id =
      actor_service()->CreateExperimentalTriggeringTaskForTesting();
  EXPECT_CALL(mock_nudge_subscriber_, OnStateChanged(/*show_bubble=*/false, _))
      .Times(1);
  OnActorTaskStateUpdate(exp_task_id);
  testing::Mock::VerifyAndClearExpectations(&mock_nudge_subscriber_);

  actor_service()
      ->GetTask(exp_task_id)
      ->SetState(actor::ActorTask::State::kActing);
  EXPECT_CALL(mock_nudge_subscriber_, OnStateChanged(/*show_bubble=*/false, _))
      .Times(testing::AtMost(1));
  OnActorTaskStateUpdate(exp_task_id);
  testing::Mock::VerifyAndClearExpectations(&mock_nudge_subscriber_);

  // 2. Experimental Triggering task in kFinished state should NOT show the
  // bubble when done notification suppression is enabled.
  EXPECT_CALL(mock_nudge_subscriber_, OnStateChanged(/*show_bubble=*/true, _))
      .Times(0);
  actor_service()->StopTaskForTesting(
      exp_task_id, actor::ActorTask::StoppedReason::kTaskComplete);
  OnActorTaskStateUpdate(exp_task_id);
  testing::Mock::VerifyAndClearExpectations(&mock_nudge_subscriber_);

  // 3. Non-Experimental Triggering task in kActing state should NOT show the
  // bubble, but when paused by actor (needing attention) it SHOULD show the
  // bubble.
  TaskId standard_task_id = actor_service()->CreateTaskForTesting();
  actor_service()
      ->GetTask(standard_task_id)
      ->SetState(actor::ActorTask::State::kActing);
  EXPECT_CALL(mock_nudge_subscriber_, OnStateChanged(/*show_bubble=*/false, _))
      .Times(1);
  OnActorTaskStateUpdate(standard_task_id);
  testing::Mock::VerifyAndClearExpectations(&mock_nudge_subscriber_);

  EXPECT_CALL(mock_nudge_subscriber_, OnStateChanged(/*show_bubble=*/true, _))
      .Times(1);
  actor_service()->PauseTaskForTesting(standard_task_id, /*from_actor=*/true);
  OnActorTaskStateUpdate(standard_task_id);
}

TEST_F(GlicActivityManagerTest,
       ExperimentalTriggeringTaskDoesNotShowDoneNotification) {
  TaskId task_id =
      actor_service()->CreateExperimentalTriggeringTaskForTesting();

  EXPECT_CALL(mock_nudge_subscriber_,
              OnStateChanged(/*show_bubble=*/false,
                             Field(&GlicActivityNudgeState::text,
                                   GlicActivityNudgeState::Text::kDefault)));
  EXPECT_CALL(mock_bubble_subscriber_, OnStateChanged(testing::_)).Times(0);
  actor_service()->StopTaskForTesting(
      task_id, actor::ActorTask::StoppedReason::kTaskComplete);
  OnActorTaskStateUpdate(task_id);
}

TEST_F(GlicActivityManagerTest,
       ExperimentalTriggeringTaskShowsDoneNotificationWhenFlagDisabled) {
  base::test::ScopedFeatureList disabled_features;
  disabled_features.InitAndDisableFeature(
      features::kGlicExperimentalTriggeringSuppressDoneNotification);

  TaskId task_id =
      actor_service()->CreateExperimentalTriggeringTaskForTesting();

  EXPECT_CALL(
      mock_nudge_subscriber_,
      OnStateChanged(/*show_bubble=*/true,
                     Field(&GlicActivityNudgeState::text,
                           GlicActivityNudgeState::Text::kCompleteTasks)));
  EXPECT_CALL(mock_bubble_subscriber_,
              OnStateChanged(ActivityInterruptionLevel::kPassiveNudge))
      .Times(1);
  actor_service()->StopTaskForTesting(
      task_id, actor::ActorTask::StoppedReason::kTaskComplete);
}

TEST_F(GlicActivityManagerTest,
       ShouldShowBubble_FeatureModeRulesWithFlagDisabled) {
  base::test::ScopedFeatureList disabled_features;
  disabled_features.InitAndDisableFeature(
      features::kGlicExperimentalTriggeringSuppressDoneNotification);

  // Experimental Triggering task in kFailed state should show the
  // bubble when suppression flag is disabled.
  TaskId task_id =
      actor_service()->CreateExperimentalTriggeringTaskForTesting();
  EXPECT_CALL(
      mock_nudge_subscriber_,
      OnStateChanged(/*show_bubble=*/true,
                     Field(&GlicActivityNudgeState::text,
                           GlicActivityNudgeState::Text::kCompleteTasks)));
  actor_service()->StopTaskForTesting(
      task_id, actor::ActorTask::StoppedReason::kModelError);
}

TEST_F(GlicActivityManagerTest, RequiresTaskProcessing_FeatureModeRules) {
  // Experimental Triggering task in kCreated state should NOT require
  // processing (has_been_seen = true), whereas in kActing state it SHOULD
  // require processing (has_been_seen = false).
  TaskId exp_task_id =
      actor_service()->CreateExperimentalTriggeringTaskForTesting();
  OnActorTaskStateUpdate(exp_task_id);
  GlicActivityKey exp_key{GlicActivityType::kActorTask,
                          base::NumberToString(exp_task_id.value())};
  ASSERT_TRUE(manager()->activities().contains(exp_key));
  EXPECT_TRUE(manager()->activities().at(exp_key).has_been_seen);

  actor_service()
      ->GetTask(exp_task_id)
      ->SetState(actor::ActorTask::State::kActing);
  OnActorTaskStateUpdate(exp_task_id);
  EXPECT_FALSE(manager()->activities().at(exp_key).has_been_seen);

  // Non-Experimental Triggering task in kActing state should NOT require
  // processing (has_been_seen = true), whereas when needing attention it SHOULD
  // require processing (has_been_seen = false).
  TaskId std_task_id = actor_service()->CreateTaskForTesting();
  actor_service()
      ->GetTask(std_task_id)
      ->SetState(actor::ActorTask::State::kActing);
  OnActorTaskStateUpdate(std_task_id);
  GlicActivityKey std_key{GlicActivityType::kActorTask,
                          base::NumberToString(std_task_id.value())};
  ASSERT_TRUE(manager()->activities().contains(std_key));
  EXPECT_TRUE(manager()->activities().at(std_key).has_been_seen);

  actor_service()->PauseTaskForTesting(std_task_id, /*from_actor=*/true);
  OnActorTaskStateUpdate(std_task_id);
  EXPECT_FALSE(manager()->activities().at(std_key).has_been_seen);
}

TEST_F(GlicActivityManagerTest, ActorTaskPopulatesActivityItemDetails) {
  TaskId task_id =
      actor_service()->CreateExperimentalTriggeringTaskForTesting();
  actor_service()->GetTask(task_id)->SetState(actor::ActorTask::State::kActing);
  OnActorTaskStateUpdate(task_id);

  GlicActivityKey key{GlicActivityType::kActorTask,
                      base::NumberToString(task_id.value())};
  ASSERT_TRUE(manager()->activities().contains(key));
  const auto& item = manager()->activities().at(key);
  EXPECT_EQ(item.type(), GlicActivityType::kActorTask);
  EXPECT_EQ(item.task_id, task_id);
  EXPECT_EQ(item.state, GlicActivityState::kInProgress);
  EXPECT_EQ(item.title, u"Test Task");
  EXPECT_EQ(item.subtitle,
            l10n_util::GetStringUTF16(
                IDS_ACTOR_TASK_LIST_BUBBLE_ROW_ACTING_TASK_SUBTITLE));
  EXPECT_EQ(item.icon, GlicActivityIcon::kAutoBrowse);
  EXPECT_TRUE(item.has_tab);
  EXPECT_TRUE(item.is_enabled);
}

TEST_F(GlicActivityManagerTest, PausedByUserTaskKeptWithPausedState) {
  TaskId task_id = actor_service()->CreateTaskForTesting();
  actor_service()->PauseTaskForTesting(task_id, /*from_actor=*/false);
  OnActorTaskStateUpdate(task_id);

  GlicActivityKey key{GlicActivityType::kActorTask,
                      base::NumberToString(task_id.value())};
  ASSERT_TRUE(manager()->activities().contains(key));
  const auto& item = manager()->activities().at(key);
  EXPECT_EQ(item.state, GlicActivityState::kPaused);
  EXPECT_TRUE(item.has_been_seen);
}

TEST_F(GlicActivityManagerTest, SeenTaskNotResetOnDuplicateStateUpdate) {
  TaskId task_id = actor_service()->CreateTaskForTesting();
  actor_service()->PauseTaskForTesting(task_id, /*from_actor=*/true);
  OnActorTaskStateUpdate(task_id);

  GlicActivityKey key{GlicActivityType::kActorTask,
                      base::NumberToString(task_id.value())};
  ASSERT_TRUE(manager()->activities().contains(key));
  EXPECT_FALSE(manager()->activities().at(key).has_been_seen);
  EXPECT_EQ(manager()->activities().at(key).icon, GlicActivityIcon::kHourglass);

  manager()->MarkActivitySeen(task_id);
  EXPECT_TRUE(manager()->activities().at(key).has_been_seen);

  // A subsequent update in the same state must not reset has_been_seen.
  OnActorTaskStateUpdate(task_id);
  EXPECT_TRUE(manager()->activities().at(key).has_been_seen);
}

TEST_F(GlicActivityManagerTest, HasActiveActivities) {
  EXPECT_FALSE(manager()->HasUnseenOrInProgressActivities());

  TaskId task_id =
      actor_service()->CreateExperimentalTriggeringTaskForTesting();
  actor_service()->GetTask(task_id)->SetState(actor::ActorTask::State::kActing);
  OnActorTaskStateUpdate(task_id);
  EXPECT_TRUE(manager()->HasUnseenOrInProgressActivities());

  actor_service()->StopTaskForTesting(
      task_id, actor::ActorTask::StoppedReason::kTaskComplete);
  OnActorTaskStateUpdate(task_id);
  GlicActivityKey key{GlicActivityType::kActorTask,
                      base::NumberToString(task_id.value())};
  ASSERT_TRUE(manager()->activities().contains(key));
  EXPECT_EQ(manager()->activities().at(key).icon, GlicActivityIcon::kTaskSpark);
  manager()->MarkActivitySeen(task_id);
  EXPECT_FALSE(manager()->HasUnseenOrInProgressActivities());
}

TEST_F(GlicActivityManagerTest, CancelledTaskClearsTracking) {
  TaskId task_id =
      actor_service()->CreateExperimentalTriggeringTaskForTesting();
  actor::ActorTask* task = actor_service()->GetTask(task_id);
  task->SetState(actor::ActorTask::State::kActing);
  OnActorTaskStateUpdate(task_id);

  GlicActivityKey key{GlicActivityType::kActorTask,
                      base::NumberToString(task_id.value())};
  EXPECT_TRUE(manager()->activities().contains(key));

  actor_service()->StopTaskForTesting(
      task_id, actor::ActorTask::StoppedReason::kStoppedByUser);
  OnActorTaskStateUpdate(task_id);
  EXPECT_FALSE(manager()->activities().contains(key));
}

#if !BUILDFLAG(IS_ANDROID)
class GlicActivityManagerOsNotificationTest : public GlicActivityManagerTest {
 public:
  GlicActivityManagerOsNotificationTest() {
    scoped_feature_list_.InitAndEnableFeature(
        features::kGlicExperimentalTriggeringOsNotification);
  }

 protected:
  // Moves `task_id` to the acting state, notifies the manager and returns the
  // resulting OS notification, if any.
  std::optional<message_center::Notification> StartTaskAndGetNotification(
      TaskId task_id) {
    actor_service()->GetTask(task_id)->SetState(
        actor::ActorTask::State::kActing);
    actor::ui::ActorUiStateManager::Get(profile_.get())
        ->OnUiEvent(actor::ui::TaskStateChanged(
            task_id, actor::ActorTask::State::kActing));
    OnActorTaskStateUpdate(task_id);
    return display_service_tester()->GetNotification(
        "actor_task_start_" + base::NumberToString(task_id.value()));
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

// Verifies the updated notification copy for a task without a title: the
// generic title is shown with a "Started" body.
TEST_F(GlicActivityManagerOsNotificationTest,
       UpdatedStrings_NoTaskTitle_ShowsGenericTitleAndStarted) {
  auto notification = StartTaskAndGetNotification(
      actor_service()->CreateExperimentalTriggeringTaskWithTitleForTesting(""));
  ASSERT_TRUE(notification.has_value());
  EXPECT_EQ(notification->title(),
            l10n_util::GetStringUTF16(
                IDS_ACTOR_EXPERIMENTAL_TRIGGERING_NOTIFICATION_TITLE_V2));
  EXPECT_EQ(
      notification->message(),
      l10n_util::GetStringUTF16(
          IDS_ACTOR_EXPERIMENTAL_TRIGGERING_NOTIFICATION_BODY_STARTED_V2));
}

// Verifies that the updated notification copy includes a custom task title in
// the body when present.
TEST_F(GlicActivityManagerOsNotificationTest,
       UpdatedStrings_WithTaskTitle_ShowsTitleInBody) {
  auto notification = StartTaskAndGetNotification(
      actor_service()->CreateExperimentalTriggeringTaskWithTitleForTesting(
          "Book a table"));
  ASSERT_TRUE(notification.has_value());
  EXPECT_EQ(notification->title(),
            l10n_util::GetStringUTF16(
                IDS_ACTOR_EXPERIMENTAL_TRIGGERING_NOTIFICATION_TITLE_V2));
  EXPECT_EQ(
      notification->message(),
      l10n_util::GetStringFUTF16(
          IDS_ACTOR_EXPERIMENTAL_TRIGGERING_NOTIFICATION_BODY_STARTED_WITH_TITLE_V2,
          u"Book a table"));
}

// Verifies that the updated notification copy ignores the default server
// placeholder task title and shows the "Started" body instead.
TEST_F(GlicActivityManagerOsNotificationTest,
       UpdatedStrings_PlaceholderTaskTitle_ShowsStartedOnly) {
  auto notification = StartTaskAndGetNotification(
      actor_service()->CreateExperimentalTriggeringTaskWithTitleForTesting(
          "Running task in Chrome"));
  ASSERT_TRUE(notification.has_value());
  EXPECT_EQ(notification->title(),
            l10n_util::GetStringUTF16(
                IDS_ACTOR_EXPERIMENTAL_TRIGGERING_NOTIFICATION_TITLE_V2));
  EXPECT_EQ(
      notification->message(),
      l10n_util::GetStringUTF16(
          IDS_ACTOR_EXPERIMENTAL_TRIGGERING_NOTIFICATION_BODY_STARTED_V2));
}

// Verifies that the legacy copy is shown when the updated strings are disabled.
TEST_F(GlicActivityManagerOsNotificationTest,
       UpdatedStringsDisabled_UsesLegacyStrings) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(
      features::kGlicExperimentalTriggeringOsNotificationUpdatedStrings);

  auto notification = StartTaskAndGetNotification(
      actor_service()->CreateExperimentalTriggeringTaskWithTitleForTesting(
          "Book a table"));
  ASSERT_TRUE(notification.has_value());
  EXPECT_EQ(notification->title(),
            l10n_util::GetStringUTF16(
                IDS_ACTOR_EXPERIMENTAL_TRIGGERING_NOTIFICATION_TITLE));
  EXPECT_EQ(notification->message(),
            l10n_util::GetStringFUTF16(
                IDS_ACTOR_EXPERIMENTAL_TRIGGERING_NOTIFICATION_BODY,
                u"Book a table"));

  notification = StartTaskAndGetNotification(
      actor_service()->CreateExperimentalTriggeringTaskWithTitleForTesting(""));
  ASSERT_TRUE(notification.has_value());
  EXPECT_EQ(notification->title(),
            l10n_util::GetStringUTF16(
                IDS_ACTOR_EXPERIMENTAL_TRIGGERING_NOTIFICATION_TITLE));
  EXPECT_EQ(notification->message(),
            l10n_util::GetStringUTF16(
                IDS_ACTOR_EXPERIMENTAL_TRIGGERING_NOTIFICATION_BODY_FALLBACK));
}

// Verifies that an OS notification is displayed when an experimental triggering
// task starts and no browser window is active.
TEST_F(GlicActivityManagerOsNotificationTest,
       ExperimentalTriggeringTask_NoActiveBrowser_ShowsNotification) {
  TaskId task_id =
      actor_service()->CreateExperimentalTriggeringTaskForTesting();
  actor::ActorTask* task = actor_service()->GetTask(task_id);
  task->SetState(actor::ActorTask::State::kActing);
  actor::ui::ActorUiStateManager::Get(profile_.get())
      ->OnUiEvent(actor::ui::TaskStateChanged(
          task_id, actor::ActorTask::State::kActing));

  OnActorTaskStateUpdate(task_id);

  std::string notification_id =
      "actor_task_start_" + base::NumberToString(task_id.value());
  auto notification =
      display_service_tester()->GetNotification(notification_id);
  ASSERT_TRUE(notification.has_value());
  EXPECT_EQ(notification->id(), notification_id);
  EXPECT_EQ(display_service_tester()
                ->GetDisplayedNotificationsForType(
                    NotificationHandler::Type::GLIC_ACTOR_TASK)
                .size(),
            1u);
}

// Verifies that clicking the OS notification marks the task list row as
// processed and dismisses the notification.
TEST_F(GlicActivityManagerOsNotificationTest,
       ExperimentalTriggeringTask_NotificationClicked_ProcessesRow) {
  TaskId task_id =
      actor_service()->CreateExperimentalTriggeringTaskForTesting();
  actor::ActorTask* task = actor_service()->GetTask(task_id);
  task->SetState(actor::ActorTask::State::kActing);
  actor::ui::ActorUiStateManager::Get(profile_.get())
      ->OnUiEvent(actor::ui::TaskStateChanged(
          task_id, actor::ActorTask::State::kActing));

  OnActorTaskStateUpdate(task_id);

  std::string notification_id =
      "actor_task_start_" + base::NumberToString(task_id.value());
  ASSERT_TRUE(
      display_service_tester()->GetNotification(notification_id).has_value());
  GlicActivityKey key{GlicActivityType::kActorTask,
                      base::NumberToString(task_id.value())};
  ASSERT_TRUE(manager()->activities().contains(key));
  EXPECT_FALSE(manager()->activities().at(key).has_been_seen);
  EXPECT_EQ(manager()->activities().at(key).icon,
            GlicActivityIcon::kAutoBrowse);

  display_service_tester()->SimulateClick(
      NotificationHandler::Type::GLIC_ACTOR_TASK, notification_id,
      /*action_index=*/std::nullopt, /*reply=*/std::nullopt);

  ASSERT_TRUE(manager()->activities().contains(key));
  EXPECT_TRUE(manager()->activities().at(key).has_been_seen);
  EXPECT_FALSE(
      display_service_tester()->GetNotification(notification_id).has_value());
}

// Verifies that no OS notification is displayed when the feature flag is
// disabled.
TEST_F(GlicActivityManagerTest,
       ExperimentalTriggeringTask_FeatureDisabled_DoesNotShowNotification) {
#if !BUILDFLAG(IS_ANDROID)
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(
      features::kGlicExperimentalTriggeringOsNotification);
  NotificationDisplayServiceTester display_service_tester(profile_.get());

  TaskId task_id =
      actor_service()->CreateExperimentalTriggeringTaskForTesting();
  actor::ActorTask* task = actor_service()->GetTask(task_id);
  task->SetState(actor::ActorTask::State::kActing);
  actor::ui::ActorUiStateManager::Get(profile_.get())
      ->OnUiEvent(actor::ui::TaskStateChanged(
          task_id, actor::ActorTask::State::kActing));

  OnActorTaskStateUpdate(task_id);

  std::string notification_id =
      "actor_task_start_" + base::NumberToString(task_id.value());
  EXPECT_FALSE(
      display_service_tester.GetNotification(notification_id).has_value());
#endif
}

// Verifies that non-experimental actor tasks do not trigger an OS notification.
TEST_F(GlicActivityManagerOsNotificationTest,
       NonExperimentalTask_DoesNotShowNotification) {
  TaskId task_id = actor_service()->CreateTaskForTesting();
  actor::ActorTask* task = actor_service()->GetTask(task_id);
  task->SetState(actor::ActorTask::State::kActing);
  actor::ui::ActorUiStateManager::Get(profile_.get())
      ->OnUiEvent(actor::ui::TaskStateChanged(
          task_id, actor::ActorTask::State::kActing));

  OnActorTaskStateUpdate(task_id);

  std::string notification_id =
      "actor_task_start_" + base::NumberToString(task_id.value());
  EXPECT_FALSE(
      display_service_tester()->GetNotification(notification_id).has_value());
}

// Verifies that completing an experimental triggering task automatically
// dismisses its OS notification.
TEST_F(GlicActivityManagerOsNotificationTest,
       ExperimentalTriggeringTask_TaskComplete_ClosesNotification) {
  TaskId task_id =
      actor_service()->CreateExperimentalTriggeringTaskForTesting();
  actor::ActorTask* task = actor_service()->GetTask(task_id);
  task->SetState(actor::ActorTask::State::kActing);
  actor::ui::ActorUiStateManager::Get(profile_.get())
      ->OnUiEvent(actor::ui::TaskStateChanged(
          task_id, actor::ActorTask::State::kActing));

  OnActorTaskStateUpdate(task_id);

  std::string notification_id =
      "actor_task_start_" + base::NumberToString(task_id.value());
  ASSERT_TRUE(
      display_service_tester()->GetNotification(notification_id).has_value());

  actor_service()->StopTaskForTesting(
      task_id, actor::ActorTask::StoppedReason::kTaskComplete);
  OnActorTaskStateUpdate(task_id);

  EXPECT_FALSE(
      display_service_tester()->GetNotification(notification_id).has_value());
}

// Verifies that stopping/cancelling an experimental triggering task
// automatically dismisses its OS notification.
TEST_F(GlicActivityManagerOsNotificationTest,
       ExperimentalTriggeringTask_TaskCancelled_ClosesNotification) {
  TaskId task_id =
      actor_service()->CreateExperimentalTriggeringTaskForTesting();
  actor::ActorTask* task = actor_service()->GetTask(task_id);
  task->SetState(actor::ActorTask::State::kActing);
  actor::ui::ActorUiStateManager::Get(profile_.get())
      ->OnUiEvent(actor::ui::TaskStateChanged(
          task_id, actor::ActorTask::State::kActing));

  OnActorTaskStateUpdate(task_id);

  std::string notification_id =
      "actor_task_start_" + base::NumberToString(task_id.value());
  ASSERT_TRUE(
      display_service_tester()->GetNotification(notification_id).has_value());

  actor_service()->StopTaskForTesting(
      task_id, actor::ActorTask::StoppedReason::kStoppedByUser);
  OnActorTaskStateUpdate(task_id);

  EXPECT_FALSE(
      display_service_tester()->GetNotification(notification_id).has_value());
}
#endif

class MockActivityNudgeStateChangeSubscriber {
 public:
  MOCK_METHOD(void,
              OnStateChanged,
              (bool show_bubble, GlicActivityNudgeState activity_nudge_state));
};

class MockActivityBubbleChangeSubscriber {
 public:
  MOCK_METHOD(void, OnStateChanged, (ActivityInterruptionLevel level));
};

class GlicUnifiedActivityManagerTest : public GlicActivityManagerTest {
 public:
  GlicUnifiedActivityManagerTest()
      : GlicActivityManagerTest({{features::kGlicActivityHub, {}}}) {}

  void SetUp() override {
    GlicActivityManagerTest::SetUp();

    nudge_subscription_ =
        manager()->RegisterActivityNudgeStateChange(base::BindRepeating(
            &MockActivityNudgeStateChangeSubscriber::OnStateChanged,
            base::Unretained(&mock_nudge_subscriber_)));

    bubble_subscription_ = manager()->RegisterActivityAlertCallback(
        base::BindRepeating(&MockActivityBubbleChangeSubscriber::OnStateChanged,
                            base::Unretained(&mock_bubble_subscriber_)));
  }

  void TearDown() override {
    nudge_subscription_ = {};
    bubble_subscription_ = {};
    GlicActivityManagerTest::TearDown();
  }

 protected:
  base::CallbackListSubscription nudge_subscription_;
  base::CallbackListSubscription bubble_subscription_;
  MockActivityNudgeStateChangeSubscriber mock_nudge_subscriber_;
  MockActivityBubbleChangeSubscriber mock_bubble_subscriber_;
};

TEST_F(GlicUnifiedActivityManagerTest, DefaultState) {
  EXPECT_FALSE(manager()->HasUnseenOrInProgressActivities());
  EXPECT_EQ(manager()->GetNumUnseenActivities(), 0u);
  EXPECT_EQ(manager()->GetCurrentActivityNudgeState().text,
            GlicActivityNudgeState::Text::kDefault);
}

TEST_F(GlicUnifiedActivityManagerTest, ConversationGenerating_State) {
  EXPECT_CALL(mock_nudge_subscriber_,
              OnStateChanged(/*show_bubble=*/false,
                             Field(&GlicActivityNudgeState::text,
                                   GlicActivityNudgeState::Text::kDefault)))
      .Times(1);

  manager()->OnConversationActivityStateChanged(
      "conv_1", {.state = GlicActivityState::kInProgress,
                 .title = "Document Search",
                 .preview_snippet = "Searching for documents..."});

  EXPECT_TRUE(manager()->HasUnseenOrInProgressActivities());
  EXPECT_EQ(manager()->GetNumUnseenActivities(), 0u);
  EXPECT_EQ(manager()->GetCurrentActivityNudgeState().text,
            GlicActivityNudgeState::Text::kDefault);
}

TEST_F(GlicUnifiedActivityManagerTest, ConversationResponse_TriggersNudge) {
  EXPECT_CALL(
      mock_nudge_subscriber_,
      OnStateChanged(/*show_bubble=*/false,
                     Field(&GlicActivityNudgeState::text,
                           GlicActivityNudgeState::Text::kResponseReady)))
      .Times(1);
  EXPECT_CALL(mock_bubble_subscriber_,
              OnStateChanged(ActivityInterruptionLevel::kPassiveNudge))
      .Times(1);

  manager()->OnConversationActivityStateChanged(
      "conv_1", {.state = GlicActivityState::kCompleted,
                 .title = "Trip Planning",
                 .preview_snippet = "Here is your itinerary."});

  EXPECT_TRUE(manager()->HasUnseenOrInProgressActivities());
  EXPECT_EQ(manager()->GetNumUnseenActivities(), 1u);
  EXPECT_EQ(manager()->GetCurrentActivityNudgeState().text,
            GlicActivityNudgeState::Text::kResponseReady);
  GlicActivityKey key{GlicActivityType::kConversationResponse, "conv_1"};
  ASSERT_TRUE(manager()->activities().contains(key));
  EXPECT_EQ(manager()->activities().at(key).icon, GlicActivityIcon::kTaskSpark);
}

TEST_F(GlicUnifiedActivityManagerTest,
       VisibleConversation_MarksSeenAndSuppressesNudge) {
  EXPECT_CALL(mock_nudge_subscriber_,
              OnStateChanged(/*show_bubble=*/false,
                             Field(&GlicActivityNudgeState::text,
                                   GlicActivityNudgeState::Text::kDefault)))
      .Times(1);
  EXPECT_CALL(mock_bubble_subscriber_,
              OnStateChanged(ActivityInterruptionLevel::kSilent))
      .Times(1);

  manager()->OnConversationActivityStateChanged(
      "conv_1", {.state = GlicActivityState::kCompleted,
                 .title = "Trip Planning",
                 .preview_snippet = "Here is your itinerary.",
                 .is_currently_visible = true});

  GlicActivityKey key{GlicActivityType::kConversationResponse, "conv_1"};
  ASSERT_TRUE(manager()->activities().contains(key));
  EXPECT_TRUE(manager()->activities().at(key).has_been_seen);
  EXPECT_TRUE(manager()->activities().at(key).subtitle.empty());
  EXPECT_EQ(manager()->activities().at(key).icon, GlicActivityIcon::kChatSpark);
  EXPECT_FALSE(manager()->HasUnseenOrInProgressActivities());
  EXPECT_EQ(manager()->GetNumUnseenActivities(), 0u);
  EXPECT_EQ(manager()->GetCurrentActivityNudgeState().text,
            GlicActivityNudgeState::Text::kDefault);
}

TEST_F(GlicUnifiedActivityManagerTest,
       ConversationNeedsInput_TriggersAttentionNudge) {
  EXPECT_CALL(
      mock_nudge_subscriber_,
      OnStateChanged(/*show_bubble=*/false,
                     Field(&GlicActivityNudgeState::text,
                           GlicActivityNudgeState::Text::kNeedsAttention)))
      .Times(1);
  EXPECT_CALL(mock_bubble_subscriber_,
              OnStateChanged(ActivityInterruptionLevel::kPassiveNudge))
      .Times(1);

  manager()->OnConversationActivityStateChanged(
      "conv_1", {.state = GlicActivityState::kNeedsAttention,
                 .title = "Trip Planning",
                 .preview_snippet = "Please confirm the date range."});

  EXPECT_EQ(manager()->GetCurrentActivityNudgeState().text,
            GlicActivityNudgeState::Text::kNeedsAttention);
}

TEST_F(GlicUnifiedActivityManagerTest,
       ConversationFailed_TriggersResponseReadyNudge) {
  EXPECT_CALL(
      mock_nudge_subscriber_,
      OnStateChanged(/*show_bubble=*/false,
                     Field(&GlicActivityNudgeState::text,
                           GlicActivityNudgeState::Text::kResponseReady)))
      .Times(1);
  EXPECT_CALL(mock_bubble_subscriber_,
              OnStateChanged(ActivityInterruptionLevel::kPassiveNudge))
      .Times(1);

  manager()->OnConversationActivityStateChanged(
      "conv_1", {.state = GlicActivityState::kFailed,
                 .title = "Trip Planning",
                 .preview_snippet = "Generation failed."});

  EXPECT_TRUE(manager()->HasUnseenOrInProgressActivities());
  EXPECT_EQ(manager()->GetNumUnseenActivities(), 1u);
  EXPECT_EQ(manager()->GetCurrentActivityNudgeState().text,
            GlicActivityNudgeState::Text::kResponseReady);
  EXPECT_FALSE(manager()->GetCurrentActivityNudgeState().has_attention_badge);
}

TEST_F(GlicUnifiedActivityManagerTest,
       PriorityArbitration_NeedsAttentionOverResponseReady) {
  EXPECT_CALL(
      mock_nudge_subscriber_,
      OnStateChanged(/*show_bubble=*/false,
                     Field(&GlicActivityNudgeState::text,
                           GlicActivityNudgeState::Text::kResponseReady)))
      .Times(1);

  manager()->OnConversationActivityStateChanged(
      "conv_1", {.state = GlicActivityState::kCompleted,
                 .title = "Conversation 1",
                 .preview_snippet = "Response 1 ready"});

  EXPECT_CALL(
      mock_nudge_subscriber_,
      OnStateChanged(/*show_bubble=*/false,
                     Field(&GlicActivityNudgeState::text,
                           GlicActivityNudgeState::Text::kNeedsAttention)))
      .Times(1);

  manager()->OnConversationActivityStateChanged(
      "conv_2", {.state = GlicActivityState::kNeedsAttention,
                 .title = "Conversation 2",
                 .preview_snippet = "Confirmation required"});

  EXPECT_EQ(manager()->GetCurrentActivityNudgeState().text,
            GlicActivityNudgeState::Text::kNeedsAttention);
}

TEST_F(GlicUnifiedActivityManagerTest,
       PluralityCalculation_MultipleConversations) {
  EXPECT_CALL(
      mock_nudge_subscriber_,
      OnStateChanged(/*show_bubble=*/false,
                     Field(&GlicActivityNudgeState::text,
                           GlicActivityNudgeState::Text::kResponseReady)))
      .Times(1);

  manager()->OnConversationActivityStateChanged(
      "conv_1", {.state = GlicActivityState::kCompleted,
                 .title = "Conversation 1",
                 .preview_snippet = "Done 1"});

  EXPECT_CALL(mock_nudge_subscriber_,
              OnStateChanged(
                  /*show_bubble=*/false,
                  AllOf(Field(&GlicActivityNudgeState::text,
                              GlicActivityNudgeState::Text::kResponseReady),
                        Field(&GlicActivityNudgeState::count, 2u))))
      .Times(1);

  manager()->OnConversationActivityStateChanged(
      "conv_2", {.state = GlicActivityState::kCompleted,
                 .title = "Conversation 2",
                 .preview_snippet = "Done 2"});

  EXPECT_EQ(manager()->GetNumUnseenActivities(), 2u);
  EXPECT_EQ(manager()->GetCurrentActivityNudgeState().text,
            GlicActivityNudgeState::Text::kResponseReady);
}

TEST_F(GlicUnifiedActivityManagerTest, DismissalLifecycle_MarkSeen) {
  manager()->OnConversationActivityStateChanged(
      "conv_1", {.state = GlicActivityState::kCompleted,
                 .title = "Conversation 1",
                 .preview_snippet = "Done"});

  EXPECT_EQ(manager()->GetNumUnseenActivities(), 1u);

  GlicActivityKey key{GlicActivityType::kConversationResponse, "conv_1"};
  EXPECT_EQ(manager()->activities().at(key).subtitle, u"Done");
  EXPECT_EQ(manager()->activities().at(key).icon, GlicActivityIcon::kTaskSpark);
  manager()->MarkActivitySeen(key);

  EXPECT_EQ(manager()->GetNumUnseenActivities(), 0u);
  EXPECT_TRUE(manager()->activities().at(key).subtitle.empty());
  EXPECT_EQ(manager()->activities().at(key).icon, GlicActivityIcon::kChatSpark);
  EXPECT_EQ(manager()->GetCurrentActivityNudgeState().text,
            GlicActivityNudgeState::Text::kDefault);
}

TEST_F(GlicUnifiedActivityManagerTest, ConversationRemoved_RemovesActivity) {
  manager()->OnConversationActivityStateChanged(
      "conv_1", {.state = GlicActivityState::kCompleted,
                 .title = "Conversation 1",
                 .preview_snippet = "Done"});
  EXPECT_TRUE(manager()->HasUnseenOrInProgressActivities());

  manager()->OnConversationDestroyed("conv_1");
  EXPECT_FALSE(manager()->HasUnseenOrInProgressActivities());
  EXPECT_EQ(manager()->GetNumUnseenActivities(), 0u);
}

TEST_F(GlicUnifiedActivityManagerTest, ActorTaskStateTransitions) {
  TaskId task_id = actor_service()->CreateTaskForTesting();
  OnActorTaskStateUpdate(task_id);

  EXPECT_TRUE(manager()->HasUnseenOrInProgressActivities());
  EXPECT_EQ(manager()->GetNumUnseenActivities(), 0u);

  EXPECT_CALL(
      mock_nudge_subscriber_,
      OnStateChanged(/*show_bubble=*/true,
                     Field(&GlicActivityNudgeState::text,
                           GlicActivityNudgeState::Text::kNeedsAttention)))
      .Times(1);

  actor_service()->PauseTaskForTesting(task_id, /*from_actor=*/true);
  OnActorTaskStateUpdate(task_id);

  EXPECT_EQ(manager()->GetNumUnseenActivities(), 1u);
  EXPECT_EQ(manager()->GetCurrentActivityNudgeState().text,
            GlicActivityNudgeState::Text::kNeedsAttention);

  EXPECT_CALL(
      mock_nudge_subscriber_,
      OnStateChanged(/*show_bubble=*/true,
                     Field(&GlicActivityNudgeState::text,
                           GlicActivityNudgeState::Text::kCompleteTasks)))
      .Times(1);

  actor_service()->StopTaskForTesting(
      task_id, actor::ActorTask::StoppedReason::kTaskComplete);
  OnActorTaskStateUpdate(task_id);

  EXPECT_EQ(manager()->GetCurrentActivityNudgeState().text,
            GlicActivityNudgeState::Text::kCompleteTasks);
}

TEST_F(GlicUnifiedActivityManagerTest,
       SimultaneousActorTaskAndConversationResponse) {
  // Start with a completed ActorTask -> kCompleteTasks with count 1.
  TaskId task_id = actor_service()->CreateTaskForTesting();
  actor_service()->StopTaskForTesting(
      task_id, actor::ActorTask::StoppedReason::kTaskComplete);
  OnActorTaskStateUpdate(task_id);

  EXPECT_EQ(manager()->GetCurrentActivityNudgeState().text,
            GlicActivityNudgeState::Text::kCompleteTasks);
  EXPECT_EQ(manager()->GetNumUnseenActivities(), 1u);

  // Add a completed ConversationResponse -> ActorTask (kCompleteTasks) remains
  // prioritized over non-actuation conversations, with state.count reflecting
  // the 1 completed ActorTask while GetNumUnseenActivities() tracks all 2.
  manager()->OnConversationActivityStateChanged(
      "conv_1", {.state = GlicActivityState::kCompleted,
                 .title = "Conversation 1",
                 .preview_snippet = "Response ready"});
  EXPECT_EQ(manager()->GetCurrentActivityNudgeState().text,
            GlicActivityNudgeState::Text::kCompleteTasks);
  EXPECT_EQ(manager()->GetCurrentActivityNudgeState().count, 1u);
  EXPECT_EQ(manager()->GetNumUnseenActivities(), 2u);

  // Marking the ActorTask seen leaves the unseen ConversationResponse
  // (kResponseReady).
  manager()->MarkActivitySeen(task_id);
  EXPECT_EQ(manager()->GetCurrentActivityNudgeState().text,
            GlicActivityNudgeState::Text::kResponseReady);
  EXPECT_EQ(manager()->GetCurrentActivityNudgeState().count, 1u);
}

TEST_F(GlicUnifiedActivityManagerTest,
       UnrelatedConversationDoesNotRetriggerShowBubble) {
  TaskId task_id = actor_service()->CreateTaskForTesting();
  EXPECT_CALL(
      mock_nudge_subscriber_,
      OnStateChanged(/*show_bubble=*/true,
                     Field(&GlicActivityNudgeState::text,
                           GlicActivityNudgeState::Text::kNeedsAttention)))
      .Times(1);
  actor_service()->PauseTaskForTesting(task_id, /*from_actor=*/true);
  OnActorTaskStateUpdate(task_id);

  // Starting an unrelated background conversation changes activities_.size()
  // while the paused ActorTask is still unseen, which must not re-emit
  // show_bubble=true.
  EXPECT_CALL(
      mock_nudge_subscriber_,
      OnStateChanged(/*show_bubble=*/false,
                     Field(&GlicActivityNudgeState::text,
                           GlicActivityNudgeState::Text::kNeedsAttention)))
      .Times(1);
  manager()->OnConversationActivityStateChanged(
      "conv_1",
      {.state = GlicActivityState::kInProgress, .title = "Conversation 1"});
}

TEST_F(GlicUnifiedActivityManagerTest, ConversationTitleUpdated_UpdatesTitle) {
  manager()->OnConversationActivityStateChanged(
      "conv_1",
      {.state = GlicActivityState::kCompleted, .preview_snippet = "Done"});

  GlicActivityKey key{GlicActivityType::kConversationResponse, "conv_1"};
  ASSERT_TRUE(manager()->activities().contains(key));
  EXPECT_TRUE(manager()->activities().at(key).title.empty());

  EXPECT_CALL(mock_bubble_subscriber_,
              OnStateChanged(ActivityInterruptionLevel::kSilent))
      .Times(1);
  manager()->OnConversationTitleUpdated("conv_1", "Updated Title");
  EXPECT_EQ(manager()->activities().at(key).title, u"Updated Title");

  // Clearing the title updates the tracked item to empty and refreshes the
  // bubble.
  EXPECT_CALL(mock_bubble_subscriber_,
              OnStateChanged(ActivityInterruptionLevel::kSilent))
      .Times(1);
  manager()->OnConversationTitleUpdated("conv_1", "");
  EXPECT_TRUE(manager()->activities().at(key).title.empty());
  testing::Mock::VerifyAndClearExpectations(&mock_bubble_subscriber_);

  // Explicit empty title in OnConversationActivityStateChanged also clears an
  // existing title, while omitting .title leaves it unchanged.
  manager()->OnConversationTitleUpdated("conv_1", "Restored Title");
  ASSERT_EQ(manager()->activities().at(key).title, u"Restored Title");
  manager()->OnConversationActivityStateChanged(
      "conv_1", {.state = GlicActivityState::kInProgress});
  EXPECT_EQ(manager()->activities().at(key).title, u"Restored Title");
  manager()->OnConversationActivityStateChanged(
      "conv_1", {.state = GlicActivityState::kInProgress, .title = ""});
  EXPECT_TRUE(manager()->activities().at(key).title.empty());

  // Updating title of a non-existent conversation should not crash or insert.
  manager()->OnConversationTitleUpdated("unknown_conv", "Unknown Title");
  GlicActivityKey unknown_key{GlicActivityType::kConversationResponse,
                              "unknown_conv"};
  EXPECT_FALSE(manager()->activities().contains(unknown_key));
}

TEST_F(GlicUnifiedActivityManagerTest,
       ConversationGenerating_ClearsPreviousTurnSnippet) {
  manager()->OnConversationActivityStateChanged(
      "conv_1", {.state = GlicActivityState::kCompleted,
                 .title = "Conversation 1",
                 .preview_snippet = "Previous turn response"});

  GlicActivityKey key{GlicActivityType::kConversationResponse, "conv_1"};
  ASSERT_TRUE(manager()->activities().contains(key));
  EXPECT_EQ(manager()->activities().at(key).subtitle,
            u"Previous turn response");

  // Starting a new turn without a snippet clears the previous turn's snippet.
  manager()->OnConversationActivityStateChanged(
      "conv_1", {.state = GlicActivityState::kInProgress});
  EXPECT_TRUE(manager()->activities().at(key).subtitle.empty());

  // If a preview snippet is provided while generating, it updates the subtitle.
  manager()->OnConversationActivityStateChanged(
      "conv_1", {.state = GlicActivityState::kInProgress,
                 .preview_snippet = "Streaming partial..."});
  EXPECT_EQ(manager()->activities().at(key).subtitle, u"Streaming partial...");

  // Completing a turn without a snippet also clears intermediate partial text.
  manager()->OnConversationActivityStateChanged(
      "conv_1", {.state = GlicActivityState::kCompleted});
  EXPECT_TRUE(manager()->activities().at(key).subtitle.empty());
}

TEST_F(GlicUnifiedActivityManagerTest, ConversationDestroyed_ClearsActivity) {
  manager()->OnConversationActivityStateChanged(
      "conv_1", {.state = GlicActivityState::kCompleted,
                 .title = "Conversation 1",
                 .preview_snippet = "Response preview"});

  EXPECT_TRUE(manager()->HasUnseenOrInProgressActivities());
  EXPECT_EQ(manager()->GetNumUnseenActivities(), 1u);

  EXPECT_CALL(mock_nudge_subscriber_,
              OnStateChanged(/*show_bubble=*/false,
                             Field(&GlicActivityNudgeState::text,
                                   GlicActivityNudgeState::Text::kDefault)))
      .Times(1);
  EXPECT_CALL(mock_bubble_subscriber_,
              OnStateChanged(ActivityInterruptionLevel::kSilent))
      .Times(1);

  manager()->OnConversationDestroyed("conv_1");

  EXPECT_FALSE(manager()->HasUnseenOrInProgressActivities());
  EXPECT_EQ(manager()->GetNumUnseenActivities(), 0u);

  // Destroying an unknown conversation does not emit a redundant bubble alert.
  EXPECT_CALL(mock_bubble_subscriber_, OnStateChanged(_)).Times(0);
  manager()->OnConversationDestroyed("conv_1");
}

TEST_F(GlicUnifiedActivityManagerTest,
       InstanceActivity_BuffersBeforeConversationRegistered) {
  testing::NiceMock<MockGlicInstance> instance;
  const InstanceId instance_id("inst_1");
  ON_CALL(instance, id()).WillByDefault(testing::ReturnRef(instance_id));
  ON_CALL(instance, conversation_id())
      .WillByDefault(testing::Return(std::nullopt));
  ON_CALL(instance, IsShowing()).WillByDefault(testing::Return(false));

  manager()->OnInstanceActivityStateChanged(
      instance, GlicActivityState::kInProgress, "Generating...");
  EXPECT_TRUE(manager()->activities().empty());

  ON_CALL(instance, conversation_id()).WillByDefault(testing::Return("conv_1"));
  ON_CALL(instance, conversation_title())
      .WillByDefault(testing::Return("Draft Email"));
  manager()->OnInstanceConversationRegistered(instance);

  GlicActivityKey key{GlicActivityType::kConversationResponse, "conv_1"};
  ASSERT_TRUE(manager()->activities().contains(key));
  EXPECT_EQ(manager()->activities().at(key).state,
            GlicActivityState::kInProgress);
  EXPECT_EQ(manager()->activities().at(key).title, u"Draft Email");
  EXPECT_EQ(manager()->activities().at(key).subtitle, u"Generating...");
}

TEST_F(GlicUnifiedActivityManagerTest,
       InstanceVisibilityChanged_SyncsInProgressOnHideAndMarksSeenOnShow) {
  testing::NiceMock<MockGlicInstance> instance;
  const InstanceId instance_id("inst_1");
  ON_CALL(instance, id()).WillByDefault(testing::ReturnRef(instance_id));
  ON_CALL(instance, conversation_id()).WillByDefault(testing::Return("conv_1"));
  ON_CALL(instance, conversation_title())
      .WillByDefault(testing::Return("Chat 1"));
  ON_CALL(instance, IsShowing()).WillByDefault(testing::Return(true));

  manager()->OnInstanceActivityStateChanged(
      instance, GlicActivityState::kInProgress, std::nullopt);
  GlicActivityKey key{GlicActivityType::kConversationResponse, "conv_1"};
  ASSERT_TRUE(manager()->activities().contains(key));
  EXPECT_TRUE(manager()->activities().at(key).has_been_seen);

  // Hiding while kInProgress re-syncs the activity while hidden.
  ON_CALL(instance, IsShowing()).WillByDefault(testing::Return(false));
  manager()->OnInstanceVisibilityChanged(instance);
  EXPECT_FALSE(manager()->activities().at(key).has_been_seen);
  EXPECT_TRUE(manager()->HasUnseenOrInProgressActivities());

  // Completing while hidden triggers an unseen response nudge.
  manager()->OnInstanceActivityStateChanged(
      instance, GlicActivityState::kCompleted, "Answer");
  EXPECT_EQ(manager()->GetNumUnseenActivities(), 1u);
  EXPECT_EQ(manager()->GetCurrentActivityNudgeState().text,
            GlicActivityNudgeState::Text::kResponseReady);

  // Showing the panel marks the activity seen and clears buffered state so a
  // subsequent hide does not resurrect it.
  ON_CALL(instance, IsShowing()).WillByDefault(testing::Return(true));
  manager()->OnInstanceVisibilityChanged(instance);
  EXPECT_EQ(manager()->GetNumUnseenActivities(), 0u);
  EXPECT_TRUE(manager()->activities().at(key).has_been_seen);

  ON_CALL(instance, IsShowing()).WillByDefault(testing::Return(false));
  manager()->OnInstanceVisibilityChanged(instance);
  EXPECT_EQ(manager()->GetNumUnseenActivities(), 0u);
  EXPECT_TRUE(manager()->activities().at(key).has_been_seen);
}

TEST_F(GlicUnifiedActivityManagerTest,
       InstanceWebClientClearedAndDestroyed_ClearBufferedAndTrackedState) {
  testing::NiceMock<MockGlicInstance> instance;
  const InstanceId instance_id("inst_1");
  ON_CALL(instance, id()).WillByDefault(testing::ReturnRef(instance_id));
  ON_CALL(instance, conversation_id())
      .WillByDefault(testing::Return(std::nullopt));
  ON_CALL(instance, IsShowing()).WillByDefault(testing::Return(false));

  // Buffered pre-registration state is cleared when the web client resets, so
  // subsequent conversation registration enters as kIdle rather than
  // resurrecting the stale kInProgress turn.
  manager()->OnInstanceActivityStateChanged(
      instance, GlicActivityState::kInProgress, "Buffered");
  manager()->OnInstanceWebClientCleared(instance);

  ON_CALL(instance, conversation_id()).WillByDefault(testing::Return("conv_1"));
  ON_CALL(instance, conversation_title())
      .WillByDefault(testing::Return("Chat 1"));
  manager()->OnInstanceConversationRegistered(instance);

  GlicActivityKey key{GlicActivityType::kConversationResponse, "conv_1"};
  ASSERT_TRUE(manager()->activities().contains(key));
  EXPECT_EQ(manager()->activities().at(key).state, GlicActivityState::kIdle);
  EXPECT_FALSE(manager()->HasUnseenOrInProgressActivities());

  // Clearing the web client while an instance is streaming resets kInProgress
  // back to kIdle, since the torn-down client can no longer report completion.
  manager()->OnInstanceActivityStateChanged(
      instance, GlicActivityState::kInProgress, "Streaming");
  EXPECT_TRUE(manager()->HasUnseenOrInProgressActivities());

  manager()->OnInstanceWebClientCleared(instance);
  ASSERT_TRUE(manager()->activities().contains(key));
  EXPECT_EQ(manager()->activities().at(key).state, GlicActivityState::kIdle);
  EXPECT_FALSE(manager()->HasUnseenOrInProgressActivities());

  // Clearing the web client (e.g. during background hibernation) preserves
  // already-recorded unseen terminal or attention states until the user views
  // the conversation; ClearInstanceActivity (on destruction) removes it.
  manager()->OnInstanceActivityStateChanged(
      instance, GlicActivityState::kCompleted, "Done");
  EXPECT_EQ(manager()->GetNumUnseenActivities(), 1u);

  manager()->OnInstanceWebClientCleared(instance);
  ASSERT_TRUE(manager()->activities().contains(key));
  EXPECT_EQ(manager()->activities().at(key).state,
            GlicActivityState::kCompleted);
  EXPECT_EQ(manager()->GetNumUnseenActivities(), 1u);

  // Showing the reloaded instance marks the preserved completion as seen, and
  // an explicit kIdle status from the reloaded client settles it back to kIdle.
  ON_CALL(instance, IsShowing()).WillByDefault(testing::Return(true));
  manager()->OnInstanceVisibilityChanged(instance);
  EXPECT_EQ(manager()->GetNumUnseenActivities(), 0u);
  EXPECT_TRUE(manager()->activities().at(key).has_been_seen);

  manager()->OnInstanceConversationStatusChanged(
      instance, *mojom::ConversationStatus::NewIdle({}));
  EXPECT_EQ(manager()->activities().at(key).state, GlicActivityState::kIdle);

  manager()->ClearInstanceActivity(instance);
  EXPECT_TRUE(manager()->activities().empty());
  EXPECT_EQ(manager()->GetNumUnseenActivities(), 0u);
}

TEST_F(GlicUnifiedActivityManagerTest,
       InstanceResponseStartedAndStopped_UpdateActivityStateByCause) {
  testing::NiceMock<MockGlicInstance> instance;
  const InstanceId instance_id("inst_1");
  ON_CALL(instance, id()).WillByDefault(testing::ReturnRef(instance_id));
  ON_CALL(instance, conversation_id()).WillByDefault(testing::Return("conv_1"));
  ON_CALL(instance, conversation_title())
      .WillByDefault(testing::Return("Chat 1"));
  ON_CALL(instance, IsShowing()).WillByDefault(testing::Return(false));

  GlicActivityKey key{GlicActivityType::kConversationResponse, "conv_1"};

  // Normal stop (kUnknown) marks the activity completed and unseen.
  EXPECT_CALL(mock_bubble_subscriber_,
              OnStateChanged(ActivityInterruptionLevel::kSilent))
      .Times(1);
  manager()->OnInstanceResponseStarted(instance);
  ASSERT_TRUE(manager()->activities().contains(key));
  EXPECT_EQ(manager()->activities().at(key).state,
            GlicActivityState::kInProgress);

  EXPECT_CALL(mock_bubble_subscriber_,
              OnStateChanged(ActivityInterruptionLevel::kPassiveNudge))
      .Times(1);
  manager()->OnInstanceResponseStopped(instance,
                                       mojom::ResponseStopCause::kUnknown);
  EXPECT_EQ(manager()->activities().at(key).state,
            GlicActivityState::kCompleted);
  EXPECT_EQ(manager()->GetNumUnseenActivities(), 1u);

  // User stop (kUser) resets in-progress activity back to kIdle without leaving
  // an unseen badge or stuck working state while keeping the live conversation
  // registered, emitting kSilent on both transitions so an open bubble
  // refreshes.
  EXPECT_CALL(mock_bubble_subscriber_,
              OnStateChanged(ActivityInterruptionLevel::kSilent))
      .Times(2);
  manager()->OnInstanceResponseStarted(instance);
  EXPECT_EQ(manager()->activities().at(key).state,
            GlicActivityState::kInProgress);
  manager()->OnInstanceResponseStopped(instance,
                                       mojom::ResponseStopCause::kUser);
  ASSERT_TRUE(manager()->activities().contains(key));
  EXPECT_EQ(manager()->activities().at(key).state, GlicActivityState::kIdle);
  EXPECT_FALSE(manager()->HasUnseenOrInProgressActivities());
  EXPECT_EQ(manager()->GetNumUnseenActivities(), 0u);

  // Non-user abort/error stop (kOther) marks the activity failed and unseen.
  EXPECT_CALL(mock_bubble_subscriber_,
              OnStateChanged(ActivityInterruptionLevel::kSilent))
      .Times(1);
  manager()->OnInstanceResponseStarted(instance);
  EXPECT_CALL(mock_bubble_subscriber_,
              OnStateChanged(ActivityInterruptionLevel::kPassiveNudge))
      .Times(1);
  manager()->OnInstanceResponseStopped(instance,
                                       mojom::ResponseStopCause::kOther);
  ASSERT_TRUE(manager()->activities().contains(key));
  EXPECT_EQ(manager()->activities().at(key).state, GlicActivityState::kFailed);
  EXPECT_EQ(manager()->GetNumUnseenActivities(), 1u);
}

TEST_F(GlicUnifiedActivityManagerTest,
       RegisteredIdleConversation_IncludedRegardlessOfVisibility) {
  testing::NiceMock<MockGlicInstance> instance;
  const InstanceId instance_id("inst_1");
  ON_CALL(instance, id()).WillByDefault(testing::ReturnRef(instance_id));
  ON_CALL(instance, conversation_id()).WillByDefault(testing::Return("conv_1"));
  ON_CALL(instance, conversation_title())
      .WillByDefault(testing::Return("Chat 1"));
  ON_CALL(instance, IsShowing()).WillByDefault(testing::Return(true));

  manager()->OnInstanceConversationRegistered(instance);

  GlicActivityKey key{GlicActivityType::kConversationResponse, "conv_1"};
  ASSERT_TRUE(manager()->activities().contains(key));
  EXPECT_EQ(manager()->activities().at(key).state, GlicActivityState::kIdle);
  EXPECT_TRUE(manager()->activities().at(key).has_been_seen);
  EXPECT_EQ(manager()->activities().at(key).title, u"Chat 1");

  // Included while showing.
  std::vector<const GlicActivityItem*> items = manager()->GetSortedActivities();
  ASSERT_EQ(items.size(), 1u);
  EXPECT_EQ(items[0]->key.id, "conv_1");

  // Remains included after the panel closes.
  ON_CALL(instance, IsShowing()).WillByDefault(testing::Return(false));
  manager()->OnInstanceVisibilityChanged(instance);
  items = manager()->GetSortedActivities();
  ASSERT_EQ(items.size(), 1u);
  EXPECT_EQ(items[0]->key.id, "conv_1");

  // Subsequent RegisterConversation with an updated title updates the item.
  ON_CALL(instance, conversation_title())
      .WillByDefault(testing::Return("Renamed Chat"));
  manager()->OnInstanceConversationRegistered(instance);
  EXPECT_EQ(manager()->activities().at(key).title, u"Renamed Chat");

  // Re-registering with an empty title clears the tracked title to match the
  // instance's conversation_title().
  ON_CALL(instance, conversation_title()).WillByDefault(testing::Return(""));
  manager()->OnInstanceConversationRegistered(instance);
  EXPECT_TRUE(manager()->activities().at(key).title.empty());
}

TEST_F(GlicUnifiedActivityManagerTest,
       MarkActivitySeen_NotifiesSilentAlertOnlyWhenUnseen) {
  manager()->OnConversationActivityStateChanged(
      "conv_seen_alert",
      {.state = GlicActivityState::kCompleted, .title = "Done Chat"});
  const GlicActivityKey key{GlicActivityType::kConversationResponse,
                            "conv_seen_alert"};

  // Marking an unseen activity seen notifies alert subscribers with kSilent so
  // an open bubble refreshes row highlight/subtitle state.
  EXPECT_CALL(mock_bubble_subscriber_,
              OnStateChanged(ActivityInterruptionLevel::kSilent))
      .Times(1);
  manager()->MarkActivitySeen(key);
  testing::Mock::VerifyAndClearExpectations(&mock_bubble_subscriber_);

  // Marking an already-seen activity seen again is a no-op for alerts.
  EXPECT_CALL(mock_bubble_subscriber_, OnStateChanged(_)).Times(0);
  manager()->MarkActivitySeen(key);
}

TEST_F(GlicUnifiedActivityManagerTest,
       ActorTaskDeduplicatesConversationWithSameConversationId) {
  manager()->OnConversationActivityStateChanged(
      "conv_1", {.state = GlicActivityState::kInProgress,
                 .title = "Trip Planner",
                 .preview_snippet = "Working..."});

  TaskId task_id =
      actor_service()->CreateTaskWithSourceInfoForTesting(actor::TaskSourceInfo(
          actor::TaskSourceInfo::Client::kGlic,
          actor::TaskSourceInfo::Conversation{
              actor::TaskSourceInfo::Conversation::Provider::kGemini,
              "conv_1"}));
  actor_service()->GetTask(task_id)->SetState(actor::ActorTask::State::kActing);
  OnActorTaskStateUpdate(task_id);

  // Only one unified entry exists in `activities_` for conv_1, with `task_id`
  // attached.
  EXPECT_EQ(manager()->activities().size(), 1u);
  std::vector<const GlicActivityItem*> items = manager()->GetSortedActivities();
  ASSERT_EQ(items.size(), 1u);
  EXPECT_EQ(items[0]->type(), GlicActivityType::kConversationResponse);
  EXPECT_EQ(items[0]->key.id, "conv_1");
  EXPECT_TRUE(items[0]->has_actor_task());
  EXPECT_EQ(items[0]->task_id, task_id);

  // When both the task and the conversation finish unseen, the unseen count and
  // nudge are not double-counted.
  actor_service()->StopTaskForTesting(
      task_id, actor::ActorTask::StoppedReason::kTaskComplete);
  manager()->OnConversationActivityStateChanged(
      "conv_1", {.state = GlicActivityState::kCompleted,
                 .title = "Trip Planner",
                 .preview_snippet = "Done"});

  EXPECT_EQ(manager()->activities().size(), 1u);
  EXPECT_EQ(manager()->GetSortedActivities().size(), 1u);
  EXPECT_EQ(manager()->GetNumUnseenActivities(), 1u);
  EXPECT_EQ(manager()->GetCurrentActivityNudgeState().text,
            GlicActivityNudgeState::Text::kCompleteTasks);
  EXPECT_EQ(manager()->GetCurrentActivityNudgeState().count, 1u);

  // Marking the task seen marks the unified conversation entry seen so task
  // expiry does not resurrect an unseen "Response ready" nudge.
  manager()->MarkActivitySeen(task_id);
  EXPECT_EQ(manager()->GetNumUnseenActivities(), 0u);
  EXPECT_EQ(manager()->GetCurrentActivityNudgeState().text,
            GlicActivityNudgeState::Text::kDefault);

  task_environment().FastForwardBy(base::Seconds(
      features::kGlicActorUiCompletedTaskExpiryDelaySeconds.Get()));

  items = manager()->GetSortedActivities();
  ASSERT_EQ(items.size(), 1u);
  EXPECT_EQ(items[0]->type(), GlicActivityType::kConversationResponse);
  EXPECT_EQ(items[0]->key.id, "conv_1");
  EXPECT_FALSE(items[0]->has_actor_task());
  EXPECT_TRUE(items[0]->has_been_seen);
  EXPECT_EQ(manager()->GetNumUnseenActivities(), 0u);
  EXPECT_EQ(manager()->GetCurrentActivityNudgeState().text,
            GlicActivityNudgeState::Text::kDefault);
}

TEST_F(GlicUnifiedActivityManagerTest,
       MultipleActorTasksInSameConversationDeduplicateToNewest) {
  manager()->OnConversationActivityStateChanged(
      "conv_1", {.state = GlicActivityState::kIdle,
                 .title = "Trip Planner",
                 .is_currently_visible = true});

  TaskId task_1 =
      actor_service()->CreateTaskWithSourceInfoForTesting(actor::TaskSourceInfo(
          actor::TaskSourceInfo::Client::kGlic,
          actor::TaskSourceInfo::Conversation{
              actor::TaskSourceInfo::Conversation::Provider::kGemini,
              "conv_1"}));
  actor_service()->StopTaskForTesting(
      task_1, actor::ActorTask::StoppedReason::kTaskComplete);

  TaskId task_2 =
      actor_service()->CreateTaskWithSourceInfoForTesting(actor::TaskSourceInfo(
          actor::TaskSourceInfo::Client::kGlic,
          actor::TaskSourceInfo::Conversation{
              actor::TaskSourceInfo::Conversation::Provider::kGemini,
              "conv_1"}));
  actor_service()->GetTask(task_2)->SetState(actor::ActorTask::State::kActing);
  OnActorTaskStateUpdate(task_2);

  EXPECT_EQ(manager()->activities().size(), 1u);
  std::vector<const GlicActivityItem*> items = manager()->GetSortedActivities();
  ASSERT_EQ(items.size(), 1u);
  EXPECT_EQ(items[0]->key.id, "conv_1");
  EXPECT_TRUE(items[0]->has_actor_task());
  EXPECT_EQ(items[0]->task_id, task_2);

  // A stale update for the older task does not resurrect it.
  manager()->OnTabAddedToTask(task_1);
  EXPECT_EQ(manager()->activities().size(), 1u);
  items = manager()->GetSortedActivities();
  ASSERT_EQ(items.size(), 1u);
  EXPECT_EQ(items[0]->task_id, task_2);
}

TEST_F(GlicUnifiedActivityManagerTest,
       NewConversationResponseClearsStaleCompletedActorTask) {
  testing::NiceMock<MockGlicInstance> instance;
  const InstanceId instance_id("inst_1");
  ON_CALL(instance, id()).WillByDefault(testing::ReturnRef(instance_id));
  ON_CALL(instance, conversation_id()).WillByDefault(testing::Return("conv_1"));
  ON_CALL(instance, conversation_title())
      .WillByDefault(testing::Return("Trip Planner"));
  ON_CALL(instance, IsShowing()).WillByDefault(testing::Return(false));

  manager()->OnInstanceConversationRegistered(instance);

  // Completed actuation from turn 1.
  TaskId task_1 =
      actor_service()->CreateTaskWithSourceInfoForTesting(actor::TaskSourceInfo(
          actor::TaskSourceInfo::Client::kGlic,
          actor::TaskSourceInfo::Conversation{
              actor::TaskSourceInfo::Conversation::Provider::kGemini,
              "conv_1"}));
  actor_service()->StopTaskForTesting(
      task_1, actor::ActorTask::StoppedReason::kTaskComplete);
  ASSERT_EQ(manager()->activities().size(), 1u);
  ASSERT_EQ(manager()->GetSortedActivities().size(), 1u);
  ASSERT_TRUE(manager()->GetSortedActivities()[0]->has_actor_task());

  // Starting a new non-actuation turn detaches the stale completed task and
  // shows the in-progress conversation on the same unified entry.
  manager()->OnInstanceResponseStarted(instance);
  EXPECT_EQ(manager()->activities().size(), 1u);
  std::vector<const GlicActivityItem*> items = manager()->GetSortedActivities();
  ASSERT_EQ(items.size(), 1u);
  EXPECT_EQ(items[0]->type(), GlicActivityType::kConversationResponse);
  EXPECT_FALSE(items[0]->has_actor_task());
  EXPECT_EQ(items[0]->state, GlicActivityState::kInProgress);

  // An active actuation is NOT detached by OnInstanceResponseStarted.
  TaskId task_2 =
      actor_service()->CreateTaskWithSourceInfoForTesting(actor::TaskSourceInfo(
          actor::TaskSourceInfo::Client::kGlic,
          actor::TaskSourceInfo::Conversation{
              actor::TaskSourceInfo::Conversation::Provider::kGemini,
              "conv_1"}));
  actor_service()->GetTask(task_2)->SetState(actor::ActorTask::State::kActing);
  OnActorTaskStateUpdate(task_2);
  manager()->OnInstanceResponseStarted(instance);

  EXPECT_EQ(manager()->activities().size(), 1u);
  items = manager()->GetSortedActivities();
  ASSERT_EQ(items.size(), 1u);
  EXPECT_TRUE(items[0]->has_actor_task());
  EXPECT_EQ(items[0]->task_id, task_2);
}

TEST_F(GlicUnifiedActivityManagerTest,
       LateConversationRegistrationBackfillsAndDeduplicatesActorTask) {
  testing::NiceMock<MockGlicInstance> instance;
  const InstanceId instance_id("inst_1");
  ON_CALL(instance, id()).WillByDefault(testing::ReturnRef(instance_id));
  ON_CALL(instance, conversation_id())
      .WillByDefault(testing::Return(std::nullopt));
  ON_CALL(instance, IsShowing()).WillByDefault(testing::Return(false));

  // Task created before conversation ID is registered.
  TaskId task_id = actor_service()->CreateTaskWithSourceInfoForTesting(
      actor::TaskSourceInfo(actor::TaskSourceInfo::Client::kGlic));
  actor_service()->GetTask(task_id)->SetState(actor::ActorTask::State::kActing);
  OnActorTaskStateUpdate(task_id);

  // Backfill conversation on task (as
  // GlicActorTaskManager::OnConversationRegistered does) before notifying
  // OnInstanceConversationRegistered.
  actor_service()->GetTask(task_id)->SetConversation(
      actor::TaskSourceInfo::Conversation{
          actor::TaskSourceInfo::Conversation::Provider::kGemini, "conv_late"});
  ON_CALL(instance, conversation_id())
      .WillByDefault(testing::Return("conv_late"));
  ON_CALL(instance, conversation_title())
      .WillByDefault(testing::Return("Late Chat"));
  manager()->OnInstanceConversationRegistered(instance);

  EXPECT_EQ(manager()->activities().size(), 1u);
  std::vector<const GlicActivityItem*> items = manager()->GetSortedActivities();
  ASSERT_EQ(items.size(), 1u);
  EXPECT_EQ(items[0]->type(), GlicActivityType::kConversationResponse);
  EXPECT_EQ(items[0]->key.id, "conv_late");
  EXPECT_TRUE(items[0]->has_actor_task());
  EXPECT_EQ(items[0]->task_id, task_id);
}

TEST_F(GlicUnifiedActivityManagerTest,
       FastStoppedActorTaskPreservesSourceInfoForDeduplication) {
  manager()->OnConversationActivityStateChanged(
      "conv_fast", {.state = GlicActivityState::kIdle,
                    .title = "Fast Chat",
                    .is_currently_visible = true});

  // Stop the task immediately without running any prior active-state update.
  TaskId task_id =
      actor_service()->CreateTaskWithSourceInfoForTesting(actor::TaskSourceInfo(
          actor::TaskSourceInfo::Client::kGlic,
          actor::TaskSourceInfo::Conversation{
              actor::TaskSourceInfo::Conversation::Provider::kGemini,
              "conv_fast"}));
  actor_service()->StopTaskForTesting(
      task_id, actor::ActorTask::StoppedReason::kTaskComplete);

  EXPECT_EQ(manager()->activities().size(), 1u);
  std::vector<const GlicActivityItem*> items = manager()->GetSortedActivities();
  ASSERT_EQ(items.size(), 1u);
  EXPECT_EQ(items[0]->key.id, "conv_fast");
  EXPECT_TRUE(items[0]->has_actor_task());
  EXPECT_EQ(items[0]->task_id, task_id);
}

TEST_F(GlicUnifiedActivityManagerTest,
       FirstTurnElicitationShowsNeedsAttentionInsteadOfResponseReady) {
  testing::NiceMock<MockGlicInstance> instance;
  const InstanceId instance_id("inst_elicit");
  ON_CALL(instance, id()).WillByDefault(testing::ReturnRef(instance_id));
  ON_CALL(instance, conversation_id())
      .WillByDefault(testing::Return("conv_elicit"));
  ON_CALL(instance, conversation_title())
      .WillByDefault(testing::Return("Book Flight"));
  ON_CALL(instance, IsShowing()).WillByDefault(testing::Return(false));
  ON_CALL(mock_coordinator(), IsConversationPresent("conv_elicit"))
      .WillByDefault(testing::Return(true));

  manager()->OnInstanceConversationRegistered(instance);
  manager()->OnInstanceResponseStarted(instance);

  // Task created in kCreated (no actions or tabs yet), then interrupted for a
  // first-turn confirmation elicitation.
  TaskId task_id =
      actor_service()->CreateTaskWithSourceInfoForTesting(actor::TaskSourceInfo(
          actor::TaskSourceInfo::Client::kGlic,
          actor::TaskSourceInfo::Conversation{
              actor::TaskSourceInfo::Conversation::Provider::kGemini,
              "conv_elicit"}));
  actor_service()->GetTask(task_id)->Interrupt(
      /*retain_user_control=*/false,
      actor::ActorTask::InterruptReason::kWaitingUserConfirmation);
  ASSERT_EQ(actor_service()->GetTask(task_id)->GetState(),
            actor::ActorTask::State::kWaitingOnUser);

  // Even before ActorUiStateManager's 500ms debounce fires, receiving
  // OnInstanceResponseStopped must sync the interrupted task and show
  // kNeedsAttention (not kResponseReady).
  manager()->OnInstanceResponseStopped(instance,
                                       mojom::ResponseStopCause::kUnknown);

  EXPECT_EQ(manager()->GetCurrentActivityNudgeState().text,
            GlicActivityNudgeState::Text::kNeedsAttention);
  EXPECT_EQ(manager()->GetNumUnseenActivities(), 1u);

  EXPECT_EQ(manager()->activities().size(), 1u);
  std::vector<const GlicActivityItem*> items = manager()->GetSortedActivities();
  ASSERT_EQ(items.size(), 1u);
  EXPECT_EQ(items[0]->key.id, "conv_elicit");
  EXPECT_TRUE(items[0]->has_actor_task());
  EXPECT_EQ(items[0]->task_id, task_id);
  EXPECT_EQ(items[0]->state, GlicActivityState::kNeedsAttention);
  EXPECT_TRUE(items[0]->has_tab);
  EXPECT_TRUE(items[0]->is_enabled);
  EXPECT_EQ(items[0]->subtitle,
            l10n_util::GetStringUTF16(
                IDS_ACTOR_TASK_LIST_BUBBLE_ROW_CHECK_TASK_SUBTITLE));
}

TEST_F(GlicUnifiedActivityManagerTest,
       DetachedTerminalActorTaskDoesNotReattachOnLateUpdate) {
  testing::NiceMock<MockGlicInstance> instance;
  const InstanceId instance_id("inst_late_update");
  ON_CALL(instance, id()).WillByDefault(testing::ReturnRef(instance_id));
  ON_CALL(instance, conversation_id())
      .WillByDefault(testing::Return("conv_late_update"));
  ON_CALL(instance, conversation_title())
      .WillByDefault(testing::Return("Follow-up Chat"));
  ON_CALL(instance, IsShowing()).WillByDefault(testing::Return(false));

  manager()->OnInstanceConversationRegistered(instance);

  TaskId stale_task_id =
      actor_service()->CreateTaskWithSourceInfoForTesting(actor::TaskSourceInfo(
          actor::TaskSourceInfo::Client::kGlic,
          actor::TaskSourceInfo::Conversation{
              actor::TaskSourceInfo::Conversation::Provider::kGemini,
              "conv_late_update"}));
  actor_service()->StopTaskForTesting(
      stale_task_id, actor::ActorTask::StoppedReason::kTaskComplete);

  std::vector<const GlicActivityItem*> items = manager()->GetSortedActivities();
  ASSERT_EQ(items.size(), 1u);
  EXPECT_EQ(items[0]->task_id, stale_task_id);
  EXPECT_EQ(items[0]->state, GlicActivityState::kCompleted);

  // Starting a new non-actor turn detaches the finished task.
  manager()->OnInstanceResponseStarted(instance);
  items = manager()->GetSortedActivities();
  ASSERT_EQ(items.size(), 1u);
  EXPECT_FALSE(items[0]->has_actor_task());
  EXPECT_EQ(items[0]->state, GlicActivityState::kInProgress);

  // A late update for the stopped task (before ActorUiStateManager expires
  // stopped_task_info_) must not re-attach or overwrite the in-progress turn.
  manager()->OnTabAddedToTask(stale_task_id);
  items = manager()->GetSortedActivities();
  ASSERT_EQ(items.size(), 1u);
  EXPECT_FALSE(items[0]->has_actor_task());
  EXPECT_EQ(items[0]->state, GlicActivityState::kInProgress);
}

TEST_F(GlicUnifiedActivityManagerTest,
       DetachingTaskWithoutConversationTitleClearsTitle) {
  TaskId task_id =
      actor_service()->CreateTaskWithSourceInfoForTesting(actor::TaskSourceInfo(
          actor::TaskSourceInfo::Client::kGlic,
          actor::TaskSourceInfo::Conversation{
              actor::TaskSourceInfo::Conversation::Provider::kGemini,
              "conv_untitled"}));
  actor_service()->GetTask(task_id)->SetState(actor::ActorTask::State::kActing);
  OnActorTaskStateUpdate(task_id);

  const GlicActivityKey key{GlicActivityType::kConversationResponse,
                            "conv_untitled"};
  ASSERT_TRUE(manager()->activities().contains(key));
  EXPECT_EQ(manager()->activities().at(key).title, u"Test Task");

  // Cancelling detaches the task from the conversation entry; with no recorded
  // conversation title, item.title must clear instead of keeping the task
  // title.
  actor_service()->StopTaskForTesting(
      task_id, actor::ActorTask::StoppedReason::kStoppedByUser);

  ASSERT_TRUE(manager()->activities().contains(key));
  const GlicActivityItem& item = manager()->activities().at(key);
  EXPECT_FALSE(item.has_actor_task());
  EXPECT_EQ(item.state, GlicActivityState::kIdle);
  EXPECT_TRUE(item.title.empty());
}

TEST_F(GlicUnifiedActivityManagerTest,
       MigratingStaleStandaloneTaskOverNewerTaskNotifiesNudgeAndAlerts) {
  // Older task initially tracked standalone (no conversation ID yet) in a
  // needs-attention state.
  TaskId older_task_id = actor_service()->CreateTaskWithSourceInfoForTesting(
      actor::TaskSourceInfo(actor::TaskSourceInfo::Client::kGlic));
  actor_service()
      ->GetTask(older_task_id)
      ->SetState(actor::ActorTask::State::kWaitingOnUser);
  OnActorTaskStateUpdate(older_task_id);
  EXPECT_EQ(manager()->GetCurrentActivityNudgeState().text,
            GlicActivityNudgeState::Text::kNeedsAttention);

  // Newer task already attached to the conversation.
  TaskId newer_task_id =
      actor_service()->CreateTaskWithSourceInfoForTesting(actor::TaskSourceInfo(
          actor::TaskSourceInfo::Client::kGlic,
          actor::TaskSourceInfo::Conversation{
              actor::TaskSourceInfo::Conversation::Provider::kGemini,
              "conv_newer"}));
  actor_service()
      ->GetTask(newer_task_id)
      ->SetState(actor::ActorTask::State::kActing);
  OnActorTaskStateUpdate(newer_task_id);
  EXPECT_EQ(manager()->activities().size(), 2u);

  int nudge_notifications = 0;
  GlicActivityNudgeState last_nudge_state;
  auto nudge_sub =
      manager()->RegisterActivityNudgeStateChange(base::BindLambdaForTesting(
          [&](bool /*show_bubble*/, GlicActivityNudgeState state) {
            ++nudge_notifications;
            last_nudge_state = state;
          }));

  std::vector<ActivityInterruptionLevel> alerts;
  auto alert_sub =
      manager()->RegisterActivityAlertCallback(base::BindLambdaForTesting(
          [&](ActivityInterruptionLevel level) { alerts.push_back(level); }));

  // Backfilling the older task's conversation ID erases its standalone entry
  // and discards it in favor of newer_task_id; observers must still be
  // notified so nudge state and bubble rows stay in sync.
  actor_service()
      ->GetTask(older_task_id)
      ->SetConversation(actor::TaskSourceInfo::Conversation{
          actor::TaskSourceInfo::Conversation::Provider::kGemini,
          "conv_newer"});
  OnActorTaskStateUpdate(older_task_id);

  EXPECT_EQ(manager()->activities().size(), 1u);
  EXPECT_EQ(manager()->GetCurrentActivityNudgeState().text,
            GlicActivityNudgeState::Text::kDefault);
  EXPECT_EQ(nudge_notifications, 1);
  EXPECT_EQ(last_nudge_state.text, GlicActivityNudgeState::Text::kDefault);
  EXPECT_THAT(alerts, testing::ElementsAre(ActivityInterruptionLevel::kSilent));
}

TEST_F(GlicUnifiedActivityManagerTest,
       ConversationStatusTransitionsAndSupersedesMetricsHooks) {
  testing::NiceMock<MockGlicInstance> instance;
  const InstanceId instance_id("inst_status");
  ON_CALL(instance, id()).WillByDefault(testing::ReturnRef(instance_id));
  ON_CALL(instance, conversation_id())
      .WillByDefault(testing::Return("conv_status"));
  ON_CALL(instance, conversation_title())
      .WillByDefault(testing::Return("Plan Review"));
  ON_CALL(instance, IsShowing()).WillByDefault(testing::Return(false));

  manager()->OnInstanceConversationRegistered(instance);

  // Explicit `kResponding` transitions to kInProgress.
  auto responding = mojom::ConversationStatus::NewResponding(std::monostate{});
  manager()->OnInstanceConversationStatusChanged(instance, *responding);
  const GlicActivityKey key{GlicActivityType::kConversationResponse,
                            "conv_status"};
  ASSERT_TRUE(manager()->activities().contains(key));
  EXPECT_EQ(manager()->activities().at(key).state,
            GlicActivityState::kInProgress);

  // Explicit `kNeedsAttention` (e.g., pre-task plan confirmation card) sets
  // kNeedsAttention and triggers the Needs Attention nudge.
  auto needs_attention = mojom::ConversationStatus::NewNeedsAttention(
      mojom::ConversationNeedsAttention::New(
          mojom::ConversationAttentionReason::kConfirmation));
  manager()->OnInstanceConversationStatusChanged(instance, *needs_attention);
  EXPECT_EQ(manager()->activities().at(key).state,
            GlicActivityState::kNeedsAttention);
  EXPECT_EQ(manager()->GetCurrentActivityNudgeState().text,
            GlicActivityNudgeState::Text::kNeedsAttention);
  EXPECT_EQ(manager()->GetNumUnseenActivities(), 1u);

  // Subsequent legacy metrics `OnInstanceResponseStopped` is ignored once the
  // instance uses explicit `ConversationStatus`, so it never flashes or
  // overwrites `kNeedsAttention` with `kCompleted`.
  manager()->OnInstanceResponseStopped(instance,
                                       mojom::ResponseStopCause::kUnknown);
  EXPECT_EQ(manager()->activities().at(key).state,
            GlicActivityState::kNeedsAttention);
  EXPECT_EQ(manager()->GetCurrentActivityNudgeState().text,
            GlicActivityNudgeState::Text::kNeedsAttention);

  // Local dismissal (e.g., "Make changes") sends `kIdle`, clearing attention.
  auto idle = mojom::ConversationStatus::NewIdle(std::monostate{});
  manager()->OnInstanceConversationStatusChanged(instance, *idle);
  EXPECT_EQ(manager()->activities().at(key).state, GlicActivityState::kIdle);
  EXPECT_TRUE(manager()->activities().at(key).has_been_seen);
  EXPECT_EQ(manager()->GetNumUnseenActivities(), 0u);
  EXPECT_EQ(manager()->GetCurrentActivityNudgeState().text,
            GlicActivityNudgeState::Text::kDefault);

  // `kResponseReady` and `kError` map cleanly to `kCompleted` and `kFailed`.
  auto ready = mojom::ConversationStatus::NewResponseReady(std::monostate{});
  manager()->OnInstanceConversationStatusChanged(instance, *ready);
  EXPECT_EQ(manager()->activities().at(key).state,
            GlicActivityState::kCompleted);
  EXPECT_EQ(manager()->GetCurrentActivityNudgeState().text,
            GlicActivityNudgeState::Text::kResponseReady);

  auto error = mojom::ConversationStatus::NewError(std::monostate{});
  manager()->OnInstanceConversationStatusChanged(instance, *error);
  EXPECT_EQ(manager()->activities().at(key).state, GlicActivityState::kFailed);
}

TEST_F(GlicUnifiedActivityManagerTest,
       SyncActiveActorTaskSkipsTaskWithoutActivityUi) {
  testing::NiceMock<MockGlicInstance> instance;
  const InstanceId instance_id("inst_hidden");
  ON_CALL(instance, id()).WillByDefault(testing::ReturnRef(instance_id));
  ON_CALL(instance, conversation_id())
      .WillByDefault(testing::Return("conv_hidden"));
  ON_CALL(instance, conversation_title())
      .WillByDefault(testing::Return("Hidden Task Chat"));
  ON_CALL(instance, IsShowing()).WillByDefault(testing::Return(false));

  manager()->OnInstanceConversationRegistered(instance);
  manager()->OnInstanceResponseStarted(instance);

  const actor::TaskSourceInfo source_info(
      actor::TaskSourceInfo::Client::kGlic,
      actor::TaskSourceInfo::Conversation{
          actor::TaskSourceInfo::Conversation::Provider::kGemini,
          "conv_hidden"});
  actor::FakeActorFlowDelegate hidden_flow_delegate(
      {.show_in_task_activity_ui = false});
  actor::ActorTaskOptions hidden_options;
  hidden_options.flow_delegate = hidden_flow_delegate.GetWeakPtr();
  TaskId hidden_task_id = actor_service()->CreateTaskForTesting(
      source_info, std::move(hidden_options));
  actor_service()
      ->GetTask(hidden_task_id)
      ->Interrupt(
          /*retain_user_control=*/false,
          actor::ActorTask::InterruptReason::kWaitingUserConfirmation);

  manager()->OnInstanceResponseStopped(instance,
                                       mojom::ResponseStopCause::kUnknown);

  const GlicActivityKey key{GlicActivityType::kConversationResponse,
                            "conv_hidden"};
  ASSERT_TRUE(manager()->activities().contains(key));
  EXPECT_FALSE(manager()->activities().at(key).has_actor_task());
}

TEST_F(GlicUnifiedActivityManagerTest,
       SyncActiveActorTaskFindsOlderVisibleTaskWhenNewerTaskIsHidden) {
  testing::NiceMock<MockGlicInstance> instance;
  const InstanceId instance_id("inst_mixed");
  ON_CALL(instance, id()).WillByDefault(testing::ReturnRef(instance_id));
  ON_CALL(instance, conversation_id())
      .WillByDefault(testing::Return("conv_mixed"));
  ON_CALL(instance, conversation_title())
      .WillByDefault(testing::Return("Mixed Task Chat"));
  ON_CALL(instance, IsShowing()).WillByDefault(testing::Return(false));

  manager()->OnInstanceConversationRegistered(instance);
  manager()->OnInstanceResponseStarted(instance);

  const actor::TaskSourceInfo source_info(
      actor::TaskSourceInfo::Client::kGlic,
      actor::TaskSourceInfo::Conversation{
          actor::TaskSourceInfo::Conversation::Provider::kGemini,
          "conv_mixed"});
  TaskId visible_task_id = actor_service()->CreateTaskForTesting(source_info);
  actor_service()
      ->GetTask(visible_task_id)
      ->Interrupt(
          /*retain_user_control=*/false,
          actor::ActorTask::InterruptReason::kWaitingUserConfirmation);
  actor::FakeActorFlowDelegate hidden_flow_delegate(
      {.show_in_task_activity_ui = false});
  actor::ActorTaskOptions hidden_options;
  hidden_options.flow_delegate = hidden_flow_delegate.GetWeakPtr();
  TaskId hidden_task_id = actor_service()->CreateTaskForTesting(
      source_info, std::move(hidden_options));
  actor_service()
      ->GetTask(hidden_task_id)
      ->SetState(actor::ActorTask::State::kActing);

  manager()->OnInstanceResponseStopped(instance,
                                       mojom::ResponseStopCause::kUnknown);

  const GlicActivityKey key{GlicActivityType::kConversationResponse,
                            "conv_mixed"};
  ASSERT_TRUE(manager()->activities().contains(key));
  EXPECT_EQ(manager()->activities().at(key).task_id, visible_task_id);
}

namespace {

// Sets up `instance` as a hidden instance with a registered conversation.
void SetUpHiddenConversationInstance(
    testing::NiceMock<MockGlicInstance>& instance,
    const InstanceId& instance_id,
    std::optional<std::string>& conversation_id) {
  ON_CALL(instance, id()).WillByDefault(testing::ReturnRef(instance_id));
  ON_CALL(instance, conversation_id()).WillByDefault([&conversation_id]() {
    return conversation_id;
  });
  ON_CALL(instance, conversation_title())
      .WillByDefault(testing::Return("Chat"));
  ON_CALL(instance, IsShowing()).WillByDefault(testing::Return(false));
}

// Consumer Gemini keeps creating rows from conversation registration and the
// legacy response callbacks.
TEST_F(GlicActivityManagerTest,
       RegistrationAndLegacyResponseCallbacksCreateRowsForGemini) {
  testing::NiceMock<MockGlicInstance> instance;
  const InstanceId instance_id("inst_gemini");
  std::optional<std::string> conversation_id = "conv_gemini";
  SetUpHiddenConversationInstance(instance, instance_id, conversation_id);
  const GlicActivityKey key{GlicActivityType::kConversationResponse,
                            "conv_gemini"};

  manager()->OnInstanceConversationRegistered(instance);
  ASSERT_TRUE(manager()->activities().contains(key));
  EXPECT_EQ(manager()->activities().at(key).state, GlicActivityState::kIdle);

  manager()->OnInstanceResponseStarted(instance);
  EXPECT_EQ(manager()->activities().at(key).state,
            GlicActivityState::kInProgress);

  manager()->OnInstanceResponseStopped(instance,
                                       mojom::ResponseStopCause::kUnknown);
  EXPECT_EQ(manager()->activities().at(key).state,
            GlicActivityState::kCompleted);
}

class GlicActivityManagerGeicTest : public GlicActivityManagerTest {
 public:
  GlicActivityManagerGeicTest()
      : GlicActivityManagerTest({{features::kGeicActivityHub, {}}}) {}

 private:
  ScopedGlicProviderOverride provider_override_{
      GlicProvider::kGeminiEnterprise};
};

// A Gemini Enterprise web client that never reports an explicit status (e.g.
// Classic Gemini Enterprise) creates no rows.
TEST_F(GlicActivityManagerGeicTest,
       RegistrationAndLegacyResponseCallbacksCreateNoRows) {
  testing::NiceMock<MockGlicInstance> instance;
  const InstanceId instance_id("inst_classic");
  std::optional<std::string> conversation_id = "conv_classic";
  SetUpHiddenConversationInstance(instance, instance_id, conversation_id);

  manager()->OnInstanceConversationRegistered(instance);
  EXPECT_TRUE(manager()->activities().empty());

  manager()->OnInstanceResponseStarted(instance);
  EXPECT_TRUE(manager()->activities().empty());

  manager()->OnInstanceResponseStopped(instance,
                                       mojom::ResponseStopCause::kUnknown);
  manager()->OnInstanceResponseStopped(instance,
                                       mojom::ResponseStopCause::kOther);
  EXPECT_TRUE(manager()->activities().empty());
  EXPECT_FALSE(manager()->HasUnseenOrInProgressActivities());
  EXPECT_EQ(manager()->GetCurrentActivityNudgeState().text,
            GlicActivityNudgeState::Text::kDefault);
}

// An explicit status opts the instance into rows, and the legacy callbacks
// stay ignored afterwards.
TEST_F(GlicActivityManagerGeicTest, ExplicitStatusCreatesRow) {
  testing::NiceMock<MockGlicInstance> instance;
  const InstanceId instance_id("inst_agent");
  std::optional<std::string> conversation_id = "conv_agent";
  SetUpHiddenConversationInstance(instance, instance_id, conversation_id);
  const GlicActivityKey key{GlicActivityType::kConversationResponse,
                            "conv_agent"};

  manager()->OnInstanceConversationRegistered(instance);
  ASSERT_TRUE(manager()->activities().empty());

  manager()->OnInstanceConversationStatusChanged(
      instance, *mojom::ConversationStatus::NewResponding(std::monostate{}));
  ASSERT_EQ(manager()->activities().size(), 1u);
  EXPECT_EQ(manager()->activities().at(key).state,
            GlicActivityState::kInProgress);

  manager()->OnInstanceResponseStopped(instance,
                                       mojom::ResponseStopCause::kUnknown);
  EXPECT_EQ(manager()->activities().at(key).state,
            GlicActivityState::kInProgress);

  manager()->OnInstanceConversationStatusChanged(
      instance, *mojom::ConversationStatus::NewNeedsAttention(
                    mojom::ConversationNeedsAttention::New(
                        mojom::ConversationAttentionReason::kConfirmation)));
  EXPECT_EQ(manager()->activities().at(key).state,
            GlicActivityState::kNeedsAttention);
}

// A status reported before the conversation ID is registered creates the row
// on registration.
TEST_F(GlicActivityManagerGeicTest,
       ExplicitStatusBeforeRegistrationCreatesRowOnRegistration) {
  testing::NiceMock<MockGlicInstance> instance;
  const InstanceId instance_id("inst_agent");
  std::optional<std::string> conversation_id;
  SetUpHiddenConversationInstance(instance, instance_id, conversation_id);
  const GlicActivityKey key{GlicActivityType::kConversationResponse,
                            "conv_agent"};

  manager()->OnInstanceConversationStatusChanged(
      instance, *mojom::ConversationStatus::NewIdle(std::monostate{}));
  EXPECT_TRUE(manager()->activities().empty());

  conversation_id = "conv_agent";
  manager()->OnInstanceConversationRegistered(instance);
  ASSERT_TRUE(manager()->activities().contains(key));
  EXPECT_EQ(manager()->activities().at(key).state, GlicActivityState::kIdle);
}

}  // namespace

}  // namespace glic
