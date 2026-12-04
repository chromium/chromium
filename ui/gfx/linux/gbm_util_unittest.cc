// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/gfx/linux/gbm_util.h"

#include <drm_fourcc.h>

#include <optional>
#include <vector>

#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace ui {

using ::testing::ElementsAre;
using ::testing::IsEmpty;

constexpr uint64_t kModifierA = I915_FORMAT_MOD_X_TILED;
constexpr uint64_t kModifierB = I915_FORMAT_MOD_Y_TILED;

TEST(GbmUtilTest, SelectGbmModifiersDropsRejectedModifier) {
  std::vector<uint64_t> rejected;
  std::vector<uint64_t> selected = SelectGbmModifiers(
      {kModifierA, kModifierB},
      [](const std::vector<uint64_t>& candidates)
          -> std::optional<GbmModifierProbeResult> {
        return GbmModifierProbeResult{.modifier = candidates.front(),
                                      .imported = candidates.size() == 1};
      },
      [&](uint64_t modifier) { rejected.push_back(modifier); });
  EXPECT_THAT(selected, ElementsAre(kModifierB));
  EXPECT_THAT(rejected, ElementsAre(kModifierA));
}

// Regression test for crbug.com/331016650: a driver that picks a modifier
// outside the candidate list (e.g. DRM_FORMAT_MOD_INVALID) and fails to
// import used to be retried forever.
TEST(GbmUtilTest, SelectGbmModifiersStopsOnModifierNotInList) {
  int probes = 0;
  std::vector<uint64_t> selected = SelectGbmModifiers(
      {kModifierA, kModifierB},
      [&](const std::vector<uint64_t>&)
          -> std::optional<GbmModifierProbeResult> {
        ++probes;
        return GbmModifierProbeResult{.modifier = DRM_FORMAT_MOD_INVALID,
                                      .imported = false};
      },
      [](uint64_t) {});
  EXPECT_THAT(selected, IsEmpty());
  EXPECT_EQ(probes, 1);
}

}  // namespace ui
