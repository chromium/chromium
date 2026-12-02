// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/tabs/horizontal/horizontal_tab_strip_overflow_indicator_view.h"

#include <algorithm>

#include "base/check.h"
#include "base/check_op.h"
#include "base/i18n/rtl.h"
#include "base/numerics/safe_conversions.h"
#include "cc/paint/paint_filter.h"
#include "cc/paint/paint_flags.h"
#include "chrome/browser/ui/color/chrome_color_id.h"
#include "chrome/browser/ui/layout_constants.h"
#include "chrome/browser/ui/tabs/tab_style.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/color/color_provider.h"
#include "ui/gfx/canvas.h"
#include "ui/gfx/geometry/insets.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/scoped_canvas.h"
#include "ui/views/border.h"
#include "ui/views/controls/scroll_view.h"

namespace {

struct ShadowLayer {
  float offset_y;
  float blur;
  SkAlpha alpha;
};

constexpr ShadowLayer kShadowLayers[] = {
    // Ambient shadow.
    {.offset_y = 6.0f, .blur = 10.0f, .alpha = 0x26},
    // Key shadow.
    {.offset_y = 2.0f, .blur = 3.0f, .alpha = 0x4D},
};

}  // namespace

// static
int HorizontalTabStripOverflowIndicatorView::GetMaxOverlap() {
  return std::max(TabStyle::Get()->GetBottomExtensionWidth(),
                  TabStyle::Get()->GetTabOverlap());
}

// static
int HorizontalTabStripOverflowIndicatorView::GetMaxTotalThickness() {
  return GetMaxOverlap() + kShadowThickness;
}

HorizontalTabStripOverflowIndicatorView::
    HorizontalTabStripOverflowIndicatorView(
        views::OverflowIndicatorAlignment side)
    : side_(side) {
  CHECK(side_ == views::OverflowIndicatorAlignment::kLeft ||
        side_ == views::OverflowIndicatorAlignment::kRight);
  SetCanProcessEventsWithinSubtree(false);
  // The tabstrip overlaps the toolbar below it. Inset the bottom of the
  // indicator by the toolbar overlap so the shadow gradient does not extend
  // past the bottom of the tabstrip into the toolbar.
  SetBorder(views::CreateEmptyBorder(gfx::Insets::TLBR(
      0, 0, GetLayoutConstant(LayoutConstant::kTabstripToolbarOverlap), 0)));
}

HorizontalTabStripOverflowIndicatorView::
    ~HorizontalTabStripOverflowIndicatorView() = default;

void HorizontalTabStripOverflowIndicatorView::SetOverlap(int overlap) {
  CHECK_GE(overlap, 0);
  CHECK_LE(overlap, GetMaxOverlap());
  if (overlap_ == overlap) {
    return;
  }
  overlap_ = overlap;
  SchedulePaint();
}

void HorizontalTabStripOverflowIndicatorView::OnPaint(gfx::Canvas* canvas) {
  const gfx::Rect contents_bounds = GetContentsBounds();
  if (contents_bounds.IsEmpty()) {
    return;
  }

  const ui::ColorProvider* color_provider = GetColorProvider();
  const bool is_left = (side_ == views::OverflowIndicatorAlignment::kLeft) !=
                       base::i18n::IsRTL();
  const int inset_width = std::min(overlap_, contents_bounds.width());
  const int shadow_width =
      std::min(kShadowThickness, contents_bounds.width() - inset_width);
  if (shadow_width <= 0) {
    return;
  }
  const gfx::Rect shadow_bounds(
      is_left ? contents_bounds.x() + inset_width
              : contents_bounds.right() - inset_width - shadow_width,
      contents_bounds.y(), shadow_width, contents_bounds.height());

  // Cast Elevation 4 key and ambient drop shadows inward across
  // `shadow_bounds`. Shifting the rect downward by each shadow's Y offset fades
  // the shadow out at the top of the tabstrip.
  const SkColor base_color =
      color_provider
          ? color_provider->GetColor(kColorTabstripScrollContainerShadow)
          : SK_ColorBLACK;

  const int shadow_padding = base::ClampCeil(
      std::ranges::max(kShadowLayers, {}, &ShadowLayer::blur).blur * 1.5f);

  // The rect that casts the shadow starts 2dp above the top of the tabs
  // (`kTabStripPadding - 2`) so the shadows fade out cleanly near the top of
  // the tabstrip, and is padded by the blur extent (3 * sigma) on its outer and
  // bottom edges so only the clipped edge and top edge cast falloff into
  // `shadow_bounds`.
  const int top_padding =
      std::max(0, GetLayoutConstant(LayoutConstant::kTabStripPadding) - 2);
  const gfx::Rect shadow_caster_bounds(
      is_left ? shadow_bounds.x() - shadow_padding : shadow_bounds.right(),
      shadow_bounds.y() + top_padding, shadow_padding,
      std::max(0, shadow_bounds.height() - top_padding) + shadow_padding);

  gfx::ScopedCanvas scoped_canvas(canvas);
  canvas->ClipRect(shadow_bounds);

  cc::PaintFlags flags;
  for (const auto& shadow_layer : kShadowLayers) {
    flags.setImageFilter(sk_make_sp<cc::DropShadowPaintFilter>(
        /*dx=*/0.0f, shadow_layer.offset_y, shadow_layer.blur / 2.0f,
        shadow_layer.blur / 2.0f,
        SkColor4f::FromColor(SkColorSetA(base_color, shadow_layer.alpha)),
        cc::DropShadowPaintFilter::ShadowMode::kDrawShadowOnly, nullptr));
    canvas->DrawRect(shadow_caster_bounds, flags);
  }
}

void HorizontalTabStripOverflowIndicatorView::OnThemeChanged() {
  views::View::OnThemeChanged();
  SchedulePaint();
}

BEGIN_METADATA(HorizontalTabStripOverflowIndicatorView)
END_METADATA
