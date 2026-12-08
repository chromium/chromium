// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/tabs/common/tab_group_view_horizontal_layout.h"

#include <algorithm>
#include <vector>

#include "base/functional/bind.h"
#include "chrome/browser/ui/tabs/tab_style.h"
#include "chrome/browser/ui/views/tabs/common/tab_collection_node.h"
#include "chrome/browser/ui/views/tabs/common/tab_group_header_view.h"
#include "chrome/browser/ui/views/tabs/common/tab_group_highlight_view.h"
#include "chrome/browser/ui/views/tabs/common/tab_group_line_view.h"
#include "chrome/browser/ui/views/tabs/common/tab_group_style.h"
#include "chrome/browser/ui/views/tabs/common/tab_group_unfocus_button.h"
#include "chrome/browser/ui/views/tabs/common/tab_group_view.h"
#include "chrome/browser/ui/views/tabs/common/tab_strip_layout_utils.h"
#include "ui/gfx/animation/tween.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/size.h"
#include "ui/views/layout/proposed_layout.h"
#include "ui/views/view.h"

namespace {
constexpr int kFocusedHeadersGap = 2;
}  // namespace

TabGroupViewHorizontalLayout::TabGroupViewHorizontalLayout() = default;
TabGroupViewHorizontalLayout::~TabGroupViewHorizontalLayout() = default;

int TabGroupViewHorizontalLayout::GetCrossoverWidth() const {
  if (!cached_crossover_width_) {
    cached_crossover_width_ = CalculateCrossoverWidth();
  }
  return *cached_crossover_width_;
}

void TabGroupViewHorizontalLayout::OnLayoutChanged() {
  TabGroupView::LayoutManager::OnLayoutChanged();
  cached_crossover_width_.reset();
}

int TabGroupViewHorizontalLayout::CalculateCrossoverWidth() const {
  if (!TabGroupView().collection_node_) {
    return 0;
  }
  const HeaderLayoutInfo header = ComputeHeaderInfo();
  int crossover_width = header.total_width();
  size_t count = 0;
  if (!TabGroupView().IsCollapsed()) {
    for (const auto* child :
         TabGroupView().collection_node_->GetDirectChildren()) {
      if (!CanBeVisible(child)) {
        continue;
      }
      auto drag_data = TabGroupView().GetVisualDataForDraggedView(*child);
      if (drag_data && drag_data->should_hide) {
        continue;
      }
      crossover_width += GetChildCrossoverWidth(child);
      count++;
    }
  }
  const int tab_overlap = TabStyle::Get()->GetTabOverlap();
  if (count > 0 && header.has_header()) {
    crossover_width =
        std::max(0, crossover_width - header.overlap -
                        static_cast<int>(count - 1) * tab_overlap);
  } else if (count > 1) {
    crossover_width = std::max(
        0, crossover_width - static_cast<int>(count - 1) * tab_overlap);
  }
  return crossover_width;
}

