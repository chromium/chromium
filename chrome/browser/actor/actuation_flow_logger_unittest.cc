// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/actor/actuation_flow_logger.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>

#include "base/check.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "chrome/browser/actor/actuation_flow_test_util.h"
#include "components/actor/core/task_id.h"
#include "components/actor/core/task_source_info.h"
#include "components/actor/public/mojom/actor_types.mojom.h"
#include "components/actor/transport/proto/actuation_transport.pb.h"
#include "components/browser_actuator/public/features.h"
#include "components/browser_actuator/public/proto/browser_actuator_flow.pb.h"
#include "components/browser_actuator/public/proto/logging_service.pb.h"
#include "components/optimization_guide/proto/features/actions_data.pb.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

#if BUILDFLAG(IS_ANDROID)
#include "base/android/device_info.h"
#endif

namespace actor {
namespace {

using Step = browser_actuator::BrowserActuatorFlow::Step;
using ActuationTurnMetadata = Step::ActuationTurnMetadata;
using FailureDetails = ActuationFlowLogger::FailureDetails;
using FailureReason = ActuationTurnMetadata::FailureReason;
using optimization_guide::proto::Action;
using optimization_guide::proto::ActionsResult;
using LatencyStep = ActionsResult::LatencyInformation::LatencyStep;
using optimization_guide::proto::TabObservation;
using testing::AllOf;
using testing::ElementsAre;

TaskSourceInfo BrowserActuatorSource() {
  return TaskSourceInfo(TaskSourceInfo::Client::kBrowserActuator, std::nullopt);
}

base::Time TimestampToTime(const google::protobuf::Timestamp& timestamp) {
  return base::Time::UnixEpoch() + base::Seconds(timestamp.seconds()) +
         base::Nanoseconds(timestamp.nanos());
}

ActionsResult MakeActionsResult(mojom::ActionResultCode code) {
  ActionsResult result;
  result.set_action_result(static_cast<int32_t>(code));
  return result;
}

// Appends a latency step that spans [`start_ms`, `stop_ms`] and returns it so
// that the caller can set its kind.
LatencyStep* AddLatencyStep(ActionsResult& result,
                            int64_t start_ms,
                            int64_t stop_ms) {
  LatencyStep* step = result.mutable_latency_information()->add_latency_steps();
  step->set_latency_start_ms(start_ms);
  step->set_latency_stop_ms(stop_ms);
  return step;
}

// Returns an OK result with one tab observation of `tab_result`.
ActionsResult MakeTabObservationResult(
    TabObservation::TabObservationResult tab_result) {
  ActionsResult result = MakeActionsResult(mojom::ActionResultCode::kOk);
  result.add_tabs()->set_result(tab_result);
  return result;
}

proto::ObservationConfig MakeObservationConfig(
    proto::ObservationConfig::ObservationLevel level) {
  proto::ObservationConfig config;
  config.set_level(level);
  return config;
}

std::optional<FailureReason> ClassifyReason(
    const ActionsResult& result,
    const proto::ObservationConfig* config = nullptr) {
  std::optional<FailureDetails> failure =
      ActuationFlowLogger::ClassifyActionsResultFailure(result, config);
  return failure ? std::make_optional(failure->reason) : std::nullopt;
}

class ActuationFlowLoggerTest : public testing::Test {
 protected:
  std::unique_ptr<ActuationFlowLogger> CreateLogger(
      std::string_view session_id = "session-1",
      std::optional<TaskId> task_id = TaskId(7)) {
    auto logger = ActuationFlowLogger::MaybeCreate(
        BrowserActuatorSource(), session_id, task_id, recorder_.GetSink());
    CHECK(logger);
    return logger;
  }

  void FastForwardMs(int64_t ms) {
    task_environment_.FastForwardBy(base::Milliseconds(ms));
  }

