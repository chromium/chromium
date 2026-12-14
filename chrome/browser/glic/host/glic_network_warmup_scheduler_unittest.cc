// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/glic/host/glic_network_warmup_scheduler.h"

#include <memory>
#include <optional>
#include <utility>
#include <vector>

#include "base/functional/bind.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "chrome/browser/glic/public/glic_keyed_service_factory.h"
#include "chrome/browser/glic/public/provider_features.h"
#include "chrome/test/base/testing_profile.h"
#include "content/public/test/browser_task_environment.h"
#include "testing/gtest/include/gtest/gtest.h"

#if BUILDFLAG(IS_ANDROID)
#include "components/background_task_scheduler/background_task_scheduler.h"
#include "components/background_task_scheduler/task_ids.h"
#include "components/background_task_scheduler/task_info.h"
#include "components/background_task_scheduler/task_parameters.h"
#endif

namespace glic {
namespace {

#if BUILDFLAG(IS_ANDROID)
class FakeBackgroundTaskScheduler
    : public background_task::BackgroundTaskScheduler {
 public:
  struct ScheduledTask {
    background_task::TaskIds task_id;
    background_task::TaskInfo::NetworkType network_type;
    bool is_persisted = false;
    bool update_current = false;
    std::optional<background_task::OneOffInfo> one_off_info;
    std::optional<background_task::PeriodicInfo> periodic_info;
  };

  bool Schedule(const background_task::TaskInfo& task_info) override {
    scheduled_tasks_.push_back(ScheduledTask{
        .task_id = task_info.task_id,
        .network_type = task_info.network_type,
        .is_persisted = task_info.is_persisted,
        .update_current = task_info.update_current,
        .one_off_info = task_info.one_off_info,
        .periodic_info = task_info.periodic_info,
    });
    return true;
  }

  void Cancel(background_task::TaskIds task_id) override {
    cancelled_task_ids_.push_back(task_id);
  }

  const std::vector<ScheduledTask>& scheduled_tasks() const {
    return scheduled_tasks_;
  }
  const std::vector<background_task::TaskIds>& cancelled_task_ids() const {
    return cancelled_task_ids_;
  }

 private:
  std::vector<ScheduledTask> scheduled_tasks_;
  std::vector<background_task::TaskIds> cancelled_task_ids_;
};

background_task::TaskFinishedCallback CaptureBool(std::optional<bool>* out) {
  return base::BindOnce(
      [](std::optional<bool>* out, bool value) { *out = value; }, out);
}

std::unique_ptr<TestingProfile> CreateTestingProfileWithoutGlicService() {
  TestingProfile::Builder builder;
  builder.AddTestingFactory(
      GlicKeyedServiceFactory::GetInstance(),
      BrowserContextKeyedServiceFactory::TestingFactory());
  return builder.Build();
}
#endif  // BUILDFLAG(IS_ANDROID)

class GlicNetworkWarmupSchedulerTest : public testing::Test {
 protected:
  void SetUp() override {
#if BUILDFLAG(IS_ANDROID)
    GlicNetworkWarmupScheduler::SetBackgroundTaskSchedulerForTesting(
        &fake_bts_);
#endif
  }

  void TearDown() override {
#if BUILDFLAG(IS_ANDROID)
    GlicNetworkWarmupScheduler::SetBackgroundTaskSchedulerForTesting(nullptr);
#endif
  }

  std::unique_ptr<GlicNetworkWarmupScheduler> CreateScheduler(
      bool allow_cellular = false) {
    return GlicNetworkWarmupScheduler::Create(
        allow_cellular,
        base::BindRepeating(
            [](int* count, base::OnceClosure* out_finished,
               base::OnceClosure on_finished) {
              ++(*count);
              *out_finished = std::move(on_finished);
            },
            &run_count_, &deferred_on_finished_),
        base::BindRepeating([](int* count) { ++(*count); }, &cancel_count_));
  }

