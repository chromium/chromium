// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/tabs/common/tab_group_highlight_view.h"

#include "cc/paint/paint_flags.h"
#include "chrome/browser/ui/layout_constants.h"
#include "chrome/browser/ui/tabs/tab_style.h"
#include "chrome/browser/ui/views/tabs/common/tab_collection_animating_layout_manager.h"
#include "chrome/browser/ui/views/tabs/common/tab_collection_z_order_manager.h"
#include "third_party/skia/include/core/SkPathBuilder.h"
#include "third_party/skia/include/core/SkPoint.h"
#include "ui/base/class_property.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/color/color_provider.h"
#include "ui/gfx/canvas.h"
#include "ui/views/widget/widget.h"

TabGroupHighlightView::TabGroupHighlightView() {
  SetProperty(kTabZOrderKey,
              TabCollectionZOrderManager::ZOrderLevel::kGroupHighlight);
  SetProperty(kIgnoredByAnimatingBoundsCalculationsKey, true);
  SetCanProcessEventsWithinSubtree(false);
  SetFocusBehavior(views::View::FocusBehavior::NEVER);
  SetVisible(false);
}

TabGroupHighlightView::~TabGroupHighlightView() = default;

void TabGroupHighlightView::OnPaint(gfx::Canvas* canvas) {
  if (!GetWidget() || !GetColorProvider() || width() <= 0 || height() <= 0) {
    return;
  }

  cc::PaintFlags flags;
  flags.setAntiAlias(true);
  flags.setStyle(cc::PaintFlags::kFill_Style);
  flags.setColor(TabStyle::Get()->GetTabBackgroundColor(
      TabStyle::TabSelectionState::kSelected, /*hovered=*/false,
      GetWidget()->ShouldPaintAsActive(), GetColorProvider()));
  canvas->DrawPath(GetPath(), flags);
}

SkPath TabGroupHighlightView::GetPath() const {
  const int corner_radius = TabStyle::Get()->GetBottomCornerRadius();
  const int top = GetLayoutConstant(LayoutConstant::kTabStripPadding);

  return SkPathBuilder()
      .moveTo(0, height())
      .arcTo(SkVector(corner_radius, corner_radius), 0,
             SkPathBuilder::kSmall_ArcSize, SkPathDirection::kCCW,
             SkPoint(corner_radius, height() - corner_radius))
      .lineTo(corner_radius, top + corner_radius)
      .arcTo(SkVector(corner_radius, corner_radius), 0,
             SkPathBuilder::kSmall_ArcSize, SkPathDirection::kCW,
             SkPoint(2 * corner_radius, top))
      .lineTo(width() - 2 * corner_radius, top)
      .arcTo(SkVector(corner_radius, corner_radius), 0,
             SkPathBuilder::kSmall_ArcSize, SkPathDirection::kCW,
             SkPoint(width() - corner_radius, top + corner_radius))
      .lineTo(width() - corner_radius, height() - corner_radius)
      .arcTo(SkVector(corner_radius, corner_radius), 0,
             SkPathBuilder::kSmall_ArcSize, SkPathDirection::kCCW,
             SkPoint(width(), height()))
      .close()
      .detach();
}

BEGIN_METADATA(TabGroupHighlightView)
END_METADATA
