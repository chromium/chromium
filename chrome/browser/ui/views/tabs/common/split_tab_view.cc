// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/tabs/common/split_tab_view.h"

#include <algorithm>
#include <optional>
#include <utility>
#include <vector>

#include "base/i18n/rtl.h"
#include "base/memory/raw_ptr.h"
#include "base/types/pass_key.h"
#include "chrome/browser/ui/color/chrome_color_id.h"
#include "chrome/browser/ui/layout_constants.h"
#include "chrome/browser/ui/tabs/tab_style.h"
#include "chrome/browser/ui/views/tabs/common/child_view_targeter_delegate.h"
#include "chrome/browser/ui/views/tabs/common/horizontal_tab_style_views.h"
#include "chrome/browser/ui/views/tabs/common/tab_collection_animating_layout_manager.h"
#include "chrome/browser/ui/views/tabs/common/tab_collection_node.h"
#include "chrome/browser/ui/views/tabs/common/tab_drag_handler.h"
#include "chrome/browser/ui/views/tabs/common/tab_strip_collection_controller.h"
#include "chrome/browser/ui/views/tabs/common/tab_strip_layout_utils.h"
#include "chrome/browser/ui/views/tabs/common/tab_view.h"
#include "chrome/browser/ui/views/tabs/hovercard/tab_hover_card_controller.h"
#include "chrome/browser/ui/views/tabs/tab/glow_hover_controller.h"
#include "chrome/browser/ui/views/tabs/tab_style_views.h"
#include "components/tabs/public/tab_collection.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/navigation_controller.h"
#include "third_party/skia/include/core/SkPath.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/compositor/clip_recorder.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/views/border.h"
#include "ui/views/layout/delegating_layout_manager.h"
#include "ui/views/layout/proposed_layout.h"
#include "ui/views/paint_info.h"
#include "ui/views/view.h"
#include "ui/views/view_class_properties.h"
#include "ui/views/view_targeter.h"
#include "ui/views/view_tracker.h"
#include "ui/views/view_utils.h"
#include "ui/views/widget/widget.h"

struct SplitTabView::NewSplitTabStartInfo {
  gfx::Rect start_bounds;
  raw_ptr<views::View> unlayered_sibling = nullptr;
};

SplitTabView::SplitTabView(TabCollectionNode* collection_node)
    : TabCollectionZOrderManager(collection_node->GetController()),
      orientation_(collection_node->orientation()),
      collection_node_(collection_node),
      hover_controller_(gfx::Animation::ShouldRenderRichAnimation()
                            ? std::make_unique<GlowHoverController>(
                                  this,
                                  TabView::kGlowHoverAnimationDuration)
                            : nullptr),
      layout_manager_(*SetLayoutManager(std::make_unique<
                                        TabCollectionAnimatingLayoutManager>(
          std::make_unique<views::DelegatingLayoutManager>(this),
          *this,
          *collection_node_->GetController(),
          collection_node_->GetController()->animation_coordinator(),
          orientation_ == TabStripOrientation::kHorizontal
              ? TabCollectionAnimatingLayoutManager::AnimationAxis::kHorizontal
              : TabCollectionAnimatingLayoutManager::AnimationAxis::kVertical,
          /*animate_host_size=*/false))) {
  if (orientation_ == TabStripOrientation::kHorizontal) {
    SetEventTargeter(std::make_unique<views::ViewTargeter>(
        std::make_unique<ChildViewTargeterDelegate>()));
  }

  collection_node->set_attach_child_to_node(base::BindRepeating(
      &SplitTabView::AttachChildViewForReparenting, base::Unretained(this)));
  collection_node->set_detach_child_from_node(base::BindRepeating(
      &SplitTabView::RemoveChildViewForReparenting, base::Unretained(this)));

  node_destroyed_subscription_ =
      collection_node_->RegisterWillDestroyCallback(base::BindOnce(
          &SplitTabView::ResetCollectionNode, base::Unretained(this)));

  if (orientation_ == TabStripOrientation::kVertical) {
    auto* state_controller =
        collection_node_->GetController()->GetStateController();
    CHECK(state_controller);
    OnCollapseStateChanged(state_controller->GetCollapseState());
    collapsed_state_changed_subscription_ =
        state_controller->RegisterOnCollapseChanged(base::BindRepeating(
            &SplitTabView::OnCollapseStateChanged, base::Unretained(this)));
  }

  // Ensures this view gets mouse events as well its children.
  SetNotifyEnterExitOnChild(true);
}

