// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/android/compositor/layer/tab_handle_layer.h"

#include <memory>

#include "base/android/jni_android.h"
#include "base/android/scoped_java_ref.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "cc/resources/scoped_ui_resource.h"
#include "cc/resources/ui_resource_bitmap.h"
#include "cc/resources/ui_resource_manager.h"
#include "cc/slim/layer.h"
#include "cc/slim/nine_patch_layer.h"
#include "cc/slim/solid_color_layer.h"
#include "cc/slim/ui_resource_layer.h"
#include "chrome/browser/android/compositor/layer_title_cache.h"
#include "chrome/browser/tab/split_view_position.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/skia/include/core/SkColor.h"
#include "ui/android/resources/nine_patch_resource.h"
#include "ui/android/resources/resource.h"
#include "ui/android/resources/resource_manager.h"
#include "ui/base/l10n/l10n_util_android.h"
#include "ui/gfx/geometry/point_f.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/rounded_corners_f.h"
#include "ui/gfx/geometry/size.h"

namespace android {
namespace {

constexpr float kTabX = 10.f;
constexpr float kTabWidth = 147.f;
constexpr float kTabHeight = 40.f;
constexpr float kTopMargin = 2.f;
constexpr int kTabBodyHeight = static_cast<int>(kTabHeight - kTopMargin);
constexpr float kContentOffsetY = 7.f;
constexpr float kOuterContentPadding = 26.f;
constexpr float kInnerSeamContentPadding = 24.f;
constexpr int kSplitSeamInset = 14;
constexpr float kSplitSeamWidth = 1.f;
constexpr SkColor kSplitSeamColor = SK_ColorLTGRAY;
constexpr int kSplitClipWidth = static_cast<int>(kTabWidth) - kSplitSeamInset;

// Matches mdpi bg_tabstrip_tab_folio.9.png (59x28, 1px aperture at x=29..30),
// leaving a 29px unstretched margin on each horizontal side.
constexpr int kNinePatchWidth = 59;
constexpr int kNinePatchSideMargin = 29;
constexpr int kStretchedNinePatchWidth = kSplitClipWidth + kNinePatchSideMargin;

constexpr int kIconSize = 20;
constexpr float kCloseButtonPadding = 5.f;
constexpr float kCloseButtonExtraOffset = 3.f;
constexpr int kEffectiveCloseWidth = kIconSize -
                                     static_cast<int>(kCloseButtonPadding) +
                                     static_cast<int>(kCloseButtonExtraOffset);
constexpr float kDesktopMinTabWidth = 68.f;

class StubResourceManager : public ui::ResourceManager {
 public:
  explicit StubResourceManager(ui::Resource* resource) : resource_(resource) {}
  ~StubResourceManager() override = default;

  base::android::ScopedJavaLocalRef<jobject> GetJavaObject() override {
    return nullptr;
  }
  ui::Resource* GetResource(ui::AndroidResourceType res_type,
                            int res_id) override {
    return resource_;
  }
  ui::Resource* GetStaticResourceWithTint(int res_id,
                                          SkColor tint_color) override {
    return nullptr;
  }
  ui::Resource* GetStaticResourceWithTint(int res_id,
                                          SkColor tint_color,
                                          bool preserve_color_alpha) override {
    return nullptr;
  }
  ui::Resource* GetAndRetainStaticResourceWithTint(
      int res_id,
      SkColor tint_color) override {
    return nullptr;
  }
  void ReleaseStaticResource(int res_id) override {}
  void PreloadResource(ui::AndroidResourceType res_type, int res_id) override {}
  void OnFrameUpdatesFinished() override {}
  base::WeakPtr<ui::ResourceManager> GetWeakPtr() override {
    return weak_factory_.GetWeakPtr();
  }

 private:
  raw_ptr<ui::Resource> resource_;
  base::WeakPtrFactory<StubResourceManager> weak_factory_{this};
};

}  // namespace

class TabHandleLayerTest : public testing::Test {
 protected:
  using SplitViewPosition = tabs::SplitViewPosition;

  struct Properties {
    int id = 1;
    SplitViewPosition split_pos = SplitViewPosition::kNone;
    float width = kTabWidth;
    float content_padding_start = kOuterContentPadding;
    float content_padding_end = kOuterContentPadding;
    bool should_show_outline = false;
    bool should_hide_favicon = false;
    bool is_pinned = false;
    float close_button_alpha = 1.f;
    float underline_opacity = 0.f;
  };

