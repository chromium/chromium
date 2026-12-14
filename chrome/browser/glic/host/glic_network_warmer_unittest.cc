// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/glic/host/glic_network_warmer.h"

#include <memory>
#include <utility>
#include <vector>

#include "base/functional/bind.h"
#include "base/run_loop.h"
#include "base/task/sequenced_task_runner.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "chrome/browser/glic/glic_pref_names.h"
#include "chrome/browser/glic/glic_warming_checks.h"
#include "chrome/browser/glic/host/glic_network_warmup_scheduler.h"
#include "chrome/browser/glic/public/features.h"
#include "chrome/browser/glic/public/glic_enabling.h"
#include "chrome/browser/glic/public/glic_provider_spec.h"
#include "chrome/browser/glic/public/provider_features.h"
#include "chrome/browser/preloading/preloading_prefs.h"
#include "chrome/common/chrome_features.h"
#include "chrome/test/base/testing_browser_process.h"
#include "chrome/test/base/testing_profile.h"
#include "chrome/test/base/testing_profile_manager.h"
#include "components/prefs/pref_service.h"
#include "content/public/test/browser_task_environment.h"
#include "net/base/mock_network_change_notifier.h"
#include "net/http/http_response_headers.h"
#include "services/network/public/cpp/url_loader_completion_status.h"
#include "services/network/public/cpp/weak_wrapper_shared_url_loader_factory.h"
#include "services/network/public/mojom/link_header.mojom.h"
#include "services/network/public/mojom/parsed_headers.mojom.h"
#include "services/network/public/mojom/url_response_head.mojom.h"
#include "services/network/test/test_url_loader_factory.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

#if BUILDFLAG(IS_ANDROID)
#include "components/background_task_scheduler/background_task_scheduler.h"
#endif

namespace glic {
namespace {

class FakeWarmupScheduler : public GlicNetworkWarmupScheduler {
 public:
  struct ScheduleCall {
    base::TimeDelta delay;
    bool persist_across_restarts = true;
  };

  FakeWarmupScheduler(base::RepeatingCallback<void(base::OnceClosure)> on_run,
                      base::RepeatingClosure on_cancel)
      : on_run_(std::move(on_run)), on_cancel_(std::move(on_cancel)) {}

  void Schedule(base::TimeDelta delay, bool persist_across_restarts) override {
    schedule_calls_.push_back({delay, persist_across_restarts});
  }

  void Cancel() override { ++cancel_count_; }

  void TriggerRun(base::OnceClosure on_finished) {
    on_run_.Run(std::move(on_finished));
  }

  void TriggerCancel() { on_cancel_.Run(); }

  const std::vector<ScheduleCall>& schedule_calls() const {
    return schedule_calls_;
  }
  int cancel_count() const { return cancel_count_; }

 private:
  base::RepeatingCallback<void(base::OnceClosure)> on_run_;
  base::RepeatingClosure on_cancel_;
  std::vector<ScheduleCall> schedule_calls_;
  int cancel_count_ = 0;
};

GlicNetworkWarmupController::SchedulerFactory MakeFakeSchedulerFactory(
    FakeWarmupScheduler** out_scheduler) {
  return base::BindRepeating(
      [](FakeWarmupScheduler** out, bool /*allow_cellular*/,
         base::RepeatingCallback<void(base::OnceClosure)> on_run,
         base::RepeatingClosure on_cancel)
          -> std::unique_ptr<GlicNetworkWarmupScheduler> {
        auto scheduler = std::make_unique<FakeWarmupScheduler>(
            std::move(on_run), std::move(on_cancel));
        *out = scheduler.get();
        return scheduler;
      },
      out_scheduler);
}

network::mojom::URLResponseHeadPtr MakeEntryResponseWithPreloadLink(
    const GURL& subresource_url) {
  auto head = network::mojom::URLResponseHead::New();
  head->headers = net::HttpResponseHeaders::TryToCreate("HTTP/1.1 200 OK\r\n");
  head->parsed_headers = network::mojom::ParsedHeaders::New();
  auto link = network::mojom::LinkHeader::New();
  link->href = subresource_url;
  link->rel = network::mojom::LinkRelAttribute::kPreload;
  link->as = network::mojom::LinkAsAttribute::kScript;
  head->parsed_headers->link_headers.push_back(std::move(link));
  return head;
}

#if BUILDFLAG(IS_ANDROID)
class NoOpBackgroundTaskScheduler
    : public background_task::BackgroundTaskScheduler {
 public:
  bool Schedule(const background_task::TaskInfo& task_info) override {
    return true;
  }
  void Cancel(background_task::TaskIds task_id) override {}
};
#endif  // BUILDFLAG(IS_ANDROID)

class GlicNetworkWarmerTest : public testing::Test {
 protected:
  // Ensures ScopedFeatureList is initialized before BrowserTaskEnvironment
  // spawns thread pool workers and destroyed after they stop.
  struct ScopedFeatureInitializer {
    ScopedFeatureInitializer(
        const std::vector<base::test::FeatureRefAndParams>& enabled_features,
        const std::vector<base::test::FeatureRef>& disabled_features) {
      list.InitWithFeaturesAndParameters(enabled_features, disabled_features);
    }
    base::test::ScopedFeatureList list;
  };

