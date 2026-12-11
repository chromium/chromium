// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/battery/battery_metrics.h"

#include <limits>
#include <optional>
#include <utility>

#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/run_until.h"
#include "base/test/task_environment.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "services/device/public/mojom/battery_monitor.mojom.h"
#include "services/device/public/mojom/battery_status.mojom.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace {

// Replaces the platform specific implementation of BatteryMonitor.
class MockBatteryMonitor : public device::mojom::BatteryMonitor {
 public:
  MockBatteryMonitor() = default;

  MockBatteryMonitor(const MockBatteryMonitor&) = delete;
  MockBatteryMonitor& operator=(const MockBatteryMonitor&) = delete;

  ~MockBatteryMonitor() override = default;

  void Bind(mojo::PendingReceiver<device::mojom::BatteryMonitor> receiver) {
    ASSERT_FALSE(receiver_.is_bound());
    receiver_.Bind(std::move(receiver));
  }

  void DidChange(const device::mojom::BatteryStatus& battery_status) {
    status_ = battery_status;
    status_to_report_ = true;

    if (!callback_.is_null()) {
      ReportStatus();
    }
    // BatteryMetrics re-queries after recording, so the next pending
    // callback means the status round-trip completed.
    ASSERT_TRUE(base::test::RunUntil([&]() { return !callback_.is_null(); }));
  }

 private:
  // mojom::BatteryMonitor methods:
  void QueryNextStatus(QueryNextStatusCallback callback) override {
    if (!callback_.is_null()) {
      receiver_.reset();
      return;
    }
    callback_ = std::move(callback);

    if (status_to_report_) {
      ReportStatus();
    }
  }

  void ReportStatus() {
    std::move(callback_).Run(status_.Clone());
    status_to_report_ = false;
  }

  QueryNextStatusCallback callback_;
  device::mojom::BatteryStatus status_;
  bool status_to_report_ = false;
  mojo::Receiver<device::mojom::BatteryMonitor> receiver_{this};
};

class BatteryMetricsTest : public testing::Test {
 public:
  void SetUp() override {
    BatteryMetrics::OverrideBatteryMonitorBinderForTesting(base::BindRepeating(
        &MockBatteryMonitor::Bind, base::Unretained(&mock_battery_monitor_)));
    battery_metrics_.emplace();
  }

  void TearDown() override {
    battery_metrics_.reset();
    BatteryMetrics::OverrideBatteryMonitorBinderForTesting(
        base::NullCallback());
  }

  MockBatteryMonitor& mock_battery_monitor() { return mock_battery_monitor_; }

 private:
  base::test::TaskEnvironment task_environment_;
  MockBatteryMonitor mock_battery_monitor_;
  std::optional<BatteryMetrics> battery_metrics_;
};

// Test that the metrics around battery usage are recorded correctly.
TEST_F(BatteryMetricsTest, BatteryDropUMA) {
  // Verify that drops in battery level are recorded, and drops by less than 1%
  // are aggregated together until there is a full percentage drop.
  device::mojom::BatteryStatus status;
  status.charging = false;
  status.charging_time = std::numeric_limits<double>::infinity();
  status.discharging_time = 100;
  status.level = 0.6;

  mock_battery_monitor().DidChange(status);

  base::HistogramTester histogram_tester;
  // A drop of 10.9% should record in the 10 bucket.
  status.level = 0.491;
  mock_battery_monitor().DidChange(status);
  histogram_tester.ExpectBucketCount("Power.BatteryPercentDrop", 10, 1);

  // .9% should be stored from the previous drop, so an additional drop to 1%
  // should be recorded in the 1% bucket.
  status.level = 0.49;
  mock_battery_monitor().DidChange(status);
  histogram_tester.ExpectBucketCount("Power.BatteryPercentDrop", 1, 1);
}

}  // namespace
