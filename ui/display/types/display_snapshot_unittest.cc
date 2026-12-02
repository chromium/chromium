// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/display/types/display_snapshot.h"

#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "base/files/file_path.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/display/types/display_constants.h"
#include "ui/display/types/display_mode.h"
#include "ui/gfx/geometry/point.h"
#include "ui/gfx/geometry/size.h"

namespace display {

namespace {

std::unique_ptr<DisplaySnapshot> CreateSnapshotWithEdidDisplayId(
    int64_t display_id,
    int64_t port_display_id,
    int64_t edid_display_id,
    bool with_modes = false) {
  DisplaySnapshot::DisplayModeList modes;
  const DisplayMode* native_mode = nullptr;
  const DisplayMode* current_mode = nullptr;
  if (with_modes) {
    modes.push_back(std::make_unique<DisplayMode>(
        gfx::Size{1920, 1080}, /*is_interlaced=*/false, 60.0f));
    modes.push_back(std::make_unique<DisplayMode>(
        gfx::Size{1280, 720}, /*is_interlaced=*/false, 60.0f));
    native_mode = modes[0].get();
    current_mode = modes[1].get();
  }
  return std::make_unique<DisplaySnapshot>(
      display_id, port_display_id, edid_display_id,
      /*connector_index=*/0x0001, gfx::Point{}, gfx::Size{},
      DISPLAY_CONNECTION_TYPE_UNKNOWN, /*base_connector_id=*/1u,
      /*path_topology=*/std::vector<uint64_t>(), false, false,
      PrivacyScreenState::kNotSupported, false, DisplaySnapshot::ColorInfo(),
      "test-display", base::FilePath(), std::move(modes),
      PanelOrientation::kNormal, std::vector<uint8_t>(), current_mode,
      native_mode, 0, 0, gfx::Size{}, VariableRefreshRateState::kVrrNotCapable,
      DrmFormatsAndModifiers());
}

}  // namespace

TEST(DisplaySnapshotTest, ClearCollidingEdidDisplayIds) {
  constexpr int64_t kEdidIdA = kEdidBasedDisplayIdFlag | 0xA;
  constexpr int64_t kEdidIdB = kEdidBasedDisplayIdFlag | 0xB;

  std::vector<std::unique_ptr<DisplaySnapshot>> snapshots;
  snapshots.push_back(CreateSnapshotWithEdidDisplayId(kEdidIdA, 0x101, kEdidIdA,
                                                      /*with_modes=*/true));
  snapshots.push_back(CreateSnapshotWithEdidDisplayId(0x102, 0x102, kEdidIdA));
  snapshots.push_back(
      CreateSnapshotWithEdidDisplayId(kEdidIdB, 0x103, kEdidIdB));
  snapshots.push_back(
      CreateSnapshotWithEdidDisplayId(0x104, 0x104, kInvalidDisplayId));
  snapshots.push_back(
      CreateSnapshotWithEdidDisplayId(kEdidIdA, 0x105, kEdidIdA));

  const DisplaySnapshot* colliding_snapshot = snapshots[0].get();
  const DisplayMode* old_native_mode = snapshots[0]->native_mode();
  const DisplayMode* old_current_mode = snapshots[0]->current_mode();
  const DisplaySnapshot* unique_snapshot = snapshots[2].get();
  const DisplaySnapshot* port_only_snapshot = snapshots[3].get();

  EXPECT_TRUE(DisplaySnapshot::ClearCollidingEdidDisplayIds(snapshots));

  EXPECT_NE(snapshots[0].get(), colliding_snapshot);
  EXPECT_EQ(snapshots[0]->display_id(), 0x101);
  EXPECT_EQ(snapshots[0]->port_display_id(), 0x101);
  EXPECT_EQ(snapshots[0]->edid_display_id(), kInvalidDisplayId);
  EXPECT_EQ(snapshots[0]->display_name(), "test-display");
  ASSERT_EQ(snapshots[0]->modes().size(), 2u);
  EXPECT_EQ(snapshots[0]->native_mode(), snapshots[0]->modes()[0].get());
  EXPECT_EQ(snapshots[0]->current_mode(), snapshots[0]->modes()[1].get());
  EXPECT_NE(snapshots[0]->native_mode(), old_native_mode);
  EXPECT_NE(snapshots[0]->current_mode(), old_current_mode);
  EXPECT_EQ(snapshots[0]->native_mode()->size(), (gfx::Size{1920, 1080}));
  EXPECT_EQ(snapshots[0]->current_mode()->size(), (gfx::Size{1280, 720}));
  EXPECT_EQ(snapshots[1]->display_id(), 0x102);
  EXPECT_EQ(snapshots[1]->edid_display_id(), kInvalidDisplayId);
  EXPECT_EQ(snapshots[2].get(), unique_snapshot);
  EXPECT_EQ(snapshots[2]->display_id(), kEdidIdB);
  EXPECT_EQ(snapshots[2]->edid_display_id(), kEdidIdB);
  EXPECT_EQ(snapshots[3].get(), port_only_snapshot);
  EXPECT_EQ(snapshots[3]->display_id(), 0x104);
  EXPECT_EQ(snapshots[3]->edid_display_id(), kInvalidDisplayId);
  EXPECT_EQ(snapshots[4]->display_id(), 0x105);
  EXPECT_EQ(snapshots[4]->edid_display_id(), kInvalidDisplayId);

  // Calling again detects no collision and leaves unique IDs intact.
  EXPECT_FALSE(DisplaySnapshot::ClearCollidingEdidDisplayIds(snapshots));
  EXPECT_EQ(snapshots[2].get(), unique_snapshot);
  EXPECT_EQ(snapshots[2]->edid_display_id(), kEdidIdB);
}

}  // namespace display