SplitTabView::~SplitTabView() = default;

void SplitTabView::AddedToWidget() {
  paint_as_active_subscription_ =
      GetWidget()->RegisterPaintAsActiveChangedCallback(base::BindRepeating(
          &SplitTabView::UpdateBorder, base::Unretained(this)));

  if (collection_node_) {
    OnDataChanged();
  }
}

void SplitTabView::RemovedFromWidget() {
  paint_as_active_subscription_ = {};

  // When a view is removed from a widget, the root view's mouse_move_handler_
  // is cleared so we do not receive an OnMouseExited event, so manually clear
  // the hover state.
  UpdateHovered(false);
}

void SplitTabView::OnMouseEntered(const ui::MouseEvent& event) {
  UpdateHovered(true);
}

void SplitTabView::OnMouseExited(const ui::MouseEvent& event) {
  UpdateHovered(false);
}

void SplitTabView::OnMouseMoved(const ui::MouseEvent& event) {
  // Linux enter/leave events are sometimes flaky, so we don't want to "miss"
  // an enter event and fail to hover the tab.
  UpdateHovered(true);
}

void SplitTabView::OnPaint(gfx::Canvas* canvas) {
  if (ShouldPaintMergedPinnedBackground()) {
    const auto children = collection_node_
                              ? collection_node_->GetDirectChildren()
                              : TabCollectionNode::ChildViews();
    std::optional<SkColor> background_color =
        !children.empty()
            ? views::AsViewClass<TabView>(children[0])->GetBackgroundColor()
            : std::nullopt;
    if (background_color.has_value()) {
      cc::PaintFlags flags;
      flags.setAntiAlias(true);
      flags.setColor(background_color.value());
      const float corner_radius =
          GetLayoutConstant(LayoutConstant::kVerticalTabCornerRadius) -
          GetInsets().top() / 2.0;
      canvas->DrawRoundRect(GetContentsBounds(), corner_radius, flags);
    }
  }

  views::View::OnPaint(canvas);
}

void SplitTabView::PaintChildren(const views::PaintInfo& info) {
  ui::ClipRecorder clip_recorder(info.context());
  if (orientation_ == TabStripOrientation::kHorizontal &&
      layout_manager_->is_animating() && !size().IsEmpty()) {
    int tab_count = 0;
    TabView* active_tab = nullptr;
    bool has_layered_tab = false;
    for (views::View* child : children()) {
      auto* tab_view = views::AsViewClass<TabView>(child);
      if (!tab_view) {
        continue;
      }
      ++tab_count;
      if (tab_view->layer()) {
        has_layered_tab = true;
      }
      if (tab_view->IsActive()) {
        active_tab = tab_view;
      }
    }
    // While unlayered horizontal split tabs animate within `this` (e.g.
    // `chrome::NewSplitTab`), clip them to the combined unsplit active tab
    // silhouette so the existing tab's square inner seam and the new tab's
    // narrower top corner radius do not bleed outside the split's outer edge or
    // group overline.
    if (tab_count >= 2 && active_tab && !has_layered_tab) {
      const TabStyleViewDelegate* delegate =
          active_tab->tab_styling() ? active_tab->tab_styling()->delegate()
                                    : nullptr;
      // Ungrouped and focused-group tabs paint their own `kBorder` outline
      // inside `SplitTabView`, so pass 0 to avoid clipping the outer half of
      // that stroke; unfocused grouped tabs let `TabGroupLineView` draw it.
      const int stroke_thickness =
          delegate && delegate->GetGroup().has_value() &&
                  !delegate->IsInFocusedGroup()
              ? active_tab->tab_styling()->GetStrokeThickness()
              : 0;
      // Skip clipping when too narrow for `GetUnsplitTabPath()` to produce a
      // valid, unclamped silhouette (otherwise `tab_left >= tab_right` yields a
      // degenerate non-empty path).
      const TabStyle* const tab_style = TabStyle::Get();
      const int min_clip_width =
          2 * tab_style->GetBottomCornerRadius() +
          std::max(stroke_thickness, tab_style->GetSeparatorSize().width());
      if (width() > min_clip_width) {
        const SkPath clip_path = HorizontalTabStyleViews::GetUnsplitTabPath(
            bounds(), TabStyle::PathType::kActiveTab,
            info.paint_recording_scale_x(), stroke_thickness);
        if (!clip_path.isEmpty()) {
          clip_recorder.ClipPathWithAntiAliasing(clip_path);
        }
      }
    }
  }
  TabCollectionZOrderManager::PaintChildren(info);
}