  void SetUp() override {
    l10n_util::SetRtlForTesting(/*is_rtl=*/false);
    TabHandleLayer::SetConstants(/*tab_underline_thickness=*/2.f,
                                 /*tab_underline_corner_radius=*/1.f,
                                 /*tab_underline_bottom_margin=*/4.f,
                                 kSplitSeamWidth);

    constexpr gfx::Size kBitmapSize(kIconSize, kIconSize);
    bitmap_res_.SetUIResource(
        cc::ScopedUIResource::Create(
            &ui_resource_manager_,
            cc::UIResourceBitmap(kBitmapSize, /*is_opaque=*/false)),
        kBitmapSize);
    constexpr gfx::Size kNinePatchSize(kNinePatchWidth, 28);
    tab_handle_res_.SetUIResource(
        cc::ScopedUIResource::Create(
            &ui_resource_manager_,
            cc::UIResourceBitmap(kNinePatchSize, /*is_opaque=*/false)),
        kNinePatchSize);

    title_cache_ = std::make_unique<LayerTitleCache>(
        base::android::AttachCurrentThread(), base::android::JavaRef<jobject>(),
        /*fade_width=*/10, /*icon_start_padding=*/0, /*icon_end_padding=*/5,
        /*spinner_resource_id=*/0, /*spinner_incognito_resource_id=*/0,
        /*bubble_inner_dimension=*/0, /*bubble_outer_dimension=*/0,
        /*bubble_offset=*/0, /*bubble_inner_tint=*/0, /*bubble_outer_tint=*/0,
        &resource_manager_);
    for (int tab_id : {1, 2}) {
      title_cache_->UpdateLayer(tab_id, /*title_resource_id=*/1,
                                /*icon_resource_id=*/1, /*is_incognito=*/false,
                                /*is_rtl=*/false, /*show_bubble=*/false);
    }

    layer_ = TabHandleLayer::Create(title_cache_.get());
  }

  void TearDown() override { l10n_util::SetRtlForTesting(/*is_rtl=*/false); }

  void CallSetProperties(const Properties& props) {
    layer_->SetProperties(
        props.id, &bitmap_res_, /*close_button_background_resource=*/nullptr,
        /*is_close_keyboard_focused=*/false,
        /*close_button_keyboard_focus_ring_resource=*/nullptr, &bitmap_res_,
        &tab_handle_res_, &tab_handle_res_, /*foreground=*/true,
        props.is_pinned, props.should_show_outline, /*close_pressed=*/false,
        props.should_hide_favicon, /*should_show_alert_indicator=*/false,
        /*alert_indicator_resource=*/nullptr, /*alert_indicator_width=*/0.f,
        /*alert_indicator_spacing=*/0.f,
        /*alert_indicator_internal_padding=*/0.f,
        /*title_to_alert_indicator_spacing=*/0.f,
        /*alert_indicator_opacity=*/0.f,
        /*alert_indicator_overlay_resource=*/nullptr, /*target_rotation=*/0.f,
        /*alert_indicator_overlay_width=*/0.f, /*toolbar_width=*/1000.f, kTabX,
        /*y=*/0.f, props.width, kTabHeight, kContentOffsetY,
        /*divider_offset_x=*/13.f, /*bottom_margin=*/0.f, kTopMargin,
        props.content_padding_start, props.content_padding_end,
        kCloseButtonPadding, kCloseButtonExtraOffset, props.close_button_alpha,
        /*is_start_divider_visible=*/false, /*is_end_divider_visible=*/false,
        /*is_loading=*/false, /*spinner_rotation=*/0.f, /*opacity=*/1.f,
        /*is_keyboard_focused=*/false, /*keyboard_focus_ring_drawable=*/nullptr,
        /*keyboard_focus_ring_offset=*/2, /*stroke_width=*/2,
        /*folio_foot_length=*/16.f, kDesktopMinTabWidth, props.split_pos,
        kSplitSeamInset, kSplitSeamColor, props.underline_opacity,
        /*underline_shimmer_offset=*/0.f, SK_ColorBLUE, SK_ColorCYAN,
        /*underline_width_threshold=*/32);
  }