  GlicNetworkWarmerTest()
      : GlicNetworkWarmerTest({{features::kGlic, {}},
                               {features::kGlicRollout, {}},
                               {features::kGlicNoWebview, {}},
                               {features::kGlicNetworkWarmup, {}}},
                              {}) {}

  GlicNetworkWarmerTest(
      const std::vector<base::test::FeatureRefAndParams>& enabled_features,
      const std::vector<base::test::FeatureRef>& disabled_features)
      : feature_list_(enabled_features, disabled_features),
        task_environment_(base::test::TaskEnvironment::TimeSource::MOCK_TIME),
        profile_manager_(TestingBrowserProcess::GetGlobal()) {}

  void SetUp() override {
#if BUILDFLAG(IS_ANDROID)
    GlicNetworkWarmupScheduler::SetBackgroundTaskSchedulerForTesting(
        &fake_bts_);
#endif
    ASSERT_TRUE(profile_manager_.SetUp());
    profile_ = profile_manager_.CreateTestingProfile("test_profile");
    bypass_enablement_ = std::make_unique<
        GlicEnabling::ScopedBypassEnablementChecksForTesting>();
    mock_notifier_ = net::test::MockNetworkChangeNotifier::Create();
    mock_notifier_->SetConnectionType(
        net::NetworkChangeNotifier::CONNECTION_WIFI);
    mock_notifier_->SetConnectionCost(
        net::NetworkChangeNotifier::CONNECTION_COST_UNMETERED);
  }

  void TearDown() override {
#if BUILDFLAG(IS_ANDROID)
    GlicNetworkWarmupScheduler::SetBackgroundTaskSchedulerForTesting(nullptr);
#endif
  }

