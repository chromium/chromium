// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/optimization_guide/optimization_guide_internals/webui/optimization_guide_internals_page_handler_impl.h"

#include <cstdint>
#include <string>
#include <vector>

#include "base/functional/bind.h"
#include "base/test/bind.h"
#include "base/test/task_environment.h"
#include "base/time/time.h"
#include "components/optimization_guide/core/optimization_guide_common.mojom.h"
#include "components/optimization_guide/core/optimization_guide_logger.h"
#include "components/optimization_guide/optimization_guide_internals/webui/optimization_guide_internals.mojom.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace {

using ::testing::ElementsAre;

class FakeOptimizationGuideInternalsPage
    : public optimization_guide_internals::mojom::Page {
 public:
  FakeOptimizationGuideInternalsPage() = default;
  ~FakeOptimizationGuideInternalsPage() override = default;

  mojo::PendingRemote<optimization_guide_internals::mojom::Page>
  BindAndGetRemote() {
    return receiver_.BindNewPipeAndPassRemote();
  }

  void OnLogMessageAdded(base::Time event_time,
                         optimization_guide_common::mojom::LogSource log_source,
                         const std::string& source_file,
                         int64_t source_line,
                         const std::string& message) override {
    messages_.push_back(message);
  }

  const std::vector<std::string>& messages() const { return messages_; }

 private:
  mojo::Receiver<optimization_guide_internals::mojom::Page> receiver_{this};
  std::vector<std::string> messages_;
};

class OptimizationGuideInternalsPageHandlerImplTest : public testing::Test {
 protected:
  void LogMessage(OptimizationGuideLogger* logger, const std::string& message) {
    logger->OnLogMessageAdded(
        base::Time::Now(), optimization_guide_common::mojom::LogSource::HINTS,
        __FILE__, __LINE__, message);
  }

  base::test::TaskEnvironment task_environment_;
};

TEST_F(OptimizationGuideInternalsPageHandlerImplTest,
       ReceivesProfileLogsOnlyAndIsolatesOtherProfiles) {
  OptimizationGuideLogger profile_logger;
  OptimizationGuideLogger other_profile_logger;
  FakeOptimizationGuideInternalsPage page;

  OptimizationGuideInternalsPageHandlerImpl handler(page.BindAndGetRemote(),
                                                    &profile_logger);

  EXPECT_TRUE(profile_logger.ShouldEnableDebugLogs());
  EXPECT_FALSE(other_profile_logger.ShouldEnableDebugLogs());

  LogMessage(&profile_logger, "profile_msg");
  LogMessage(&other_profile_logger, "other_profile_secret_url");
  task_environment_.RunUntilIdle();

  EXPECT_THAT(page.messages(), ElementsAre("profile_msg"));
}

TEST_F(OptimizationGuideInternalsPageHandlerImplTest,
       ReceivesGlobalLogsWhenAllowed) {
  OptimizationGuideLogger profile_logger;
  OptimizationGuideLogger global_logger;
  FakeOptimizationGuideInternalsPage page;

  OptimizationGuideInternalsPageHandlerImpl handler(
      page.BindAndGetRemote(), &profile_logger, &global_logger,
      base::BindRepeating([]() { return true; }));

  EXPECT_TRUE(profile_logger.ShouldEnableDebugLogs());
  EXPECT_TRUE(global_logger.ShouldEnableDebugLogs());

  LogMessage(&profile_logger, "profile_msg");
  LogMessage(&global_logger, "global_msg");
  task_environment_.RunUntilIdle();

  EXPECT_THAT(page.messages(), ElementsAre("profile_msg", "global_msg"));
}

TEST_F(OptimizationGuideInternalsPageHandlerImplTest,
       DoesNotObserveGlobalLoggerWhenDisallowedAtConstruction) {
  OptimizationGuideLogger profile_logger;
  OptimizationGuideLogger global_logger;
  FakeOptimizationGuideInternalsPage page;

  OptimizationGuideInternalsPageHandlerImpl handler(
      page.BindAndGetRemote(), &profile_logger, &global_logger,
      base::BindRepeating([]() { return false; }));

  EXPECT_TRUE(profile_logger.ShouldEnableDebugLogs());
  EXPECT_FALSE(global_logger.ShouldEnableDebugLogs());

  LogMessage(&profile_logger, "profile_msg");
  LogMessage(&global_logger, "global_msg");
  task_environment_.RunUntilIdle();

  EXPECT_THAT(page.messages(), ElementsAre("profile_msg"));
}

TEST_F(OptimizationGuideInternalsPageHandlerImplTest,
       StopsForwardingGlobalLogsWhenDisallowedLater) {
  OptimizationGuideLogger profile_logger;
  OptimizationGuideLogger global_logger;
  FakeOptimizationGuideInternalsPage page;
  bool allow_global_logs = true;

  OptimizationGuideInternalsPageHandlerImpl handler(
      page.BindAndGetRemote(), &profile_logger, &global_logger,
      base::BindLambdaForTesting(
          [&allow_global_logs]() { return allow_global_logs; }));

  LogMessage(&global_logger, "global_before");
  EXPECT_TRUE(global_logger.ShouldEnableDebugLogs());
  allow_global_logs = false;
  LogMessage(&global_logger, "global_after_blocked");
  EXPECT_FALSE(global_logger.ShouldEnableDebugLogs());
  LogMessage(&profile_logger, "profile_after");
  task_environment_.RunUntilIdle();

  EXPECT_THAT(page.messages(), ElementsAre("global_before", "profile_after"));
}

TEST_F(OptimizationGuideInternalsPageHandlerImplTest,
       FailsClosedOnDefaultAllowGlobalLogsCallback) {
  OptimizationGuideLogger profile_logger;
  OptimizationGuideLogger global_logger;
  FakeOptimizationGuideInternalsPage page;

  OptimizationGuideInternalsPageHandlerImpl handler(
      page.BindAndGetRemote(), &profile_logger, &global_logger);

  EXPECT_TRUE(profile_logger.ShouldEnableDebugLogs());
  EXPECT_FALSE(global_logger.ShouldEnableDebugLogs());

  LogMessage(&profile_logger, "profile_msg");
  LogMessage(&global_logger, "global_msg");
  task_environment_.RunUntilIdle();

  EXPECT_THAT(page.messages(), ElementsAre("profile_msg"));
}

}  // namespace