  void ExpectDecorationGeometry(bool masked,
                                int clip_x,
                                int clip_width,
                                int nine_patch_x,
                                int nine_patch_width,
                                bool expect_outline = false) {
    EXPECT_EQ(layer_->decoration_clip_->masks_to_bounds(), masked);
    EXPECT_EQ(layer_->decoration_clip_->position(), gfx::PointF(clip_x, 0.f));
    EXPECT_EQ(layer_->decoration_clip_->bounds(),
              gfx::Size(clip_width, kTabBodyHeight));
    EXPECT_EQ(layer_->decoration_tab_->position(),
              gfx::PointF(nine_patch_x, 0.f));
    EXPECT_EQ(layer_->decoration_tab_->bounds(),
              gfx::Size(nine_patch_width, kTabBodyHeight));
    EXPECT_EQ(layer_->tab_outline_->draws_content(), expect_outline);
    if (expect_outline) {
      EXPECT_EQ(layer_->tab_outline_->position(),
                gfx::PointF(nine_patch_x, 0.f));
      EXPECT_EQ(layer_->tab_outline_->bounds(),
                gfx::Size(nine_patch_width, kTabBodyHeight));
    }
  }

  void ExpectSeamDivider(float expected_x) {
    EXPECT_TRUE(layer_->split_seam_divider_->draws_content());
    EXPECT_EQ(layer_->split_seam_divider_->position(),
              gfx::PointF(expected_x, kContentOffsetY));
    EXPECT_EQ(layer_->split_seam_divider_->bounds(),
              gfx::Size(static_cast<int>(kSplitSeamWidth), kIconSize));
    EXPECT_EQ(layer_->split_seam_divider_->corner_radii(),
              gfx::RoundedCornersF(kSplitSeamWidth / 2.f));
    EXPECT_EQ(layer_->split_seam_divider_->background_color(),
              SkColor4f::FromColor(kSplitSeamColor));
  }

  bool IsTitleTextDrawable() const {
    const auto& children = layer_->title_layer_->children();
    return children[0]->draws_content() || children[1]->draws_content();
  }

  cc::slim::Layer* tab() { return layer_->tab_.get(); }
  cc::slim::SolidColorLayer* split_seam_divider() {
    return layer_->split_seam_divider_.get();
  }
  cc::slim::UIResourceLayer* close_button_hover_highlight() {
    return layer_->close_button_hover_highlight_.get();
  }
  cc::slim::SolidColorLayer* underline_start_layer() {
    return layer_->underline_start_layer_.get();
  }
  cc::slim::Layer* title_layer() { return layer_->title_layer_.get(); }