views::ProposedLayout SplitTabView::CalculateProposedLayout(
    const views::SizeBounds& size_bounds) const {
  if (orientation_ == TabStripOrientation::kHorizontal) {
    return CalculateHorizontalLayout(size_bounds);
  }
  return CalculateVerticalLayout(size_bounds);
}

gfx::Size SplitTabView::GetMinimumSize() const {
  if (orientation_ == TabStripOrientation::kHorizontal) {
    const int min_width = ComputeHorizontalWidth([](const views::View* child) {
      return child->GetMinimumSize().width();
    });
    return gfx::Size(min_width, TabStyle::Get()->GetStandardHeight());
  }
  return views::View::GetMinimumSize();
}

bool SplitTabView::ShouldAnimateOpacityForAddAndRemove(
    const views::View& child_view) const {
  if (orientation_ == TabStripOrientation::kHorizontal) {
    return false;
  }
  return views::IsViewClass<TabView>(&child_view);
}

void SplitTabView::OnAnimationEnded() {
  SetIsAnimatingMerge(false);
  if (orientation_ == TabStripOrientation::kHorizontal) {
    // Repaint so the temporary `PaintChildren()` clip is cleared even when the
    // final animation step already placed both tabs at their target bounds.
    SchedulePaint();
  }
}

bool SplitTabView::ShouldPaintMergedPinnedBackground() const {
  return orientation_ == TabStripOrientation::kVertical && pinned_ &&
         !is_animating_merge_;
}

int SplitTabView::GetCrossoverWidth() const {
  if (orientation_ == TabStripOrientation::kHorizontal) {
    return ComputeHorizontalWidth(&GetChildCrossoverWidth);
  }
  return GetMinimumSize().width();
}

std::optional<BrowserRootView::DropIndex> SplitTabView::GetLinkDropIndex(
    const gfx::Point& loc_in_view) {
  if (!collection_node_ || !collection_node_->GetController()) {
    return std::nullopt;
  }

  CHECK_EQ(collection_node_->children().size(), 2ul);

  const auto& start_node = collection_node_->children()[0];
  gfx::Point start_loc = views::View::ConvertPointToTarget(
      start_node->view(), this,
      start_node->view()->GetLocalBounds().CenterPoint());
  const auto& end_node = collection_node_->children()[1];
  gfx::Point end_loc = views::View::ConvertPointToTarget(
      end_node->view(), this, end_node->view()->GetLocalBounds().CenterPoint());

  TabDragHandler& drag_handler =
      collection_node_->GetController()->GetDragHandler();

  // Links can't be dropped between tabs in a split view so just determine the
  // closest tab to the drop point.
  if ((start_loc - loc_in_view).LengthSquared() <
      (end_loc - loc_in_view).LengthSquared()) {
    return drag_handler.GetLinkDropIndexForNode(*start_node, std::nullopt);
  } else {
    return drag_handler.GetLinkDropIndexForNode(*end_node, std::nullopt);
  }
}