  base::test::TaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  int run_count_ = 0;
  int cancel_count_ = 0;
  base::OnceClosure deferred_on_finished_;
#if BUILDFLAG(IS_ANDROID)
  FakeBackgroundTaskScheduler fake_bts_;
#endif
};

TEST_F(GlicNetworkWarmupSchedulerTest,
       FiresAfterDelayAndCanBeReplacedOrCancelled) {
  auto scheduler = CreateScheduler();

  scheduler->Schedule(base::Minutes(10), /*persist_across_restarts=*/true);
  task_environment_.FastForwardBy(base::Minutes(9));
  EXPECT_EQ(run_count_, 0);

  // Rescheduling replaces the pending delay.
  scheduler->Schedule(base::Minutes(20), /*persist_across_restarts=*/true);
  task_environment_.FastForwardBy(base::Minutes(10));
  EXPECT_EQ(run_count_, 0);

  task_environment_.FastForwardBy(base::Minutes(10));
  EXPECT_EQ(run_count_, 1);

  // Cancelling suppresses firing.
  scheduler->Schedule(base::Minutes(5), /*persist_across_restarts=*/true);
  scheduler->Cancel();
  task_environment_.FastForwardBy(base::Minutes(10));
  EXPECT_EQ(run_count_, 1);
}

#if BUILDFLAG(IS_ANDROID)
TEST_F(GlicNetworkWarmupSchedulerTest,
       AndroidSchedulesOneOffInfoAndTimerWinsRace) {
  auto scheduler = CreateScheduler();

  // Cancel() and non-persistent Schedule() do not call BTS::Cancel when no BTS
  // job has been scheduled.
  scheduler->Cancel();
  scheduler->Schedule(base::Hours(1), /*persist_across_restarts=*/false);
  EXPECT_TRUE(fake_bts_.scheduled_tasks().empty());
  EXPECT_TRUE(fake_bts_.cancelled_task_ids().empty());

  scheduler->Schedule(base::Hours(6), /*persist_across_restarts=*/true);
  ASSERT_EQ(fake_bts_.scheduled_tasks().size(), 1u);
  const auto& task = fake_bts_.scheduled_tasks()[0];
  EXPECT_EQ(task.task_id, background_task::TaskIds::GLIC_NETWORK_WARMUP_JOB_ID);
  EXPECT_EQ(task.network_type,
            background_task::TaskInfo::NetworkType::UNMETERED);
  EXPECT_TRUE(task.is_persisted);
  EXPECT_TRUE(task.update_current);
  ASSERT_TRUE(task.one_off_info.has_value());
  EXPECT_FALSE(task.periodic_info.has_value());
  EXPECT_TRUE(task.one_off_info->expires_after_window_end_time);
  EXPECT_EQ(task.one_off_info->window_start_time_ms,
            base::Hours(6).InMilliseconds());
  EXPECT_EQ(task.one_off_info->window_end_time_ms,
            base::Hours(30).InMilliseconds());

  // First-in-wins: timer cancels the BTS job once, and a follow-up Cancel()
  // does not double-cancel.
  task_environment_.FastForwardBy(base::Hours(6));
  EXPECT_EQ(run_count_, 1);
  EXPECT_TRUE(deferred_on_finished_.is_null());
  ASSERT_EQ(fake_bts_.cancelled_task_ids().size(), 1u);
  EXPECT_EQ(fake_bts_.cancelled_task_ids()[0],
            background_task::TaskIds::GLIC_NETWORK_WARMUP_JOB_ID);
  scheduler->Cancel();
  EXPECT_EQ(fake_bts_.cancelled_task_ids().size(), 1u);

  // Switching from persisted to non-persistent cancels BTS once; repeated
  // non-persistent schedules do not cancel again.
  scheduler->Schedule(base::Hours(6), /*persist_across_restarts=*/true);
  scheduler->Schedule(base::Hours(1), /*persist_across_restarts=*/false);
  scheduler->Schedule(base::Hours(1), /*persist_across_restarts=*/false);
  EXPECT_EQ(fake_bts_.cancelled_task_ids().size(), 2u);
}

TEST_F(GlicNetworkWarmupSchedulerTest,
       AndroidBackgroundTaskWinsRaceAndDefersReschedule) {
  auto scheduler = CreateScheduler(/*allow_cellular=*/true);

  scheduler->Schedule(base::Hours(6), /*persist_across_restarts=*/true);
  ASSERT_EQ(fake_bts_.scheduled_tasks().size(), 1u);
  EXPECT_EQ(fake_bts_.scheduled_tasks()[0].network_type,
            background_task::TaskInfo::NetworkType::ANY);

  // BTS fires before the 6h timer and stops the in-process timer.
  std::optional<bool> bts_needs_reschedule;
  size_t tasks_when_finished = 0;
  scheduler->OnBackgroundTaskStarted(base::BindOnce(
      [](std::optional<bool>* out, size_t* tasks_when_finished,
         const FakeBackgroundTaskScheduler* fake_bts, bool needs_reschedule) {
        *out = needs_reschedule;
        *tasks_when_finished = fake_bts->scheduled_tasks().size();
      },
      &bts_needs_reschedule, &tasks_when_finished, &fake_bts_));
  EXPECT_EQ(run_count_, 1);
  EXPECT_FALSE(bts_needs_reschedule.has_value());

  task_environment_.FastForwardBy(base::Hours(6));
  EXPECT_EQ(run_count_, 1);

  // Rescheduling while BTS is active is deferred until after
  // TaskFinishedCallback runs so it does not preempt the active job.
  scheduler->Schedule(base::Days(1), /*persist_across_restarts=*/true);
  EXPECT_EQ(fake_bts_.scheduled_tasks().size(), 1u);

  std::move(deferred_on_finished_).Run();
  EXPECT_EQ(bts_needs_reschedule, std::optional<bool>(false));
  EXPECT_EQ(tasks_when_finished, 1u);
  ASSERT_EQ(fake_bts_.scheduled_tasks().size(), 2u);
  EXPECT_EQ(fake_bts_.scheduled_tasks()[1].one_off_info->window_start_time_ms,
            base::Days(1).InMilliseconds());
}

TEST_F(GlicNetworkWarmupSchedulerTest, AndroidActiveBackgroundTaskGuards) {
  auto scheduler = CreateScheduler();
  std::optional<bool> finished;

  // Cancel() while active drops pending BTS delay without calling BTS::Cancel.
  scheduler->OnBackgroundTaskStarted(CaptureBool(&finished));
  scheduler->Schedule(base::Hours(4), /*persist_across_restarts=*/true);
  scheduler->Cancel();
  EXPECT_TRUE(fake_bts_.cancelled_task_ids().empty());
  std::move(deferred_on_finished_).Run();
  EXPECT_EQ(finished, std::optional<bool>(false));
  EXPECT_TRUE(fake_bts_.scheduled_tasks().empty());
  task_environment_.FastForwardBy(base::Hours(4));
  EXPECT_EQ(run_count_, 1);

  // Non-persistent Schedule() while active drops pending BTS delay and arms
  // only the in-process timer.
  finished.reset();
  scheduler->OnBackgroundTaskStarted(CaptureBool(&finished));
  scheduler->Schedule(base::Hours(4), /*persist_across_restarts=*/true);
  scheduler->Schedule(base::Hours(2), /*persist_across_restarts=*/false);
  EXPECT_TRUE(fake_bts_.cancelled_task_ids().empty());
  std::move(deferred_on_finished_).Run();
  EXPECT_EQ(finished, std::optional<bool>(false));
  EXPECT_TRUE(fake_bts_.scheduled_tasks().empty());
  task_environment_.FastForwardBy(base::Hours(2));
  EXPECT_EQ(run_count_, 3);

  // OnBackgroundTaskStopped() when inactive is a no-op.
  EXPECT_FALSE(scheduler->OnBackgroundTaskStopped());
  EXPECT_EQ(cancel_count_, 0);

  // Stopping while active ignores stale on_finished and marks BTS as scheduled
  // (since JobScheduler will reschedule it) so a later Cancel() cancels it.
  finished.reset();
  scheduler->OnBackgroundTaskStarted(CaptureBool(&finished));
  scheduler->Schedule(base::Days(1), /*persist_across_restarts=*/true);
  EXPECT_TRUE(scheduler->OnBackgroundTaskStopped());
  EXPECT_EQ(cancel_count_, 1);
  std::move(deferred_on_finished_).Run();
  EXPECT_FALSE(finished.has_value());
  EXPECT_TRUE(fake_bts_.scheduled_tasks().empty());
  scheduler->Cancel();
  EXPECT_EQ(fake_bts_.cancelled_task_ids().size(), 1u);

  // Destructor while active finishes the callback with false without
  // scheduling or cancelling BTS.
  finished.reset();
  scheduler->OnBackgroundTaskStarted(CaptureBool(&finished));
  scheduler->Schedule(base::Days(1), /*persist_across_restarts=*/true);
  scheduler.reset();
  EXPECT_EQ(finished, std::optional<bool>(false));
  EXPECT_TRUE(fake_bts_.scheduled_tasks().empty());
  EXPECT_EQ(fake_bts_.cancelled_task_ids().size(), 1u);

  // Destructor while idle preserves a persisted BTS job across restarts.
  {
    auto idle_scheduler = CreateScheduler();
    idle_scheduler->Schedule(base::Days(1), /*persist_across_restarts=*/true);
    ASSERT_EQ(fake_bts_.scheduled_tasks().size(), 1u);
  }
  EXPECT_EQ(fake_bts_.cancelled_task_ids().size(), 1u);
}

TEST(GlicNetworkWarmupBackgroundTaskTest, DisabledFeatureSkipsLookup) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(features::kGlicNetworkWarmup);
  content::BrowserTaskEnvironment task_environment;
  auto profile = CreateTestingProfileWithoutGlicService();

