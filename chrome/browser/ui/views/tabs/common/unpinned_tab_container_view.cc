// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/tabs/common/unpinned_tab_container_view.h"

#include <optional>
#include <utility>
#include <vector>

#include "base/check_op.h"
#include "base/functional/callback.h"
#include "chrome/browser/ui/animation/browser_animation_controller.h"
#include "chrome/browser/ui/animation/browser_animation_types.h"
#include "chrome/browser/ui/layout_constants.h"
#include "chrome/browser/ui/tabs/tab_style.h"
#include "chrome/browser/ui/tabs/vertical_tab_strip_state_controller.h"
#include "chrome/browser/ui/views/animations/focus_mode_animations.h"
#include "chrome/browser/ui/views/tabs/common/child_view_targeter_delegate.h"
#include "chrome/browser/ui/views/tabs/common/dragged_tabs_container.h"
#include "chrome/browser/ui/views/tabs/common/horizontal_tab_style_views.h"
#include "chrome/browser/ui/views/tabs/common/split_tab_view.h"
#include "chrome/browser/ui/views/tabs/common/tab_collection_animating_layout_manager.h"
#include "chrome/browser/ui/views/tabs/common/tab_collection_node.h"
#include "chrome/browser/ui/views/tabs/common/tab_drag_handler.h"
#include "chrome/browser/ui/views/tabs/common/tab_group_view.h"
#include "chrome/browser/ui/views/tabs/common/tab_strip_collection_controller.h"
#include "chrome/browser/ui/views/tabs/common/tab_strip_layout_utils.h"
#include "chrome/browser/ui/views/tabs/common/tab_strip_utils.h"
#include "chrome/browser/ui/views/tabs/common/tab_view.h"
#include "chrome/browser/ui/views/tabs/common/unpinned_tab_container_view_horizontal_layout.h"
#include "chrome/browser/ui/views/tabs/common/unpinned_tab_container_view_vertical_layout.h"
#include "components/tabs/public/tab_group.h"
#include "content/public/browser/navigation_controller.h"
#include "ui/base/class_property.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/compositor/layer.h"
#include "ui/gfx/animation/tween.h"
#include "ui/gfx/canvas.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/scoped_canvas.h"
#include "ui/views/controls/scroll_view.h"
#include "ui/views/layout/layout_types.h"
#include "ui/views/layout/normalized_geometry.h"
#include "ui/views/layout/proposed_layout.h"
#include "ui/views/view.h"
#include "ui/views/view_class_properties.h"
#include "ui/views/view_targeter.h"
#include "ui/views/view_targeter_delegate.h"
#include "ui/views/view_utils.h"

