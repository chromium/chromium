// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/ozone/platform/wayland/host/wayland_zwp_linux_dmabuf.h"

#include <drm_fourcc.h>

#include <vector>

#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/test/scoped_command_line.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/gfx/linux/drm_util_linux.h"
#include "ui/ozone/platform/wayland/host/wayland_buffer_factory.h"
#include "ui/ozone/platform/wayland/host/wayland_connection.h"
#include "ui/ozone/platform/wayland/test/wayland_test.h"
#include "ui/ozone/public/ozone_switches.h"

namespace ui {

class WaylandZwpLinuxDmabufTest : public WaylandTestSimple {
 protected:
  void SetUp() override {
    WaylandTestSimple::SetUp();
    ASSERT_TRUE(temp_dir_.CreateUniqueTempDir());
    main_device_ = temp_dir_.GetPath().Append("renderD128");
    ASSERT_TRUE(base::WriteFile(main_device_, ""));
  }

  // Simulates the compositor advertising `modifiers` for ARGB8888 in a tranche
  // targeting the main device at `main_device_`, and returns the modifiers
  // that end up supported.
  std::vector<uint64_t> AdvertiseModifiers(
      const std::vector<uint64_t>& modifiers) {
    WaylandZwpLinuxDmabuf* dmabuf =
        connection_->buffer_factory()->wayland_zwp_dmabuf_.get();
    dmabuf->format_table_.clear();
    dmabuf->main_dev_ = 1;
    dmabuf->pending_tranche_.target_device = dmabuf->main_dev_;
    for (uint64_t modifier : modifiers) {
      dmabuf->pending_tranche_.formats.push_back(dmabuf->format_table_.size());
      dmabuf->format_table_.push_back({DRM_FORMAT_ARGB8888, modifier});
    }
    dmabuf->OnMainDeviceRenderNode(main_device_.value().c_str());
    WaylandZwpLinuxDmabuf::OnTrancheDone(dmabuf, nullptr);

    auto formats = dmabuf->supported_formats();
    auto it =
        formats.find(GetSharedImageFormatFromFourCCFormat(DRM_FORMAT_ARGB8888));
    return it == formats.end() ? std::vector<uint64_t>() : it->second;
  }

  base::ScopedTempDir temp_dir_;
  base::FilePath main_device_;
  base::test::ScopedCommandLine command_line_;
};

constexpr uint64_t kTiledModifier = I915_FORMAT_MOD_Y_TILED;

TEST_F(WaylandZwpLinuxDmabufTest, KeepsModifiersWhenOverrideIsMainDevice) {
  // A symlink to the main device's render node is the same device.
  const base::FilePath link = temp_dir_.GetPath().Append("by-path-render");
  ASSERT_TRUE(base::CreateSymbolicLink(main_device_, link));
  command_line_.GetProcessCommandLine()->AppendSwitchPath(
      switches::kRenderNodeOverride, link);

  EXPECT_THAT(AdvertiseModifiers({kTiledModifier, DRM_FORMAT_MOD_LINEAR,
                                  DRM_FORMAT_MOD_INVALID}),
              testing::ElementsAre(kTiledModifier, DRM_FORMAT_MOD_LINEAR,
                                   DRM_FORMAT_MOD_INVALID));
}

// Regression test for https://crbug.com/518227401: buffers allocated on a
// different device than the compositor's main device must be linear, or the
// compositor fails to import them.
TEST_F(WaylandZwpLinuxDmabufTest, OnlyLinearWhenOverrideIsOtherDevice) {
  const base::FilePath other_device = temp_dir_.GetPath().Append("renderD129");
  ASSERT_TRUE(base::WriteFile(other_device, ""));
  command_line_.GetProcessCommandLine()->AppendSwitchPath(
      switches::kRenderNodeOverride, other_device);

  EXPECT_THAT(AdvertiseModifiers({kTiledModifier, DRM_FORMAT_MOD_LINEAR,
                                  DRM_FORMAT_MOD_INVALID}),
              testing::ElementsAre(DRM_FORMAT_MOD_LINEAR));
}

}  // namespace ui
