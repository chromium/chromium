// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/browser_apis/tab_strip/tab_strip_api.mojom.h"
#include "components/browser_apis/tab_strip/types/image_mojom_traits.h"
#include "components/browser_apis/tab_strip/types/node_id_mojom_traits.h"
#include "components/browser_apis/tab_strip/types/path_mojom_traits.h"
#include "components/browser_apis/tab_strip/types/position_mojom_traits.h"
#include "components/browser_apis/tab_strip/types/tab.h"
#include "components/browser_apis/tab_strip/types/tab_mojom_traits.h"
#include "components/split_tabs/split_tab_visual_data.h"
#include "components/tab_groups/tab_group_visual_data.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "ui/gfx/image/image_skia_rep.h"

namespace tabs_api {
namespace {

TEST(TabsStripServiceMojoTraitsTest, ConvertNodeId) {
  NodeId original(NodeId::Type::kCollection, "super_secret_id");

  auto serialized = mojom::NodeId::Serialize(&original);

  NodeId deserialized;
  mojom::NodeId::Deserialize(serialized, &deserialized);

  ASSERT_TRUE(original == deserialized);
}

TEST(TabsStripServiceMojoTraitsTest, ConvertPath) {
  Path original({NodeId(NodeId::Type::kCollection, "id1"),
                 NodeId(NodeId::Type::kCollection, "id2")});

  auto serialized = mojom::Path::Serialize(&original);

  Path deserialized;
  mojom::Path::Deserialize(serialized, &deserialized);

  ASSERT_TRUE(original == deserialized);
}

TEST(TabsStripServiceMojoTraitsTest, ConvertPosition) {
  Position original(0, Path({NodeId(NodeId::Type::kCollection, "id1")}));

  auto serialized = mojom::Position::Serialize(&original);

  Position deserialized;
  mojom::Position::Deserialize(serialized, &deserialized);

  ASSERT_TRUE(original == deserialized);
}

TEST(TabsStripServiceMojoTraitsTest, ConvertTabGroupVisualData) {
  tab_groups::TabGroupVisualData original(
      u"super_secret_title", tab_groups::TabGroupColorId::kBlue, true);

  std::vector<uint8_t> serialized =
      mojom::TabGroupVisualData::Serialize(&original);

  tab_groups::TabGroupVisualData deserialized;
  ASSERT_TRUE(
      mojom::TabGroupVisualData::Deserialize(serialized, &deserialized));

  ASSERT_TRUE(original == deserialized);
}

TEST(TabsStripServiceMojoTraitsTest, ConvertSplitTabVisualData) {
  split_tabs::SplitTabVisualData original(
      split_tabs::SplitTabLayout::kSideBySide, 0.75);

  std::vector<uint8_t> serialized =
      mojom::SplitTabVisualData::Serialize(&original);

  split_tabs::SplitTabVisualData deserialized;
  ASSERT_TRUE(
      mojom::SplitTabVisualData::Deserialize(serialized, &deserialized));

  ASSERT_TRUE(original == deserialized);
}

TEST(TabsStripServiceMojoTraitsTest, ConvertImage) {
  SkBitmap bitmap;
  bitmap.allocN32Pixels(1, 1);
  bitmap.eraseColor(SK_ColorRED);
  gfx::ImageSkia original = gfx::ImageSkia::CreateFromBitmap(bitmap, 1.0f);

  std::vector<uint8_t> serialized = mojom::Image::Serialize(&original);

  gfx::ImageSkia deserialized;
  ASSERT_TRUE(mojom::Image::Deserialize(serialized, &deserialized));

  ASSERT_FALSE(deserialized.isNull());
  ASSERT_EQ(original.bitmap()->getColor(0, 0),
            deserialized.bitmap()->getColor(0, 0));
}

TEST(TabsStripServiceMojoTraitsTest, ConvertImagePreservesHighestScaleRep) {
  SkBitmap bitmap_1x;
  bitmap_1x.allocN32Pixels(16, 16);
  bitmap_1x.eraseColor(SK_ColorRED);

  SkBitmap bitmap_2x;
  bitmap_2x.allocN32Pixels(32, 32);
  bitmap_2x.eraseColor(SK_ColorGREEN);

  gfx::ImageSkia multi_rep;
  multi_rep.AddRepresentation(gfx::ImageSkiaRep(bitmap_1x, 1.0f));
  multi_rep.AddRepresentation(gfx::ImageSkiaRep(bitmap_2x, 2.0f));

  std::vector<uint8_t> serialized = mojom::Image::Serialize(&multi_rep);

  gfx::ImageSkia deserialized;
  ASSERT_TRUE(mojom::Image::Deserialize(serialized, &deserialized));

  ASSERT_FALSE(deserialized.isNull());
  EXPECT_EQ(deserialized.bitmap()->width(), 32);
  EXPECT_EQ(deserialized.bitmap()->height(), 32);
  EXPECT_EQ(deserialized.bitmap()->getColor(0, 0), SK_ColorGREEN);
}

TEST(TabsStripServiceMojoTraitsTest, ConvertTab) {
  SkBitmap bitmap;
  bitmap.allocN32Pixels(1, 1);
  bitmap.eraseColor(SK_ColorBLUE);

  SkBitmap crashed_bitmap;
  crashed_bitmap.allocN32Pixels(2, 2);
  crashed_bitmap.eraseColor(SK_ColorRED);

  Tab original;
  original.id = NodeId::FromTabHandle(tabs::TabHandle(42));
  original.title = u"Example Tab Title";
  original.url = GURL("https://example.com/path");
  original.favicon = gfx::ImageSkia::CreateFromBitmap(bitmap, 1.0f);
  original.crashed_favicon =
      gfx::ImageSkia::CreateFromBitmap(crashed_bitmap, 2.0f);
  original.alert_states = {tabs::TabAlert::kAudioPlaying,
                           tabs::TabAlert::kPipPlaying};
  original.network_state = tabs::TabNetworkState::kLoading;
  // Use distinct values for paired booleans so swapped trait accessors fail.
  original.is_active = false;
  original.is_selected = true;
  original.is_detachable = false;
  original.can_close = true;
  original.is_blocked = true;
  original.is_crashed = true;
  original.needs_attention = true;
  original.favicon_kind = FaviconKind::kCustom;
  original.should_hide_throbber = true;
  original.should_render_loading_title = true;
  original.should_show_discard_status = true;
  original.glic_underline = {.phase = TabUnderlinePhase::kShowing,
                             .cycle_seq = 7u};
  original.accessible_name = u"Example Tab Title - Pinned - Crashed";
  original.last_active = base::TimeTicks() + base::Seconds(123);

  std::vector<uint8_t> serialized = mojom::Tab::Serialize(&original);

  Tab deserialized;
  ASSERT_TRUE(mojom::Tab::Deserialize(serialized, &deserialized));

  EXPECT_EQ(original.id, deserialized.id);
  EXPECT_EQ(deserialized.ToTabHandle(), tabs::TabHandle(42));
  EXPECT_EQ(Tab().ToTabHandle(), tabs::TabHandle::Null());
  EXPECT_EQ(original.title, deserialized.title);
  EXPECT_EQ(original.url, deserialized.url);
  ASSERT_FALSE(deserialized.favicon.isNull());
  EXPECT_EQ(original.favicon.bitmap()->getColor(0, 0),
            deserialized.favicon.bitmap()->getColor(0, 0));
  ASSERT_TRUE(deserialized.crashed_favicon.has_value());
  ASSERT_FALSE(deserialized.crashed_favicon->isNull());
  EXPECT_EQ(deserialized.crashed_favicon->bitmap()->width(), 2);
  EXPECT_EQ(deserialized.crashed_favicon->bitmap()->getColor(0, 0),
            SK_ColorRED);
  EXPECT_EQ(original.alert_states, deserialized.alert_states);
  EXPECT_EQ(original.network_state, deserialized.network_state);
  EXPECT_EQ(original.is_active, deserialized.is_active);
  EXPECT_EQ(original.is_selected, deserialized.is_selected);
  EXPECT_EQ(original.is_detachable, deserialized.is_detachable);
  EXPECT_EQ(original.can_close, deserialized.can_close);
  EXPECT_EQ(original.is_blocked, deserialized.is_blocked);
  EXPECT_EQ(original.is_crashed, deserialized.is_crashed);
  EXPECT_EQ(original.needs_attention, deserialized.needs_attention);
  EXPECT_EQ(original.favicon_kind, deserialized.favicon_kind);
  EXPECT_EQ(original.should_hide_throbber, deserialized.should_hide_throbber);
  EXPECT_EQ(original.should_render_loading_title,
            deserialized.should_render_loading_title);
  EXPECT_EQ(original.should_show_discard_status,
            deserialized.should_show_discard_status);
  EXPECT_EQ(original.glic_underline, deserialized.glic_underline);
  EXPECT_EQ(original.accessible_name, deserialized.accessible_name);
  EXPECT_EQ(original.last_active, deserialized.last_active);

  // Also round-trip default values, including nullopt crashed_favicon.
  Tab default_original;
  std::vector<uint8_t> default_serialized =
      mojom::Tab::Serialize(&default_original);
  Tab default_deserialized;
  ASSERT_TRUE(
      mojom::Tab::Deserialize(default_serialized, &default_deserialized));
  EXPECT_FALSE(default_deserialized.crashed_favicon.has_value());
  EXPECT_FALSE(default_deserialized.is_active);
  EXPECT_TRUE(default_deserialized.is_detachable);
  EXPECT_TRUE(default_deserialized.can_close);
  EXPECT_EQ(default_deserialized.favicon_kind, FaviconKind::kDefault);
  EXPECT_EQ(default_deserialized.glic_underline, TabUnderlineState{});
  EXPECT_EQ(default_deserialized.glic_underline.phase,
            TabUnderlinePhase::kHidden);
}

}  // namespace
}  // namespace tabs_api