void SplitTabView::ShowHover(TabStyle::ShowHoverStyle style) {
  hovered_ = true;

  float radial_highlight_opacity = 1.0f;
  for (views::View* child : children()) {
    if (auto* tab_view = views::AsViewClass<TabView>(child)) {
      tab_view->OnHoverStateChanged(base::PassKey<SplitTabView>());
      radial_highlight_opacity = tab_view->radial_highlight_opacity();
    }
  }

  if (hover_controller_) {
    if (style == TabStyle::ShowHoverStyle::kSubtle) {
      hover_controller_->SetSubtleOpacityScale(radial_highlight_opacity);
    }
    hover_controller_->Show(style);
  }

  SchedulePaint();
}

void SplitTabView::HideHover(TabStyle::HideHoverStyle style) {
  hovered_ = false;

  for (views::View* child : children()) {
    if (auto* tab_view = views::AsViewClass<TabView>(child)) {
      tab_view->OnHoverStateChanged(base::PassKey<SplitTabView>());
    }
  }

  if (hover_controller_) {
    hover_controller_->Hide(style);
  }

  SchedulePaint();
}

double SplitTabView::GetHoverAnimationValue() const {
  if (!hover_controller_) {
    return hovered_ ? 1.0 : 0.0;
  }
  return hover_controller_->GetAnimationValue();
}

void SplitTabView::ResetCollectionNode() {
  CHECK(collection_node_);
  TabHoverCardController* hover_card_controller =
      collection_node_->GetController()->GetHoverCardController();
  if (hover_card_controller) {
    hover_card_controller->UpdateHoverCard(nullptr,
                                           HoverCardUpdateType::kTabRemoved);
  }

  node_destroyed_subscription_ = {};
  collapsed_state_changed_subscription_ = {};
  collection_node_ = nullptr;
}

void SplitTabView::OnDataChanged() {
  CHECK(collection_node_);
  const tabs::TabCollection* tab_collection =
      collection_node_->GetTabCollection();
  const std::vector<tabs::TabInterface*> tabs =
      tab_collection->GetTabsRecursive();
  pinned_ = tabs[0]->IsPinned();

  UpdateBorder();
}

void SplitTabView::UpdateBorder() {
  if (orientation_ == TabStripOrientation::kVertical && pinned_) {
    const int border_thickness =
        GetLayoutConstant(LayoutConstant::kVerticalTabPinnedBorderThickness);
    if (ShouldPaintMergedPinnedBackground()) {
      const bool is_frame_active =
          GetWidget() ? GetWidget()->ShouldPaintAsActive() : true;
      SetBorder(views::CreateRoundedRectBorder(
          border_thickness,
          GetLayoutConstant(LayoutConstant::kVerticalTabCornerRadius),
          is_frame_active ? kColorTabDividerFrameActive
                          : kColorTabDividerFrameInactive));
    } else {
      // Keep the same insets while merging so GetContentsBounds() stays steady
      // and does not trigger an extra layout pass in OnAnimationEnded().
      SetBorder(views::CreateEmptyBorder(border_thickness));
    }
  } else if (GetBorder()) {
    SetBorder(nullptr);
  }
}

void SplitTabView::SetIsAnimatingMerge(bool is_animating_merge) {
  if (is_animating_merge_ == is_animating_merge) {
    return;
  }
  is_animating_merge_ = is_animating_merge;
  UpdateBorder();
  for (views::View* child : children()) {
    if (auto* tab_view = views::AsViewClass<TabView>(child)) {
      tab_view->OnSplitMergedStateChanged(base::PassKey<SplitTabView>());
    }
  }
  SchedulePaint();
}

