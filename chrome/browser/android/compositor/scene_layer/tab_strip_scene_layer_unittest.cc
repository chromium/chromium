// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/android/compositor/scene_layer/tab_strip_scene_layer.h"

#include <memory>

#include "cc/slim/layer.h"
#include "cc/slim/nine_patch_layer.h"
#include "cc/slim/ui_resource_layer.h"
#include "chrome/browser/android/compositor/fake_resource_manager.h"
#include "chrome/browser/android/compositor/layer/group_indicator_layer.h"
#include "chrome/browser/android/compositor/layer/tab_handle_layer.h"
#include "chrome/browser/android/compositor/layer_title_cache.h"
#include "chrome/browser/tab/split_view_position.h"
#include "components/tab_groups/tab_group_id.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/jni_zero/jni_zero.h"
#include "third_party/skia/include/core/SkColor.h"
#include "ui/gfx/geometry/point_f.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/size.h"

namespace android {
namespace {

constexpr int kTabHandleResId = 1;
constexpr int kTabOutlineResId = 2;
constexpr int kFocusRingResId = 3;

jni_zero::ScopedJavaLocalRef<JSceneLayer> CreateJavaSceneLayer(JNIEnv* env) {
  jni_zero::ScopedJavaLocalRef<jclass> clazz = jni_zero::GetClass(
      env, "org.chromium.chrome.browser.layouts.scene_layer.SceneLayer");
  // `AllocObject` returns an untyped `jobject` for `SceneLayer`.
  return jni_zero::AdoptRef(env, env->AllocObject(clazz.obj()))
      .As<JSceneLayer>();
}

}  // namespace

class TabStripSceneLayerTest : public testing::Test {
 protected:
  void SetUp() override {
    fake_resource_manager_.SetDefaultResource(gfx::Size(40, 40));
    for (int res_id : {kTabHandleResId, kTabOutlineResId, kFocusRingResId}) {
      fake_resource_manager_.AddNinePatchResource(res_id, gfx::Size(40, 40),
                                                  gfx::Rect(4, 4, 32, 32),
                                                  gfx::Rect(10, 10, 20, 20));
    }
    JNIEnv* env = jni_zero::AttachCurrentThread();
    java_scene_layer_.Reset(CreateJavaSceneLayer(env));
    scene_layer_ = std::make_unique<TabStripSceneLayer>(env, java_scene_layer_);
  }

  void TearDown() override {
    scene_layer_.reset();
    layer_title_cache_.reset();
    java_scene_layer_.Reset();
  }

