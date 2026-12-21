// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/tabs/common/tab_group_line_view.h"

#include <algorithm>
#include <optional>

#include "base/check.h"
#include "base/i18n/rtl.h"
#include "base/numerics/safe_conversions.h"
#include "chrome/browser/ui/color/chrome_color_id.h"
#include "chrome/browser/ui/layout_constants.h"
#include "chrome/browser/ui/tabs/tab_group_data.h"
#include "chrome/browser/ui/tabs/tab_group_theme.h"
#include "chrome/browser/ui/tabs/tab_style.h"
#include "chrome/browser/ui/views/tabs/common/horizontal_tab_style_views.h"
#include "chrome/browser/ui/views/tabs/common/tab_collection_animating_layout_manager.h"
#include "chrome/browser/ui/views/tabs/common/tab_collection_node.h"
#include "chrome/browser/ui/views/tabs/common/tab_collection_z_order_manager.h"
#include "chrome/browser/ui/views/tabs/common/tab_group_header_view.h"
#include "chrome/browser/ui/views/tabs/common/tab_group_style.h"
#include "chrome/browser/ui/views/tabs/common/tab_group_view.h"
#include "chrome/browser/ui/views/tabs/common/tab_strip_collection_controller.h"
#include "chrome/browser/ui/views/tabs/common/tab_view.h"
#include "chrome/browser/ui/views/tabs/shared/tab_strip_types.h"
#include "chrome/browser/ui/views/tabs/tab_style_views.h"
#include "third_party/skia/include/core/SkPath.h"
#include "third_party/skia/include/core/SkPathBuilder.h"
#include "third_party/skia/include/core/SkRRect.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/color/color_provider.h"
#include "ui/gfx/canvas.h"
#include "ui/gfx/geometry/point.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/scoped_canvas.h"
#include "ui/views/view.h"
#include "ui/views/view_utils.h"
#include "ui/views/widget/widget.h"

namespace {
constexpr int kGroupLineCornerRadius = 4;

int GetMinOverlineWidth() {
  return 2 * TabStyle::Get()->GetBottomCornerRadius() +
         TabStyle::Get()->GetSeparatorSize().width();
}
}  // namespace

TabGroupLineView::TabGroupLineView(TabGroupView& tab_group_view)
    : tab_group_view_(tab_group_view) {
  SetProperty(kTabZOrderKey,
              TabCollectionZOrderManager::ZOrderLevel::kGroupUnderline);
  SetProperty(kIgnoredByAnimatingBoundsCalculationsKey, true);
  SetCanProcessEventsWithinSubtree(false);
  SetFocusBehavior(views::View::FocusBehavior::NEVER);
}

TabGroupLineView::~TabGroupLineView() = default;

void TabGroupLineView::SetOpacity(float opacity) {
  if (opacity_ == opacity) {
    return;
  }
  opacity_ = opacity;
  SchedulePaint();
}

void TabGroupLineView::OnPaint(gfx::Canvas* canvas) {
  if (opacity_ <= 0.0f || !tab_group_view_->GetColorProvider() ||
      !tab_group_view_->GetWidget()) {
    return;
  }

  const bool is_agent_group = !tab_group_view_->is_ephemeral() &&
                              tab_group_view_->group_header() &&
                              tab_group_view_->group_header()->HasAgentIcon();
  SkColor color =
      is_agent_group
          ? tab_group_view_->GetColorProvider()->GetColor(
                kColorTabGroupAgentHeaderBackgroundGradientStart)
          : tab_group_view_->GetColorProvider()->GetColor(
                GetTabGroupTabStripColorId(
                    tab_group_view_->tab_group_visual_data().color(),
                    tab_group_view_->GetWidget()->ShouldPaintAsActive()));
  if (opacity_ < 1.0f) {
    color = SkColorSetA(color,
                        base::ClampRound<U8CPU>(SkColorGetA(color) * opacity_));
  }

  if (tab_group_view_->orientation() == TabStripOrientation::kVertical) {
    PaintVertical(canvas, color);
  } else {
    PaintHorizontal(canvas, color);
  }
}