void SplitTabView::UpdateHovered(bool hovered) {
  if (hovered_ == hovered) {
    return;
  }

  if (hovered) {
    ShowHover(TabStyle::ShowHoverStyle::kSubtle);
  } else {
    HideHover(TabStyle::HideHoverStyle::kGradual);
  }
}

int SplitTabView::ComputeHorizontalWidth(
    base::FunctionRef<int(const views::View*)> get_child_width) const {
  const auto split_children = collection_node_
                                  ? collection_node_->GetDirectChildren()
                                  : TabCollectionNode::ChildViews();
  if (split_children.empty()) {
    return 0;
  }
  int width = 0;
  for (const views::View* split_child : split_children) {
    width += get_child_width(split_child);
  }
  const int total_overlap = static_cast<int>(split_children.size() - 1) *
                            TabStyle::Get()->GetTabOverlap();
  return std::max(0, width - total_overlap);
}

views::ProposedLayout SplitTabView::CalculateHorizontalLayout(
    const views::SizeBounds& size_bounds) const {
  views::ProposedLayout layouts;
  const int height = TabStyle::Get()->GetStandardHeight();
  const auto children = collection_node_ ? collection_node_->GetDirectChildren()
                                         : TabCollectionNode::ChildViews();
  if (children.empty()) {
    layouts.host_size = gfx::Size(0, height);
    return layouts;
  }

  const int tab_overlap = TabStyle::Get()->GetTabOverlap();

  // Layout children horizontally side-by-side in order.
  int x = 0;
  int first_child_width = 0;
  for (size_t i = 0; i < children.size(); ++i) {
    views::View* child = children[i];
    gfx::Rect bounds = gfx::Rect(child->GetPreferredSize());
    bounds.set_x(x);
    bounds.set_height(height);

    // Fill available width evenly if bounded.
    if (size_bounds.width().is_bounded()) {
      if (children.size() == 1) {
        bounds.set_width(size_bounds.width().value());
      } else {
        const int available_width = size_bounds.width().value() + tab_overlap;
        bounds.set_width(i == 0 ? std::floor(available_width / 2)
                                : available_width - first_child_width);
      }
    }
    first_child_width = bounds.width();
    if (i < children.size() - 1) {
      x += bounds.width() - tab_overlap;
    } else {
      x += bounds.width();
    }
    layouts.child_layouts.emplace_back(child, child->GetVisible(), bounds);
  }

  layouts.host_size = gfx::Size(x, height);
  return layouts;
}

views::ProposedLayout SplitTabView::CalculateVerticalLayout(
    const views::SizeBounds& size_bounds) const {
  views::ProposedLayout layouts;
  int width = 0;
  int height = 0;

  const auto children = collection_node_ ? collection_node_->GetDirectChildren()
                                         : TabCollectionNode::ChildViews();
  if (children.size() != 2) {
    layouts.host_size = gfx::Size(size_bounds.width().value_or(0), 0);
    return layouts;
  }

  const int border_thickness =
      pinned_
          ? GetLayoutConstant(LayoutConstant::kVerticalTabPinnedBorderThickness)
          : 0;

  // Layout children in order. Children will have their preferred height and
  // fill available width. If unbounded or uncollapsed and both children fit on
  // one row they will share it, otherwise they will be stacked vertically.
  if (!size_bounds.width().is_bounded() ||
      !IsVerticalSplitStacked(size_bounds.width().value())) {
    int x = 0;
    for (auto* child : children) {
      bool is_first_child = x == 0;
      gfx::Rect bounds = gfx::Rect(child->GetPreferredSize());
      bounds.set_x(x);
      // Fill available width if bounded.
      if (size_bounds.width().is_bounded()) {
        // Split available space between the two children. Once this calculation
        // is done for the first child, the second fills the remaining space.
        bounds.set_width(
            is_first_child ? (std::floor(size_bounds.width().value() +
                                         2 * border_thickness - kSplitViewGap) /
                              2)
                           : size_bounds.width().value() - x);
      }
      // Advance x position by child width, accounting for any border and gap.
      x += bounds.width() - 2 * border_thickness +
           (is_first_child ? kSplitViewGap : 0);
      height = std::max(height, bounds.height());
      layouts.child_layouts.emplace_back(child, child->GetVisible(), bounds);
    }
    width = x;
  } else {
    int y = 0;
    for (auto* child : children) {
      gfx::Rect bounds = gfx::Rect(child->GetPreferredSize());
      bounds.set_y(y);
      bounds.set_width(size_bounds.width().value());
      bounds.set_height(bounds.height());
      // Advance y position by child height, accounting for any border and gap.
      y +=
          bounds.height() - 2 * border_thickness + (y == 0 ? kSplitViewGap : 0);
      layouts.child_layouts.emplace_back(child, child->GetVisible(), bounds);
    }
    width = size_bounds.width().value();
    height = y + 2 * border_thickness;
  }
  layouts.host_size = gfx::Size(width, height);
  return layouts;
}