  base::test::ScopedFeatureList feature_list_{
      browser_actuator::kBrowserActuatorFlowLogging};
  base::test::SingleThreadTaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  FlowRecorder recorder_;
};

TEST_F(ActuationFlowLoggerTest, MaybeCreateReturnsNullWhenFeatureDisabled) {
  base::test::ScopedFeatureList disabled_features;
  disabled_features.InitAndDisableFeature(
      browser_actuator::kBrowserActuatorFlowLogging);

  EXPECT_EQ(
      ActuationFlowLogger::MaybeCreate(BrowserActuatorSource(), "session-1",
                                       TaskId(1), recorder_.GetSink()),
      nullptr);
}

TEST_F(ActuationFlowLoggerTest, MaybeCreateRejectsNonBrowserActuatorClients) {
  for (TaskSourceInfo::Client client : {
           TaskSourceInfo::Client::kUnknown,
           TaskSourceInfo::Client::kTest,
           TaskSourceInfo::Client::kExperimentalActor,
           TaskSourceInfo::Client::kGlic,
           TaskSourceInfo::Client::kContextualTasks,
           TaskSourceInfo::Client::kTtc,
       }) {
    EXPECT_EQ(ActuationFlowLogger::MaybeCreate(
                  TaskSourceInfo(client, std::nullopt), "session-1", TaskId(1),
                  recorder_.GetSink()),
              nullptr);
  }
}

TEST_F(ActuationFlowLoggerTest, MaybeCreateRejectsEmptySessionIdOrNullSink) {
  EXPECT_EQ(ActuationFlowLogger::MaybeCreate(BrowserActuatorSource(), "",
                                             TaskId(1), recorder_.GetSink()),
            nullptr);
  EXPECT_EQ(ActuationFlowLogger::MaybeCreate(BrowserActuatorSource(),
                                             "session-1", TaskId(1),
                                             ActuationFlowLogger::FlowSink()),
            nullptr);
}

TEST_F(ActuationFlowLoggerTest,
       FlushSendsFlowWithPlatformStartWalltimeAndTimeOffset) {
  auto logger = CreateLogger("session-abc", TaskId(42));
  const base::Time flow_start = base::Time::Now();

  logger->LogCreateTask();
  EXPECT_TRUE(recorder_.batches().empty());

  FastForwardMs(50);
  logger->Flush();
  // A second flush without an open flow is a no-op.
  logger->Flush();

  ASSERT_EQ(recorder_.batches().size(), 1u);
  const FlowRecorder::Batch& batch = recorder_.batches()[0];
  EXPECT_EQ(batch.session_id, "session-abc");
  EXPECT_EQ(batch.task_id, 42);
  EXPECT_EQ(batch.client,
            browser_actuator::BROWSER_ACTUATOR_CLIENT_UNSPECIFIED);
  ASSERT_EQ(batch.flows.size(), 1u);
#if BUILDFLAG(IS_ANDROID)
  EXPECT_EQ(
      batch.flows[0].platform(),
      base::android::device_info::is_desktop()
          ? browser_actuator::BrowserActuatorFlow::PLATFORM_ANDROID_DESKTOP
          : browser_actuator::BrowserActuatorFlow::PLATFORM_ANDROID);
#else
  EXPECT_EQ(batch.flows[0].platform(),
            browser_actuator::BrowserActuatorFlow::PLATFORM_DESKTOP);
#endif
  ASSERT_TRUE(batch.flows[0].has_start_walltime());
  EXPECT_EQ(TimestampToTime(batch.flows[0].start_walltime()), flow_start);
  EXPECT_THAT(batch.flows[0].steps(),
              ElementsAre(AllOf(HasType(Step::ACTUATION_TURN_FLOW_START),
                                HasTimeOffsetMs(0))));
}

TEST_F(ActuationFlowLoggerTest, LogCreateTaskFlushesOpenFlowAndStartsNewFlow) {
  auto logger = CreateLogger();
  const base::Time flow0_start = base::Time::Now();

  logger->LogCreateTask();
  FastForwardMs(150);
  logger->LogCreateTask();
  ASSERT_EQ(recorder_.batches().size(), 1u);

  logger->Flush();
  ASSERT_EQ(recorder_.batches().size(), 2u);
  EXPECT_EQ(TimestampToTime(recorder_.flow(0).start_walltime()), flow0_start);
  EXPECT_EQ(TimestampToTime(recorder_.flow(1).start_walltime()),
            flow0_start + base::Milliseconds(150));
  for (size_t i = 0; i < recorder_.batches().size(); ++i) {
    EXPECT_THAT(recorder_.flow(i).steps(),
                ElementsAre(AllOf(HasType(Step::ACTUATION_TURN_FLOW_START),
                                  HasTimeOffsetMs(0))));
  }
}

TEST_F(ActuationFlowLoggerTest,
       PauseResumeAndCompleteLifecycleLocksOutAfterEnd) {
  auto logger = CreateLogger("session-abc", TaskId(42));
  const base::Time flow0_start = base::Time::Now();

  logger->LogCreateTask(/*turn_index=*/0);
  EXPECT_TRUE(recorder_.batches().empty());

  FastForwardMs(50);
  logger->LogActuationPaused();

  ASSERT_EQ(recorder_.batches().size(), 1u);
  const FlowRecorder::Batch& batch = recorder_.batches()[0];
  EXPECT_EQ(batch.session_id, "session-abc");
  EXPECT_EQ(batch.task_id, 42);
  EXPECT_EQ(batch.client,
            browser_actuator::BROWSER_ACTUATOR_CLIENT_UNSPECIFIED);
  ASSERT_EQ(batch.flows.size(), 1u);
#if BUILDFLAG(IS_ANDROID)
  EXPECT_EQ(
      batch.flows[0].platform(),
      base::android::device_info::is_desktop()
          ? browser_actuator::BrowserActuatorFlow::PLATFORM_ANDROID_DESKTOP
          : browser_actuator::BrowserActuatorFlow::PLATFORM_ANDROID);
#else
  EXPECT_EQ(batch.flows[0].platform(),
            browser_actuator::BrowserActuatorFlow::PLATFORM_DESKTOP);
#endif
  ASSERT_TRUE(batch.flows[0].has_start_walltime());
  EXPECT_EQ(TimestampToTime(batch.flows[0].start_walltime()), flow0_start);
  EXPECT_THAT(
      batch.flows[0].steps(),
      ElementsAre(
          AllOf(HasType(Step::ACTUATION_TURN_FLOW_START), HasTimeOffsetMs(0),
                HasTaskStepIndex(1), HasTurnIndex(0)),
          AllOf(HasType(Step::ACTUATION_TURN_TASK_PAUSED_BY_USER),
                HasTimeOffsetMs(50), HasTaskStepIndex(1), HasTurnIndex(0))));

  // Resume opens step 2, which stays open until an end step arrives.
  FastForwardMs(100);
  logger->LogActuationResumed();
  EXPECT_EQ(recorder_.batches().size(), 1u);

  // Advance by more than 1000ms to cover non-zero seconds in PopulateDuration.
  FastForwardMs(1250);
  EXPECT_EQ(logger->LogTaskCompleted(), 2);
  EXPECT_TRUE(logger->has_ended());

  ASSERT_EQ(recorder_.batches().size(), 2u);
  ASSERT_TRUE(recorder_.flow(1).has_start_walltime());
  EXPECT_EQ(TimestampToTime(recorder_.flow(1).start_walltime()),
            flow0_start + base::Milliseconds(150));
  EXPECT_THAT(
      recorder_.flow(1).steps(),
      ElementsAre(
          AllOf(HasType(Step::ACTUATION_TURN_FLOW_START), HasTimeOffsetMs(0),
                HasTaskStepIndex(2), HasTurnIndex(0)),
          AllOf(HasType(Step::ACTUATION_TURN_TASK_RESUMED_BY_USER),
                HasTimeOffsetMs(0), HasTaskStepIndex(2), HasTurnIndex(0)),
          AllOf(HasType(Step::ACTUATION_TURN_TASK_COMPLETED_RESPONSE_RECEIVED),
                HasTimeOffsetMs(1250), HasTaskStepIndex(2), HasTurnIndex(0))));
  EXPECT_EQ(recorder_.flow(1).steps(2).time_offset().seconds(), 1);
  EXPECT_EQ(recorder_.flow(1).steps(2).time_offset().nanos(), 250'000'000);

  // The task has ended, so every later call is ignored.
  EXPECT_EQ(logger->LogTaskCompleted(), std::nullopt);
  EXPECT_EQ(
      logger->LogTaskStoppedByUser(ActuationTurnMetadata::USER_STOP_BUTTON),
      std::nullopt);
  EXPECT_EQ(
      logger->LogActuationFailed(ActuationTurnMetadata::CREATE_TASK_FAILED),
      std::nullopt);
  logger->LogActuationPaused();
  logger->LogActuationResumed();
  logger->LogCreateTask(/*turn_index=*/1);
  logger->Flush();
  EXPECT_EQ(recorder_.batches().size(), 2u);
}

#if BUILDFLAG(IS_ANDROID)
TEST_F(ActuationFlowLoggerTest, PlatformReflectsAndroidDesktopMode) {
  base::ScopedClosureRunner reset_is_desktop(base::BindOnce(
      &base::android::device_info::reset_is_desktop_for_testing));
  base::android::device_info::set_is_desktop_for_testing(false);
  {
    auto logger = CreateLogger("session-mobile", TaskId(1));
    logger->LogCreateTask();
    logger->Flush();
  }
  base::android::device_info::set_is_desktop_for_testing(true);
  {
    auto logger = CreateLogger("session-desktop", TaskId(2));
    logger->LogCreateTask();
    logger->Flush();
  }

  ASSERT_EQ(recorder_.batches().size(), 2u);
  EXPECT_EQ(recorder_.flow(0).platform(),
            browser_actuator::BrowserActuatorFlow::PLATFORM_ANDROID);
  EXPECT_EQ(recorder_.flow(1).platform(),
            browser_actuator::BrowserActuatorFlow::PLATFORM_ANDROID_DESKTOP);
}
#endif

TEST_F(ActuationFlowLoggerTest, LocksOutAfterUserStop) {
  auto logger = CreateLogger();
  logger->LogCreateTask(/*turn_index=*/0);

  EXPECT_EQ(
      logger->LogTaskStoppedByUser(ActuationTurnMetadata::USER_STOP_BUTTON), 1);
  EXPECT_TRUE(logger->has_ended());
  ASSERT_EQ(recorder_.batches().size(), 1u);

  EXPECT_EQ(logger->LogTaskCompleted(), std::nullopt);
  EXPECT_EQ(
      logger->LogTaskStoppedByUser(ActuationTurnMetadata::USER_STOP_BUTTON),
      std::nullopt);
  EXPECT_EQ(
      logger->LogActuationFailed(ActuationTurnMetadata::CREATE_TASK_FAILED),
      std::nullopt);
  logger->LogActuationPaused();
  logger->LogActuationResumed();
  logger->LogCreateTask(/*turn_index=*/1);
  logger->Flush();
  EXPECT_EQ(recorder_.batches().size(), 1u);
}

TEST_F(ActuationFlowLoggerTest, LocksOutAfterActuationFailed) {
  auto logger = CreateLogger();
  logger->LogCreateTask(/*turn_index=*/0);

  EXPECT_EQ(
      logger->LogActuationFailed(ActuationTurnMetadata::CREATE_TASK_FAILED), 1);
  EXPECT_TRUE(logger->has_ended());
  ASSERT_EQ(recorder_.batches().size(), 1u);

  EXPECT_EQ(logger->LogTaskCompleted(), std::nullopt);
  EXPECT_EQ(
      logger->LogTaskStoppedByUser(ActuationTurnMetadata::USER_STOP_BUTTON),
      std::nullopt);
  EXPECT_EQ(
      logger->LogActuationFailed(ActuationTurnMetadata::CREATE_TASK_FAILED),
      std::nullopt);
  logger->LogActuationPaused();
  logger->LogActuationResumed();
  logger->LogCreateTask(/*turn_index=*/1);
  logger->Flush();
  EXPECT_EQ(recorder_.batches().size(), 1u);
}

TEST_F(ActuationFlowLoggerTest, ExplicitFlushClosesFlowAndAdvancesStepIndex) {
  auto logger = CreateLogger();
  logger->LogCreateTask(/*turn_index=*/0);
  logger->Flush();
  // Second flush on an empty flow is a no-op.
  logger->Flush();

  ASSERT_EQ(recorder_.batches().size(), 1u);
  EXPECT_THAT(recorder_.flow(0).steps(),
              ElementsAre(AllOf(HasType(Step::ACTUATION_TURN_FLOW_START),
                                HasTaskStepIndex(1), HasTurnIndex(0))));

  // A subsequent FLOW_START on the same turn must open step 2, not reuse 1.
  FastForwardMs(25);
  logger->LogCreateTask(/*turn_index=*/0);
  FastForwardMs(35);
  EXPECT_EQ(logger->LogTaskCompleted(), 2);

  ASSERT_EQ(recorder_.batches().size(), 2u);
  EXPECT_THAT(
      recorder_.flow(1).steps(),
      ElementsAre(
          AllOf(HasType(Step::ACTUATION_TURN_FLOW_START), HasTimeOffsetMs(0),
                HasTaskStepIndex(2), HasTurnIndex(0)),
          AllOf(HasType(Step::ACTUATION_TURN_TASK_COMPLETED_RESPONSE_RECEIVED),
                HasTimeOffsetMs(35), HasTaskStepIndex(2), HasTurnIndex(0))));
}

TEST_F(ActuationFlowLoggerTest, TaskEndAfterPauseEmitsTerminalStepAndLocksOut) {
  auto logger = CreateLogger();
  logger->LogCreateTask(/*turn_index=*/0);
  FastForwardMs(20);
  logger->LogActuationPaused();
  ASSERT_EQ(recorder_.batches().size(), 1u);

  FastForwardMs(40);
  EXPECT_EQ(
      logger->LogTaskStoppedByUser(ActuationTurnMetadata::USER_STOP_BUTTON), 1);
  EXPECT_TRUE(logger->has_ended());
  ASSERT_EQ(recorder_.batches().size(), 2u);
  EXPECT_THAT(
      recorder_.flow(1).steps(),
      ElementsAre(
          AllOf(HasType(Step::ACTUATION_TURN_TASK_STOPPED_BY_USER),
                HasTimeOffsetMs(0), HasTaskStepIndex(1), HasTurnIndex(0),
                HasTaskDisposition(ActuationTurnMetadata::USER_STOP_BUTTON))));

  EXPECT_EQ(logger->LogTaskCompleted(), std::nullopt);
  EXPECT_EQ(recorder_.batches().size(), 2u);
}

TEST_F(ActuationFlowLoggerTest,
       FailureAfterPauseEmitsStandaloneTerminalStepWithClosedFlowIndex) {
  auto logger = CreateLogger();
  logger->LogCreateTask(/*turn_index=*/0);
  FastForwardMs(20);
  logger->LogActuationPaused();
  ASSERT_EQ(recorder_.batches().size(), 1u);

  FastForwardMs(40);
  EXPECT_EQ(
      logger->LogActuationFailed(ActuationTurnMetadata::PERFORM_ACTIONS_FAILED),
      1);
  EXPECT_TRUE(logger->has_ended());
  ASSERT_EQ(recorder_.batches().size(), 2u);
  EXPECT_THAT(
      recorder_.flow(1).steps(),
      ElementsAre(AllOf(
          HasType(Step::ACTUATION_TURN_FAILED), HasTimeOffsetMs(0),
          HasTaskStepIndex(1), HasTurnIndex(0),
          HasFailureReason(ActuationTurnMetadata::PERFORM_ACTIONS_FAILED))));
}

TEST_F(ActuationFlowLoggerTest, UnturnedFlowStartsDoNotMerge) {
  auto logger = CreateLogger();

  logger->LogCreateTask(std::nullopt);
  EXPECT_TRUE(recorder_.batches().empty());

  FastForwardMs(30);
  logger->LogCreateTask(std::nullopt);
  ASSERT_EQ(recorder_.batches().size(), 1u);
  EXPECT_THAT(recorder_.flow(0).steps(),
              ElementsAre(AllOf(HasType(Step::ACTUATION_TURN_FLOW_START),
                                HasTaskStepIndex(1))));

  FastForwardMs(10);
  EXPECT_EQ(logger->LogTaskCompleted(), 2);
  ASSERT_EQ(recorder_.batches().size(), 2u);
  EXPECT_THAT(
      recorder_.flow(1).steps(),
      ElementsAre(
          AllOf(HasType(Step::ACTUATION_TURN_FLOW_START), HasTimeOffsetMs(0),
                HasTaskStepIndex(2)),
          AllOf(HasType(Step::ACTUATION_TURN_TASK_COMPLETED_RESPONSE_RECEIVED),
                HasTimeOffsetMs(10), HasTaskStepIndex(2))));
}

TEST_F(ActuationFlowLoggerTest,
       SameTurnFlowStartContinuesFlowAndDifferentTurnFlushesPrevious) {
  auto logger = CreateLogger();

  logger->LogCreateTask(/*turn_index=*/0);
  FastForwardMs(30);
  logger->LogCreateTask(/*turn_index=*/0);
  EXPECT_TRUE(recorder_.batches().empty());

  FastForwardMs(40);
  logger->LogCreateTask(/*turn_index=*/1);
  ASSERT_EQ(recorder_.batches().size(), 1u);
  EXPECT_THAT(
      recorder_.flow(0).steps(),
      ElementsAre(
          AllOf(HasTimeOffsetMs(0), HasTaskStepIndex(1), HasTurnIndex(0)),
          AllOf(HasTimeOffsetMs(30), HasTaskStepIndex(1), HasTurnIndex(0))));

  EXPECT_EQ(
      logger->LogTaskStoppedByUser(ActuationTurnMetadata::USER_STOP_BUTTON), 2);
  ASSERT_EQ(recorder_.batches().size(), 2u);
  EXPECT_THAT(
      recorder_.flow(1).steps(),
      ElementsAre(
          AllOf(HasTaskStepIndex(2), HasTurnIndex(1)),
          AllOf(HasType(Step::ACTUATION_TURN_TASK_STOPPED_BY_USER),
                HasTaskDisposition(ActuationTurnMetadata::USER_STOP_BUTTON))));
}

TEST_F(ActuationFlowLoggerTest, ResumeWhileFlowIsOpenIsIgnored) {
  auto logger = CreateLogger();

  logger->LogCreateTask(/*turn_index=*/0);
  FastForwardMs(30);
  logger->LogActuationResumed();
  EXPECT_TRUE(recorder_.batches().empty());

  FastForwardMs(20);
  EXPECT_EQ(logger->LogTaskCompleted(), 1);
  ASSERT_EQ(recorder_.batches().size(), 1u);
  EXPECT_THAT(
      recorder_.flow(0).steps(),
      ElementsAre(
          AllOf(HasType(Step::ACTUATION_TURN_FLOW_START), HasTimeOffsetMs(0),
                HasTaskStepIndex(1), HasTurnIndex(0)),
          AllOf(HasType(Step::ACTUATION_TURN_TASK_COMPLETED_RESPONSE_RECEIVED),
                HasTimeOffsetMs(50), HasTaskStepIndex(1), HasTurnIndex(0))));
}

TEST_F(ActuationFlowLoggerTest,
       SameTurnFlowStartAfterResumeFlushesResumeFlowAndStartsNewStep) {
  auto logger = CreateLogger();

  logger->LogCreateTask(/*turn_index=*/0);
  FastForwardMs(20);
  logger->LogActuationPaused();
  ASSERT_EQ(recorder_.batches().size(), 1u);

  FastForwardMs(30);
  logger->LogActuationResumed();
  EXPECT_EQ(recorder_.batches().size(), 1u);

  // A FLOW_START for the same turn does not continue the resume flow.
  FastForwardMs(40);
  logger->LogCreateTask(/*turn_index=*/0);
  ASSERT_EQ(recorder_.batches().size(), 2u);
  EXPECT_THAT(
      recorder_.flow(1).steps(),
      ElementsAre(AllOf(HasType(Step::ACTUATION_TURN_FLOW_START),
                        HasTaskStepIndex(2), HasTurnIndex(0)),
                  AllOf(HasType(Step::ACTUATION_TURN_TASK_RESUMED_BY_USER),
                        HasTaskStepIndex(2), HasTurnIndex(0))));

  FastForwardMs(10);
  EXPECT_EQ(logger->LogTaskCompleted(), 3);
  ASSERT_EQ(recorder_.batches().size(), 3u);
  EXPECT_THAT(
      recorder_.flow(2).steps(),
      ElementsAre(
          AllOf(HasType(Step::ACTUATION_TURN_FLOW_START), HasTimeOffsetMs(0),
                HasTaskStepIndex(3), HasTurnIndex(0)),
          AllOf(HasType(Step::ACTUATION_TURN_TASK_COMPLETED_RESPONSE_RECEIVED),
                HasTimeOffsetMs(10), HasTaskStepIndex(3), HasTurnIndex(0))));
}

TEST_F(ActuationFlowLoggerTest, FailedStepFormatsDefaultFailureCode) {
  auto logger = CreateLogger("session-fail", TaskId());
  logger->LogCreateTask(/*turn_index=*/0);

  EXPECT_EQ(
      logger->LogActuationFailed(
          ActuationTurnMetadata::PERFORM_ACTIONS_RESULT_SCREENSHOT_TIMEOUT),
      1);

  ASSERT_EQ(recorder_.batches().size(), 1u);
  EXPECT_EQ(recorder_.batches()[0].task_id, std::nullopt);
  EXPECT_THAT(
      recorder_.flow(0).steps(1),
      AllOf(
          HasType(Step::ACTUATION_TURN_FAILED),
          HasFailureReason(
              ActuationTurnMetadata::PERFORM_ACTIONS_RESULT_SCREENSHOT_TIMEOUT),
          HasFailureCode("ACT_10")));
}

TEST_F(ActuationFlowLoggerTest, FailedStepUsesExplicitFailureCode) {
  auto logger = CreateLogger("session-custom", std::nullopt);
  logger->LogCreateTask(/*turn_index=*/0);

  EXPECT_EQ(logger->LogActuationFailed(
                ActuationTurnMetadata::PERFORM_ACTIONS_FAILED,
                /*action_result_code=*/std::nullopt, "CUSTOM_ERR"),
            1);

  ASSERT_EQ(recorder_.batches().size(), 1u);
  EXPECT_EQ(recorder_.batches()[0].task_id, std::nullopt);
  EXPECT_THAT(
      recorder_.flow(0).steps(1),
      AllOf(HasFailureReason(ActuationTurnMetadata::PERFORM_ACTIONS_FAILED),
            HasFailureCode("CUSTOM_ERR")));
}

TEST_F(ActuationFlowLoggerTest, TaskEndBeforeFlowStartReturnsNullopt) {
  auto logger = CreateLogger();

  EXPECT_EQ(
      logger->LogActuationFailed(ActuationTurnMetadata::UNKNOWN_FAILURE_REASON),
      std::nullopt);

  ASSERT_EQ(recorder_.batches().size(), 1u);
  EXPECT_THAT(
      recorder_.flow(0).steps(),
      ElementsAre(
          AllOf(HasType(Step::ACTUATION_TURN_FAILED),
                HasFailureReason(ActuationTurnMetadata::UNKNOWN_FAILURE_REASON),
                HasFailureCode("UNKNOWN"), HasNoTaskStepIndex())));
}

TEST_F(ActuationFlowLoggerTest, DestructorFlushesOpenFlowOnlyWhenNonEmpty) {
  CreateLogger().reset();
  EXPECT_TRUE(recorder_.batches().empty());

  auto logger = CreateLogger();
  logger->LogCreateTask();
  EXPECT_TRUE(recorder_.batches().empty());

  logger.reset();
  ASSERT_EQ(recorder_.batches().size(), 1u);
  EXPECT_THAT(StepTypes(recorder_.flow(0)),
              ElementsAre(Step::ACTUATION_TURN_FLOW_START));
}

TEST_F(ActuationFlowLoggerTest,
       LogLatencyInfoSkipsZeroMsWaitAndOffsetsCumulativeActionIndices) {
  auto logger = CreateLogger();
  logger->LogCreateTask(/*turn_index=*/0);
  const base::TimeTicks start = base::TimeTicks::Now();

  // Batch 1: a 0 ms wait (omitted) and a click, then APC and screenshot
  // captures of tab 10.
  ActuationFlowLogger::Actions batch1;
  batch1.Add()->mutable_wait()->set_wait_time_ms(0);
  batch1.Add()->mutable_click()->set_tab_id(10);
  ActionsResult result1 = MakeActionsResult(mojom::ActionResultCode::kOk);
  AddLatencyStep(result1, 0, 1)->mutable_action()->set_action_index(0);
  AddLatencyStep(result1, 1, 2)
      ->mutable_page_stabilization()
      ->set_action_index(0);
  AddLatencyStep(result1, 10, 40)->mutable_action()->set_action_index(1);
  AddLatencyStep(result1, 40, 90)
      ->mutable_page_stabilization()
      ->set_action_index(1);
  AddLatencyStep(result1, 95, 130)
      ->mutable_annotated_page_content()
      ->set_id(10);
  AddLatencyStep(result1, 95, 160)->mutable_screenshot()->set_id(10);
  logger->LogLatencyInfo(result1, start, batch1);

  // Batch 2 continues the same turn, so its failed wait gets action index 2.
  ActuationFlowLogger::Actions batch2;
  batch2.Add()->mutable_wait()->set_wait_time_ms(500);
  ActionsResult result2 =
      MakeActionsResult(mojom::ActionResultCode::kTabWentAway);
  result2.set_index_of_failed_action(0);
  AddLatencyStep(result2, 200, 250)->mutable_action()->set_action_index(0);
  logger->LogLatencyInfo(result2, start, batch2);
  logger->Flush();

  ASSERT_EQ(recorder_.batches().size(), 1u);
  EXPECT_THAT(
      recorder_.flow(0).steps(),
      ElementsAre(
          HasType(Step::ACTUATION_TURN_FLOW_START),
          AllOf(HasType(Step::ACTUATION_TURN_ACTION_EXECUTION_START),
                HasTimeOffsetMs(10), HasActionIndex(1),
                HasActionCase(Action::kClick)),
          AllOf(HasType(Step::ACTUATION_TURN_ACTION_EXECUTION_END),
                HasTimeOffsetMs(40), HasActionIndex(1), HasNoActionCase(),
                HasNoActionResultCode()),
          AllOf(HasType(Step::ACTUATION_TURN_PAGE_STABILIZATION_START),
                HasTimeOffsetMs(40), HasActionIndex(1)),
          AllOf(HasType(Step::ACTUATION_TURN_PAGE_STABILIZATION_END),
                HasTimeOffsetMs(90), HasActionIndex(1)),
          AllOf(HasType(Step::ACTUATION_TURN_APC_CAPTURE_START),
                HasTimeOffsetMs(95), HasTabIds(ElementsAre(10))),
          AllOf(HasType(Step::ACTUATION_TURN_SCREENSHOT_CAPTURE_START),
                HasTimeOffsetMs(95), HasTabIds(ElementsAre(10))),
          AllOf(HasType(Step::ACTUATION_TURN_APC_CAPTURE_END),
                HasTimeOffsetMs(130), HasTabIds(ElementsAre(10))),
          AllOf(HasType(Step::ACTUATION_TURN_SCREENSHOT_CAPTURE_END),
                HasTimeOffsetMs(160), HasTabIds(ElementsAre(10))),
          AllOf(HasType(Step::ACTUATION_TURN_ACTION_EXECUTION_START),
                HasTimeOffsetMs(200), HasActionIndex(2),
                HasActionCase(Action::kWait)),
          AllOf(HasType(Step::ACTUATION_TURN_ACTION_EXECUTION_FAILED),
                HasTimeOffsetMs(250), HasActionIndex(2),
                HasActionResultCode(mojom::ActionResultCode::kTabWentAway))));
}

TEST_F(ActuationFlowLoggerTest,
       LogLatencyInfoHandlesEdgeCasesClampsOffsetsAndResetsAfterResume) {
  auto logger = CreateLogger();
  logger->LogCreateTask(/*turn_index=*/0);
  const base::TimeTicks flow_start = base::TimeTicks::Now();
  const ActuationFlowLogger::Actions no_actions;

  // A result without latency information logs nothing.
  logger->LogLatencyInfo(ActionsResult(), flow_start, no_actions);

  // An out-of-range action index logs no action case. A step that starts
  // before the flow gets a 0 ms offset.
  ActionsResult out_of_range;
  AddLatencyStep(out_of_range, 0, 15)->mutable_action()->set_action_index(0);
  logger->LogLatencyInfo(out_of_range, flow_start - base::Milliseconds(10),
                         no_actions);

  // A capture of two tabs logs one step pair per tab, each with its tab ID.
  ActionsResult apc_captures;
  AddLatencyStep(apc_captures, 20, 35)
      ->mutable_annotated_page_content()
      ->set_id(11);
  AddLatencyStep(apc_captures, 20, 35)
      ->mutable_annotated_page_content()
      ->set_id(22);
  logger->LogLatencyInfo(apc_captures, flow_start, no_actions);

  // Two more actions advance the turn's action count. The resume below resets
  // it, so the next turn starts again at action index 0.
  ActuationFlowLogger::Actions two_clicks;
  two_clicks.Add()->mutable_click()->set_tab_id(11);
  two_clicks.Add()->mutable_click()->set_tab_id(22);
  ActionsResult no_latency_steps;
  no_latency_steps.mutable_latency_information();
  logger->LogLatencyInfo(no_latency_steps, flow_start, two_clicks);

  logger->LogActuationPaused();
  ASSERT_EQ(recorder_.batches().size(), 1u);
  EXPECT_THAT(
      recorder_.flow(0).steps(),
      ElementsAre(HasType(Step::ACTUATION_TURN_FLOW_START),
                  AllOf(HasType(Step::ACTUATION_TURN_ACTION_EXECUTION_START),
                        HasTimeOffsetMs(0), HasNoActionCase()),
                  AllOf(HasType(Step::ACTUATION_TURN_ACTION_EXECUTION_END),
                        HasTimeOffsetMs(5)),
                  AllOf(HasType(Step::ACTUATION_TURN_APC_CAPTURE_START),
                        HasTimeOffsetMs(20), HasTabIds(ElementsAre(11))),
                  AllOf(HasType(Step::ACTUATION_TURN_APC_CAPTURE_START),
                        HasTimeOffsetMs(20), HasTabIds(ElementsAre(22))),
                  AllOf(HasType(Step::ACTUATION_TURN_APC_CAPTURE_END),
                        HasTimeOffsetMs(35), HasTabIds(ElementsAre(11))),
                  AllOf(HasType(Step::ACTUATION_TURN_APC_CAPTURE_END),
                        HasTimeOffsetMs(35), HasTabIds(ElementsAre(22))),
                  HasType(Step::ACTUATION_TURN_TASK_PAUSED_BY_USER)));

  logger->LogActuationResumed();
  const base::TimeTicks resume_start = base::TimeTicks::Now();
  ActuationFlowLogger::Actions one_click;
  one_click.Add()->mutable_click()->set_tab_id(33);
  ActionsResult after_resume;
  AddLatencyStep(after_resume, 5, 25)->mutable_action()->set_action_index(0);
  logger->LogLatencyInfo(after_resume, resume_start, one_click);
  EXPECT_EQ(logger->LogTaskCompleted(), 2);

  // Latency info after the task ends is ignored.
  logger->LogLatencyInfo(after_resume, resume_start, one_click);
  ASSERT_EQ(recorder_.batches().size(), 2u);
  EXPECT_THAT(
      recorder_.flow(1).steps(),
      ElementsAre(
          HasType(Step::ACTUATION_TURN_FLOW_START),
          HasType(Step::ACTUATION_TURN_TASK_RESUMED_BY_USER),
          AllOf(HasType(Step::ACTUATION_TURN_ACTION_EXECUTION_START),
                HasActionIndex(0), HasActionCase(Action::kClick)),
          HasType(Step::ACTUATION_TURN_ACTION_EXECUTION_END),
          HasType(Step::ACTUATION_TURN_TASK_COMPLETED_RESPONSE_RECEIVED)));
}

TEST_F(ActuationFlowLoggerTest,
       LogLatencyInfoLogsDefaultWaitActionWithUnsetWaitTimeMs) {
  auto logger = CreateLogger();
  logger->LogCreateTask(/*turn_index=*/0);
  const base::TimeTicks start = base::TimeTicks::Now();

  // WaitAction without wait_time_ms represents the default 3-second wait and
  // must not be skipped as a 0 ms wait.
  ActuationFlowLogger::Actions actions;
  actions.Add()->mutable_wait();
  ActionsResult result = MakeActionsResult(mojom::ActionResultCode::kOk);
  AddLatencyStep(result, 10, 50)->mutable_action()->set_action_index(0);
  AddLatencyStep(result, 50, 80)
      ->mutable_page_stabilization()
      ->set_action_index(0);

  logger->LogLatencyInfo(result, start, actions);
  logger->Flush();

  ASSERT_EQ(recorder_.batches().size(), 1u);
  EXPECT_THAT(
      recorder_.flow(0).steps(),
      ElementsAre(HasType(Step::ACTUATION_TURN_FLOW_START),
                  AllOf(HasType(Step::ACTUATION_TURN_ACTION_EXECUTION_START),
                        HasTimeOffsetMs(10), HasActionIndex(0),
                        HasActionCase(Action::kWait)),
                  AllOf(HasType(Step::ACTUATION_TURN_ACTION_EXECUTION_END),
                        HasTimeOffsetMs(50), HasActionIndex(0)),
                  AllOf(HasType(Step::ACTUATION_TURN_PAGE_STABILIZATION_START),
                        HasTimeOffsetMs(50), HasActionIndex(0)),
                  AllOf(HasType(Step::ACTUATION_TURN_PAGE_STABILIZATION_END),
                        HasTimeOffsetMs(80), HasActionIndex(0))));
}

TEST_F(ActuationFlowLoggerTest, LogLatencyInfoIgnoredWhilePaused) {
  auto logger = CreateLogger();
  logger->LogCreateTask(/*turn_index=*/0);
  const base::TimeTicks start = base::TimeTicks::Now();
  logger->LogActuationPaused();
  ASSERT_EQ(recorder_.batches().size(), 1u);

  ActuationFlowLogger::Actions actions;
  actions.Add()->mutable_click()->set_tab_id(10);
  ActionsResult result = MakeActionsResult(mojom::ActionResultCode::kOk);
  AddLatencyStep(result, 10, 25)->mutable_action()->set_action_index(0);
  logger->LogLatencyInfo(result, start, actions);
  EXPECT_EQ(recorder_.batches().size(), 1u);

  logger->LogActuationResumed();
  EXPECT_EQ(logger->LogTaskCompleted(), 2);
  ASSERT_EQ(recorder_.batches().size(), 2u);
  EXPECT_THAT(
      StepTypes(recorder_.flow(1)),
      ElementsAre(Step::ACTUATION_TURN_FLOW_START,
                  Step::ACTUATION_TURN_TASK_RESUMED_BY_USER,
                  Step::ACTUATION_TURN_TASK_COMPLETED_RESPONSE_RECEIVED));
}

TEST_F(ActuationFlowLoggerTest,
       LogCreateTaskSameTurnPreservesActionOffsetAndNewTurnResetsIt) {
  auto logger = CreateLogger();
  logger->LogCreateTask(/*turn_index=*/0);
  const base::TimeTicks start = base::TimeTicks::Now();

  ActuationFlowLogger::Actions batch1;
  batch1.Add()->mutable_click()->set_tab_id(10);
  batch1.Add()->mutable_click()->set_tab_id(10);
  ActionsResult result1 = MakeActionsResult(mojom::ActionResultCode::kOk);
  AddLatencyStep(result1, 5, 10)->mutable_action()->set_action_index(0);
  AddLatencyStep(result1, 10, 15)->mutable_action()->set_action_index(1);
  logger->LogLatencyInfo(result1, start, batch1);

  // Repeated LogCreateTask for the same turn continues the flow and keeps the
  // action offset from earlier batches.
  logger->LogCreateTask(/*turn_index=*/0);
  ActuationFlowLogger::Actions batch2;
  batch2.Add()->mutable_click()->set_tab_id(10);
  ActionsResult result2 = MakeActionsResult(mojom::ActionResultCode::kOk);
  AddLatencyStep(result2, 20, 30)->mutable_action()->set_action_index(0);
  logger->LogLatencyInfo(result2, start, batch2);

  // A new turn flushes the previous flow and resets action indices to 0.
  FastForwardMs(50);
  const base::TimeTicks turn1_start = base::TimeTicks::Now();
  logger->LogCreateTask(/*turn_index=*/1);
  ActuationFlowLogger::Actions batch3;
  batch3.Add()->mutable_click()->set_tab_id(10);
  ActionsResult result3 = MakeActionsResult(mojom::ActionResultCode::kOk);
  AddLatencyStep(result3, 5, 15)->mutable_action()->set_action_index(0);
  logger->LogLatencyInfo(result3, turn1_start, batch3);
  logger->Flush();

  ASSERT_EQ(recorder_.batches().size(), 2u);
  EXPECT_THAT(
      recorder_.flow(0).steps(),
      ElementsAre(AllOf(HasType(Step::ACTUATION_TURN_FLOW_START),
                        HasTaskStepIndex(1), HasTurnIndex(0)),
                  AllOf(HasType(Step::ACTUATION_TURN_ACTION_EXECUTION_START),
                        HasActionIndex(0)),
                  AllOf(HasType(Step::ACTUATION_TURN_ACTION_EXECUTION_END),
                        HasActionIndex(0)),
                  AllOf(HasType(Step::ACTUATION_TURN_ACTION_EXECUTION_START),
                        HasActionIndex(1)),
                  AllOf(HasType(Step::ACTUATION_TURN_ACTION_EXECUTION_END),
                        HasActionIndex(1)),
                  AllOf(HasType(Step::ACTUATION_TURN_FLOW_START),
                        HasTaskStepIndex(1), HasTurnIndex(0)),
                  AllOf(HasType(Step::ACTUATION_TURN_ACTION_EXECUTION_START),
                        HasActionIndex(2)),
                  AllOf(HasType(Step::ACTUATION_TURN_ACTION_EXECUTION_END),
                        HasActionIndex(2))));
  EXPECT_THAT(
      recorder_.flow(1).steps(),
      ElementsAre(
          AllOf(HasType(Step::ACTUATION_TURN_FLOW_START), HasTaskStepIndex(2),
                HasTurnIndex(1)),
          AllOf(HasType(Step::ACTUATION_TURN_ACTION_EXECUTION_START),
                HasActionIndex(0), HasTaskStepIndex(2), HasTurnIndex(1)),
          AllOf(HasType(Step::ACTUATION_TURN_ACTION_EXECUTION_END),
                HasActionIndex(0), HasTaskStepIndex(2), HasTurnIndex(1))));
}

TEST_F(ActuationFlowLoggerTest,
       LogLatencyInfoHandlesUnsetStepAndActionAndScreenshotTabLists) {
  auto logger = CreateLogger();
  logger->LogCreateTask(/*turn_index=*/0);
  const base::TimeTicks start = base::TimeTicks::Now();

  // Include STEP_NOT_SET (ignored) and an in-range ACTION_NOT_SET action.
  ActuationFlowLogger::Actions actions;
  actions.Add();
  ActionsResult result = MakeActionsResult(mojom::ActionResultCode::kOk);
  AddLatencyStep(result, 5, 10);  // STEP_NOT_SET.
  AddLatencyStep(result, 15, 25)->mutable_action()->set_action_index(0);
  // A screenshot step without a tab ID logs no tab IDs. A capture of two tabs
  // logs one step pair per tab.
  AddLatencyStep(result, 30, 40)->mutable_screenshot();
  AddLatencyStep(result, 45, 60)->mutable_screenshot()->set_id(41);
  AddLatencyStep(result, 45, 60)->mutable_screenshot()->set_id(42);
  logger->LogLatencyInfo(result, start, actions);
  logger->Flush();

  ASSERT_EQ(recorder_.batches().size(), 1u);
  EXPECT_THAT(
      recorder_.flow(0).steps(),
      ElementsAre(
          HasType(Step::ACTUATION_TURN_FLOW_START),
          AllOf(HasType(Step::ACTUATION_TURN_ACTION_EXECUTION_START),
                HasTimeOffsetMs(15), HasActionIndex(0), HasNoActionCase()),
          AllOf(HasType(Step::ACTUATION_TURN_ACTION_EXECUTION_END),
                HasTimeOffsetMs(25), HasActionIndex(0)),
          AllOf(HasType(Step::ACTUATION_TURN_SCREENSHOT_CAPTURE_START),
                HasTimeOffsetMs(30), HasTabIds(testing::IsEmpty())),
          AllOf(HasType(Step::ACTUATION_TURN_SCREENSHOT_CAPTURE_END),
                HasTimeOffsetMs(40), HasTabIds(testing::IsEmpty())),
          AllOf(HasType(Step::ACTUATION_TURN_SCREENSHOT_CAPTURE_START),
                HasTimeOffsetMs(45), HasTabIds(ElementsAre(41))),
          AllOf(HasType(Step::ACTUATION_TURN_SCREENSHOT_CAPTURE_START),
                HasTimeOffsetMs(45), HasTabIds(ElementsAre(42))),
          AllOf(HasType(Step::ACTUATION_TURN_SCREENSHOT_CAPTURE_END),
                HasTimeOffsetMs(60), HasTabIds(ElementsAre(41))),
          AllOf(HasType(Step::ACTUATION_TURN_SCREENSHOT_CAPTURE_END),
                HasTimeOffsetMs(60), HasTabIds(ElementsAre(42)))));
}

TEST_F(ActuationFlowLoggerTest,
       LogLatencyInfoMatchesFailedActionWithoutResultAndIgnoresNegativeIndex) {
  auto logger = CreateLogger();
  logger->LogCreateTask(/*turn_index=*/0);
  const base::TimeTicks start = base::TimeTicks::Now();

  // Action 0 succeeds and action 1 fails. The result has no `action_result`,
  // so the failed step has no action result code.
  ActuationFlowLogger::Actions batch1;
  batch1.Add()->mutable_click()->set_tab_id(10);
  batch1.Add()->mutable_click()->set_tab_id(10);
  ActionsResult result1;
  result1.set_index_of_failed_action(1);
  AddLatencyStep(result1, 5, 10)->mutable_action()->set_action_index(0);
  AddLatencyStep(result1, 10, 20)->mutable_action()->set_action_index(1);
  logger->LogLatencyInfo(result1, start, batch1);

  // A negative `index_of_failed_action` matches no action, so every action
  // ends normally.
  ActuationFlowLogger::Actions batch2;
  batch2.Add()->mutable_click()->set_tab_id(10);
  ActionsResult result2 =
      MakeActionsResult(mojom::ActionResultCode::kTabWentAway);
  result2.set_index_of_failed_action(-1);
  AddLatencyStep(result2, 30, 40)->mutable_action()->set_action_index(0);
  logger->LogLatencyInfo(result2, start, batch2);
  logger->Flush();

  ASSERT_EQ(recorder_.batches().size(), 1u);
  EXPECT_THAT(
      recorder_.flow(0).steps(),
      ElementsAre(HasType(Step::ACTUATION_TURN_FLOW_START),
                  AllOf(HasType(Step::ACTUATION_TURN_ACTION_EXECUTION_START),
                        HasTimeOffsetMs(5), HasActionIndex(0)),
                  AllOf(HasType(Step::ACTUATION_TURN_ACTION_EXECUTION_END),
                        HasTimeOffsetMs(10), HasActionIndex(0)),
                  AllOf(HasType(Step::ACTUATION_TURN_ACTION_EXECUTION_START),
                        HasTimeOffsetMs(10), HasActionIndex(1)),
                  AllOf(HasType(Step::ACTUATION_TURN_ACTION_EXECUTION_FAILED),
                        HasTimeOffsetMs(20), HasActionIndex(1),
                        HasNoActionResultCode()),
                  AllOf(HasType(Step::ACTUATION_TURN_ACTION_EXECUTION_START),
                        HasTimeOffsetMs(30), HasActionIndex(2)),
                  AllOf(HasType(Step::ACTUATION_TURN_ACTION_EXECUTION_END),
                        HasTimeOffsetMs(40), HasActionIndex(2),
                        HasNoActionResultCode())));
}

TEST_F(ActuationFlowLoggerTest,
       LogLatencyInfoSortsOverlappingCapturesMonotonically) {
  auto logger = CreateLogger();
  logger->LogCreateTask(/*turn_index=*/0);
  const base::TimeTicks start = base::TimeTicks::Now();

  ActuationFlowLogger::Actions actions;
  actions.Add()->mutable_click()->set_tab_id(10);
  ActionsResult result = MakeActionsResult(mojom::ActionResultCode::kOk);
  // 0 ms duration action keeps START before END on the timestamp tie.
  AddLatencyStep(result, 10, 10)->mutable_action()->set_action_index(0);
  // Screenshot finishes before APC even though APC appears first in input.
  AddLatencyStep(result, 20, 80)->mutable_annotated_page_content()->set_id(10);
  AddLatencyStep(result, 30, 50)->mutable_screenshot()->set_id(10);
  logger->LogLatencyInfo(result, start, actions);
  logger->Flush();

  ASSERT_EQ(recorder_.batches().size(), 1u);
  EXPECT_THAT(
      recorder_.flow(0).steps(),
      ElementsAre(HasType(Step::ACTUATION_TURN_FLOW_START),
                  AllOf(HasType(Step::ACTUATION_TURN_ACTION_EXECUTION_START),
                        HasTimeOffsetMs(10), HasActionIndex(0)),
                  AllOf(HasType(Step::ACTUATION_TURN_ACTION_EXECUTION_END),
                        HasTimeOffsetMs(10), HasActionIndex(0)),
                  AllOf(HasType(Step::ACTUATION_TURN_APC_CAPTURE_START),
                        HasTimeOffsetMs(20), HasTabIds(ElementsAre(10))),
                  AllOf(HasType(Step::ACTUATION_TURN_SCREENSHOT_CAPTURE_START),
                        HasTimeOffsetMs(30), HasTabIds(ElementsAre(10))),
                  AllOf(HasType(Step::ACTUATION_TURN_SCREENSHOT_CAPTURE_END),
                        HasTimeOffsetMs(50), HasTabIds(ElementsAre(10))),
                  AllOf(HasType(Step::ACTUATION_TURN_APC_CAPTURE_END),
                        HasTimeOffsetMs(80), HasTabIds(ElementsAre(10)))));
}

TEST_F(ActuationFlowLoggerTest, CombinedCreateAndFirstActionsContinueStepOne) {
  auto logger = CreateLogger("session-abc", TaskId(42));

  logger->LogCreateTask(/*turn_index=*/0);
  FastForwardMs(50);
  logger->LogModelResponseWithBrowserActionsReceived(
      /*has_previous_turn=*/false, /*turn_index=*/0, /*action_count=*/2);
  FastForwardMs(100);
  logger->LogApcScreenshotUploadStart();
  FastForwardMs(25);
  logger->LogApcScreenshotUploadEnd(/*action_count=*/5);
  EXPECT_TRUE(recorder_.batches().empty());

  // The second turn closes step 1 and opens step 2.
  FastForwardMs(200);
  logger->LogModelResponseWithBrowserActionsReceived(
      /*has_previous_turn=*/true, /*turn_index=*/1, /*action_count=*/1);

  // Every step of the closed flow, including the closing
  // ACTION_RESPONSE_RECEIVED step, keeps the previous turn's `turn_index`.
  ASSERT_EQ(recorder_.batches().size(), 1u);
  EXPECT_THAT(
      recorder_.flow(0).steps(),
      ElementsAre(
          AllOf(HasType(Step::ACTUATION_TURN_FLOW_START), HasTimeOffsetMs(0),
                HasTaskStepIndex(1), HasTurnIndex(0), HasNoActionCount()),
          AllOf(HasType(Step::ACTUATION_TURN_FLOW_START), HasTimeOffsetMs(50),
                HasTaskStepIndex(1), HasTurnIndex(0), HasActionCount(2)),
          AllOf(HasType(Step::ACTUATION_TURN_APC_SCREENSHOT_UPLOAD_START),
                HasTimeOffsetMs(150), HasTurnIndex(0), HasActionCount(2)),
          AllOf(HasType(Step::ACTUATION_TURN_APC_SCREENSHOT_UPLOAD_END),
                HasTimeOffsetMs(175), HasTurnIndex(0), HasActionCount(5)),
          AllOf(HasType(Step::ACTUATION_TURN_ACTION_RESPONSE_RECEIVED),
                HasTimeOffsetMs(375), HasTaskStepIndex(1), HasTurnIndex(0))));

  // The new turn's FLOW_START gets the new `turn_index`.
  FastForwardMs(80);
  EXPECT_EQ(logger->LogTaskCompleted(), 2);
  ASSERT_EQ(recorder_.batches().size(), 2u);
  EXPECT_THAT(recorder_.flow(1).steps(),
              ElementsAre(AllOf(HasType(Step::ACTUATION_TURN_FLOW_START),
                                HasTaskStepIndex(2), HasTurnIndex(1),
                                HasActionCount(1)),
                          AllOf(HasTimeOffsetMs(80), HasTurnIndex(1))));
}

TEST_F(ActuationFlowLoggerTest,
       ApcScreenshotUploadStepsIgnoredBeforeCreateTask) {
  auto logger = CreateLogger();

  logger->LogApcScreenshotUploadStart(/*action_count=*/1);
  logger->LogApcScreenshotUploadEnd(/*action_count=*/1);
  logger->Flush();
  EXPECT_TRUE(recorder_.batches().empty());
}

TEST_F(ActuationFlowLoggerTest, ApcScreenshotUploadStepsIgnoredAfterPause) {
  auto logger = CreateLogger();
  logger->LogCreateTask(/*turn_index=*/0);
  logger->LogActuationPaused();
  ASSERT_EQ(recorder_.batches().size(), 1u);

  logger->LogApcScreenshotUploadStart(/*action_count=*/1);
  logger->LogApcScreenshotUploadEnd(/*action_count=*/1);
  logger->Flush();
  EXPECT_EQ(recorder_.batches().size(), 1u);
}

TEST_F(ActuationFlowLoggerTest, ApcScreenshotUploadStepsLoggedAfterResume) {
  auto logger = CreateLogger();
  logger->LogCreateTask(/*turn_index=*/0);
  logger->LogActuationPaused();

  logger->LogActuationResumed();
  logger->LogApcScreenshotUploadStart(/*action_count=*/1);
  logger->LogApcScreenshotUploadEnd(/*action_count=*/1);
  logger->Flush();
  ASSERT_EQ(recorder_.batches().size(), 2u);
  EXPECT_THAT(
      recorder_.flow(1).steps(),
      ElementsAre(HasType(Step::ACTUATION_TURN_FLOW_START),
                  HasType(Step::ACTUATION_TURN_TASK_RESUMED_BY_USER),
                  HasType(Step::ACTUATION_TURN_APC_SCREENSHOT_UPLOAD_START),
                  HasType(Step::ACTUATION_TURN_APC_SCREENSHOT_UPLOAD_END)));
}

TEST_F(ActuationFlowLoggerTest, ApcScreenshotUploadStepsIgnoredAfterTaskEnds) {
  auto logger = CreateLogger();
  logger->LogCreateTask(/*turn_index=*/0);
  logger->LogTaskCompleted();
  ASSERT_EQ(recorder_.batches().size(), 1u);

  logger->LogApcScreenshotUploadStart(/*action_count=*/1);
  logger->LogApcScreenshotUploadEnd(/*action_count=*/1);
  logger->Flush();
  EXPECT_EQ(recorder_.batches().size(), 1u);
}

TEST_F(ActuationFlowLoggerTest, HasStartedTurnBeyondCreation) {
  auto logger = CreateLogger();
  // Before `LogCreateTask()` runs, no flow has started.
  EXPECT_FALSE(logger->has_started_turn_beyond_creation());

  // The open creation flow has not moved past creation.
  logger->LogCreateTask(/*turn_index=*/0);
  EXPECT_FALSE(logger->has_started_turn_beyond_creation());

  // A pause closes the creation flow.
  logger->LogActuationPaused();
  EXPECT_TRUE(logger->has_started_turn_beyond_creation());

  // The resume opens task step 2.
  logger->LogActuationResumed();
  EXPECT_TRUE(logger->has_started_turn_beyond_creation());
}

TEST_F(ActuationFlowLoggerTest, HasStartedTurnBeyondCreationAfterFirstActions) {
  auto logger = CreateLogger();
  logger->LogCreateTask(/*turn_index=*/0);
  EXPECT_FALSE(logger->has_started_turn_beyond_creation());

  // The first actions continue the creation flow but start turn actions.
  logger->LogModelResponseWithBrowserActionsReceived(
      /*has_previous_turn=*/false, /*turn_index=*/0, /*action_count=*/1);
  EXPECT_TRUE(logger->has_started_turn_beyond_creation());

  logger->LogModelResponseWithBrowserActionsReceived(
      /*has_previous_turn=*/true, /*turn_index=*/1, /*action_count=*/1);
  EXPECT_TRUE(logger->has_started_turn_beyond_creation());
}

TEST_F(ActuationFlowLoggerTest,
       ActionsAfterClosedFlowDoNotEmitOrphanActionResponseReceived) {
  auto logger = CreateLogger();
  logger->LogCreateTask(/*turn_index=*/0);
  logger->LogActuationPaused();
  ASSERT_EQ(recorder_.batches().size(), 1u);

  // The pause already closed the flow, so the new turn must not emit a stray
  // one-step ACTION_RESPONSE_RECEIVED flow.
  logger->LogModelResponseWithBrowserActionsReceived(
      /*has_previous_turn=*/true, /*turn_index=*/1, /*action_count=*/1);
  EXPECT_EQ(recorder_.batches().size(), 1u);

  EXPECT_EQ(logger->LogTaskCompleted(), 2);
  ASSERT_EQ(recorder_.batches().size(), 2u);
  EXPECT_THAT(
      recorder_.flow(1).steps(),
      ElementsAre(
          AllOf(HasType(Step::ACTUATION_TURN_FLOW_START), HasTaskStepIndex(2)),
          HasType(Step::ACTUATION_TURN_TASK_COMPLETED_RESPONSE_RECEIVED)));
}

TEST_F(ActuationFlowLoggerTest,
       FailedStepInheritsActionCountAndIncludesActionResultCode) {
  auto logger = CreateLogger("session-fail", std::nullopt);

  logger->LogModelResponseWithBrowserActionsReceived(
      /*has_previous_turn=*/false, /*turn_index=*/0, /*action_count=*/3);
  EXPECT_EQ(
      logger->LogActuationFailed(
          ActuationTurnMetadata::PERFORM_ACTIONS_RESULT_SCREENSHOT_TIMEOUT,
          static_cast<int32_t>(mojom::ActionResultCode::kOk)),
      1);

  ASSERT_EQ(recorder_.batches().size(), 1u);
  EXPECT_THAT(
      recorder_.flow(0).steps(1),
      AllOf(
          HasType(Step::ACTUATION_TURN_FAILED),
          HasFailureReason(
              ActuationTurnMetadata::PERFORM_ACTIONS_RESULT_SCREENSHOT_TIMEOUT),
          HasFailureCode("ACT_10"),
          HasActionResultCode(mojom::ActionResultCode::kOk),
          HasActionCount(3)));
}

TEST_F(ActuationFlowLoggerTest, PendingFailureClearedOnNewTurnPauseAndResume) {
  const FailureDetails failure{
      ActuationTurnMetadata::PERFORM_ACTIONS_RESULT_PAGE_CRASHED,
      static_cast<int32_t>(mojom::ActionResultCode::kOk)};
  auto logger = CreateLogger();
  logger->LogCreateTask(/*turn_index=*/0);

  logger->SetPendingFailure(failure);
  ASSERT_TRUE(logger->pending_failure());
  logger->LogModelResponseWithBrowserActionsReceived(
      /*has_previous_turn=*/false, /*turn_index=*/0, /*action_count=*/1);
  EXPECT_FALSE(logger->pending_failure());

  logger->SetPendingFailure(failure);
  logger->LogActuationPaused();
  EXPECT_FALSE(logger->pending_failure());

  logger->SetPendingFailure(failure);
  logger->LogActuationResumed();
  EXPECT_FALSE(logger->pending_failure());
}

TEST_F(ActuationFlowLoggerTest,
       ClassifyActionsResultFailureHandlesActionResultCodesAndObservations) {
  // Cancelled and paused actions are ignored even with broken observations.
  for (mojom::ActionResultCode interrupt_code :
       {mojom::ActionResultCode::kActionsCancelled,
        mojom::ActionResultCode::kTaskPaused}) {
    ActionsResult interrupted =
        MakeTabObservationResult(TabObservation::TAB_OBSERVATION_PAGE_CRASHED);
    interrupted.set_action_result(static_cast<int32_t>(interrupt_code));
    EXPECT_EQ(ClassifyReason(interrupted), std::nullopt);
  }

  // A non-kOk action result with valid observations is usable (returned to the
  // model for recovery) and does not report a failure.
  ActionsResult recoverable_ok_obs =
      MakeTabObservationResult(TabObservation::TAB_OBSERVATION_OK);
  recoverable_ok_obs.set_action_result(
      static_cast<int32_t>(mojom::ActionResultCode::kElementDisabled));
  TabObservation& ok_tab = *recoverable_ok_obs.mutable_tabs(0);
  ok_tab.mutable_annotated_page_content();
  ok_tab.set_screenshot("png");
  EXPECT_EQ(ClassifyReason(recoverable_ok_obs), std::nullopt);

  // A non-kOk action result followed by a broken tab observation reports the
  // observation failure and preserves the action result code.
  ActionsResult recoverable_with_crash =
      MakeTabObservationResult(TabObservation::TAB_OBSERVATION_PAGE_CRASHED);
  recoverable_with_crash.set_action_result(
      static_cast<int32_t>(mojom::ActionResultCode::kElementDisabled));
  std::optional<FailureDetails> crashed_failure =
      ActuationFlowLogger::ClassifyActionsResultFailure(recoverable_with_crash);
  ASSERT_TRUE(crashed_failure);
  EXPECT_EQ(crashed_failure->reason,
            ActuationTurnMetadata::PERFORM_ACTIONS_RESULT_PAGE_CRASHED);
  EXPECT_EQ(crashed_failure->action_result_code,
            static_cast<int32_t>(mojom::ActionResultCode::kElementDisabled));

  // Non-kOk action result with no tab observations under non-NONE levels
  // reports PERFORM_ACTIONS_FAILED and preserves action_result_code.
  std::optional<FailureDetails> failed_actions_failure =
      ActuationFlowLogger::ClassifyActionsResultFailure(
          MakeActionsResult(mojom::ActionResultCode::kWindowWentAway));
  ASSERT_TRUE(failed_actions_failure);
  EXPECT_EQ(failed_actions_failure->reason,
            ActuationTurnMetadata::PERFORM_ACTIONS_FAILED);
  EXPECT_EQ(failed_actions_failure->action_result_code,
            static_cast<int32_t>(mojom::ActionResultCode::kWindowWentAway));

  // Missing tab observations with kOk under non-NONE levels report
  // PERFORM_ACTIONS_RESULT_MISSING_TAB_OBSERVATION and keep action_result_code.
  std::optional<FailureDetails> missing_tabs_failure =
      ActuationFlowLogger::ClassifyActionsResultFailure(
          MakeActionsResult(mojom::ActionResultCode::kOk));
  ASSERT_TRUE(missing_tabs_failure);
  EXPECT_EQ(
      missing_tabs_failure->reason,
      ActuationTurnMetadata::PERFORM_ACTIONS_RESULT_MISSING_TAB_OBSERVATION);
  EXPECT_EQ(missing_tabs_failure->action_result_code,
            static_cast<int32_t>(mojom::ActionResultCode::kOk));

  const proto::ObservationConfig none =
      MakeObservationConfig(proto::ObservationConfig::OBSERVATION_LEVEL_NONE);
  EXPECT_EQ(
      ClassifyReason(
          MakeActionsResult(mojom::ActionResultCode::kWindowWentAway), &none),
      std::nullopt);
  EXPECT_EQ(
      ClassifyReason(MakeActionsResult(mojom::ActionResultCode::kOk), &none),
      std::nullopt);
}

struct TabObservationClassificationCase {
  std::string_view name;
  TabObservation::TabObservationResult tab_result;
  std::optional<TabObservation::ScreenshotResult> screenshot_result;
  std::optional<TabObservation::AnnotatedPageContentResult> apc_result;
  bool has_screenshot = false;
  bool has_apc = false;
  std::optional<proto::ObservationConfig::ObservationLevel> level;
  std::optional<FailureReason> expected_reason;
};

class ClassifyActionsResultTabObservationTest
    : public ActuationFlowLoggerTest,
      public testing::WithParamInterface<TabObservationClassificationCase> {};

TEST_P(ClassifyActionsResultTabObservationTest, MapsObservationErrors) {
  const TabObservationClassificationCase& test_case = GetParam();
  ActionsResult result = MakeTabObservationResult(test_case.tab_result);
  TabObservation& tab = *result.mutable_tabs(0);
  if (test_case.screenshot_result) {
    tab.set_screenshot_result(*test_case.screenshot_result);
  }
  if (test_case.apc_result) {
    tab.set_annotated_page_content_result(*test_case.apc_result);
  }
  if (test_case.has_screenshot) {
    tab.set_screenshot("png");
  }
  if (test_case.has_apc) {
    tab.mutable_annotated_page_content();
  }

  std::optional<proto::ObservationConfig> config;
  if (test_case.level) {
    config = MakeObservationConfig(*test_case.level);
  }
  EXPECT_EQ(ClassifyReason(result, config ? &*config : nullptr),
            test_case.expected_reason);
}

constexpr TabObservationClassificationCase kTabObservationCases[] = {
    {
        .name = "PageCrashed",
        .tab_result = TabObservation::TAB_OBSERVATION_PAGE_CRASHED,
        .expected_reason =
            ActuationTurnMetadata::PERFORM_ACTIONS_RESULT_PAGE_CRASHED,
    },
    {
        .name = "NoneIgnoresTabErrors",
        .tab_result = TabObservation::TAB_OBSERVATION_PAGE_CRASHED,
        .level = proto::ObservationConfig::OBSERVATION_LEVEL_NONE,
    },
    {
        .name = "FetchErrorBothFailed",
        .tab_result = TabObservation::TAB_OBSERVATION_FETCH_ERROR,
        .screenshot_result = TabObservation::SCREENSHOT_ERROR,
        .apc_result = TabObservation::ANNOTATED_PAGE_CONTENT_TIMEOUT,
        .expected_reason = ActuationTurnMetadata::
            PERFORM_ACTIONS_RESULT_MISSING_SCREENSHOT_AND_APC,
    },
    {
        .name = "FetchErrorOptionalScreenshotFull",
        .tab_result = TabObservation::TAB_OBSERVATION_FETCH_ERROR,
        .screenshot_result = TabObservation::SCREENSHOT_ERROR,
        .apc_result = TabObservation::ANNOTATED_PAGE_CONTENT_OK,
        .has_apc = true,
    },
    {
        .name = "FetchErrorMissingApcProtoFull",
        .tab_result = TabObservation::TAB_OBSERVATION_FETCH_ERROR,
        .screenshot_result = TabObservation::SCREENSHOT_ERROR,
        .apc_result = TabObservation::ANNOTATED_PAGE_CONTENT_OK,
        .has_apc = false,
        .expected_reason = ActuationTurnMetadata::
            PERFORM_ACTIONS_RESULT_MISSING_SCREENSHOT_AND_APC,
    },
    {
        .name = "FetchErrorApcFailedFull",
        .tab_result = TabObservation::TAB_OBSERVATION_FETCH_ERROR,
        .screenshot_result = TabObservation::SCREENSHOT_OK,
        .apc_result = TabObservation::ANNOTATED_PAGE_CONTENT_ERROR,
        .has_screenshot = true,
        .expected_reason =
            ActuationTurnMetadata::PERFORM_ACTIONS_RESULT_MISSING_APC,
    },
    {
        .name = "FetchErrorBothSubResultsOk",
        .tab_result = TabObservation::TAB_OBSERVATION_FETCH_ERROR,
        .screenshot_result = TabObservation::SCREENSHOT_OK,
        .apc_result = TabObservation::ANNOTATED_PAGE_CONTENT_OK,
        .has_screenshot = true,
        .has_apc = true,
        .expected_reason =
            ActuationTurnMetadata::PERFORM_ACTIONS_RESULT_FETCH_ERROR,
    },
    {
        .name = "FetchErrorScreenshotOnlyTimeout",
        .tab_result = TabObservation::TAB_OBSERVATION_FETCH_ERROR,
        .screenshot_result = TabObservation::SCREENSHOT_TIMEOUT,
        .apc_result = TabObservation::ANNOTATED_PAGE_CONTENT_ERROR,
        .level = proto::ObservationConfig::OBSERVATION_LEVEL_SCREENSHOT_ONLY,
        .expected_reason =
            ActuationTurnMetadata::PERFORM_ACTIONS_RESULT_SCREENSHOT_TIMEOUT,
    },
    {
        .name = "FetchErrorScreenshotOnlyError",
        .tab_result = TabObservation::TAB_OBSERVATION_FETCH_ERROR,
        .screenshot_result = TabObservation::SCREENSHOT_ERROR,
        .apc_result = TabObservation::ANNOTATED_PAGE_CONTENT_ERROR,
        .level = proto::ObservationConfig::OBSERVATION_LEVEL_SCREENSHOT_ONLY,
        .expected_reason =
            ActuationTurnMetadata::PERFORM_ACTIONS_RESULT_MISSING_SCREENSHOT,
    },
    {
        .name = "FetchErrorScreenshotOnlyIgnoresApc",
        .tab_result = TabObservation::TAB_OBSERVATION_FETCH_ERROR,
        .screenshot_result = TabObservation::SCREENSHOT_OK,
        .apc_result = TabObservation::ANNOTATED_PAGE_CONTENT_ERROR,
        .has_screenshot = true,
        .level = proto::ObservationConfig::OBSERVATION_LEVEL_SCREENSHOT_ONLY,
    },
    {
        .name = "FetchErrorStatusOnly",
        .tab_result = TabObservation::TAB_OBSERVATION_FETCH_ERROR,
        .screenshot_result = TabObservation::SCREENSHOT_ERROR,
        .apc_result = TabObservation::ANNOTATED_PAGE_CONTENT_ERROR,
        .level = proto::ObservationConfig::OBSERVATION_LEVEL_STATUS_ONLY,
    },
    {
        .name = "ScreenshotTimeoutFullWithApc",
        .tab_result = TabObservation::TAB_OBSERVATION_SCREENSHOT_TIMEOUT,
        .has_apc = true,
    },
    {
        .name = "ScreenshotTimeoutFullMissingApc",
        .tab_result = TabObservation::TAB_OBSERVATION_SCREENSHOT_TIMEOUT,
        .has_apc = false,
        .expected_reason = ActuationTurnMetadata::
            PERFORM_ACTIONS_RESULT_MISSING_SCREENSHOT_AND_APC,
    },
    {
        .name = "ScreenshotTimeoutScreenshotOnly",
        .tab_result = TabObservation::TAB_OBSERVATION_SCREENSHOT_TIMEOUT,
        .has_apc = true,
        .level = proto::ObservationConfig::OBSERVATION_LEVEL_SCREENSHOT_ONLY,
        .expected_reason =
            ActuationTurnMetadata::PERFORM_ACTIONS_RESULT_SCREENSHOT_TIMEOUT,
    },
};

INSTANTIATE_TEST_SUITE_P(
    All,
    ClassifyActionsResultTabObservationTest,
    testing::ValuesIn(kTabObservationCases),
    [](const testing::TestParamInfo<TabObservationClassificationCase>& info) {
      return std::string(info.param.name);
    });

TEST_F(ActuationFlowLoggerTest,
       ClassifyActionsResultFailureChecksContentExpectedByObservationLevel) {
  // A successful tab observation with APC and no screenshot. Window
  // observations are not required.
  ActionsResult result =
      MakeTabObservationResult(TabObservation::TAB_OBSERVATION_OK);
  TabObservation& tab = *result.mutable_tabs(0);
  tab.mutable_annotated_page_content();

  const proto::ObservationConfig apc_only = MakeObservationConfig(
      proto::ObservationConfig::OBSERVATION_LEVEL_APC_ONLY);
  const proto::ObservationConfig screenshot_only = MakeObservationConfig(
      proto::ObservationConfig::OBSERVATION_LEVEL_SCREENSHOT_ONLY);
  const proto::ObservationConfig unspecified = MakeObservationConfig(
      proto::ObservationConfig::OBSERVATION_LEVEL_UNSPECIFIED);
  // The screenshot is optional under full observation when APC is present.
  EXPECT_EQ(ClassifyReason(result), std::nullopt);
  EXPECT_EQ(ClassifyReason(result, &unspecified), std::nullopt);
  EXPECT_EQ(ClassifyReason(result, &apc_only), std::nullopt);
  EXPECT_EQ(ClassifyReason(result, &screenshot_only),
            ActuationTurnMetadata::PERFORM_ACTIONS_RESULT_MISSING_SCREENSHOT);

  tab.set_screenshot("png");
  EXPECT_EQ(ClassifyReason(result), std::nullopt);
  EXPECT_EQ(ClassifyReason(result, &screenshot_only), std::nullopt);

  // APC is required under full observation.
  tab.clear_annotated_page_content();
  EXPECT_EQ(ClassifyReason(result),
            ActuationTurnMetadata::PERFORM_ACTIONS_RESULT_MISSING_APC);
  tab.clear_screenshot();
  EXPECT_EQ(
      ClassifyReason(result),
      ActuationTurnMetadata::PERFORM_ACTIONS_RESULT_MISSING_SCREENSHOT_AND_APC);
}

TEST_F(ActuationFlowLoggerTest,
       UserConfirmationLifecycleTracksAwaitingStateAndClearsPendingFailure) {
  auto logger = CreateLogger();
  logger->LogCreateTask(/*turn_index=*/0);
  logger->SetPendingFailure(
      FailureDetails{ActuationTurnMetadata::PERFORM_ACTIONS_RESULT_PAGE_CRASHED,
                     static_cast<int32_t>(mojom::ActionResultCode::kOk)});

  logger->LogUserConfirmationRequired();
  EXPECT_TRUE(logger->is_awaiting_user_confirmation());
  EXPECT_FALSE(logger->pending_failure());
  ASSERT_EQ(recorder_.batches().size(), 1u);
  EXPECT_THAT(
      recorder_.flow(0).steps(),
      ElementsAre(
          HasType(Step::ACTUATION_TURN_FLOW_START),
          AllOf(
              HasType(Step::ACTUATION_TURN_USER_CONFIRMATION_RESPONSE_RECEIVED),
              HasTaskStepIndex(1))));

  logger->LogUserProvidedResponse();
  EXPECT_FALSE(logger->is_awaiting_user_confirmation());
  EXPECT_EQ(
      logger->LogTaskStoppedByUser(ActuationTurnMetadata::USER_STOP_BUTTON), 2);

  ASSERT_EQ(recorder_.batches().size(), 2u);
  EXPECT_THAT(
      recorder_.flow(1).steps(),
      ElementsAre(
          AllOf(HasType(Step::ACTUATION_TURN_FLOW_START), HasTaskStepIndex(2)),
          HasType(Step::ACTUATION_TURN_USER_PROVIDED_RESPONSE),
          AllOf(HasType(Step::ACTUATION_TURN_TASK_STOPPED_BY_USER),
                HasTaskDisposition(ActuationTurnMetadata::USER_STOP_BUTTON))));

  // The task has ended, so a later confirmation request changes nothing.
  logger->LogUserConfirmationRequired();
  EXPECT_FALSE(logger->is_awaiting_user_confirmation());
  EXPECT_EQ(recorder_.batches().size(), 2u);
}

TEST_F(ActuationFlowLoggerTest,
       PauseAndNewTurnClearAwaitingUserConfirmationState) {
  // Pause clears awaiting_user_confirmation_ and flushes the confirmation flow.
  {
    FlowRecorder pause_recorder;
    auto logger = ActuationFlowLogger::MaybeCreate(BrowserActuatorSource(),
                                                   "session-pause", TaskId(1),
                                                   pause_recorder.GetSink());
    ASSERT_TRUE(logger);
    logger->LogCreateTask(/*turn_index=*/0);
    logger->LogUserConfirmationRequired();
    ASSERT_TRUE(logger->is_awaiting_user_confirmation());

    logger->LogActuationPaused();
    EXPECT_FALSE(logger->is_awaiting_user_confirmation());
    ASSERT_EQ(pause_recorder.batches().size(), 2u);
    EXPECT_THAT(
        StepTypes(pause_recorder.flow(0)),
        ElementsAre(Step::ACTUATION_TURN_FLOW_START,
                    Step::ACTUATION_TURN_USER_CONFIRMATION_RESPONSE_RECEIVED));
    EXPECT_THAT(StepTypes(pause_recorder.flow(1)),
                ElementsAre(Step::ACTUATION_TURN_FLOW_START,
                            Step::ACTUATION_TURN_TASK_PAUSED_BY_USER));
  }

  // A new model response clears awaiting_user_confirmation_ and starts the next
  // turn flow cleanly.
  {
    auto logger = CreateLogger();
    logger->LogCreateTask(/*turn_index=*/0);
    logger->LogUserConfirmationRequired();
    ASSERT_TRUE(logger->is_awaiting_user_confirmation());

    // Matches ActorKeyedServiceAdapter::LogTurnStart(), which passes
    // `has_previous_turn=true` once the task has moved past creation.
    ASSERT_TRUE(logger->has_started_turn_beyond_creation());
    logger->LogModelResponseWithBrowserActionsReceived(
        /*has_previous_turn=*/true, /*turn_index=*/1, /*action_count=*/1);
    EXPECT_FALSE(logger->is_awaiting_user_confirmation());
    EXPECT_EQ(logger->LogTaskCompleted(), 3);

    ASSERT_EQ(recorder_.batches().size(), 3u);
    EXPECT_THAT(
        StepTypes(recorder_.flow(0)),
        ElementsAre(Step::ACTUATION_TURN_FLOW_START,
                    Step::ACTUATION_TURN_USER_CONFIRMATION_RESPONSE_RECEIVED));
    EXPECT_THAT(StepTypes(recorder_.flow(1)),
                ElementsAre(Step::ACTUATION_TURN_FLOW_START,
                            Step::ACTUATION_TURN_ACTION_RESPONSE_RECEIVED));
    EXPECT_THAT(
        StepTypes(recorder_.flow(2)),
        ElementsAre(Step::ACTUATION_TURN_FLOW_START,
                    Step::ACTUATION_TURN_TASK_COMPLETED_RESPONSE_RECEIVED));
  }
}

// After a mid-Act() yield, the post-yield flow starts after the actions did.
// Latency steps that predate the latest recorded step are clamped to it, so
// `time_offset` values stay monotonic.
TEST_F(ActuationFlowLoggerTest,
       LogLatencyInfoClampsPreYieldStepsToPreserveMonotonicOffsets) {
  auto logger = CreateLogger();
  logger->LogCreateTask(/*turn_index=*/0);
  const base::TimeTicks act_start = base::TimeTicks::Now();
  FastForwardMs(100);
  logger->LogUserConfirmationRequired();
  FastForwardMs(30000);
  logger->LogUserProvidedResponse();
  FastForwardMs(200);

  ActuationFlowLogger::Actions actions;
  actions.Add()->mutable_click()->set_tab_id(10);
  ActionsResult result = MakeActionsResult(mojom::ActionResultCode::kOk);
  AddLatencyStep(result, 10, 30300)->mutable_action()->set_action_index(0);
  AddLatencyStep(result, 30250, 30300)
      ->mutable_annotated_page_content()
      ->set_id(10);
  logger->LogLatencyInfo(result, act_start, actions);
  logger->Flush();

  ASSERT_EQ(recorder_.batches().size(), 2u);
  EXPECT_THAT(
      recorder_.flow(1).steps(),
      ElementsAre(
          AllOf(HasType(Step::ACTUATION_TURN_FLOW_START), HasTimeOffsetMs(0)),
          AllOf(HasType(Step::ACTUATION_TURN_USER_PROVIDED_RESPONSE),
                HasTimeOffsetMs(30000)),
          AllOf(HasType(Step::ACTUATION_TURN_ACTION_EXECUTION_START),
                HasTimeOffsetMs(30000)),
          AllOf(HasType(Step::ACTUATION_TURN_APC_CAPTURE_START),
                HasTimeOffsetMs(30150)),
          AllOf(HasType(Step::ACTUATION_TURN_ACTION_EXECUTION_END),
                HasTimeOffsetMs(30200)),
          AllOf(HasType(Step::ACTUATION_TURN_APC_CAPTURE_END),
                HasTimeOffsetMs(30200))));
}

TEST_F(ActuationFlowLoggerTest,
       DuplicateConfirmationAndSpuriousUserResponseAreIgnored) {
  auto logger = CreateLogger();
  logger->LogCreateTask(/*turn_index=*/0);

  // Calling LogUserProvidedResponse() when not awaiting confirmation is a
  // no-op.
  logger->LogUserProvidedResponse();
  EXPECT_TRUE(recorder_.batches().empty());

  // Calling LogUserConfirmationRequired() while already awaiting confirmation
  // does not emit a duplicate confirmation flow.
  logger->LogUserConfirmationRequired();
  ASSERT_EQ(recorder_.batches().size(), 1u);
  logger->LogUserConfirmationRequired();
  EXPECT_EQ(recorder_.batches().size(), 1u);

  // Calling LogUserProvidedResponse() twice emits only one response step.
  logger->LogUserProvidedResponse();
  logger->LogUserProvidedResponse();
  EXPECT_EQ(logger->LogTaskCompleted(), 2);

  ASSERT_EQ(recorder_.batches().size(), 2u);
  EXPECT_THAT(
      StepTypes(recorder_.flow(1)),
      ElementsAre(Step::ACTUATION_TURN_FLOW_START,
                  Step::ACTUATION_TURN_USER_PROVIDED_RESPONSE,
                  Step::ACTUATION_TURN_TASK_COMPLETED_RESPONSE_RECEIVED));
}

TEST_F(ActuationFlowLoggerTest,
       CancelAndTaskEndResetAwaitingUserConfirmationState) {
  auto logger = CreateLogger();
  logger->LogCreateTask(/*turn_index=*/0);
  logger->LogUserConfirmationRequired();
  ASSERT_TRUE(logger->is_awaiting_user_confirmation());
  ASSERT_EQ(recorder_.batches().size(), 1u);

  // Cancelling logs no step, and a later user response logs nothing.
  logger->CancelUserConfirmation();
  EXPECT_FALSE(logger->is_awaiting_user_confirmation());
  logger->LogUserProvidedResponse();
  EXPECT_EQ(recorder_.batches().size(), 1u);

  logger->LogUserConfirmationRequired();
  ASSERT_TRUE(logger->is_awaiting_user_confirmation());
  EXPECT_EQ(logger->LogTaskCompleted(), 3);
  EXPECT_FALSE(logger->is_awaiting_user_confirmation());
  ASSERT_EQ(recorder_.batches().size(), 3u);
  EXPECT_THAT(
      StepTypes(recorder_.flow(1)),
      ElementsAre(Step::ACTUATION_TURN_FLOW_START,
                  Step::ACTUATION_TURN_USER_CONFIRMATION_RESPONSE_RECEIVED));
}

}  // namespace
}  // namespace actor