namespace {

// Set on a view while it holds a layer reference for a focus transition fade
// (see `FadeViewForFocusTransition()` / `UnfadeViewForFocusTransition()`).
DEFINE_UI_CLASS_PROPERTY_KEY(bool, kFadedForFocusTransitionKey, false)

// All `kFocusMode` sequences persist between motions, so the controller always
// has a value for them.
float GetFocusModeValue(const BrowserAnimationController& controller,
                        BrowserAnimationSequence sequence) {
  return static_cast<float>(
      controller.GetCurrentValue(FocusModeAnimations::kFocusMode, sequence)
          .value());
}

// The fade helpers walk the container's children(), which can still hold a
// group view whose node is gone (pending deletion), so `IsValid()` is required.
bool IsViewForGroup(const views::View& view, tab_groups::TabGroupId group_id) {
  const auto* group_view = views::AsViewClass<TabGroupView>(&view);
  return group_view && group_view->IsValid() &&
         group_view->GetTabGroup().id() == group_id;
}

void FadeViewForFocusTransition(views::View* view, float opacity) {
  if (!view->GetProperty(kFadedForFocusTransitionKey)) {
    view->SetProperty(kFadedForFocusTransitionKey, true);
    AcquireViewLayer(view);
  }
  view->layer()->SetOpacity(opacity);
}

void UnfadeViewForFocusTransition(views::View* view) {
  if (!view->GetProperty(kFadedForFocusTransitionKey)) {
    return;
  }
  view->SetProperty(kFadedForFocusTransitionKey, false);
  // Restore full opacity before releasing; another holder (e.g. a drag) may
  // keep the layer alive.
  view->layer()->SetOpacity(1.0f);
  ReleaseViewLayer(view);
}

// The following are percentages used to determine the amount that dragged
// tabs must be peeking into/out of a tab group view in order for the handling
// drag container to change.
//
// If the group is handling the drag, then the dragged tabs should exit the
// group if at least kMin{Height/Width}PctForGroupExit of any tab's size
// (height or width) is peeking out of the group.
//
// If this (the unpinned tabs container) is handling the drag, then
// the dragged tabs should enter the group if at least
// kMin{Height/Width}PctForGroupEntry of any tab's size (height or width) is
// peeking into the group.
//
// The latter percentage should be larger enough than the former to make it easy
// to place dragged tabs between two groups.
constexpr float kMinHeightPctForGroupExit = 0.1;
constexpr float kMinHeightPctForGroupEntry = 0.4;

// For horizontal tabs, these percentages are calculated based on the tab bounds
// prior to adjusting for the tab overlap.
constexpr float kMinWidthPctForGroupExit = 0.0;
constexpr float kMinWidthPctForGroupEntry = 0.25;

// Before checking intersection with group bounds, adjust tab bounds by half the
// tab overlap so that dragging a tab out of a group (especially at low tab
// widths) doesn't cause the tab to immediately enter the group again on the
// next drag update.
int HorizontalOverlapAdjustment() {
  return TabStyle::Get()->GetTabOverlap() / 2;
}

class VerticalUnpinnedTabContainerViewTargeter
    : public views::ViewTargeterDelegate {
 public:
  explicit VerticalUnpinnedTabContainerViewTargeter(views::View* view)
      : view_(view) {}
  ~VerticalUnpinnedTabContainerViewTargeter() override = default;

  bool DoesIntersectRect(const views::View* target,
                         const gfx::Rect& rect) const override {
    gfx::Rect content_bounds;
    for (const views::View* child : view_->children()) {
      if (child->GetVisible()) {
        content_bounds.Union(child->GetMirroredBounds());
      }
    }
    return content_bounds.Intersects(rect);
  }

 private:
  raw_ptr<views::View> view_;
};

std::unique_ptr<UnpinnedTabContainerView::LayoutManager>
CreateUnpinnedTabContainerViewLayout(TabStripOrientation orientation) {
  if (orientation == TabStripOrientation::kVertical) {
    return std::make_unique<UnpinnedTabContainerViewVerticalLayout>();
  }
  return std::make_unique<UnpinnedTabContainerViewHorizontalLayout>();
}

}  // namespace