void TabGroupLineView::PaintVertical(gfx::Canvas* canvas, SkColor color) {
  cc::PaintFlags flags;
  flags.setAntiAlias(true);
  flags.setColor(color);
  flags.setStyle(cc::PaintFlags::kFill_Style);

  SkRRect rrect;
  SkVector radii[4] = {
      SkVector(0, 0), SkVector(kGroupLineCornerRadius, kGroupLineCornerRadius),
      SkVector(kGroupLineCornerRadius, kGroupLineCornerRadius), SkVector(0, 0)};
  gfx::Rect local_bounds = GetLocalBounds();
  rrect.setRectRadii(
      SkRect::MakeXYWH(local_bounds.x(), local_bounds.y(), local_bounds.width(),
                       local_bounds.height()),
      radii);
  SkPathBuilder path_builder;
  path_builder.addRRect(rrect);
  canvas->DrawPath(path_builder.detach(), flags);
}

void TabGroupLineView::PaintHorizontal(gfx::Canvas* canvas, SkColor color) {
  gfx::ScopedCanvas scoped_canvas(canvas);
  const float scale = canvas->UndoDeviceScaleFactor();
  const float stroke_thickness =
      TabGroupStyle::GetUnderlineStrokeThickness() * scale;

  cc::PaintFlags flags;
  flags.setAntiAlias(true);
  flags.setColor(color);
  flags.setStyle(cc::PaintFlags::kStroke_Style);
  flags.setStrokeWidth(stroke_thickness);

  std::optional<SkPath> active_tab_path = GetActiveOverlinePath(scale);
  SkPath path = GetHorizontalLinePath(active_tab_path, scale);
  canvas->DrawPath(path, flags);
}

SkPath TabGroupLineView::GetHorizontalLinePath(
    const std::optional<SkPath>& active_tab_path,
    float scale) const {
  const float stroke_inset = TabGroupStyle::GetUnderlineStrokeInset() * scale;
  const float stroke_thickness =
      TabGroupStyle::GetUnderlineStrokeThickness() * scale;
  const bool is_rtl = base::i18n::IsRTL();
  int effective_width = width();
  if (TabCollectionAnimatingLayoutManager::IsViewAnimating(
          &tab_group_view_.get())) {
    int max_logical_right = 0;
    for (const views::View* child : tab_group_view_->children()) {
      if (!child->GetVisible() ||
          child->GetProperty(kIgnoredByAnimatingBoundsCalculationsKey) ||
          IsViewDragging(child)) {
        continue;
      }
      max_logical_right = std::max(max_logical_right, child->bounds().right());
    }
    effective_width = std::min(effective_width, max_logical_right);
  }
  const float width_pixels = width() * scale;
  const float start_x =
      is_rtl ? (width() - effective_width) * scale + stroke_inset : 0.0f;
  const float end_x =
      is_rtl ? width_pixels : (effective_width * scale - stroke_inset);
  if (end_x <= start_x) {
    return SkPath();
  }

  SkPathBuilder path_builder;
  if (active_tab_path.has_value() && !active_tab_path->isEmpty() &&
      active_tab_path->countPoints() > 0) {
    SkPoint start_pt = active_tab_path->getPoint(0);
    SkPoint end_pt = active_tab_path->getLastPt().value_or(start_pt);

    if (start_pt.x() > start_x) {
      path_builder.moveTo(start_x, start_pt.y());
      path_builder.lineTo(start_pt.x(), start_pt.y());
    }
    path_builder.addPath(*active_tab_path);

    if (end_x > end_pt.x()) {
      path_builder.lineTo(end_x, end_pt.y());
    }
  } else {
    float bottom_extension =
        GetLayoutConstant(LayoutConstant::kTabstripToolbarOverlap) * scale;
    float y = height() * scale - bottom_extension - 0.5f * stroke_thickness;
    path_builder.moveTo(start_x, y);
    path_builder.lineTo(end_x, y);
  }
  return path_builder.detach();
}

