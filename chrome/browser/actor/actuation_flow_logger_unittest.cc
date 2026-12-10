// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/actor/actuation_flow_logger.h"

#include <cstdint>
#include <memory>
#include <optional>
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
#include "components/browser_actuator/public/features.h"
#include "components/browser_actuator/public/proto/browser_actuator_flow.pb.h"
#include "components/browser_actuator/public/proto/logging_service.pb.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

#if BUILDFLAG(IS_ANDROID)
#include "base/android/device_info.h"
#endif

namespace actor {
namespace {

using Step = browser_actuator::BrowserActuatorFlow::Step;
using testing::AllOf;
using testing::ElementsAre;

TaskSourceInfo BrowserActuatorSource() {
  return TaskSourceInfo(TaskSourceInfo::Client::kBrowserActuator, std::nullopt);
}

base::Time TimestampToTime(const google::protobuf::Timestamp& timestamp) {
  return base::Time::UnixEpoch() + base::Seconds(timestamp.seconds()) +
         base::Nanoseconds(timestamp.nanos());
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

}  // namespace
}  // namespace actor
