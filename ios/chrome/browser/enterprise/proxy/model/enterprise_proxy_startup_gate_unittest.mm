// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/enterprise/proxy/model/enterprise_proxy_startup_gate.h"

#import <string_view>
#import <vector>

#import "base/test/bind.h"
#import "base/test/metrics/histogram_tester.h"
#import "base/test/task_environment.h"
#import "base/test/test_future.h"
#import "base/time/time.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"

namespace {

constexpr std::string_view kOpenReasonHistogram =
    "Enterprise.SecureGateway.StartupGate.OpenReason";
constexpr std::string_view kTimeToOpenCachedRulesHistogram =
    "Enterprise.SecureGateway.StartupGate.TimeToOpen.CachedRules";
constexpr std::string_view kTimeToOpenNoCachedRulesHistogram =
    "Enterprise.SecureGateway.StartupGate.TimeToOpen.NoCachedRules";
constexpr std::string_view kTimeToRulesAppliedCachedRulesHistogram =
    "Enterprise.SecureGateway.StartupGate.TimeToRulesApplied.CachedRules";
constexpr std::string_view kTimeToRulesAppliedNoCachedRulesHistogram =
    "Enterprise.SecureGateway.StartupGate.TimeToRulesApplied.NoCachedRules";
constexpr std::string_view kHeldNavigationsHistogram =
    "Enterprise.SecureGateway.StartupGate.HeldNavigations";
constexpr std::string_view kBypassedNavigationsHistogram =
    "Enterprise.SecureGateway.StartupGate.BypassedNavigations";

using RuleCacheState = EnterpriseProxyStartupGate::RuleCacheState;

class EnterpriseProxyStartupGateTest : public PlatformTest {
 protected:
  base::test::TaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  base::HistogramTester histogram_tester_;
};

// Tests that the gate starts closed.
TEST_F(EnterpriseProxyStartupGateTest, StartsClosed) {
  EnterpriseProxyStartupGate gate(RuleCacheState::kCachedRules);

  EXPECT_FALSE(gate.IsOpen());
}

// Tests that `OnRulesApplied()` opens the gate with `kRulesApplied` and records
// `TimeToOpen` and `TimeToRulesApplied` with the same sample for cached rules.
TEST_F(EnterpriseProxyStartupGateTest,
       OnRulesAppliedOpensGateAndRecordsCachedRulesMetrics) {
  EnterpriseProxyStartupGate gate(RuleCacheState::kCachedRules);
  task_environment_.FastForwardBy(base::Milliseconds(850));

  gate.OnRulesApplied();

  EXPECT_TRUE(gate.IsOpen());
  histogram_tester_.ExpectUniqueSample(
      kOpenReasonHistogram,
      EnterpriseProxyStartupGate::OpenReason::kRulesApplied, 1);
  histogram_tester_.ExpectUniqueTimeSample(kTimeToOpenCachedRulesHistogram,
                                           base::Milliseconds(850), 1);
  histogram_tester_.ExpectUniqueTimeSample(
      kTimeToRulesAppliedCachedRulesHistogram, base::Milliseconds(850), 1);
  histogram_tester_.ExpectTotalCount(kTimeToOpenNoCachedRulesHistogram, 0);
  histogram_tester_.ExpectTotalCount(kTimeToRulesAppliedNoCachedRulesHistogram,
                                     0);
}

// Tests that `OnRulesApplied()` stops the deadline timer, so that `kDeadline`
// passing afterwards records no other open metrics.
TEST_F(EnterpriseProxyStartupGateTest, OnRulesAppliedStopsDeadlineTimer) {
  EnterpriseProxyStartupGate gate(RuleCacheState::kCachedRules);

  gate.OnRulesApplied();

  EXPECT_EQ(task_environment_.GetPendingMainThreadTaskCount(), 0u);
  task_environment_.FastForwardBy(EnterpriseProxyStartupGate::kDeadline);
  histogram_tester_.ExpectUniqueSample(
      kOpenReasonHistogram,
      EnterpriseProxyStartupGate::OpenReason::kRulesApplied, 1);
  histogram_tester_.ExpectTotalCount(kTimeToOpenCachedRulesHistogram, 1);
}

// Tests that `OnRulesApplied()` records the `NoCachedRules` histograms when not
// all domains had cached rules at creation.
TEST_F(EnterpriseProxyStartupGateTest,
       OnRulesAppliedOpensGateAndRecordsNoCachedRulesMetrics) {
  EnterpriseProxyStartupGate gate(RuleCacheState::kNoCachedRules);
  task_environment_.FastForwardBy(base::Milliseconds(1500));

  gate.OnRulesApplied();

  EXPECT_TRUE(gate.IsOpen());
  histogram_tester_.ExpectUniqueSample(
      kOpenReasonHistogram,
      EnterpriseProxyStartupGate::OpenReason::kRulesApplied, 1);
  histogram_tester_.ExpectUniqueTimeSample(kTimeToOpenNoCachedRulesHistogram,
                                           base::Milliseconds(1500), 1);
  histogram_tester_.ExpectUniqueTimeSample(
      kTimeToRulesAppliedNoCachedRulesHistogram, base::Milliseconds(1500), 1);
  histogram_tester_.ExpectTotalCount(kTimeToOpenCachedRulesHistogram, 0);
  histogram_tester_.ExpectTotalCount(kTimeToRulesAppliedCachedRulesHistogram,
                                     0);
}

// Tests that the gate stays closed until `kDeadline` and opens with `kDeadline`
// when the deadline expires.
TEST_F(EnterpriseProxyStartupGateTest, OpensAtDeadlineAndNotBefore) {
  EnterpriseProxyStartupGate gate(RuleCacheState::kNoCachedRules);

  task_environment_.FastForwardBy(EnterpriseProxyStartupGate::kDeadline -
                                  base::Milliseconds(1));
  EXPECT_FALSE(gate.IsOpen());
  histogram_tester_.ExpectTotalCount(kOpenReasonHistogram, 0);

  task_environment_.FastForwardBy(base::Milliseconds(1));
  EXPECT_TRUE(gate.IsOpen());
  histogram_tester_.ExpectUniqueSample(
      kOpenReasonHistogram, EnterpriseProxyStartupGate::OpenReason::kDeadline,
      1);
  histogram_tester_.ExpectUniqueTimeSample(
      kTimeToOpenNoCachedRulesHistogram, EnterpriseProxyStartupGate::kDeadline,
      1);
  histogram_tester_.ExpectTotalCount(kTimeToRulesAppliedNoCachedRulesHistogram,
                                     0);
}

// Tests that `OnRulesApplied()` after a deadline open records
// `TimeToRulesApplied` with the later time without recording the open metrics
// again.
TEST_F(EnterpriseProxyStartupGateTest,
       OnRulesAppliedAfterDeadlineRecordsTimeToRulesAppliedOnly) {
  EnterpriseProxyStartupGate gate(RuleCacheState::kNoCachedRules);

  task_environment_.FastForwardBy(EnterpriseProxyStartupGate::kDeadline);
  ASSERT_TRUE(gate.IsOpen());

  task_environment_.FastForwardBy(base::Seconds(5));
  gate.OnRulesApplied();

  histogram_tester_.ExpectUniqueSample(
      kOpenReasonHistogram, EnterpriseProxyStartupGate::OpenReason::kDeadline,
      1);
  histogram_tester_.ExpectUniqueTimeSample(
      kTimeToOpenNoCachedRulesHistogram, EnterpriseProxyStartupGate::kDeadline,
      1);
  histogram_tester_.ExpectUniqueTimeSample(
      kTimeToRulesAppliedNoCachedRulesHistogram,
      EnterpriseProxyStartupGate::kDeadline + base::Seconds(5), 1);
}

// Tests that calling `OnRulesApplied()` more than once records histograms only
// once.
TEST_F(EnterpriseProxyStartupGateTest, OnRulesAppliedTwiceRecordsOnce) {
  EnterpriseProxyStartupGate gate(RuleCacheState::kCachedRules);
  task_environment_.FastForwardBy(base::Seconds(1));
  gate.OnRulesApplied();

  task_environment_.FastForwardBy(base::Seconds(2));
  gate.OnRulesApplied();

  histogram_tester_.ExpectUniqueSample(
      kOpenReasonHistogram,
      EnterpriseProxyStartupGate::OpenReason::kRulesApplied, 1);
  histogram_tester_.ExpectUniqueTimeSample(kTimeToOpenCachedRulesHistogram,
                                           base::Seconds(1), 1);
  histogram_tester_.ExpectUniqueTimeSample(
      kTimeToRulesAppliedCachedRulesHistogram, base::Seconds(1), 1);
}

// Tests that destroying the gate before it opens stops the timer, drops pending
// waiters without running them, and records no open metrics.
TEST_F(EnterpriseProxyStartupGateTest, DestroyingBeforeOpenRecordsNoMetrics) {
  bool waiter_ran = false;
  {
    EnterpriseProxyStartupGate gate(RuleCacheState::kNoCachedRules);
    gate.WaitUntilOpen(
        base::BindLambdaForTesting([&waiter_ran]() { waiter_ran = true; }));
  }

  EXPECT_EQ(task_environment_.GetPendingMainThreadTaskCount(), 0u);
  task_environment_.FastForwardBy(EnterpriseProxyStartupGate::kDeadline);
  EXPECT_FALSE(waiter_ran);
  histogram_tester_.ExpectTotalCount(kOpenReasonHistogram, 0);
  histogram_tester_.ExpectTotalCount(kTimeToOpenNoCachedRulesHistogram, 0);
  histogram_tester_.ExpectTotalCount(kTimeToRulesAppliedNoCachedRulesHistogram,
                                     0);
  histogram_tester_.ExpectTotalCount(kHeldNavigationsHistogram, 0);
  histogram_tester_.ExpectTotalCount(kBypassedNavigationsHistogram, 0);
}

// Tests that `WaitUntilOpen()` never runs callbacks synchronously when the gate
// opens, and runs queued callbacks in FIFO order once posted tasks execute.
TEST_F(EnterpriseProxyStartupGateTest,
       WaitUntilOpenPostsCallbacksAndRunsInOrderOnOpen) {
  EnterpriseProxyStartupGate gate(RuleCacheState::kCachedRules);
  std::vector<int> order;
  base::test::TestFuture<void> second_waiter;

  gate.WaitUntilOpen(
      base::BindLambdaForTesting([&order]() { order.push_back(1); }));
  gate.WaitUntilOpen(base::BindLambdaForTesting([&order, &second_waiter]() {
    order.push_back(2);
    second_waiter.SetValue();
  }));

  gate.OnRulesApplied();
  // Never synchronous inside `OnRulesApplied()`.
  EXPECT_TRUE(order.empty());

  ASSERT_TRUE(second_waiter.Wait());
  EXPECT_EQ(order, (std::vector<int>{1, 2}));
}

// Tests that `WaitUntilOpen()` posts the callback asynchronously even when the
// gate is already open.
TEST_F(EnterpriseProxyStartupGateTest, WaitUntilOpenPostsWhenAlreadyOpen) {
  EnterpriseProxyStartupGate gate(RuleCacheState::kCachedRules);
  gate.OnRulesApplied();
  ASSERT_TRUE(gate.IsOpen());

  bool ran = false;
  base::test::TestFuture<void> waiter;
  gate.WaitUntilOpen(base::BindLambdaForTesting([&ran, &waiter]() {
    ran = true;
    waiter.SetValue();
  }));
  EXPECT_FALSE(ran);

  ASSERT_TRUE(waiter.Wait());
  EXPECT_TRUE(ran);
}

// Tests that `RecordHeldNavigation()` and `RecordBypassedNavigation()` emit
// their accumulated counts once when the gate opens.
TEST_F(EnterpriseProxyStartupGateTest,
       RecordsHeldAndBypassedNavigationCountsOnOpen) {
  EnterpriseProxyStartupGate gate(RuleCacheState::kNoCachedRules);
  gate.RecordHeldNavigation();
  gate.RecordHeldNavigation();
  gate.RecordHeldNavigation();
  gate.RecordBypassedNavigation();

  gate.OnRulesApplied();

  histogram_tester_.ExpectUniqueSample(kHeldNavigationsHistogram, 3, 1);
  histogram_tester_.ExpectUniqueSample(kBypassedNavigationsHistogram, 1, 1);
}

}  // namespace