SkPath TabGroupLineView::GetOffsetOverlinePath(const TabView& tab_view,
                                               float scale) const {
  if (!tab_view.tab_styling() || tab_view.width() <= GetMinOverlineWidth()) {
    return SkPath();
  }
  SkPath path = tab_view.tab_styling()->GetOverlinePath(scale);
  if (path.isEmpty() || path.countPoints() == 0) {
    return SkPath();
  }
  gfx::Point origin =
      views::View::ConvertPointToTarget(&tab_view, this, gfx::Point(0, 0));
  float tx = origin.x() * scale;
  float ty = origin.y() * scale;
  return path.makeOffset(tx, ty);
}

bool TabGroupLineView::IsViewDragging(const views::View* view) const {
  CHECK(view);
  if (!tab_group_view_->collection_node() ||
      !tab_group_view_->collection_node()->GetController()) {
    return false;
  }
  return tab_group_view_->collection_node()->GetController()->IsViewDragging(
      *view);
}

std::optional<SkPath> TabGroupLineView::GetActiveTabOverlinePath(
    const TabCollectionNode& node,
    float scale) const {
  auto* tab_view = views::AsViewClass<TabView>(node.view());
  if (!tab_view || !tab_view->IsActive() || IsViewDragging(tab_view)) {
    return std::nullopt;
  }
  SkPath path = GetOffsetOverlinePath(*tab_view, scale);
  if (path.isEmpty() || path.countPoints() == 0) {
    return std::nullopt;
  }
  return path;
}

std::optional<SkPath> TabGroupLineView::GetActiveSplitOverlinePath(
    const TabCollectionNode& split_node,
    float scale) const {
  const views::View* split_view = split_node.view();
  if (!split_view || IsViewDragging(split_view) ||
      split_view->width() <= GetMinOverlineWidth() ||
      split_node.children().size() != 2) {
    return std::nullopt;
  }
  bool is_split_active = false;
  bool all_tabs_layered = true;
  for (const auto& split_child : split_node.children()) {
    auto* tab_view = views::AsViewClass<TabView>(split_child->view());
    CHECK(tab_view);
    if (tab_view->parent() != split_view) {
      return std::nullopt;
    }
    is_split_active |= tab_view->IsActive();
    all_tabs_layered &= tab_view->layer() != nullptr;
  }
  // When both split tabs paint to their own layers above an unlayered group
  // line (e.g. while splitting two existing tabs that animate in from outside),
  // each tab draws its own `kBorder` stroke via
  // `HorizontalTabStyleViews::PaintBackgroundStroke()`. Fall back to the flat
  // bottom underline to avoid double-painting or bridging across intervening
  // views while the split tabs animate together.
  if (!is_split_active || (!layer() && all_tabs_layered)) {
    return std::nullopt;
  }
  SkPath path = HorizontalTabStyleViews::GetUnsplitTabPath(
      split_view->bounds(), TabStyle::PathType::kBorder, scale,
      TabGroupStyle::GetUnderlineStrokeThickness(),
      {.should_paint_extension = false});
  if (path.isEmpty() || path.countPoints() == 0) {
    return std::nullopt;
  }
  gfx::Point origin =
      views::View::ConvertPointToTarget(split_view, this, gfx::Point(0, 0));
  return path.makeOffset(origin.x() * scale, origin.y() * scale);
}

std::optional<SkPath> TabGroupLineView::GetActiveOverlinePath(
    float scale) const {
  if (!tab_group_view_->collection_node()) {
    return std::nullopt;
  }

  for (const auto& child : tab_group_view_->collection_node()->children()) {
    if (child->type() == TabCollectionNode::Type::TAB) {
      if (auto path = GetActiveTabOverlinePath(*child, scale)) {
        return path;
      }
    } else if (child->type() == TabCollectionNode::Type::SPLIT) {
      if (auto path = GetActiveSplitOverlinePath(*child, scale)) {
        return path;
      }
    }
  }
  return std::nullopt;
}

BEGIN_METADATA(TabGroupLineView)
END_METADATA