  ScopedFeatureInitializer feature_list_;
  content::BrowserTaskEnvironment task_environment_;
  TestingProfileManager profile_manager_;
  raw_ptr<TestingProfile> profile_ = nullptr;
  std::unique_ptr<GlicEnabling::ScopedBypassEnablementChecksForTesting>
      bypass_enablement_;
  std::unique_ptr<net::test::MockNetworkChangeNotifier> mock_notifier_;
#if BUILDFLAG(IS_ANDROID)
  NoOpBackgroundTaskScheduler fake_bts_;
#endif
};

class GlicNetworkWarmerFeatureDisabledTest : public GlicNetworkWarmerTest {
 protected:
  GlicNetworkWarmerFeatureDisabledTest()
      : GlicNetworkWarmerTest({{features::kGlic, {}},
                               {features::kGlicRollout, {}},
                               {features::kGlicNoWebview, {}}},
                              {features::kGlicNetworkWarmup}) {}
};

class GlicNetworkWarmerAllowCellularTest : public GlicNetworkWarmerTest {
 protected:
  GlicNetworkWarmerAllowCellularTest()
      : GlicNetworkWarmerTest(
            {{features::kGlic, {}},
             {features::kGlicRollout, {}},
             {features::kGlicNoWebview, {}},
             {features::kGlicNetworkWarmup,
              {{features::kGlicNetworkWarmupAllowCellularParam, "true"}}}},
            {}) {}
};

class GlicNetworkWarmerNonPositiveIntervalTest : public GlicNetworkWarmerTest {
 protected:
  GlicNetworkWarmerNonPositiveIntervalTest()
      : GlicNetworkWarmerTest(
            {{features::kGlic, {}},
             {features::kGlicRollout, {}},
             {features::kGlicNoWebview, {}},
             {features::kGlicNetworkWarmup,
              {{features::kGlicNetworkWarmupIntervalParam, "0s"}}}},
            {}) {}
};

TEST_F(GlicNetworkWarmerFeatureDisabledTest,
       ShouldWarmForProfile_FeatureDisabled) {
  EXPECT_FALSE(GlicNetworkWarmupController(profile_).ShouldWarm());
}

TEST_F(GlicNetworkWarmerTest, ShouldWarmForProfile_RequiresReadyAndConsented) {
  // Without ScopedBypassEnablementChecksForTesting, a default TestingProfile
  // is signed out and unconsented, so warmup must be skipped.
  bypass_enablement_.reset();
  EXPECT_FALSE(GlicNetworkWarmupController(profile_).ShouldWarm());
}

TEST_F(GlicNetworkWarmerTest,
       ShouldWarmForProfile_RespectsPreloadPagesSetting) {
  GlicNetworkWarmupController controller(profile_);
  EXPECT_TRUE(controller.ShouldWarm());

  prefetch::SetPreloadPagesState(profile_->GetPrefs(),
                                 prefetch::PreloadPagesState::kNoPreloading);
  EXPECT_FALSE(controller.ShouldWarm());

  prefetch::SetPreloadPagesState(
      profile_->GetPrefs(), prefetch::PreloadPagesState::kStandardPreloading);
  EXPECT_TRUE(controller.ShouldWarm());
}

TEST_F(GlicNetworkWarmerTest, ShouldWarmForProfile_RespectsDailyInterval) {
  GlicNetworkWarmupController controller(profile_);

  // Initially never warmed: should warm immediately.
  EXPECT_TRUE(controller.ShouldWarm());
  EXPECT_EQ(controller.GetDelayUntilNextWarmup(), base::TimeDelta());

  // Record a warmup now.
  profile_->GetPrefs()->SetTime(prefs::kGlicLastNetworkWarmupTime,
                                base::Time::Now());
  EXPECT_FALSE(controller.ShouldWarm());
  EXPECT_EQ(controller.GetDelayUntilNextWarmup(), base::Days(1));

  // Advance 12 hours: still within the 24-hour interval.
  task_environment_.FastForwardBy(base::Hours(12));
  EXPECT_FALSE(controller.ShouldWarm());
  EXPECT_EQ(controller.GetDelayUntilNextWarmup(), base::Hours(12));

  // Advance another 12 hours (total 24h): now due for warmup again.
  task_environment_.FastForwardBy(base::Hours(12));
  EXPECT_TRUE(controller.ShouldWarm());
  EXPECT_EQ(controller.GetDelayUntilNextWarmup(), base::TimeDelta());
}

TEST_F(GlicNetworkWarmerNonPositiveIntervalTest, ClampsIntervalToMinimum) {
  GlicNetworkWarmupController controller(profile_);
  profile_->GetPrefs()->SetTime(prefs::kGlicLastNetworkWarmupTime,
                                base::Time::Now());

  EXPECT_FALSE(controller.ShouldWarm());
  EXPECT_EQ(controller.GetDelayUntilNextWarmup(),
            GlicNetworkWarmupController::kMinWarmupInterval);
}

TEST_F(GlicNetworkWarmerTest,
       ShouldWarmForProfile_SkipsCellularAndMeteredByDefault) {
  GlicNetworkWarmupController controller(profile_);

  // NetworkChangeNotifier::IsOffline() is not reliable across platforms, so
  // CONNECTION_NONE does not block warmup; the fetch itself fails fast if
  // truly offline.
  mock_notifier_->SetConnectionType(
      net::NetworkChangeNotifier::CONNECTION_NONE);
  EXPECT_TRUE(controller.IsNetworkSuitableForWarming());
  EXPECT_TRUE(controller.ShouldWarm());

  mock_notifier_->SetConnectionType(net::NetworkChangeNotifier::CONNECTION_4G);
  EXPECT_FALSE(controller.IsNetworkSuitableForWarming());
  EXPECT_FALSE(controller.ShouldWarm());

  mock_notifier_->SetConnectionType(
      net::NetworkChangeNotifier::CONNECTION_WIFI);
  mock_notifier_->SetConnectionCost(
      net::NetworkChangeNotifier::CONNECTION_COST_METERED);
  EXPECT_FALSE(controller.IsNetworkSuitableForWarming());
  EXPECT_FALSE(controller.ShouldWarm());

  mock_notifier_->SetConnectionCost(
      net::NetworkChangeNotifier::CONNECTION_COST_UNMETERED);
  EXPECT_TRUE(controller.IsNetworkSuitableForWarming());
  EXPECT_TRUE(controller.ShouldWarm());
}

TEST_F(GlicNetworkWarmerAllowCellularTest,
       ShouldWarmForProfile_AllowsCellularWhenConfigured) {
  mock_notifier_->SetConnectionType(net::NetworkChangeNotifier::CONNECTION_4G);
  GlicNetworkWarmupController controller(profile_);
  EXPECT_TRUE(controller.IsNetworkSuitableForWarming());
  EXPECT_TRUE(controller.ShouldWarm());
}

TEST_F(GlicNetworkWarmerTest,
       ScheduleStartupWarmup_DoesNotEmitWarmingSchedulerHistograms) {
  base::HistogramTester histograms;
  GlicNetworkWarmupController controller(profile_);
  controller.ScheduleStartupWarmup();
  histograms.ExpectTotalCount("Glic.WarmingScheduler.SchedulingMethod", 0);
  histograms.ExpectTotalCount("Glic.WarmingScheduler.TimeToIdle", 0);
}

TEST_F(GlicNetworkWarmerTest, FutureLastWarmupTimestampIsDueImmediately) {
  GlicNetworkWarmupController controller(profile_);
  profile_->GetPrefs()->SetTime(prefs::kGlicLastNetworkWarmupTime,
                                base::Time::Now() + base::Days(365));

  EXPECT_EQ(controller.GetDelayUntilNextWarmup(), base::TimeDelta());
  EXPECT_TRUE(controller.ShouldWarm());
}

TEST_F(GlicNetworkWarmerTest,
       IneligibleProfileDoesNotAttachConnectionObserverOnCellular) {
  bypass_enablement_.reset();
  mock_notifier_->SetConnectionType(net::NetworkChangeNotifier::CONNECTION_4G);

  GlicNetworkWarmupController controller(profile_);
  controller.MaybeStartWarmup();
  EXPECT_FALSE(controller.HasConnectionObserverForTesting());
}

TEST_F(GlicNetworkWarmerTest, ShouldWarmForProfile_RequiresPinnedToTabstrip) {
  GlicNetworkWarmupController controller(profile_);
  EXPECT_TRUE(controller.ShouldWarm());

  profile_->GetPrefs()->SetBoolean(prefs::kGlicPinnedToTabstrip, false);
  EXPECT_FALSE(controller.ShouldWarm());

  profile_->GetPrefs()->SetBoolean(prefs::kGlicPinnedToTabstrip, true);
  EXPECT_TRUE(controller.ShouldWarm());
}

TEST_F(GlicNetworkWarmerTest,
       ShouldWarmForProfile_RespectsPrewarmingEnabledForTesting) {
  GlicNetworkWarmupController controller(profile_);
  EXPECT_TRUE(controller.ShouldWarm());

  SetPrewarmingEnabledForTesting(false);
  EXPECT_FALSE(controller.ShouldWarm());

  SetPrewarmingEnabledForTesting(true);
  EXPECT_TRUE(controller.ShouldWarm());
}

TEST_F(GlicNetworkWarmerTest, ConsumerProviderSpecSupportsNetworkWarmup) {
  EXPECT_TRUE(
      GetGlicProviderSpec(profile_).GetNetworkWarmupFeatureParams().enabled);
}

TEST_F(GlicNetworkWarmerFeatureDisabledTest,
       ScheduleStartupWarmup_DoesNothingWhenDisabled) {
  FakeWarmupScheduler* scheduler_ptr = nullptr;
  GlicNetworkWarmupController controller(
      profile_, MakeFakeSchedulerFactory(&scheduler_ptr));

  controller.ScheduleStartupWarmup();
  EXPECT_EQ(scheduler_ptr->cancel_count(), 0);
  EXPECT_TRUE(scheduler_ptr->schedule_calls().empty());
}

TEST_F(GlicNetworkWarmerTest,
       MaybeStartWarmup_IneligibleProfileSchedulesNonPersistentBackoff) {
  // Even when a recent warmup timestamp exists, an ineligible profile must not
  // persist a background wakeup.
  profile_->GetPrefs()->SetTime(prefs::kGlicLastNetworkWarmupTime,
                                base::Time::Now());
  bypass_enablement_.reset();

  FakeWarmupScheduler* scheduler_ptr = nullptr;
  GlicNetworkWarmupController controller(
      profile_, MakeFakeSchedulerFactory(&scheduler_ptr));

  controller.MaybeStartWarmup();
  ASSERT_EQ(scheduler_ptr->schedule_calls().size(), 1u);
  EXPECT_EQ(scheduler_ptr->schedule_calls()[0].delay, base::Hours(1));
  EXPECT_FALSE(scheduler_ptr->schedule_calls()[0].persist_across_restarts);
  EXPECT_FALSE(controller.HasConnectionObserverForTesting());
}

TEST_F(GlicNetworkWarmerTest,
       MaybeStartWarmup_RespectsRemainingIntervalWithPersistentSchedule) {
  profile_->GetPrefs()->SetTime(prefs::kGlicLastNetworkWarmupTime,
                                base::Time::Now() - base::Hours(6));

  FakeWarmupScheduler* scheduler_ptr = nullptr;
  GlicNetworkWarmupController controller(
      profile_, MakeFakeSchedulerFactory(&scheduler_ptr));

  controller.MaybeStartWarmup();
  ASSERT_EQ(scheduler_ptr->schedule_calls().size(), 1u);
  EXPECT_EQ(scheduler_ptr->schedule_calls()[0].delay, base::Hours(18));
  EXPECT_TRUE(scheduler_ptr->schedule_calls()[0].persist_across_restarts);
}

TEST_F(GlicNetworkWarmerTest,
       MaybeStartWarmup_CellularSchedulesPersistentRetryAndAttachesObserver) {
  mock_notifier_->SetConnectionType(net::NetworkChangeNotifier::CONNECTION_4G);

  FakeWarmupScheduler* scheduler_ptr = nullptr;
  GlicNetworkWarmupController controller(
      profile_, MakeFakeSchedulerFactory(&scheduler_ptr));

  controller.MaybeStartWarmup();
  EXPECT_TRUE(controller.HasConnectionObserverForTesting());
  ASSERT_EQ(scheduler_ptr->schedule_calls().size(), 1u);
  EXPECT_EQ(scheduler_ptr->schedule_calls()[0].delay, base::Hours(1));
  EXPECT_TRUE(scheduler_ptr->schedule_calls()[0].persist_across_restarts);
}

TEST_F(GlicNetworkWarmerTest,
       RunScheduledWarmup_FinishesSynchronouslyWhenSkipped) {
  profile_->GetPrefs()->SetTime(prefs::kGlicLastNetworkWarmupTime,
                                base::Time::Now() - base::Hours(6));

  FakeWarmupScheduler* scheduler_ptr = nullptr;
  GlicNetworkWarmupController controller(
      profile_, MakeFakeSchedulerFactory(&scheduler_ptr));

  bool finished = false;
  scheduler_ptr->TriggerRun(
      base::BindOnce([](bool* out) { *out = true; }, &finished));
  EXPECT_TRUE(finished);
  EXPECT_FALSE(controller.HasActiveWarmerForTesting());
  ASSERT_EQ(scheduler_ptr->schedule_calls().size(), 1u);
  EXPECT_EQ(scheduler_ptr->schedule_calls()[0].delay, base::Hours(18));
  EXPECT_TRUE(scheduler_ptr->schedule_calls()[0].persist_across_restarts);
}

TEST_F(GlicNetworkWarmerTest,
       RunScheduledWarmup_FinishesAsynchronouslyOnCompletion) {
  network::TestURLLoaderFactory test_url_loader_factory;
  FakeWarmupScheduler* scheduler_ptr = nullptr;
  GlicNetworkWarmupController controller(
      profile_, MakeFakeSchedulerFactory(&scheduler_ptr));
  controller.SetURLLoaderFactoryForTesting(
      test_url_loader_factory.GetSafeWeakWrapper());

  base::test::TestFuture<void> finished;
  scheduler_ptr->TriggerRun(finished.GetCallback());
  EXPECT_FALSE(finished.IsReady());
  EXPECT_TRUE(controller.HasActiveWarmerForTesting());
  ASSERT_EQ(test_url_loader_factory.NumPending(), 1);

  const GURL entry_url =
      test_url_loader_factory.GetPendingRequest(0)->request.url;
  const GURL subresource_url("https://example.com/bundle.js");
  test_url_loader_factory.AddResponse(subresource_url.spec(), "console.log(1)");
  ASSERT_TRUE(test_url_loader_factory.SimulateResponseForPendingRequest(
      entry_url, network::URLLoaderCompletionStatus(net::OK),
      MakeEntryResponseWithPreloadLink(subresource_url), ""));

  ASSERT_TRUE(finished.Wait());
  EXPECT_FALSE(controller.HasActiveWarmerForTesting());
  EXPECT_FALSE(profile_->GetPrefs()
                   ->GetTime(prefs::kGlicLastNetworkWarmupTime)
                   .is_null());
  ASSERT_EQ(scheduler_ptr->schedule_calls().size(), 1u);
  EXPECT_EQ(scheduler_ptr->schedule_calls()[0].delay, base::Days(1));
  EXPECT_TRUE(scheduler_ptr->schedule_calls()[0].persist_across_restarts);
}

TEST_F(GlicNetworkWarmerTest,
       RunScheduledWarmup_OverwritesCallbackWhenAlreadyInFlight) {
  network::TestURLLoaderFactory test_url_loader_factory;
  FakeWarmupScheduler* scheduler_ptr = nullptr;
  GlicNetworkWarmupController controller(
      profile_, MakeFakeSchedulerFactory(&scheduler_ptr));
  controller.SetURLLoaderFactoryForTesting(
      test_url_loader_factory.GetSafeWeakWrapper());

  bool first_finished = false;
  scheduler_ptr->TriggerRun(
      base::BindOnce([](bool* out) { *out = true; }, &first_finished));
  ASSERT_EQ(test_url_loader_factory.NumPending(), 1);

  // A second scheduled run while the warmup is still in flight replaces the
  // pending callback without running the superseded one.
  base::test::TestFuture<void> second_finished;
  scheduler_ptr->TriggerRun(second_finished.GetCallback());
  EXPECT_FALSE(first_finished);
  EXPECT_FALSE(second_finished.IsReady());
  EXPECT_EQ(test_url_loader_factory.NumPending(), 1);

  const GURL entry_url =
      test_url_loader_factory.GetPendingRequest(0)->request.url;
  const GURL subresource_url("https://example.com/bundle.js");
  test_url_loader_factory.AddResponse(subresource_url.spec(), "console.log(1)");
  ASSERT_TRUE(test_url_loader_factory.SimulateResponseForPendingRequest(
      entry_url, network::URLLoaderCompletionStatus(net::OK),
      MakeEntryResponseWithPreloadLink(subresource_url), ""));

  ASSERT_TRUE(second_finished.Wait());
  EXPECT_FALSE(first_finished);
}

TEST_F(GlicNetworkWarmerTest,
       RunScheduledWarmup_RevokedEligibilityWhileInFlightDoesNotPersist) {
  network::TestURLLoaderFactory test_url_loader_factory;
  FakeWarmupScheduler* scheduler_ptr = nullptr;
  GlicNetworkWarmupController controller(
      profile_, MakeFakeSchedulerFactory(&scheduler_ptr));
  controller.SetURLLoaderFactoryForTesting(
      test_url_loader_factory.GetSafeWeakWrapper());

  base::test::TestFuture<void> finished;
  scheduler_ptr->TriggerRun(finished.GetCallback());
  ASSERT_EQ(test_url_loader_factory.NumPending(), 1);

  // Revoke eligibility while the warmup is in flight.
  bypass_enablement_.reset();

  const GURL entry_url =
      test_url_loader_factory.GetPendingRequest(0)->request.url;
  const GURL subresource_url("https://example.com/bundle.js");
  test_url_loader_factory.AddResponse(subresource_url.spec(), "console.log(1)");
  ASSERT_TRUE(test_url_loader_factory.SimulateResponseForPendingRequest(
      entry_url, network::URLLoaderCompletionStatus(net::OK),
      MakeEntryResponseWithPreloadLink(subresource_url), ""));

  ASSERT_TRUE(finished.Wait());
  ASSERT_EQ(scheduler_ptr->schedule_calls().size(), 1u);
  EXPECT_EQ(scheduler_ptr->schedule_calls()[0].delay, base::Hours(1));
  EXPECT_FALSE(scheduler_ptr->schedule_calls()[0].persist_across_restarts);
}

TEST_F(GlicNetworkWarmerTest,
       CancelActiveWarmup_CancelsInFlightRequestAndDropsCallback) {
  network::TestURLLoaderFactory test_url_loader_factory;
  FakeWarmupScheduler* scheduler_ptr = nullptr;
  GlicNetworkWarmupController controller(
      profile_, MakeFakeSchedulerFactory(&scheduler_ptr));
  controller.SetURLLoaderFactoryForTesting(
      test_url_loader_factory.GetSafeWeakWrapper());

  bool finished = false;
  scheduler_ptr->TriggerRun(
      base::BindOnce([](bool* out) { *out = true; }, &finished));
  EXPECT_TRUE(controller.HasActiveWarmerForTesting());
  ASSERT_EQ(test_url_loader_factory.NumPending(), 1);

  scheduler_ptr->TriggerCancel();
  base::RunLoop run_loop;
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, run_loop.QuitClosure());
  run_loop.Run();
  EXPECT_FALSE(controller.HasActiveWarmerForTesting());
  EXPECT_FALSE(finished);
}

TEST_F(GlicNetworkWarmerTest, ConnectionObserver_RecoversFromCellularToWifi) {
  network::TestURLLoaderFactory test_url_loader_factory;
  mock_notifier_->SetConnectionType(net::NetworkChangeNotifier::CONNECTION_4G);

  FakeWarmupScheduler* scheduler_ptr = nullptr;
  GlicNetworkWarmupController controller(
      profile_, MakeFakeSchedulerFactory(&scheduler_ptr));
  controller.SetURLLoaderFactoryForTesting(
      test_url_loader_factory.GetSafeWeakWrapper());

  controller.MaybeStartWarmup();
  EXPECT_TRUE(controller.HasConnectionObserverForTesting());
  EXPECT_FALSE(controller.HasActiveWarmerForTesting());

  // Transition to unmetered Wi-Fi: ConnectionObserver should re-trigger
  // MaybeStartWarmup(), detach itself, and start warming.
  base::RunLoop request_started;
  test_url_loader_factory.SetInterceptor(base::BindLambdaForTesting(
      [&](const network::ResourceRequest&) { request_started.Quit(); }));
  mock_notifier_->SetConnectionTypeAndNotifyObservers(
      net::NetworkChangeNotifier::CONNECTION_WIFI);
  request_started.Run();
  EXPECT_FALSE(controller.HasConnectionObserverForTesting());
  EXPECT_TRUE(controller.HasActiveWarmerForTesting());
  EXPECT_EQ(test_url_loader_factory.NumPending(), 1);
}

}  // namespace
}  // namespace glic