UnpinnedTabContainerView::UnpinnedTabContainerView(
    TabCollectionNode* collection_node)
    : TabCollectionZOrderManager(collection_node->GetController()),
      DraggedTabsContainer(
          static_cast<views::View&>(*this),
          collection_node,
          collection_node && collection_node->orientation() ==
                                 TabStripOrientation::kHorizontal
              ? DragAxes::kHorizontalOnly
              : DragAxes::kVerticalOnly,
          collection_node && collection_node->orientation() ==
                                 TabStripOrientation::kHorizontal
              ? DragLayout::kHorizontal
              : DragLayout::kVertical),
      orientation_(collection_node->orientation()),
      collection_node_(collection_node),
      layout_manager_(*SetLayoutManager(std::make_unique<
                                        TabCollectionAnimatingLayoutManager>(
          CreateUnpinnedTabContainerViewLayout(orientation_),
          /*delegate=*/*this,
          *collection_node_->GetController(),
          collection_node->GetController()->animation_coordinator(),
          /*animation_axis=*/
          orientation_ == TabStripOrientation::kHorizontal
              ? TabCollectionAnimatingLayoutManager::AnimationAxis::kHorizontal
              : TabCollectionAnimatingLayoutManager::AnimationAxis::kVertical,
          /*animate_host_size=*/true))) {
  if (orientation_ == TabStripOrientation::kHorizontal) {
    // Delegate to child targeters so non-interactive child regions (e.g. top
    // kTabStripPadding when restored) pass through to window-caption hit tests.
    SetEventTargeter(std::make_unique<views::ViewTargeter>(
        std::make_unique<ChildViewTargeterDelegate>()));
  } else {
    // Union visible child bounds so empty space below the last vertical tab
    // passes through while vertical inter-tab gaps stay inside the container.
    SetEventTargeter(std::make_unique<views::ViewTargeter>(
        std::make_unique<VerticalUnpinnedTabContainerViewTargeter>(this)));
  }

  collection_node->set_remove_child_from_node(base::BindRepeating(
      &TabCollectionAnimatingLayoutManager::AnimateAndDestroyChildView,
      base::Unretained(&layout_manager_.get())));
  collection_node->set_attach_child_to_node(base::BindRepeating(
      &TabCollectionAnimatingLayoutManager::AnimateAndReparentView,
      base::Unretained(&layout_manager_.get())));
  // A child reparented to another node must not keep its focus transition fade.
  collection_node->set_detach_child_from_node(base::BindRepeating(
      [](UnpinnedTabContainerView* container, views::View* child) {
        UnfadeViewForFocusTransition(child);
        return container->RemoveChildViewT(child);
      },
      base::Unretained(this)));

  node_destroyed_subscription_ = collection_node_->RegisterWillDestroyCallback(
      base::BindOnce(&UnpinnedTabContainerView::ResetCollectionNode,
                     base::Unretained(this)));

  if (orientation_ == TabStripOrientation::kVertical) {
    auto* state_controller =
        collection_node_->GetController()->GetStateController();
    CHECK(state_controller);
    collapsed_state_changed_subscription_ =
        state_controller->RegisterOnCollapseChanged(base::BindRepeating(
            &UnpinnedTabContainerView::OnCollapseStateChanged,
            base::Unretained(this)));
  }

  focus_animation_subscription_ =
      collection_node_->GetController()
          ->GetBrowserAnimationController()
          ->Subscribe(FocusModeAnimations::kFocusMode,
                      base::BindRepeating(
                          &UnpinnedTabContainerView::OnFocusAnimationUpdated,
                          base::Unretained(this)));
}

UnpinnedTabContainerView::~UnpinnedTabContainerView() = default;

void UnpinnedTabContainerView::Layout(PassKey) {
  LayoutSuperclass<TabCollectionZOrderManager>(this);
  if (orientation_ != TabStripOrientation::kHorizontal) {
    return;
  }
  // A group header's separators depend on the slot following the group, which
  // can change without the group itself changing, e.g. while a tab is dragged
  // between two groups. Repaint them whenever the children are laid out.
  for (views::View* child : children()) {
    if (auto* group_view = views::AsViewClass<TabGroupView>(child)) {
      group_view->SchedulePaintSeparators();
    }
  }
}

void UnpinnedTabContainerView::OnPaint(gfx::Canvas* canvas) {
  TabCollectionZOrderManager::OnPaint(canvas);
  if (orientation_ != TabStripOrientation::kHorizontal) {
    return;
  }
  // Group headers' separators extend past the group's bounds, so they are
  // painted here, which lets TabGroupView keep clipping its children to its
  // bounds.
  for (views::View* child : children()) {
    auto* group_view = views::AsViewClass<TabGroupView>(child);
    if (!group_view || !group_view->GetVisible()) {
      continue;
    }
    const TabStyle::SeparatorOpacities opacities =
        group_view->GetSeparatorOpacities();
    if (!opacities.left && !opacities.right) {
      continue;
    }
    gfx::Rect reference_bounds = group_view->GetSeparatorReferenceBounds();
    reference_bounds.Offset(
        group_view->GetMirroredPosition().OffsetFromOrigin());
    gfx::ScopedCanvas scoped_canvas(canvas);
    canvas->Translate(reference_bounds.OffsetFromOrigin());
    HorizontalTabStyleViews::PaintSeparators(canvas, this, reference_bounds,
                                             opacities,
                                             /*stroke_thickness=*/0);
  }
}

gfx::Rect UnpinnedTabContainerView::TakeScheduledPaintRectForTesting() {
  return std::exchange(scheduled_paint_rect_for_testing_, gfx::Rect());
}

base::CallbackListSubscription
UnpinnedTabContainerView::RegisterLeadingEdgePaintScheduledCallback(
    base::RepeatingClosure callback) {
  CHECK_EQ(orientation_, TabStripOrientation::kHorizontal);
  return leading_edge_paint_scheduled_callbacks_.Add(std::move(callback));
}