  // Declared before resources so it outlives their cc::ScopedUIResource.
  cc::UIResourceManager ui_resource_manager_;
  ui::Resource bitmap_res_;
  ui::NinePatchResource tab_handle_res_{
      gfx::Rect(26, 0, 7, 27), gfx::Rect(kNinePatchSideMargin, 14, 1, 1)};
  StubResourceManager resource_manager_{&bitmap_res_};
  std::unique_ptr<LayerTitleCache> title_cache_;
  scoped_refptr<TabHandleLayer> layer_;
};

TEST_F(TabHandleLayerTest, SplitViewClipAndSeamDivider_LtrAndRecycling) {
  // START (LTR): clip anchors at x=0 and stretches the NinePatch past the right
  // inner edge; END owns the seam divider so START hides it.
  CallSetProperties(
      {.split_pos = SplitViewPosition::kStart, .should_show_outline = true});
  cc::slim::Layer* first_title_layer = title_layer();
  EXPECT_EQ(tab()->children().size(), 5u);
  ExpectDecorationGeometry(/*masked=*/true, /*clip_x=*/0, kSplitClipWidth,
                           /*nine_patch_x=*/0, kStretchedNinePatchWidth,
                           /*expect_outline=*/true);
  EXPECT_FALSE(split_seam_divider()->draws_content());

  // END (LTR): shift clip to kSplitSeamInset, shift NinePatches left to mask
  // the inner corner, and draw the seam hairline flush at kSplitSeamInset.
  CallSetProperties(
      {.split_pos = SplitViewPosition::kEnd, .should_show_outline = true});
  ExpectDecorationGeometry(/*masked=*/true, kSplitSeamInset, kSplitClipWidth,
                           -kNinePatchSideMargin, kStretchedNinePatchWidth,
                           /*expect_outline=*/true);
  ExpectSeamDivider(kSplitSeamInset);

  // Narrow/closing split half (width < kSplitSeamInset): skips the kNone
  // margin_width x-shift, clamps clip width to 0, and hides the seam hairline.
  CallSetProperties({.split_pos = SplitViewPosition::kEnd, .width = 10.f});
  EXPECT_EQ(layer_->layer()->position().x(), kTabX);
  ExpectDecorationGeometry(/*masked=*/true, /*clip_x=*/10, /*clip_width=*/0,
                           -kNinePatchWidth, kNinePatchWidth);
  EXPECT_FALSE(split_seam_divider()->draws_content());

  // Recycling to another tab as NONE clears clip/seam state and replaces the
  // title child in place without leaking children.
  CallSetProperties({.id = 2, .split_pos = SplitViewPosition::kNone});
  ExpectDecorationGeometry(/*masked=*/false, /*clip_x=*/0,
                           static_cast<int>(kTabWidth), /*nine_patch_x=*/0,
                           static_cast<int>(kTabWidth));
  EXPECT_FALSE(split_seam_divider()->draws_content());
  EXPECT_EQ(tab()->children().size(), 5u);
  EXPECT_NE(title_layer(), first_title_layer);
  EXPECT_EQ(tab()->children()[4].get(), title_layer());
}

TEST_F(TabHandleLayerTest, SplitViewClipAndSeamDivider_Rtl) {
  l10n_util::SetRtlForTesting(/*is_rtl=*/true);

  // START (RTL): physically on the right, so the inner seam is on the left.
  CallSetProperties({.split_pos = SplitViewPosition::kStart});
  ExpectDecorationGeometry(/*masked=*/true, kSplitSeamInset, kSplitClipWidth,
                           -kNinePatchSideMargin, kStretchedNinePatchWidth);
  EXPECT_FALSE(split_seam_divider()->draws_content());

  // END (RTL): physically on the left, so the seam hairline sits at the clip's
  // right edge.
  CallSetProperties({.split_pos = SplitViewPosition::kEnd});
  ExpectDecorationGeometry(/*masked=*/true, /*clip_x=*/0, kSplitClipWidth,
                           /*nine_patch_x=*/0, kStretchedNinePatchWidth);
  ExpectSeamDivider(kSplitClipWidth - kSplitSeamWidth);
}

TEST_F(TabHandleLayerTest, AsymmetricPaddingAndUnderlineAlignment_LtrAndRtl) {
  const int expected_content_width = static_cast<int>(
      kTabWidth - kOuterContentPadding - kInnerSeamContentPadding);

  // LTR START: outer padding on left, narrower inner seam padding on right.
  CallSetProperties({.split_pos = SplitViewPosition::kStart,
                     .content_padding_end = kInnerSeamContentPadding,
                     .underline_opacity = 1.f});
  EXPECT_EQ(title_layer()->position().x(), kOuterContentPadding);
  EXPECT_EQ(title_layer()->bounds().width(),
            expected_content_width - kEffectiveCloseWidth);
  EXPECT_EQ(close_button_hover_highlight()->position().x(),
            kTabWidth - kInnerSeamContentPadding - kEffectiveCloseWidth);
  EXPECT_EQ(underline_start_layer()->position().x(), kOuterContentPadding);
  EXPECT_EQ(underline_start_layer()->bounds().width(), expected_content_width);

  // RTL START: inner seam padding moves to left (beside close button).
  l10n_util::SetRtlForTesting(/*is_rtl=*/true);
  CallSetProperties({.split_pos = SplitViewPosition::kStart,
                     .content_padding_end = kInnerSeamContentPadding,
                     .underline_opacity = 1.f});
  EXPECT_EQ(close_button_hover_highlight()->position().x(),
            kInnerSeamContentPadding - kCloseButtonPadding);
  EXPECT_EQ(title_layer()->position().x(),
            kInnerSeamContentPadding + kEffectiveCloseWidth);
  EXPECT_EQ(title_layer()->bounds().width(),
            expected_content_width - kEffectiveCloseWidth);
  EXPECT_EQ(underline_start_layer()->position().x(), kInnerSeamContentPadding);
  EXPECT_EQ(underline_start_layer()->bounds().width(), expected_content_width);
}

TEST_F(TabHandleLayerTest, HideTitleTextThresholdAndPinned) {
  // Hide favicon and close button so width <= kDesktopMinTabWidth controls
  // title visibility.
  auto set_width = [&](float width, bool is_pinned = false) {
    CallSetProperties({.width = width,
                       .should_hide_favicon = true,
                       .is_pinned = is_pinned,
                       .close_button_alpha = 0.f});
  };

  set_width(kDesktopMinTabWidth);
  EXPECT_FALSE(IsTitleTextDrawable());

  set_width(kDesktopMinTabWidth + 1.f);
  EXPECT_TRUE(IsTitleTextDrawable());

  // Pinned tabs always hide title text even above threshold.
  set_width(kDesktopMinTabWidth + 1.f, /*is_pinned=*/true);
  EXPECT_FALSE(IsTitleTextDrawable());
}

}  // namespace android