views::ProposedLayout TabGroupViewHorizontalLayout::CalculateProposedLayout(
    const views::SizeBounds& size_bounds) const {
  const int container_height = TabStyle::Get()->GetStandardHeight();
  views::ProposedLayout layouts;
  layouts.host_size.set_height(container_height);
  if (!TabGroupView().collection_node_) {
    return layouts;
  }

  const int tab_overlap = TabStyle::Get()->GetTabOverlap();

  // Place the Unfocus button and the group header. A header with zero width
  // is laid out hidden so it neither paints nor takes events.
  const HeaderLayoutInfo header = ComputeHeaderInfo();
  const int header_width = header.total_width();
  if (TabGroupView().group_header_) {
    const int header_y =
        TabGroupStyle::GetHeaderOffset(header.header_height).y();
    if (TabGroupView().unfocus_header_) {
      const bool unfocus_visible = TabGroupView().ShouldShowUnfocusButton();
      layouts.child_layouts.emplace_back(
          TabGroupView().unfocus_header_.get(), unfocus_visible,
          unfocus_visible ? gfx::Rect(0, header_y, header.unfocus_width,
                                      header.header_height)
                          : gfx::Rect());
    }
    const bool header_visible = header.header_width > 0;
    layouts.child_layouts.emplace_back(
        TabGroupView().group_header_.get(), header_visible,
        header_visible ? gfx::Rect(header.header_x(), header_y,
                                   header.header_width, header.header_height)
                       : gfx::Rect());
  }

  TabStripCollectionLayoutInfo collection = CollectVisibleChildLayoutInfo(
      TabGroupView().collection_node_->GetDirectChildren(), container_height,
      base::BindRepeating(
          [](const TabGroupViewHorizontalLayout* layout,
             const views::View* child) {
            if (!layout->CanBeVisible(child)) {
              return false;
            }
            auto drag_data =
                layout->TabGroupView().GetVisualDataForDraggedView(*child);
            return !(drag_data && drag_data->should_hide);
          },
          this));

  const size_t num_children = collection.visible_children.size();
  const bool is_collapsed = TabGroupView().IsCollapsed();
  const int header_space =
      (header_width > 0 && num_children > 0 && !is_collapsed)
          ? std::max(0, header_width - header.overlap)
          : header_width;
  const int overlap_total = collection.overlap_total;

  int x = header_space;

  if (num_children > 0) {
    if (is_collapsed) {
      for (const auto& info : collection.visible_children) {
        auto drag_data = TabGroupView().GetVisualDataForDraggedView(*info.view);
        int child_x = drag_data ? drag_data->offset.x() : header_width;
        layouts.child_layouts.emplace_back(
            info.view.get(), true, gfx::Rect(child_x, 0, 0, container_height));
      }
    } else {
      const int net_preferred_width =
          std::max(0, collection.total_preferred_width - overlap_total);

      int available_width =
          size_bounds.width().value_or(net_preferred_width + header_space);
      int width_for_children = std::max(0, available_width - header_space);

      const int available_for_children_allocation =
          width_for_children + overlap_total;

      std::vector<int> allocated_widths = CalculateProportionalChildWidths(
          available_for_children_allocation, collection.preferred_widths,
          collection.crossover_widths, collection.min_widths,
          collection.total_preferred_width, collection.total_crossover_width,
          collection.total_min_width);

      for (size_t i = 0; i < collection.visible_children.size(); ++i) {
        const auto& info = collection.visible_children[i];
        int child_width = allocated_widths[i];

        auto drag_data = TabGroupView().GetVisualDataForDraggedView(*info.view);
        int child_x = drag_data ? drag_data->offset.x() : x;
        gfx::Rect bounds(child_x, 0, child_width, container_height);
        layouts.child_layouts.emplace_back(info.view.get(), true, bounds);

        x += child_width - tab_overlap;
      }
    }
  }

  // If collapsed, the group only takes up the width of the header.
  const int total_group_width =
      (num_children > 0 && !is_collapsed) ? (x + tab_overlap) : header_width;

  if (TabGroupView().group_highlight_) {
    const bool show_group_highlight = TabGroupView().ShouldShowGroupHighlight();
    const int leading_padding = TabGroupStyle::GetLeadingGroupHeaderPadding();
    const int trailing_padding =
        (num_children > 0 && !is_collapsed)
            ? 0
            : TabGroupStyle::GetTrailingGroupHeaderPadding();
    gfx::Rect highlight_bounds(
        -leading_padding, 0,
        total_group_width + leading_padding + trailing_padding,
        container_height);
    layouts.child_layouts.emplace_back(TabGroupView().group_highlight_.get(),
                                       show_group_highlight, highlight_bounds);
  }

  if (TabGroupView().group_line_) {
    const bool show_group_line = TabGroupView().ShouldShowGroupLine();
    gfx::Rect group_line_bounds(0, 0, total_group_width, container_height);
    layouts.child_layouts.emplace_back(TabGroupView().group_line_.get(),
                                       show_group_line, group_line_bounds);
  }

  // If the group is focused and we are handling a drag, we need to account for
  // the dragged views' trailing bound. In focus mode the focused group owns the
  // drag instead of the unpinned container, so the group's preferred width is
  // what lets parent layouts (and the new tab button) follow the drag.
  int dragged_view_right = 0;
  if (TabGroupView().IsGroupFocused() && TabGroupView().IsHandlingDrag()) {
    const gfx::Rect dragging_bounds = TabGroupView().GetDraggingViewsBounds();
    dragged_view_right = TabGroupView().GetMirroredXForRect(dragging_bounds) +
                         dragging_bounds.width();
    if (size_bounds.width().is_bounded()) {
      dragged_view_right =
          std::min(dragged_view_right, size_bounds.width().value());
    }
  }

  layouts.host_size.set_width(std::max(total_group_width, dragged_view_right));
  return layouts;
}

TabGroupViewHorizontalLayout::HeaderLayoutInfo
TabGroupViewHorizontalLayout::ComputeHeaderInfo() const {
  HeaderLayoutInfo info;
  if (!TabGroupView().group_header_) {
    return info;
  }
  const float focus_progress = TabGroupView().GetFocusProgress();

  // The header chip grows taller and the Unfocus button slides in ahead of it
  // as the group gains focus; both reverse as it loses focus. Ephemeral groups
  // always use the focused height and instead collapse horizontally to zero
  // width as they dissolve.
  const int focused_height =
      TabGroupStyle::GetHeaderHeight(/*in_focused_state=*/true);
  info.header_height =
      TabGroupView().is_ephemeral()
          ? focused_height
          : gfx::Tween::LinearIntValueBetween(
                focus_progress,
                TabGroupStyle::GetHeaderHeight(/*in_focused_state=*/false),
                focused_height);

  if (TabGroupView().unfocus_header_) {
    info.unfocus_width = gfx::Tween::LinearIntValueBetween(
        focus_progress, 0,
        TabGroupView()
            .unfocus_header_
            ->GetPreferredSize(
                views::SizeBounds({}, TabGroupStyle::GetUnfocusButtonHeight()))
            .width());
    if (info.unfocus_width > 0) {
      info.gap = gfx::Tween::LinearIntValueBetween(focus_progress, 0,
                                                   kFocusedHeadersGap);
    }
  }
  const int target_header_width =
      TabGroupView()
          .group_header_
          ->GetPreferredSize(views::SizeBounds({}, info.header_height))
          .width();
  const int target_overlap = TabGroupStyle::GetOverlapAdjustment();
  info.header_width = TabGroupView().is_ephemeral()
                          ? gfx::Tween::LinearIntValueBetween(
                                focus_progress, 0, target_header_width)
                          : target_header_width;
  info.overlap =
      TabGroupView().is_ephemeral()
          ? gfx::Tween::LinearIntValueBetween(focus_progress, 0, target_overlap)
          : target_overlap;
  return info;
}