void UnpinnedTabContainerView::OnDidSchedulePaint(const gfx::Rect& rect) {
  TabCollectionZOrderManager::OnDidSchedulePaint(rect);
  scheduled_paint_rect_for_testing_.Union(rect);
  if (!leading_edge_paint_scheduled_callbacks_.empty() &&
      GetMirroredRect(
          gfx::Rect(0, 0, TabStyle::Get()->GetTabOverlap(), height()))
          .Intersects(rect)) {
    leading_edge_paint_scheduled_callbacks_.Notify();
  }
}

int UnpinnedTabContainerView::LayoutManager::GetUnconstrainedPreferredWidth()
    const {
  return 0;
}

void UnpinnedTabContainerView::LayoutManager::OnInstalled(views::View* host) {
  CHECK(IsViewClass<class UnpinnedTabContainerView>(host));
}

views::ProposedLayout
UnpinnedTabContainerView::LayoutManager::CalculateProposedLayout(
    const views::SizeBounds& size_bounds) const {
  if (!UnpinnedTabContainerView().collection_node_) {
    return CalculateProposedLayout(size_bounds, std::nullopt);
  }
  const TabStripCollectionController* const controller =
      UnpinnedTabContainerView().collection_node_->GetController();
  const auto transition = controller->GetFocusTransition();
  if (!transition.has_value()) {
    return CalculateProposedLayout(size_bounds, controller->GetFocusedGroup());
  }
  const float progress =
      static_cast<float>(controller->GetBrowserAnimationController()
                             ->GetCurrentValue(FocusModeAnimations::kFocusMode,
                                               FocusModeAnimations::kProgress)
                             .value());
  if (transition->previous_group.has_value()) {
    return CalculateProposedLayout(
        size_bounds, progress < TabGroupView::kFocusSwitchHandoffProgress
                         ? transition->previous_group
                         : transition->target_group);
  }
  if (progress <= 0.0f) {
    return CalculateProposedLayout(size_bounds, transition->previous_group);
  }
  if (progress >= 1.0f) {
    return CalculateProposedLayout(size_bounds, transition->target_group);
  }
  return BlendProposedLayouts(
      progress,
      CalculateProposedLayout(size_bounds, transition->previous_group),
      CalculateProposedLayout(size_bounds, transition->target_group));
}

const UnpinnedTabContainerView&
UnpinnedTabContainerView::LayoutManager::UnpinnedTabContainerView() const {
  return static_cast<const class UnpinnedTabContainerView&>(*host_view());
}

bool UnpinnedTabContainerView::LayoutManager::IsChildVisibleInContainer(
    std::optional<tab_groups::TabGroupId> focused_group_id,
    const views::View* child) const {
  if (!CanBeVisible(child)) {
    return false;
  }
  auto drag_data =
      UnpinnedTabContainerView().GetVisualDataForDraggedView(*child);
  if (drag_data && drag_data->should_hide) {
    return false;
  }
  if (focused_group_id.has_value() &&
      GetGroupIdForChild(child) != focused_group_id.value()) {
    return false;
  }
  return true;
}

std::optional<tab_groups::TabGroupId>
UnpinnedTabContainerView::LayoutManager::GetFocusedGroupId() const {
  if (!UnpinnedTabContainerView().collection_node_ ||
      !UnpinnedTabContainerView().collection_node_->GetController()) {
    return std::nullopt;
  }
  return UnpinnedTabContainerView()
      .collection_node_->GetController()
      ->GetFocusedGroup();
}

std::optional<tab_groups::TabGroupId>
UnpinnedTabContainerView::LayoutManager::GetGroupIdForChild(
    const views::View* child) const {
  if (auto* group_view = views::AsViewClass<TabGroupView>(child)) {
    return group_view->GetTabGroup().id();
  }
  return std::nullopt;
}

