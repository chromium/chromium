// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/enterprise/proxy/model/enterprise_proxy_startup_gate.h"

#import <string_view>

#import "base/test/metrics/histogram_tester.h"
#import "base/test/task_environment.h"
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

// Tests that destroying the gate before it opens stops the timer and records no
// open metrics.
TEST_F(EnterpriseProxyStartupGateTest, DestroyingBeforeOpenRecordsNoMetrics) {
  {
    EnterpriseProxyStartupGate gate(RuleCacheState::kNoCachedRules);
  }

  EXPECT_EQ(task_environment_.GetPendingMainThreadTaskCount(), 0u);
  task_environment_.FastForwardBy(EnterpriseProxyStartupGate::kDeadline);
  histogram_tester_.ExpectTotalCount(kOpenReasonHistogram, 0);
  histogram_tester_.ExpectTotalCount(kTimeToOpenNoCachedRulesHistogram, 0);
  histogram_tester_.ExpectTotalCount(kTimeToRulesAppliedNoCachedRulesHistogram,
                                     0);
}

}  // namespace
