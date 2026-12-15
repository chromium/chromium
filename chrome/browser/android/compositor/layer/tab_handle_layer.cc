// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/android/compositor/layer/tab_handle_layer.h"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <vector>

#include "cc/slim/layer.h"
#include "cc/slim/nine_patch_layer.h"
#include "cc/slim/solid_color_layer.h"
#include "chrome/browser/android/compositor/decoration_tab_title.h"
#include "chrome/browser/android/compositor/layer_title_cache.h"
#include "ui/android/resources/nine_patch_resource.h"
#include "ui/base/l10n/l10n_util_android.h"
#include "ui/gfx/geometry/rounded_corners_f.h"

namespace android {

// static
scoped_refptr<TabHandleLayer> TabHandleLayer::Create(
    LayerTitleCache* layer_title_cache) {
  return base::WrapRefCounted(new TabHandleLayer(layer_title_cache));
}

// static
void TabHandleLayer::SetConstants(float tab_underline_thickness,
                                  float tab_underline_corner_radius,
                                  float tab_underline_bottom_margin,
                                  float split_seam_width) {
  tab_underline_thickness_ = tab_underline_thickness;
  tab_underline_corner_radius_ = tab_underline_corner_radius;
  tab_underline_bottom_margin_ = tab_underline_bottom_margin;
  split_seam_width_ = split_seam_width;
}

void TabHandleLayer::SetProperties(
    int id,
    ui::Resource* close_button_resource,
    ui::Resource* close_button_background_resource,
    bool is_close_keyboard_focused,
    ui::Resource* close_button_keyboard_focus_ring_resource,
    ui::Resource* divider_resource,
    ui::NinePatchResource* tab_handle_resource,
    ui::NinePatchResource* tab_handle_outline_resource,
    bool foreground,
    bool is_pinned,
    bool shouldShowTabOutline,
    bool close_pressed,
    bool should_hide_favicon,
    bool should_show_alert_indicator,
    ui::Resource* alert_indicator_resource,
    float alert_indicator_width,
    float alert_indicator_spacing,
    float alert_indicator_internal_padding,
    float title_to_alert_indicator_spacing,
    float alert_indicator_opacity,
    ui::Resource* alert_indicator_overlay_resource,
    float target_rotation,
    float alert_indicator_overlay_width,
    float toolbar_width,
    float x,
    float y,
    float width,
    float height,
    float content_offset_y,
    float divider_offset_x,
    float bottom_margin,
    float top_margin,
    float content_padding_start,
    float content_padding_end,
    float close_button_padding,
    float close_button_extra_offset,
    float close_button_alpha,
    bool is_start_divider_visible,
    bool is_end_divider_visible,
    bool is_loading,
    float spinner_rotation,
    float opacity,
    bool is_keyboard_focused,
    ui::NinePatchResource* keyboard_focus_ring_drawable,
    int keyboard_focus_ring_offset,
    int stroke_width,
    float folio_foot_length,
    float desktop_min_tab_width,
    tabs::SplitViewPosition split_view_position,
    int split_seam_inset,
    SkColor split_seam_color,
    float underline_opacity,
    float underline_shimmer_offset,
    SkColor underline_start_color,
    SkColor underline_end_color,
    int underline_width_threshold) {
  if (foreground != foreground_ || opacity != opacity_ ||
      is_pinned != is_pinned_) {
    foreground_ = foreground;
    opacity_ = opacity;
    is_pinned_ = is_pinned;
  }

  y += top_margin;

  bool is_rtl = l10n_util::IsLayoutRtl();

  float margin_width = tab_handle_resource->size().width() -
                       tab_handle_resource->aperture().width();
  float margin_height = tab_handle_resource->size().height() -
                        tab_handle_resource->aperture().height();

  // In the inset case, the |decoration_tab_| nine-patch layer should not have a
  // margin that is greater than the content size of the layer.  This case can
  // happen at initialization.  The sizes used below are just temp values until
  // the real content sizes arrive.
  if (split_view_position == tabs::SplitViewPosition::kNone &&
      margin_width >= width) {
    // Shift the left edge over by the adjusted amount for more
    // aesthetic animations.
    x = x - (margin_width - width);
    width = margin_width;
  }
  if (margin_height >= height) {
    y = y - (margin_height - height);
    height = margin_height;
  }
  height -= top_margin;
  height = ceil(height);
  gfx::Size tab_bounds(width, height - bottom_margin);

  layer_->SetPosition(gfx::PointF(x, y));

  DecorationTabTitle* title_layer = nullptr;
  // Only pull if tab id is valid.
  if (layer_title_cache_ && id != -1) {
    title_layer = layer_title_cache_->GetTitleLayer(id);
  }

  if (title_layer) {
    unsigned expected_children = 5;
    title_layer_ = title_layer->layer();
    if (tab_->children().size() < expected_children) {
      tab_->AddChild(title_layer_);
    } else if (tab_->children()[expected_children - 1]->id() !=
               title_layer_->id()) {
      tab_->ReplaceChild((tab_->children()[expected_children - 1]).get(),
                         title_layer_);
    }
    title_layer->SetUIResourceIds();
  } else if (title_layer_.get()) {
    title_layer_->RemoveFromParent();
    title_layer_ = nullptr;
  }

  // For bonded Split View halves, clip the inner edge flush at the seam so the
  // outer rounded corners and folio foot are preserved while the inner corners
  // and inner vertical outline stroke are masked out.
  const bool is_split = split_view_position != tabs::SplitViewPosition::kNone;
  const bool seam_on_right =
      is_split &&
      ((split_view_position == tabs::SplitViewPosition::kStart) != is_rtl);
  const bool seam_on_left = is_split && !seam_on_right;

  int clip_x = 0;
  int clip_width = tab_bounds.width();
  int seam_inset_px = std::max(0, split_seam_inset);
  if (seam_on_right) {
    clip_width = std::max(0, tab_bounds.width() - seam_inset_px);
  } else if (seam_on_left) {
    clip_x = std::min(tab_bounds.width(), seam_inset_px);
    clip_width = tab_bounds.width() - clip_x;
  }
  decoration_clip_->SetMasksToBounds(is_split);
  decoration_clip_->SetPosition(gfx::PointF(clip_x, 0));
  decoration_clip_->SetBounds(gfx::Size(clip_width, tab_bounds.height()));

  auto configure_nine_patch = [&](cc::slim::NinePatchLayer* layer,
                                  ui::NinePatchResource* resource) {
    layer->SetUIResourceId(resource->ui_resource()->id());
    layer->SetAperture(resource->aperture());
    layer->SetFillCenter(true);
    int layer_x = 0;
    int layer_width = tab_bounds.width();
    if (seam_on_right) {
      int right_margin =
          resource->size().width() - resource->aperture().right();
      layer_width =
          std::max(resource->size().width(), clip_width + right_margin);
    } else if (seam_on_left) {
      int left_margin = resource->aperture().x();
      layer_width =
          std::max(resource->size().width(), clip_width + left_margin);
      layer_x = clip_width - layer_width;
    }
    layer->SetPosition(gfx::PointF(layer_x, 0));
    layer->SetBounds(gfx::Size(layer_width, tab_bounds.height()));
    layer->SetBorder(resource->Border(layer->bounds()));
  };

  configure_nine_patch(decoration_tab_.get(), tab_handle_resource);
  decoration_tab_->SetOpacity(opacity_);

  // Display the tab outline only for the currently selected tab in group when
  // TabGroupIndicator is enabled.
  if (shouldShowTabOutline && tab_handle_outline_resource) {
    configure_nine_patch(tab_outline_.get(), tab_handle_outline_resource);
    tab_outline_->SetIsDrawable(true);
  } else {
    tab_outline_->SetIsDrawable(false);
  }

  close_button_->SetUIResourceId(close_button_resource->ui_resource()->id());
  close_button_->SetBounds(close_button_resource->size());

  const float padding_left =
      is_rtl ? content_padding_end : content_padding_start;
  const float padding_right =
      is_rtl ? content_padding_start : content_padding_end;

  float close_width = close_button_->bounds().width() - close_button_padding +
                      close_button_extra_offset;

  // If close button is not shown, fill
  // the remaining space with the title text
  if (close_button_alpha == 0.f) {
    close_width = 0.f;
  }

  // Spacing between the alert indicator and the close button.
  float alert_close_spacing =
      (close_button_alpha > 0.f)
          ? (alert_indicator_spacing - close_button_padding -
             alert_indicator_internal_padding)
          : 0.f;

  int divider_y = content_offset_y;
  int divider_width = divider_resource->size().width();

  if (!is_start_divider_visible) {
    start_divider_->SetIsDrawable(false);
  } else {
    start_divider_->SetIsDrawable(true);
    start_divider_->SetUIResourceId(divider_resource->ui_resource()->id());
    start_divider_->SetBounds(divider_resource->size());
    int divider_x =
        is_rtl ? width - divider_width - divider_offset_x : divider_offset_x;
    start_divider_->SetPosition(gfx::PointF(divider_x, divider_y));
  }

  if (!is_end_divider_visible) {
    end_divider_->SetIsDrawable(false);
  } else {
    end_divider_->SetIsDrawable(true);
    end_divider_->SetUIResourceId(divider_resource->ui_resource()->id());
    end_divider_->SetBounds(divider_resource->size());
    int divider_x =
        is_rtl ? divider_offset_x : width - divider_width - divider_offset_x;
    end_divider_->SetPosition(gfx::PointF(divider_x, divider_y));
  }

  // Draw the 1dp inner seam hairline once per Split View pair on the END half
  // (which renders after START and stays flush within END's side of the seam).
  int seam_width =
      split_seam_width_ > 0.0f
          ? std::max(1, static_cast<int>(std::round(split_seam_width_)))
          : 0;
  int seam_height = std::min(divider_resource->size().height(),
                             tab_bounds.height() - divider_y);
  if (split_view_position == tabs::SplitViewPosition::kEnd && seam_width > 0 &&
      clip_width >= seam_width && seam_height > 0) {
    float seam_x = seam_on_right ? (clip_width - seam_width) : clip_x;
    split_seam_divider_->SetIsDrawable(true);
    split_seam_divider_->SetBackgroundColor(
        SkColor4f::FromColor(split_seam_color));
    split_seam_divider_->SetBounds(gfx::Size(seam_width, seam_height));
    split_seam_divider_->SetPosition(gfx::PointF(seam_x, divider_y));
    split_seam_divider_->SetRoundedCorner(
        gfx::RoundedCornersF(seam_width / 2.f));
  } else {
    split_seam_divider_->SetIsDrawable(false);
  }

  float alert_indicator_size = 0.f;
  if (should_show_alert_indicator && alert_indicator_resource) {
    alert_indicator_size = alert_indicator_width;
    alert_indicator_layer_->SetIsDrawable(true);
    alert_indicator_layer_->SetUIResourceId(
        alert_indicator_resource->ui_resource()->id());
    alert_indicator_layer_->SetBounds(
        gfx::Size(alert_indicator_size, alert_indicator_size));
    alert_indicator_layer_->SetOpacity(alert_indicator_opacity);
  } else {
    alert_indicator_layer_->SetIsDrawable(false);
  }

  if (should_show_alert_indicator && alert_indicator_overlay_resource) {
    alert_indicator_overlay_layer_->SetIsDrawable(true);
    alert_indicator_overlay_layer_->SetUIResourceId(
        alert_indicator_overlay_resource->ui_resource()->id());
    float overlay_size = alert_indicator_overlay_width;
    alert_indicator_overlay_layer_->SetBounds(
        gfx::Size(overlay_size, overlay_size));
    alert_indicator_overlay_layer_->SetOpacity(alert_indicator_opacity);

    // Apply spinning animation.
    alert_indicator_overlay_layer_->SetTransformOrigin(
        gfx::PointF(overlay_size / 2, overlay_size / 2));
    float diff = target_rotation - alert_indicator_overlay_rotation_;
    alert_indicator_overlay_rotation_ = target_rotation;
    if (diff != 0) {
      transform_->RotateAboutZAxis(diff);
    }
    alert_indicator_overlay_layer_->SetTransform(*transform_.get());
  } else {
    alert_indicator_overlay_layer_->SetIsDrawable(false);
  }

  if (title_layer) {
    int title_y;
    float title_y_offset_mid = (tab_handle_resource->padding().y() + height -
                                title_layer->size().height()) /
                               2;
    // 8dp top padding for folio.
    title_y = std::min(content_offset_y, title_y_offset_mid);

    // Hide tab title text when it reached threshold or when pinned.
    float hide_title_threshold = desktop_min_tab_width;
    if (alert_indicator_size > 0) {
      hide_title_threshold += alert_indicator_size +
                              title_to_alert_indicator_spacing +
                              alert_close_spacing;
    }
    title_layer->SetShouldHideTitleText(is_pinned ||
                                        width <= hide_title_threshold);

    // Hide tab favicon if necessary.
    title_layer->SetShouldHideIcon(should_hide_favicon);

    int title_x = is_rtl ? padding_left + close_width + alert_indicator_size
                         : padding_left;
    int title_width = width - padding_left - padding_right - close_width -
                      alert_indicator_size;

    if (alert_indicator_size > 0) {
      // Account for the spacing between the title and the alert indicator.
      title_width -= title_to_alert_indicator_spacing;

      // Account for the spacing between the alert indicator and the close
      // button.
      title_width -= alert_close_spacing;

      if (is_rtl) {
        title_x += title_to_alert_indicator_spacing + alert_close_spacing;
      }
    }
    title_layer->setBounds(gfx::Size(title_width, height));
    title_layer->layer()->SetPosition(gfx::PointF(title_x, title_y));
    if (is_loading) {
      title_layer->SetIsLoading(true);
      title_layer->SetSpinnerRotation(spinner_rotation);
    } else {
      title_layer->SetIsLoading(false);
    }
  }

  // Pull this out of the close-button-related block so it can be used for
  // keyboard focus ring calculation as well.
  int close_y;

  // Close button image is larger than divider image, so close button will
  // appear slightly lower even the close_y are set in the same value as
  // divider_y. Thus need this offset to account for the effect of image
  // size difference has on close_y.
  int close_y_offset_tsr = std::max(0, (close_button_resource->size().height() -
                                        divider_resource->size().height()) /
                                           2);
  close_y = content_offset_y - std::abs(close_y_offset_tsr);

  // The keyboard focus ring should not be drawn by default. Make sure this
  // happens whether the parent tab is selected or unselected.
  close_keyboard_focus_ring_->SetIsDrawable(false);
  if (close_button_alpha == 0.f) {
    close_button_->SetIsDrawable(false);
    close_button_hover_highlight_->SetIsDrawable(false);
  } else {
    close_button_->SetIsDrawable(true);

    int close_x = is_rtl ? padding_left - close_button_padding
                         : width - padding_right - close_width;

    close_button_hover_highlight_->SetPosition(gfx::PointF(close_x, close_y));
    if (close_button_background_resource) {
      close_button_hover_highlight_->SetIsDrawable(true);
      close_button_hover_highlight_->SetUIResourceId(
          close_button_background_resource->ui_resource()->id());
      close_button_hover_highlight_->SetBounds(
          close_button_background_resource->size());

      float background_left_offset =
          (close_button_background_resource->size().width() -
           close_button_resource->size().width()) /
          2;
      float background_top_offset =
          (close_button_background_resource->size().height() -
           close_button_resource->size().height()) /
          2;
      close_button_->SetPosition(
          gfx::PointF(background_left_offset, background_top_offset));
    } else {
      close_button_hover_highlight_->SetIsDrawable(false);
      close_button_->SetPosition(gfx::PointF(0, 0));
    }
    close_button_->SetOpacity(close_button_alpha);
    if (is_close_keyboard_focused &&
        close_button_keyboard_focus_ring_resource) {
      close_keyboard_focus_ring_->SetIsDrawable(true);
      close_keyboard_focus_ring_->SetUIResourceId(
          close_button_keyboard_focus_ring_resource->ui_resource()->id());
      // We need to make sure that the keyboard focus ring's position is
      // int-aligned. That is, we want the final position of the focus ring to
      // be (close_x + std::round(x), close_y + std::round(y)). Because
      // close_keyboard_focus_ring is a child of layer, the final position of
      // the ring will be whatever coordinates we use in SetPosition plus
      // (x, y). Therefore we just use the coordinates we want,
      // (close_x + std::round(x), close_y + std::round(y)), and subtract
      // (x, y).
      close_keyboard_focus_ring_->SetPosition(gfx::PointF(
          close_x + std::round(x) - x, close_y + std::round(y) - y));
      close_keyboard_focus_ring_->SetBounds(gfx::Size(
          close_button_keyboard_focus_ring_resource->size().width(),
          close_button_keyboard_focus_ring_resource->size().height()));
    }
  }

  if (alert_indicator_size > 0) {
    float right_aligned_icon_x = is_rtl ? padding_left - close_button_padding
                                        : width - padding_right - close_width;
    if (close_button_alpha == 0.f) {
      right_aligned_icon_x = is_rtl ? padding_left : width - padding_right;
    }

    float alert_x_spacing = alert_close_spacing;
    if (is_rtl && close_button_alpha > 0.f) {
      alert_x_spacing += close_button_padding;
    }

    float alert_x =
        is_rtl ? right_aligned_icon_x + close_width + alert_x_spacing
               : right_aligned_icon_x - alert_indicator_size - alert_x_spacing;
    float alert_y =
        close_y + std::round((close_button_resource->size().height() -
                              alert_indicator_size) /
                             2);
    alert_indicator_layer_->SetPosition(gfx::PointF(alert_x, alert_y));
    float overlay_size = alert_indicator_overlay_width;
    float overlay_x = alert_x + (alert_indicator_size - overlay_size) / 2;
    float overlay_y = alert_y + (alert_indicator_size - overlay_size) / 2;
    alert_indicator_overlay_layer_->SetPosition(
        gfx::PointF(overlay_x, overlay_y));
  }

  if (underline_opacity > 0.f) {
    float underline_width = width - padding_left - padding_right;

    underline_start_layer_->SetIsDrawable(true);
    underline_start_layer_->SetOpacity(underline_opacity);
    underline_start_layer_->SetBackgroundColor(
        SkColor4f::FromColor(underline_start_color));
    underline_start_layer_->SetBounds(gfx::Size(
        std::round(underline_width), std::round(tab_underline_thickness_)));
    underline_start_layer_->SetPosition(gfx::PointF(
        padding_left,
        height - tab_underline_thickness_ - tab_underline_bottom_margin_));
    underline_start_layer_->SetRoundedCorner(
        gfx::RoundedCornersF(tab_underline_corner_radius_));

    if (underline_width < underline_width_threshold) {
      underline_end_layer_->SetIsDrawable(false);
      underline_start_layer_->SetGradientMask(gfx::LinearGradient());
    } else {
      underline_end_layer_->SetIsDrawable(true);
      underline_end_layer_->SetOpacity(underline_opacity);
      underline_end_layer_->SetBackgroundColor(
          SkColor4f::FromColor(underline_end_color));
      underline_end_layer_->SetBounds(gfx::Size(
          std::round(underline_width), std::round(tab_underline_thickness_)));
      underline_end_layer_->SetPosition(gfx::PointF(
          padding_left,
          height - tab_underline_thickness_ - tab_underline_bottom_margin_));
      underline_end_layer_->SetRoundedCorner(
          gfx::RoundedCornersF(tab_underline_corner_radius_));

      // Use a 3-point gradient mask to create a moving wave/shimmer effect
      // across the underline.
      gfx::LinearGradient gradient;
      gradient.AddStep(
          0.f, static_cast<uint8_t>(
                   255 * (0.5f +
                          0.5f * cos(std::numbers::pi_v<float> *
                                     (0.f - 2.f * underline_shimmer_offset)))));
      gradient.AddStep(
          0.5f,
          static_cast<uint8_t>(
              255 *
              (0.5f + 0.5f * cos(std::numbers::pi_v<float> *
                                 (0.5f - 2.f * underline_shimmer_offset)))));
      gradient.AddStep(
          1.f, static_cast<uint8_t>(
                   255 * (0.5f +
                          0.5f * cos(std::numbers::pi_v<float> *
                                     (1.f - 2.f * underline_shimmer_offset)))));
      gradient.set_angle(is_rtl ? 180 : 0);
      underline_start_layer_->SetGradientMask(gradient);
    }
  } else {
    underline_end_layer_->SetIsDrawable(false);
    underline_start_layer_->SetIsDrawable(false);
  }

  if (is_keyboard_focused && keyboard_focus_ring_drawable) {
    keyboard_focus_ring_->SetIsDrawable(true);
    keyboard_focus_ring_->SetUIResourceId(
        keyboard_focus_ring_drawable->ui_resource()->id());
    keyboard_focus_ring_->SetAperture(keyboard_focus_ring_drawable->aperture());

    float close_button_center_y =
        close_y + close_button_resource->size().height() / 2;
    if (shouldShowTabOutline) {
      float keyboard_focus_ring_y = keyboard_focus_ring_offset + stroke_width;
      keyboard_focus_ring_->SetPosition(
          gfx::PointF(folio_foot_length + keyboard_focus_ring_offset,
                      keyboard_focus_ring_y));
      keyboard_focus_ring_->SetBounds(gfx::Size(
          width - folio_foot_length * 2 - keyboard_focus_ring_offset * 2,
          (close_button_center_y - keyboard_focus_ring_y) * 2));
    } else {
      float keyboard_focus_ring_y = 0;
      keyboard_focus_ring_->SetPosition(
          gfx::PointF(folio_foot_length, keyboard_focus_ring_y));
      keyboard_focus_ring_->SetBounds(
          gfx::Size(width - folio_foot_length * 2,
                    (close_button_center_y - keyboard_focus_ring_y) * 2));
    }

    keyboard_focus_ring_->SetFillCenter(true);
    keyboard_focus_ring_->SetBorder(
        keyboard_focus_ring_drawable->Border(keyboard_focus_ring_->bounds()));
  } else {
    // Clean up the keyboard focus ring if it was previously showing but
    // shouldn't be showing now.
    keyboard_focus_ring_->SetIsDrawable(false);
  }
}

bool TabHandleLayer::foreground() {
  return foreground_;
}

bool TabHandleLayer::is_pinned() {
  return is_pinned_;
}

scoped_refptr<cc::slim::Layer> TabHandleLayer::layer() {
  return layer_;
}

TabHandleLayer::TabHandleLayer(LayerTitleCache* layer_title_cache)
    : layer_title_cache_(layer_title_cache),
      layer_(cc::slim::Layer::Create()),
      tab_(cc::slim::Layer::Create()),
      decoration_clip_(cc::slim::Layer::Create()),
      close_button_(cc::slim::UIResourceLayer::Create()),
      close_button_hover_highlight_(cc::slim::UIResourceLayer::Create()),
      close_keyboard_focus_ring_(cc::slim::UIResourceLayer::Create()),
      start_divider_(cc::slim::UIResourceLayer::Create()),
      end_divider_(cc::slim::UIResourceLayer::Create()),
      split_seam_divider_(cc::slim::SolidColorLayer::Create()),
      alert_indicator_layer_(cc::slim::UIResourceLayer::Create()),
      alert_indicator_overlay_layer_(cc::slim::UIResourceLayer::Create()),
      decoration_tab_(cc::slim::NinePatchLayer::Create()),
      tab_outline_(cc::slim::NinePatchLayer::Create()),
      underline_end_layer_(cc::slim::SolidColorLayer::Create()),
      underline_start_layer_(cc::slim::SolidColorLayer::Create()),
      keyboard_focus_ring_(cc::slim::NinePatchLayer::Create()),
      transform_(new gfx::Transform()) {
  decoration_tab_->SetIsDrawable(true);

  decoration_clip_->AddChild(decoration_tab_);
  decoration_clip_->AddChild(tab_outline_);
  tab_->AddChild(decoration_clip_);
  tab_->AddChild(close_button_hover_highlight_);
  tab_->AddChild(alert_indicator_layer_);
  tab_->AddChild(alert_indicator_overlay_layer_);
  close_button_hover_highlight_->AddChild(close_button_);

  decoration_tab_->SetPosition(gfx::PointF(0, 0));
  tab_outline_->SetPosition(gfx::PointF(0, 0));

  // The divider is added as a separate child so its opacity can be controlled
  // separately from the other tab items.
  layer_->AddChild(tab_);
  layer_->AddChild(start_divider_);
  layer_->AddChild(end_divider_);
  layer_->AddChild(split_seam_divider_);
  layer_->AddChild(close_keyboard_focus_ring_);
  layer_->AddChild(underline_end_layer_);
  layer_->AddChild(underline_start_layer_);
  layer_->AddChild(keyboard_focus_ring_);
}

TabHandleLayer::~TabHandleLayer() = default;

}  // namespace android