  int lookup_count = 0;
  GlicNetworkWarmupBackgroundTask task(base::BindRepeating(
      [](int* count, Profile*) -> GlicNetworkWarmupScheduler* {
        ++(*count);
        return nullptr;
      },
      &lookup_count));

  std::optional<bool> result;
  task.OnStartTaskWithFullBrowser(background_task::TaskParameters(),
                                  CaptureBool(&result), profile.get());
  EXPECT_EQ(result, std::optional<bool>(false));
  EXPECT_EQ(lookup_count, 0);
}

TEST(GlicNetworkWarmupBackgroundTaskTest, DispatchesAndHandlesLifecycle) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(features::kGlicNetworkWarmup);
  content::BrowserTaskEnvironment task_environment;
  auto profile = CreateTestingProfileWithoutGlicService();

  // Null profile and null scheduler finish without reschedule.
  GlicNetworkWarmupBackgroundTask null_task(base::BindRepeating(
      [](Profile*) -> GlicNetworkWarmupScheduler* { return nullptr; }));
  std::optional<bool> result;
  null_task.OnStartTaskWithFullBrowser(background_task::TaskParameters(),
                                       CaptureBool(&result), nullptr);
  EXPECT_EQ(result, std::optional<bool>(false));

  result.reset();
  null_task.OnStartTaskWithFullBrowser(background_task::TaskParameters(),
                                       CaptureBool(&result), profile.get());
  EXPECT_EQ(result, std::optional<bool>(false));