std::optional<BrowserRootView::DropIndex>
UnpinnedTabContainerView::GetLinkDropIndex(const gfx::Point& loc_in_container) {
  if (!collection_node_) {
    return std::nullopt;
  }
  const bool is_horizontal = orientation_ == TabStripOrientation::kHorizontal;

  for (auto& child_node : collection_node_->children()) {
    auto* view = child_node->view();
    CHECK(view);
    if (is_horizontal) {
      const int logical_x = GetMirroredXInView(loc_in_container.x());
      if (logical_x >= view->bounds().right()) {
        continue;
      }
    } else {
      if (loc_in_container.y() >= view->bounds().bottom()) {
        continue;
      }
    }

    if (child_node->type() == TabCollectionNode::Type::GROUP) {
      auto* group_view = views::AsViewClass<TabGroupView>(view);
      if (group_view->IsCollapsed()) {
        gfx::Point loc_in_group = views::View::ConvertPointToTarget(
            this, group_view, loc_in_container);
        const bool is_leading =
            is_horizontal
                ? group_view->GetMirroredXInView(loc_in_group.x()) <
                      group_view->group_header()->bounds().CenterPoint().x()
                : loc_in_group.y() <
                      group_view->group_header()->bounds().CenterPoint().y();
        return GetDragHandler().GetLinkDropIndexForNode(
            *group_view->collection_node(),
            is_leading ? DragPositionHint::kBefore : DragPositionHint::kAfter);
      }
      // Recursive call into the group view.
      gfx::Point loc_in_group =
          views::View::ConvertPointToTarget(this, group_view, loc_in_container);
      return group_view->GetLinkDropIndex(loc_in_group);
    }

    gfx::Point loc_in_child =
        views::View::ConvertPointToTarget(this, view, loc_in_container);

    // If the drag is over the margins from the edges of the tab, then
    // consider this drag as a before/after rather than over.
    constexpr double kDragOverMargins = 0.2;
    std::optional<DragPositionHint> hint;
    const int child_coord = is_horizontal
                                ? view->GetMirroredXInView(loc_in_child.x())
                                : loc_in_child.y();
    const int child_size = is_horizontal ? view->width() : view->height();
    if (child_coord < child_size * kDragOverMargins) {
      hint = DragPositionHint::kBefore;
    } else if (child_coord > child_size * (1 - kDragOverMargins)) {
      hint = DragPositionHint::kAfter;
    } else if (child_node->type() == TabCollectionNode::Type::SPLIT) {
      // If landing in the middle of the split, let the split view decide which
      // tab to replace.
      auto* split_view = views::AsViewClass<SplitTabView>(view);
      gfx::Point loc_in_split =
          views::View::ConvertPointToTarget(this, split_view, loc_in_container);
      return split_view->GetLinkDropIndex(loc_in_split);
    } else {
      hint = std::nullopt;
    }
    return GetDragHandler().GetLinkDropIndexForNode(*child_node, hint);
  }

  // Fallback to the end of the container.
  return GetDragHandler().GetLinkDropIndexForNode(*collection_node_,
                                                  std::nullopt);
}

bool UnpinnedTabContainerView::ShouldAnimateOpacityForAddAndRemove(
    const views::View& child_view) const {
  if (orientation_ == TabStripOrientation::kHorizontal) {
    return false;
  }
  // Only animate opacity for tab views.
  return views::IsViewClass<TabView>(&child_view);
}

gfx::Size UnpinnedTabContainerView::GetTargetPreferredSize() const {
  return layout_manager_->GetTargetPreferredSize();
}

int UnpinnedTabContainerView::GetUnconstrainedPreferredWidth() const {
  return static_cast<const UnpinnedTabContainerView::LayoutManager*>(
             layout_manager_->target_layout_manager())
      ->GetUnconstrainedPreferredWidth();
}

void UnpinnedTabContainerView::ResetCollectionNode() {
  ReleaseFocusTransitionFade();
  focus_animation_subscription_ = {};
  collapsed_state_changed_subscription_ = {};
  collection_node_ = nullptr;
}

void UnpinnedTabContainerView::OnCollapseStateChanged(
    tabs::VerticalTabStripCollapseState state) {
  InvalidateLayout();
}