bool SplitTabView::IsVerticalSplitStacked(int available_width) const {
  return orientation_ == TabStripOrientation::kVertical &&
         (collapsed_ ||
          available_width <
              2 * GetLayoutConstant(LayoutConstant::kVerticalTabMinWidth));
}

void SplitTabView::OnCollapseStateChanged(
    tabs::VerticalTabStripCollapseState state) {
  const bool collapsed =
      state == tabs::VerticalTabStripCollapseState::kCollapsed;
  if (collapsed_ != collapsed) {
    collapsed_ = collapsed;
    InvalidateLayout();
  }
}

std::optional<SplitTabView::NewSplitTabStartInfo>
SplitTabView::GetNewSplitTabStartInfo(const views::View* child_view) {
  const bool is_horizontal = orientation_ == TabStripOrientation::kHorizontal;
  if (!is_horizontal &&
      IsVerticalSplitStacked(
          layout_manager_->target_layout().host_size.width())) {
    return std::nullopt;
  }
  // When splitting a tab with a brand-new tab that has not been laid out yet
  // (e.g. `chrome::NewSplitTab`), start the new tab flush with its sibling's
  // edge (at `tab_overlap` width for horizontal splits so the outer silhouette
  // stays stationary, or zero width for vertical side-by-side splits so it
  // expands horizontally). For horizontal splits whose existing sibling is
  // already inside `parent()`, keep both split tabs unlayered so
  // `TabGroupLineView` paints the continuous combined overline and
  // `SplitTabView::PaintChildren()` clips them without layer-transition
  // flicker.
  bool seen_child = false;
  for (views::View* sibling : collection_node_->GetDirectChildren()) {
    if (sibling == child_view) {
      seen_child = true;
      continue;
    }
    if (sibling->parent() != this) {
      continue;
    }
    const gfx::Rect sibling_bounds = sibling->GetBoundsInScreen();
    if (sibling_bounds.IsEmpty()) {
      continue;
    }
    const int initial_width =
        is_horizontal
            ? std::min(TabStyle::Get()->GetTabOverlap(), sibling_bounds.width())
            : 0;
    const bool is_trailing = !seen_child;
    const bool attach_on_physical_right = is_trailing != base::i18n::IsRTL();
    const int initial_x = attach_on_physical_right
                              ? sibling_bounds.right() - initial_width
                              : sibling_bounds.x();
    return NewSplitTabStartInfo{
        .start_bounds = gfx::Rect(initial_x, sibling_bounds.y(), initial_width,
                                  sibling_bounds.height()),
        .unlayered_sibling =
            (is_horizontal && parent() &&
             parent()->GetBoundsInScreen().Contains(sibling_bounds))
                ? sibling
                : nullptr,
    };
  }
  return std::nullopt;
}