  // Full browser forwards to scheduler, and OnStopTask cancels and reschedules.
  int run_count = 0;
  int cancel_count = 0;
  base::OnceClosure deferred_finished;
  auto scheduler = GlicNetworkWarmupScheduler::Create(
      /*allow_cellular=*/false,
      base::BindRepeating(
          [](int* count, base::OnceClosure* out, base::OnceClosure done) {
            ++(*count);
            *out = std::move(done);
          },
          &run_count, &deferred_finished),
      base::BindRepeating([](int* count) { ++(*count); }, &cancel_count));
  auto lookup = base::BindRepeating(
      [](GlicNetworkWarmupScheduler* ptr, Profile*) { return ptr; },
      scheduler.get());

  GlicNetworkWarmupBackgroundTask full_task(lookup);
  result.reset();
  full_task.OnStartTaskWithFullBrowser(background_task::TaskParameters(),
                                       CaptureBool(&result), profile.get());
  EXPECT_EQ(run_count, 1);
  EXPECT_FALSE(result.has_value());
  EXPECT_TRUE(full_task.OnStopTask(background_task::TaskParameters()));
  EXPECT_EQ(cancel_count, 1);

  // Reduced mode defers until OnFullBrowserLoaded().
  GlicNetworkWarmupBackgroundTask reduced_task(lookup);
  result.reset();
  reduced_task.OnStartTaskInReducedMode(background_task::TaskParameters(),
                                        CaptureBool(&result), nullptr);
  EXPECT_EQ(run_count, 1);
  reduced_task.OnFullBrowserLoaded(profile.get());
  EXPECT_EQ(run_count, 2);
  std::move(deferred_finished).Run();
  EXPECT_EQ(result, std::optional<bool>(false));

  // Stopping in reduced mode clears the callback and requests reschedule.
  GlicNetworkWarmupBackgroundTask stopped_task(lookup);
  result.reset();
  stopped_task.OnStartTaskInReducedMode(background_task::TaskParameters(),
                                        CaptureBool(&result), nullptr);
  EXPECT_TRUE(stopped_task.OnStopTask(background_task::TaskParameters()));
  stopped_task.OnFullBrowserLoaded(profile.get());
  EXPECT_EQ(run_count, 2);
  EXPECT_FALSE(result.has_value());
}
#endif  // BUILDFLAG(IS_ANDROID)

}  // namespace
}  // namespace glic