void UnpinnedTabContainerView::OnFocusAnimationUpdated(
    const BrowserAnimationController* controller,
    BrowserAnimationUpdate status) {
  if (!collection_node_) {
    return;
  }
  switch (status) {
    case BrowserAnimationUpdate::kStarted:
      // Children are layered on the first `kProgressed` step instead: the fade
      // is still at its resting value here, and reduced motion ends the motion
      // synchronously.
      break;
    case BrowserAnimationUpdate::kProgressed:
      UpdateFocusTransitionFade(*controller);
      break;
    case BrowserAnimationUpdate::kEnded:
    case BrowserAnimationUpdate::kCanceled:
      ReleaseFocusTransitionFade();
      break;
  }
  // Re-lay out from the transition's current progress (see
  // `LayoutManager::CalculateProposedLayout()`). The transitioning group's view
  // invalidates too, but this keeps the container following the motion if that
  // view goes away mid-transition and settles it when the motion ends.
  InvalidateLayout();
}

void UnpinnedTabContainerView::UpdateFocusTransitionFade(
    const BrowserAnimationController& controller) {
  const auto transition =
      collection_node_->GetController()->GetFocusTransition();
  if (!transition.has_value()) {
    return;
  }
  if (!transition->previous_group.has_value()) {
    const float opacity = GetFocusModeValue(
        controller, FocusModeAnimations::kUnrelatedTabsOpacity);
    for (views::View* child : children()) {
      if (IsViewForGroup(*child, transition->target_group)) {
        UnfadeViewForFocusTransition(child);
      } else {
        FadeViewForFocusTransition(child, opacity);
      }
    }
    return;
  }

  // During a switch only the active group fades: the outgoing group fades out
  // before the handoff and the incoming group fades in after it.
  const float progress =
      GetFocusModeValue(controller, FocusModeAnimations::kProgress);
  const bool is_incoming_phase =
      progress >= TabGroupView::kFocusSwitchHandoffProgress;
  const tab_groups::TabGroupId active_group = is_incoming_phase
                                                  ? transition->target_group
                                                  : *transition->previous_group;
  const float phase_progress =
      TabGroupView::GetFocusSwitchPhaseProgress(progress, is_incoming_phase);
  const float opacity =
      is_incoming_phase ? phase_progress : 1.0f - phase_progress;
  for (views::View* child : children()) {
    if (IsViewForGroup(*child, active_group)) {
      FadeViewForFocusTransition(child, opacity);
    } else {
      UnfadeViewForFocusTransition(child);
    }
  }
}

void UnpinnedTabContainerView::ReleaseFocusTransitionFade() {
  for (views::View* child : children()) {
    UnfadeViewForFocusTransition(child);
  }
}

views::ScrollView* UnpinnedTabContainerView::GetScrollViewForContainer() const {
  if (!collection_node_) {
    return nullptr;
  }
  return views::ScrollView::GetScrollViewForContents(
      const_cast<UnpinnedTabContainerView*>(this));
}

void UnpinnedTabContainerView::SnapViewsToTargetLayout(
    const std::vector<const views::View*>& views_to_snap) {
  layout_manager_->SnapViewsToTargetLayout(views_to_snap);
}
const views::ProposedLayout& UnpinnedTabContainerView::GetLayoutForDrag()
    const {
  return layout_manager_->target_layout();
}