void SplitTabView::AttachChildViewForReparenting(
    std::unique_ptr<views::View> child_view,
    const gfx::Rect& previous_bounds_in_screen) {
  detached_first_child_.SetView(nullptr);
  detached_split_was_stacked_vertically_ = false;
  if (previous_bounds_in_screen.IsEmpty()) {
    views::View* const attached_child = child_view.get();
    if (std::optional<NewSplitTabStartInfo> start_info =
            GetNewSplitTabStartInfo(attached_child)) {
      layout_manager_->AnimateAndAddViewFromBounds(std::move(child_view),
                                                   start_info->start_bounds);
      if (start_info->unlayered_sibling) {
        TabCollectionAnimatingLayoutManager::ReleaseAnimationLayer(
            start_info->unlayered_sibling);
        // If no other holder owns a layer on the sibling, release the new tab's
        // animation layer as well so both halves paint consistently.
        if (!start_info->unlayered_sibling->layer()) {
          TabCollectionAnimatingLayoutManager::ReleaseAnimationLayer(
              attached_child);
        }
      }
      return;
    }
  }
  TabCollectionAnimatingLayoutManager::MergeAnimationStartBounds(
      this, previous_bounds_in_screen);
  layout_manager_->AnimateAndReparentView(std::move(child_view),
                                          previous_bounds_in_screen);
  if (orientation_ == TabStripOrientation::kVertical && pinned_ &&
      !previous_bounds_in_screen.IsEmpty() && layout_manager_->is_animating()) {
    SetIsAnimatingMerge(true);
  }
}

std::unique_ptr<views::View> SplitTabView::RemoveChildViewForReparenting(
    views::View* child_view) {
  CHECK(std::ranges::contains(children(), child_view),
        base::NotFatalUntil::M162);
  CHECK(collection_node_);

  auto children = collection_node_->GetDirectChildren();
  // Tabs are removed from the split view collection from the front first and
  // the node is removed from `collection_node_` before detaching the view, so
  // 1 remaining child indicates the first tab is being removed.
  const bool is_first_detached = children.size() == 1;
  views::View* sibling_view =
      is_first_detached ? children[0] : detached_first_child_.view();
  detached_first_child_.SetView(is_first_detached ? child_view : nullptr);

  const int available_width =
      layout_manager_->target_layout().host_size.width() > 0
          ? layout_manager_->target_layout().host_size.width()
          : width();
  const bool is_stacked_vertically =
      is_first_detached ? IsVerticalSplitStacked(available_width)
                        : detached_split_was_stacked_vertically_;
  detached_split_was_stacked_vertically_ =
      is_first_detached && is_stacked_vertically;
  auto source_layout_info =
      std::make_unique<TabCollectionAnimatingLayoutManager::SourceLayoutInfo>();
  source_layout_info->animation_axis =
      is_stacked_vertically
          ? TabCollectionAnimatingLayoutManager::AnimationAxis::kVertical
          : TabCollectionAnimatingLayoutManager::AnimationAxis::kHorizontal;
  // Stacked vertical split tabs always collapse upward (`kEndToStart`) so a
  // closing bottom tab animates toward the top tab, matching standard vertical
  // tab closing; side-by-side split tabs collapse toward their sibling.
  source_layout_info->animation_direction =
      (is_stacked_vertically || is_first_detached)
          ? TabCollectionAnimatingLayoutManager::AnimationDirection::kEndToStart
          : TabCollectionAnimatingLayoutManager::AnimationDirection::
                kStartToEnd;
  if (!is_stacked_vertically && sibling_view) {
    source_layout_info->anchor_view.SetView(sibling_view);
  }

  // Ensure we remove the child view before setting source layout info to
  // prevent the manager from clearing the metadata.
  auto removed_child_view = RemoveChildViewT(child_view);
  TabCollectionAnimatingLayoutManager::SetSourceLayoutInfo(
      child_view, std::move(source_layout_info));

  return removed_child_view;
}

BEGIN_METADATA(SplitTabView)
END_METADATA