  FakeResourceManager fake_resource_manager_;
  std::unique_ptr<LayerTitleCache> layer_title_cache_;
  jni_zero::ScopedJavaGlobalRef<JSceneLayer> java_scene_layer_;
  std::unique_ptr<TabStripSceneLayer> scene_layer_;
};

TEST_F(TabStripSceneLayerTest, HiddenButtonsSkipResourceLookupsAndHideLayers) {
  constexpr int kButtonResId = 10;
  constexpr int kButtonBgResId = 11;
  constexpr int kGlicIconResId = 12;
  constexpr int kGlicDismissResId = 13;
  constexpr int kGlicDismissFocusRingResId = 14;
  constexpr int kGlicActorIconResId = 15;
  constexpr int kGlicTextResId = 16;
  constexpr int kGlicActorTextResId = 17;

  scene_layer_->BeginBuildingFrame(/*visible=*/true, &fake_resource_manager_,
                                   /*layer_title_cache=*/nullptr);

  auto update_all_buttons = [&](bool visible, bool is_focused,
                                bool dismiss_visible = true,
                                float glic_x = 160.0f) {
    scene_layer_->UpdateNewTabButton(
        kButtonResId, kButtonBgResId, /*x=*/10.0f, /*y=*/5.0f,
        /*touch_target_offset=*/0.0f, visible,
        /*should_apply_hover_highlight=*/true, SK_ColorWHITE, SK_ColorGRAY,
        /*button_alpha=*/1.0f, is_focused, kFocusRingResId, SK_ColorBLUE);
    scene_layer_->UpdateModelSelectorButton(
        kButtonResId, kButtonBgResId, /*x=*/60.0f, /*y=*/5.0f, visible,
        /*should_apply_hover_highlight=*/true, SK_ColorWHITE, SK_ColorGRAY,
        /*button_alpha=*/1.0f, is_focused, kFocusRingResId, SK_ColorBLUE);
    scene_layer_->UpdateTabSearchButton(
        kButtonResId, kButtonBgResId, /*x=*/110.0f, /*y=*/5.0f, visible,
        /*should_apply_hover_highlight=*/true, SK_ColorWHITE, SK_ColorGRAY,
        /*button_alpha=*/1.0f, is_focused, kFocusRingResId, SK_ColorBLUE);
    scene_layer_->UpdateGlicButton(
        kGlicIconResId, glic_x, /*y=*/5.0f, /*button_width=*/80.0f,
        /*button_height=*/32.0f, visible, SK_ColorWHITE, /*should_tint=*/true,
        SK_ColorGRAY, /*button_alpha=*/1.0f, is_focused, kFocusRingResId,
        SK_ColorBLUE, /*keyboard_focus_ring_offset=*/2.0f, kGlicTextResId,
        /*button_start_padding=*/8.0f, /*icon_text_padding=*/4.0f,
        /*corner_radius_outer=*/16.0f, /*corner_radius_inner=*/8.0f,
        kGlicDismissResId, /*dismiss_x=*/210.0f, /*dismiss_y=*/8.0f,
        dismiss_visible, SK_ColorWHITE,
        /*dismiss_is_keyboard_focused=*/is_focused, kGlicDismissFocusRingResId,
        SK_ColorBLUE);
    scene_layer_->UpdateGlicActorButton(
        kGlicActorIconResId, /*x=*/250.0f, /*y=*/5.0f, /*button_width=*/80.0f,
        /*button_height=*/32.0f, visible, SK_ColorWHITE, /*should_tint=*/true,
        SK_ColorGRAY, /*button_alpha=*/1.0f, is_focused, kFocusRingResId,
        SK_ColorBLUE, /*keyboard_focus_ring_offset=*/2.0f, kGlicActorTextResId,
        /*button_start_padding=*/8.0f, /*icon_text_padding=*/4.0f,
        /*corner_radius_outer=*/16.0f, /*corner_radius_inner=*/8.0f);
  };

  // Visible and unfocused: focus ring resources must not be requested.
  update_all_buttons(/*visible=*/true, /*is_focused=*/false);
  EXPECT_FALSE(fake_resource_manager_.WasRequested(kFocusRingResId));
  EXPECT_FALSE(fake_resource_manager_.WasRequested(kGlicDismissFocusRingResId));
  EXPECT_FALSE(
      scene_layer_->new_tab_button_keyboard_focus_ring_->draws_content());
  EXPECT_FALSE(scene_layer_->model_selector_button_keyboard_focus_ring_
                   ->draws_content());
  EXPECT_FALSE(
      scene_layer_->tab_search_button_keyboard_focus_ring_->draws_content());
  EXPECT_FALSE(scene_layer_->glic_button_keyboard_focus_ring_->draws_content());
  EXPECT_FALSE(scene_layer_->glic_dismiss_nudge_button_keyboard_focus_ring_
                   ->draws_content());
  EXPECT_FALSE(
      scene_layer_->glic_actor_button_keyboard_focus_ring_->draws_content());

  // Visible and focused: layers and focus rings become visible/drawable.
  update_all_buttons(/*visible=*/true, /*is_focused=*/true);
  EXPECT_TRUE(fake_resource_manager_.WasRequested(kFocusRingResId));
  EXPECT_TRUE(fake_resource_manager_.WasRequested(kGlicDismissFocusRingResId));
  EXPECT_TRUE(fake_resource_manager_.WasRequested(kGlicTextResId));
  EXPECT_TRUE(fake_resource_manager_.WasRequested(kGlicActorTextResId));
  EXPECT_FALSE(scene_layer_->new_tab_button_->hide_layer_and_subtree());
  EXPECT_FALSE(
      scene_layer_->new_tab_button_background_->hide_layer_and_subtree());
  EXPECT_TRUE(
      scene_layer_->new_tab_button_keyboard_focus_ring_->draws_content());
  EXPECT_FALSE(scene_layer_->model_selector_button_->hide_layer_and_subtree());
  EXPECT_FALSE(scene_layer_->model_selector_button_background_
                   ->hide_layer_and_subtree());
  EXPECT_TRUE(scene_layer_->model_selector_button_keyboard_focus_ring_
                  ->draws_content());
  EXPECT_FALSE(scene_layer_->tab_search_button_->hide_layer_and_subtree());
  EXPECT_FALSE(
      scene_layer_->tab_search_button_background_->hide_layer_and_subtree());
  EXPECT_TRUE(
      scene_layer_->tab_search_button_keyboard_focus_ring_->draws_content());
  EXPECT_FALSE(scene_layer_->glic_button_container_->hide_layer_and_subtree());
  EXPECT_FALSE(
      scene_layer_->glic_dismiss_nudge_button_->hide_layer_and_subtree());
  EXPECT_TRUE(scene_layer_->glic_button_keyboard_focus_ring_->draws_content());
  EXPECT_TRUE(scene_layer_->glic_dismiss_nudge_button_keyboard_focus_ring_
                  ->draws_content());
  EXPECT_FALSE(
      scene_layer_->glic_actor_button_container_->hide_layer_and_subtree());
  EXPECT_TRUE(
      scene_layer_->glic_actor_button_keyboard_focus_ring_->draws_content());

  // Visible Glic button with hidden dismiss button: Glic lookups and layout
  // update occur while dismiss lookups are skipped and dismiss layers hide.
  fake_resource_manager_.ResetTracking();
  update_all_buttons(/*visible=*/true, /*is_focused=*/true,
                     /*dismiss_visible=*/false, /*glic_x=*/170.0f);
  EXPECT_TRUE(fake_resource_manager_.WasRequested(kGlicIconResId));
  EXPECT_FALSE(fake_resource_manager_.WasRequested(kGlicDismissResId));
  EXPECT_FALSE(fake_resource_manager_.WasRequested(kGlicDismissFocusRingResId));
  EXPECT_FALSE(scene_layer_->glic_button_container_->hide_layer_and_subtree());
  EXPECT_EQ(scene_layer_->glic_button_container_->position(),
            gfx::PointF(170.0f, 5.0f));
  EXPECT_TRUE(scene_layer_->glic_button_keyboard_focus_ring_->draws_content());
  EXPECT_TRUE(
      scene_layer_->glic_dismiss_nudge_button_->hide_layer_and_subtree());
  EXPECT_FALSE(scene_layer_->glic_dismiss_nudge_button_keyboard_focus_ring_
                   ->draws_content());

  // Hidden: zero resource lookups, all containers/buttons hidden, and all
  // focus rings non-drawable.
  fake_resource_manager_.ResetTracking();
  update_all_buttons(/*visible=*/false, /*is_focused=*/true);
  EXPECT_EQ(fake_resource_manager_.call_count(), 0);
  EXPECT_TRUE(fake_resource_manager_.requested_res_ids().empty());
  EXPECT_TRUE(scene_layer_->new_tab_button_->hide_layer_and_subtree());
  EXPECT_TRUE(
      scene_layer_->new_tab_button_background_->hide_layer_and_subtree());
  EXPECT_FALSE(
      scene_layer_->new_tab_button_keyboard_focus_ring_->draws_content());
  EXPECT_TRUE(scene_layer_->model_selector_button_->hide_layer_and_subtree());
  EXPECT_TRUE(scene_layer_->model_selector_button_background_
                  ->hide_layer_and_subtree());
  EXPECT_FALSE(scene_layer_->model_selector_button_keyboard_focus_ring_
                   ->draws_content());
  EXPECT_TRUE(scene_layer_->tab_search_button_->hide_layer_and_subtree());
  EXPECT_TRUE(
      scene_layer_->tab_search_button_background_->hide_layer_and_subtree());
  EXPECT_FALSE(
      scene_layer_->tab_search_button_keyboard_focus_ring_->draws_content());
  EXPECT_TRUE(scene_layer_->glic_button_container_->hide_layer_and_subtree());
  EXPECT_TRUE(
      scene_layer_->glic_dismiss_nudge_button_->hide_layer_and_subtree());
  EXPECT_FALSE(scene_layer_->glic_button_keyboard_focus_ring_->draws_content());
  EXPECT_FALSE(scene_layer_->glic_dismiss_nudge_button_keyboard_focus_ring_
                   ->draws_content());
  EXPECT_TRUE(
      scene_layer_->glic_actor_button_container_->hide_layer_and_subtree());
  EXPECT_FALSE(
      scene_layer_->glic_actor_button_keyboard_focus_ring_->draws_content());

  scene_layer_->FinishBuildingFrame();
}

TEST_F(TabStripSceneLayerTest, UnshownTabAndGroupResourcesSkippedSafely) {
  constexpr int kCloseResId = 20;
  constexpr int kCloseHoverResId = 21;
  constexpr int kCloseFocusRingResId = 22;
  constexpr int kDividerResId = 23;
  constexpr int kTitleResId = 30;
  constexpr int kFaviconResId = 31;
  constexpr int kGroupAvatarResId = 32;
  constexpr int kAlertResId = 33;
  constexpr int kAlertOverlayResId = 34;

  constexpr int kTabId = 42;
  const tab_groups::TabGroupId kGroupId = tab_groups::TabGroupId::GenerateNew();

  JNIEnv* env = jni_zero::AttachCurrentThread();
  layer_title_cache_ = std::make_unique<LayerTitleCache>(
      env, /*obj=*/nullptr, /*fade_width=*/10,
      /*icon_start_padding=*/2, /*icon_end_padding=*/2,
      /*spinner_resource_id=*/0, /*spinner_incognito_resource_id=*/0,
      /*bubble_inner_dimension=*/6, /*bubble_outer_dimension=*/10,
      /*bubble_offset=*/2, /*bubble_inner_tint=*/0xFFFFFFFF,
      /*bubble_outer_tint=*/0xFF0000FF, &fake_resource_manager_);
  layer_title_cache_->UpdateLayer(kTabId, kTitleResId, kFaviconResId,
                                  /*is_incognito=*/false, /*is_rtl=*/false,
                                  /*show_bubble=*/false);
  layer_title_cache_->UpdateGroupLayer(
      kGroupId, kTitleResId, kGroupAvatarResId, /*avatar_padding=*/2,
      /*is_incognito=*/false, /*is_rtl=*/false);

  auto push_frame = [&](bool shown, bool is_close_keyboard_focused,
                        float close_button_alpha, int close_hover_bg_tint) {
    scene_layer_->BeginBuildingFrame(/*visible=*/true, &fake_resource_manager_,
                                     layer_title_cache_.get());
    scene_layer_->UpdateTabStripLayer(/*width=*/400, /*height=*/40,
                                      /*y_offset=*/0.0f, SK_ColorBLACK,
                                      SK_ColorBLACK, /*scrim_opacity=*/0.0f,
                                      /*left_padding=*/0.0f,
                                      /*right_padding=*/0.0f,
                                      /*top_padding=*/0.0f);
    scene_layer_->PutStripTabLayer(
        kTabId, kCloseResId, kCloseHoverResId, is_close_keyboard_focused,
        kCloseFocusRingResId, kDividerResId, kTabHandleResId, kTabOutlineResId,
        SK_ColorWHITE, close_hover_bg_tint, SK_ColorGRAY, SK_ColorWHITE,
        SK_ColorWHITE, /*foreground=*/false, /*shouldShowTabOutline=*/shown,
        /*close_pressed=*/false, /*should_hide_favicon=*/false,
        /*should_show_alert_indicator=*/shown, kAlertResId, SK_ColorWHITE,
        /*alert_indicator_width=*/16.0f, /*alert_indicator_spacing=*/4.0f,
        /*alert_indicator_internal_padding=*/2.0f,
        /*title_to_alert_indicator_spacing=*/4.0f, kAlertOverlayResId,
        /*alert_indicator_overlay_rotation=*/0.0f,
        /*alert_indicator_overlay_width=*/12.0f, /*toolbar_width=*/400.0f,
        /*x=*/0.0f, /*y=*/0.0f, /*width=*/120.0f, /*height=*/40.0f,
        /*content_offset_y=*/4.0f, /*divider_offset_x=*/2.0f,
        /*bottom_margin=*/0.0f, /*top_margin=*/0.0f,
        /*content_padding_start=*/8.0f, /*content_padding_end=*/8.0f,
        /*close_button_padding=*/4.0f, /*close_button_extra_offset=*/0.0f,
        close_button_alpha, /*desktop_min_tab_width=*/48.0f,
        /*is_start_divider_visible=*/false, /*is_end_divider_visible=*/false,
        /*is_loading=*/false, /*spinner_rotation=*/0.0f, /*opacity=*/1.0f,
        /*is_keyboard_focused=*/shown, kFocusRingResId, SK_ColorBLUE,
        /*keyboard_focus_ring_offset=*/2, /*stroke_width=*/2,
        /*folio_foot_length=*/4.0f, /*is_pinned=*/false,
        tabs::SplitViewPosition::kNone, /*split_seam_inset=*/0,
        /*underline_opacity=*/0.0f, /*underline_shimmer_offset=*/0.0f,
        SK_ColorTRANSPARENT, SK_ColorTRANSPARENT,
        /*underline_width_threshold=*/0);
    scene_layer_->PutGroupIndicatorLayer(
        /*incognito=*/false, /*foreground=*/false, /*collapsed=*/false,
        /*show_bubble=*/false, kGroupId, SK_ColorBLUE, SK_ColorGRAY,
        SK_ColorRED, /*x=*/130.0f, /*y=*/4.0f, /*width=*/100.0f,
        /*height=*/32.0f, /*title_start_padding=*/8.0f,
        /*title_end_padding=*/8.0f, /*corner_radius=*/8.0f,
        /*bottom_indicator_width=*/120.0f, /*bottom_indicator_height=*/2.0f,
        /*bubble_padding=*/4.0f, /*bubble_size=*/6.0f,
        /*is_keyboard_focused=*/shown, kFocusRingResId, SK_ColorBLUE,
        /*keyboard_focus_ring_offset=*/2, /*keyboard_focus_ring_width=*/2);
    scene_layer_->FinishBuildingFrame();
  };

  auto check_layers_drawable = [&](bool expected_drawable) {
    ASSERT_EQ(scene_layer_->tab_handle_layers_.size(), 1u);
    ASSERT_EQ(scene_layer_->group_title_layers_.size(), 1u);
    const auto& handle_children =
        scene_layer_->tab_handle_layers_[0]->layer()->children();
    ASSERT_EQ(handle_children.size(), 8u);
    const auto& tab_children = handle_children[0]->children();
    ASSERT_GE(tab_children.size(), 4u);
    const auto& decoration_clip_children = tab_children[0]->children();
    ASSERT_EQ(decoration_clip_children.size(), 2u);
    const auto& group_children =
        scene_layer_->group_title_layers_[0]->layer()->children();
    ASSERT_EQ(group_children.size(), 4u);

    // TabHandleLayer::decoration_clip_ children: [1]=tab_outline_.
    // TabHandleLayer::tab_ children: [1]=close_button_hover_highlight_,
    // [2]=alert_indicator_layer_, [3]=alert_indicator_overlay_layer_.
    EXPECT_EQ(decoration_clip_children[1]->draws_content(), expected_drawable);
    EXPECT_EQ(tab_children[1]->draws_content(), expected_drawable);
    EXPECT_EQ(tab_children[2]->draws_content(), expected_drawable);
    EXPECT_EQ(tab_children[3]->draws_content(), expected_drawable);
    // TabHandleLayer::layer_ children: [4]=close_keyboard_focus_ring_,
    // [7]=keyboard_focus_ring_.
    EXPECT_EQ(handle_children[4]->draws_content(), expected_drawable);
    EXPECT_EQ(handle_children[7]->draws_content(), expected_drawable);
    // GroupIndicatorLayer::layer_ children: [3]=keyboard_focus_ring_.
    EXPECT_EQ(group_children[3]->draws_content(), expected_drawable);
  };

  // Shown/focused frame: optional resources are requested and layers are shown.
  fake_resource_manager_.ResetTracking();
  push_frame(/*shown=*/true, /*is_close_keyboard_focused=*/true,
             /*close_button_alpha=*/1.0f, SK_ColorGRAY);
  EXPECT_TRUE(fake_resource_manager_.WasRequested(kTabOutlineResId));
  EXPECT_TRUE(fake_resource_manager_.WasRequested(kCloseHoverResId));
  EXPECT_TRUE(fake_resource_manager_.WasRequested(kCloseFocusRingResId));
  EXPECT_TRUE(fake_resource_manager_.WasRequested(kFocusRingResId));
  EXPECT_TRUE(fake_resource_manager_.WasRequested(kAlertResId));
  EXPECT_TRUE(fake_resource_manager_.WasRequested(kAlertOverlayResId));
  check_layers_drawable(true);

  // Visible close button with transparent hover tint and unfocused close
  // button: hover background and close focus ring lookups are skipped and their
  // layers hide while the close button itself remains drawable.
  fake_resource_manager_.ResetTracking();
  push_frame(/*shown=*/true, /*is_close_keyboard_focused=*/false,
             /*close_button_alpha=*/1.0f, SK_ColorTRANSPARENT);
  EXPECT_FALSE(fake_resource_manager_.WasRequested(kCloseHoverResId));
  EXPECT_FALSE(fake_resource_manager_.WasRequested(kCloseFocusRingResId));
  const auto& handle_children =
      scene_layer_->tab_handle_layers_[0]->layer()->children();
  ASSERT_EQ(handle_children.size(), 8u);
  const auto& tab_children = handle_children[0]->children();
  ASSERT_GE(tab_children.size(), 4u);
  EXPECT_FALSE(tab_children[1]->draws_content());
  ASSERT_EQ(tab_children[1]->children().size(), 1u);
  EXPECT_TRUE(tab_children[1]->children()[0]->draws_content());
  EXPECT_EQ(tab_children[1]->children()[0]->position(),
            gfx::PointF(0.0f, 0.0f));
  EXPECT_FALSE(handle_children[4]->draws_content());

  // Hidden/unfocused frame (even with is_close_keyboard_focused=true while
  // close_button_alpha=0.0f): optional lookups are skipped and layers hide.
  fake_resource_manager_.ResetTracking();
  push_frame(/*shown=*/false, /*is_close_keyboard_focused=*/true,
             /*close_button_alpha=*/0.0f, SK_ColorGRAY);
  EXPECT_FALSE(fake_resource_manager_.WasRequested(kTabOutlineResId));
  EXPECT_FALSE(fake_resource_manager_.WasRequested(kCloseHoverResId));
  EXPECT_FALSE(fake_resource_manager_.WasRequested(kCloseFocusRingResId));
  EXPECT_FALSE(fake_resource_manager_.WasRequested(kFocusRingResId));
  EXPECT_FALSE(fake_resource_manager_.WasRequested(kAlertResId));
  EXPECT_FALSE(fake_resource_manager_.WasRequested(kAlertOverlayResId));
  check_layers_drawable(false);
}

}  // namespace android