DraggedTabsContainer& UnpinnedTabContainerView::GetTabDragTarget(
    const gfx::Point& point_in_screen) {
  if (GetDragHandler().IsDraggingGroups()) {
    // Don't consider other tab group views as a drag target if we're dragging
    // a group header already.
    return *this;
  }

  gfx::Point point_in_container =
      views::View::ConvertPointFromScreen(this, point_in_screen);
  std::optional<std::pair<gfx::Rect, gfx::Rect>> extremal_dragging_view_bounds =
      IsHandlingDrag()
          ? std::make_optional(
                GetExtremalDraggingViewsBoundsAtPoint(point_in_container))
          : std::nullopt;
  const views::ProposedLayout& target_layout = layout_manager_->target_layout();
  const bool is_horizontal = orientation_ == TabStripOrientation::kHorizontal;
  for (const views::ChildLayout& layout : target_layout.child_layouts) {
    if (!layout.visible ||
        GetDragHandler().IsViewDragging(*layout.child_view)) {
      continue;
    }
    auto* group_view = views::AsViewClass<TabGroupView>(layout.child_view);
    if (!group_view || group_view->IsCollapsed()) {
      continue;
    }

    if (group_view->IsGroupFocused()) {
      return *group_view;
    }

    const gfx::Rect group_bounds = GetMirroredRect(layout.bounds);
    if (group_view->IsHandlingDrag()) {
      if (ShouldDragRemainInGroup(*group_view, group_bounds, point_in_screen)) {
        return *group_view;
      } else {
        return *this;
      }
    }

    if (extremal_dragging_view_bounds) {
      for (auto bounds : {extremal_dragging_view_bounds->first,
                          extremal_dragging_view_bounds->second}) {
        const auto required_overlap_amount =
            is_horizontal ? bounds.width() * kMinWidthPctForGroupEntry
                          : bounds.height() * kMinHeightPctForGroupEntry;
        if (is_horizontal) {
          bounds.Inset(gfx::Insets::VH(0, HorizontalOverlapAdjustment()));
        }
        if (HasMinimumOverlap(
                bounds, group_bounds,
                is_horizontal ? std::make_optional(required_overlap_amount)
                              : std::nullopt,
                is_horizontal ? std::nullopt
                              : std::make_optional(required_overlap_amount))) {
          return *group_view;
        }
      }
    } else if (is_horizontal
                   ? (group_bounds.x() <= point_in_container.x() -
                                              HorizontalOverlapAdjustment() &&
                      group_bounds.right() >= point_in_container.x() +
                                                  HorizontalOverlapAdjustment())
                   : (group_bounds.y() <= point_in_container.y() &&
                      group_bounds.bottom() >= point_in_container.y())) {
      // If neither the group or this container are handling a drag and the drag
      // point falls in the group (e.g. when starting the drag), then use the
      // group.
      return *group_view;
    }
  }
  return *this;
}

bool UnpinnedTabContainerView::ShouldDragRemainInGroup(
    const TabGroupView& group_view,
    const gfx::Rect& proposed_group_bounds,
    const gfx::Point& point_in_screen) const {
  // If in focused mode, then the group should always handle the drag.
  if (group_view.IsGroupFocused()) {
    return true;
  }

  const bool is_horizontal = orientation_ == TabStripOrientation::kHorizontal;
  const auto orientation = is_horizontal ? views::LayoutOrientation::kHorizontal
                                         : views::LayoutOrientation::kVertical;
  gfx::Point point_in_group =
      views::View::ConvertPointFromScreen(&group_view, point_in_screen);
  std::pair<gfx::Rect, gfx::Rect> extremal_dragging_view_bounds =
      group_view.GetExtremalDraggingViewsBoundsAtPoint(point_in_group);
  for (auto bounds_in_group : {extremal_dragging_view_bounds.first,
                               extremal_dragging_view_bounds.second}) {
    auto bounds_from_group = views::Normalize(
        orientation,
        views::View::ConvertRectToTarget(&group_view, this, bounds_in_group));
    const auto peek_out_amount =
        bounds_from_group.size_main() *
        (is_horizontal ? kMinWidthPctForGroupExit : kMinHeightPctForGroupExit);
    if (is_horizontal) {
      bounds_from_group.Inset(HorizontalOverlapAdjustment(), 0);
    }
    const auto required_overlap_amount =
        bounds_from_group.size_main() - peek_out_amount;
    if (!HasMinimumOverlap(
            views::Denormalize(orientation, bounds_from_group),
            proposed_group_bounds,
            is_horizontal ? std::make_optional(required_overlap_amount)
                          : std::nullopt,
            is_horizontal ? std::nullopt
                          : std::make_optional(required_overlap_amount))) {
      return false;
    }
  }
  return true;
}

const TabCollectionNode* UnpinnedTabContainerView::GetCollectionNodeFromView(
    const views::View& view) const {
  if (auto* tab_view = views::AsViewClass<TabView>(&view)) {
    return tab_view->collection_node();
  } else if (auto* group_view = views::AsViewClass<TabGroupView>(&view)) {
    return group_view->collection_node();
  } else if (auto* split_tab_view = views::AsViewClass<SplitTabView>(&view)) {
    return split_tab_view->collection_node();
  }
  return nullptr;
}

BEGIN_METADATA(UnpinnedTabContainerView)
END_METADATA
