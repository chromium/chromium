// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ttc/core/output_volume_monitor.h"

#include <memory>
#include <optional>

#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/test/task_environment.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace ttc {

namespace {

class FakeOutputVolumeMonitor : public OutputVolumeMonitor {
 public:
  std::optional<OutputVolumeState> GetState() const override {
    return OutputVolumeState{.muted = true, .level = 0.5f};
  }
};

std::unique_ptr<OutputVolumeMonitor> CreateFake(
    int* call_count,
    OutputVolumeMonitor::StateChangedCallback callback) {
  ++(*call_count);
  return std::make_unique<FakeOutputVolumeMonitor>();
}

TEST(OutputVolumeMonitorTest, FactoryForTestingReplacesPlatformMonitor) {
  base::test::TaskEnvironment task_environment;
  int fake_calls = 0;
  {
    OutputVolumeMonitor::ScopedFactoryForTesting factory(
        base::BindRepeating(&CreateFake, &fake_calls));
    std::unique_ptr<OutputVolumeMonitor> monitor =
        OutputVolumeMonitor::Create(base::DoNothing());
    ASSERT_TRUE(monitor);
    EXPECT_EQ(fake_calls, 1);
    EXPECT_EQ(monitor->GetState(),
              (OutputVolumeState{.muted = true, .level = 0.5f}));
  }
  // Without the factory, `Create()` falls back to the platform's monitor and
  // does not call the expired test factory.
  std::unique_ptr<OutputVolumeMonitor> fallback =
      OutputVolumeMonitor::Create(base::DoNothing());
  EXPECT_EQ(fake_calls, 1);
}

TEST(OutputVolumeMonitorTest, PlatformMonitorReturnsValidBoundsWhenPresent) {
  base::test::TaskEnvironment task_environment;
  std::optional<OutputVolumeState> reported;
  std::unique_ptr<OutputVolumeMonitor> monitor = OutputVolumeMonitor::Create(
      base::BindRepeating([](std::optional<OutputVolumeState>* out,
                             const OutputVolumeState& state) { *out = state; },
                          &reported));
  if (!monitor) {
    return;
  }
  task_environment.RunUntilIdle();
  std::optional<OutputVolumeState> state =
      reported ? reported : monitor->GetState();
  if (state && state->level) {
    EXPECT_GE(*state->level, 0.0f);
    EXPECT_LE(*state->level, 1.0f);
  }
}

}  // namespace

}  // namespace ttc
