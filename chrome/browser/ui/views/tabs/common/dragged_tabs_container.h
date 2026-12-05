// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_VIEWS_TABS_COMMON_DRAGGED_TABS_CONTAINER_H_
#define CHROME_BROWSER_UI_VIEWS_TABS_COMMON_DRAGGED_TABS_CONTAINER_H_

#include "base/callback_list.h"
#include "base/containers/flat_map.h"
#include "base/memory/raw_ref.h"
#include "base/scoped_multi_source_observation.h"
#include "base/scoped_observation.h"
#include "chrome/browser/ui/views/tabs/common/tab_drag_scroll_handler.h"
#include "chrome/browser/ui/views/tabs/dragging/tab_drag_target.h"
#include "ui/gfx/animation/animation_delegate.h"
#include "ui/gfx/animation/slide_animation.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/vector2d.h"
#include "ui/views/view_observer.h"

class TabCollectionNode;
class TabDragHandler;

namespace tabs {
enum class VerticalTabStripCollapseState;
}  // namespace tabs

namespace views {
class View;
struct ProposedLayout;
class ScrollView;
}  // namespace views

// `DraggedTabsContainer` is an abstract class that can be derived to
// support handling dragged tabs within the tab strip view
// hierarchy. The class implements the `TabDragTarget` interface, allowing it to
// be targeted by the core tab dragging logic. It also supports nested targets,
// allowing the dragged tab view to be reparented into child views of this.
class DraggedTabsContainer : public TabDragTarget,
                             public views::ViewObserver,
                             public gfx::AnimationDelegate {
 public:
  // The axes that the dragged tabs can move on.
  enum class DragAxes { kVerticalOnly, kHorizontalOnly, kBoth };

  // How the dragged tabs should be laid out.
  enum class DragLayout { kVertical, kHorizontal, kSquash };

  DraggedTabsContainer(views::View& host_view,
                       TabCollectionNode* collection_node,
                       DragAxes drag_axis,
                       DragLayout drag_layout);
  DraggedTabsContainer(const DraggedTabsContainer& other) = delete;
  DraggedTabsContainer& operator=(const DraggedTabsContainer&) = delete;
  ~DraggedTabsContainer() override;

  // Recursively searches through the view hierarchy to find the collection
  // that should should be handling the tab drag at the given point.
  virtual DraggedTabsContainer& GetTabDragTarget(
      const gfx::Point& point_in_screen);

  // TabDragTarget
  TabDragContext* OnTabDragUpdated(TabDragTarget::DragController& controller,
                                   const gfx::Point& point_in_screen) override;
  void OnTabDragEntered() final {}
  void OnTabDragExited(const gfx::Point& point_in_screen) final;
  void OnTabDragEnded() final;
  bool CanDropTab() final;
  void HandleTabDrop(TabDragTarget::DragController& controller) final {}
  base::CallbackListSubscription RegisterWillDestroyCallback(
      base::OnceClosure callback) final;

  // ViewObserver
  void OnViewBoundsChanged(views::View* observed_view) override;
  void OnViewIsDeleting(views::View* observed_view) override;

  // AnimationDelegate
  void AnimationProgressed(const gfx::Animation* animation) override;
  void AnimationEnded(const gfx::Animation* animation) override;

  // Whether this container is currently handling a drag.
  bool IsHandlingDrag() const;

  DragAxes drag_axes() const { return drag_axes_; }
  void set_drag_axes(DragAxes drag_axes) { drag_axes_ = drag_axes; }

  // Returns the bounds of the box containing all dragged views, adjusted to
  // the point `point_in_container`. The returned bounds are not clamped to the
  // container bounds.
  gfx::Rect GetDraggingViewsBoundsAtPoint(
      const gfx::Point& point_in_container) const;
  // Returns the bounds of the box containing all dragged views, adjusted to the
  // last drag point. The returned bounds are not clamped to the container
  // bounds.
  gfx::Rect GetDraggingViewsBounds() const;

  // Returns the bounds of the first and last dragging views, adjusted to
  // `point_in_container`. The returned bounds are not clamped to the container
  // bounds. `IsHandlingDrag()` needs to be true in order to call this, or else
  // it will crash.
  std::pair<gfx::Rect, gfx::Rect> GetExtremalDraggingViewsBoundsAtPoint(
      const gfx::Point& point_in_container) const;

 protected:
  struct DraggedViewVisualData {
    gfx::Vector2d offset;
    bool should_hide = false;
    // If true, surrounding views do not have to be laid out around this
    // view.
    bool should_float = false;
  };

  // Returns the expected visual data, relative to the host view, for a dragged
  // view. Returns std::nullopt if the view is not being dragged.
  std::optional<DraggedViewVisualData> GetVisualDataForDraggedView(
      const views::View& view) const;

  // Returns whether the two rects overlap by at least the provided minimums for
  // each axis.
  // E.g, if only `min_x_overlap` is provided, then this will return true
  // iff the range of [a.x(), a.right()] overlaps with the range [b.x(),
  // b.right()]. If both axes are specified, then this must be true for each
  // respective axis.
  bool HasMinimumOverlap(const gfx::Rect& a,
                         const gfx::Rect& b,
                         std::optional<float> min_x_overlap,
                         std::optional<float> min_y_overlap) const;

  TabDragHandler& GetDragHandler();
  const TabDragHandler& GetDragHandler() const;

  tabs::VerticalTabStripCollapseState GetTabStripCollapseState() const;

 private:
  // Returns the scroll view for the container.
  virtual views::ScrollView* GetScrollViewForContainer() const = 0;

  // Snaps `views_to_snap` to their target layout without animating.
  virtual void SnapViewsToTargetLayout(
      const std::vector<const views::View*>& views_to_snap) = 0;

  // Get the layout of the host view, skipping animations.
  virtual const views::ProposedLayout& GetLayoutForDrag() const = 0;

  // Gets the collection node from the view.
  virtual const TabCollectionNode* GetCollectionNodeFromView(
      const views::View& view) const = 0;

  // Handles a dragged tab that is parented within this target.
  // `point_in_container` is a point relative to this target's view.
  void HandleTabDragInContainer(const gfx::Rect& dragged_tab_bounds,
                                const gfx::Point& point_in_container);

  // Handles dragged tabs entering this container, applying the necessary
  // updates to reparent them into this.
  void HandleTabDragEnteredContainer();

  // Updates state related to dragging tabs, to be used when this container
  // starts handling a drag.
  void InitializeDragState(TabDragTarget::DragController& controller);

  // Initializes the animation for dragged views to be ordered contiguously.
  void InitializeDragStartAnimation(
      const TabDragTarget::DragController& controller);

  // Builds `dragging_views_` and `dragging_views_bounds_` for the given
  // drag data.
  void BuildDragLayout(const DragSessionData& drag_data);
  void AddViewToDragLayout(views::View* dragging_view,
                           const gfx::Rect& view_bounds,
                           bool is_source_dragged_view);
  void AddViewToHorizontalDragLayout(views::View* dragging_view,
                                     const views::View* prev_dragging_view,
                                     const gfx::Rect& view_bounds,
                                     bool is_source_dragged_view);
  void AddViewToSquashedDragLayout(views::View* dragging_view,
                                   const gfx::Rect& view_bounds,
                                   bool is_source_dragged_view);

  // Clears drag state and removes the transformations that were being used for
  // the drag.
  void ResetDragState();

  // Updates the transformations applied to dragging views, according to
  // the last drag point.
  void UpdateDraggingViewTransforms(const gfx::Point& point_in_container);

  // Updates the transformation applied to a single dragging view, according to
  // the bounding box of all dragged views.
  void UpdateDraggingViewTransform(views::View* dragged_view,
                                   const DraggedViewVisualData& visual_data,
                                   const gfx::Rect& bounding_box_for_point);

  bool IsHorizontalDragSupported() const;
  bool IsVerticalDragSupported() const;

  // Returns the bounds in `host_view_` coordinates to which dragged views
  // should be clamped.
  gfx::Rect GetDraggingViewsClampingBounds() const;

  // Returns the bounds of the box containing all dragged views, adjusted to
  // the point `point_in_container` and clamped to the bounds of the
  // scroll view, which should be used for visual representation of the dragged
  // views.
  gfx::Rect GetDraggingViewsBoundsAtPointClamped(
      const gfx::Point& point_in_container) const;

  // Returns the expected position for the dragging view, given position of
  // the bounding box for views and a target offset within it.
  // This takes animation progress into account.
  gfx::Vector2d GetDraggingViewPositionForBounds(
      const views::View* dragging_view,
      const gfx::Rect& dragging_views_bounding_box,
      const gfx::Vector2d& target_offset) const;

  void ResetCollectionNode();

  // Handles updates, both visually and in the model, for whenever the dragged
  // tabs' position changes.
  void ApplyUpdatesForDragPositionChange();

  std::vector<const views::View*> GetDraggingViews() const;

  // Finds the node that the tab drag occurs *before*.
  // A null value indicates that the drag is not before any node (i.e., at
  // the end of the this container).
  const TabCollectionNode* GetTargetForTabDrag(
      const views::ProposedLayout& layout,
      const gfx::Rect& dragged_tab_bounds) const;

  // This is a helper method for grid-like layout (i.e. when horizontal
  // dragging in the tab strip is supported), which finds the node that
  // the drag occurs *before*, within the row. `row_y` is the y-coordinate of
  // the row, and `row_start_idx` is the first child layout from `layout` that
  // belongs to the row. `is_after_dragged_views` indicates whether the dragged
  // view(s) have been passed, which indicates whether their size should be
  // discounted while doing bounds comparisons.
  const TabCollectionNode* GetTargetForTabDragInRow(
      const views::ProposedLayout& layout,
      const gfx::Rect& dragged_tab_bounds,
      int row_y,
      size_t row_start_idx,
      bool is_after_dragged_views) const;

  const raw_ref<views::View> host_view_;
  raw_ptr<TabCollectionNode> collection_node_;

  base::CallbackListSubscription node_destroyed_subscription_;

  gfx::Point last_drag_point_in_screen_;

  // The bounding box of all the dragged views, relative to the drag point.
  gfx::Rect dragging_views_bounds_;

  // The bounding box of the first and last views along the drag layout axis,
  // relative to the drag point.
  std::optional<std::pair<gfx::Rect, gfx::Rect>> extremal_view_bounds_;

  // Child views that are being dragged, mapped to their DraggedViewVisualData,
  // whose offset is relative within `dragging_views_bounds_`.
  base::flat_map<raw_ptr<views::View>, DraggedViewVisualData> dragging_views_;

  // Dragged views must animate into contiguous/stacked order. This keeps track
  // of the starting position, used for animation.
  base::flat_map<raw_ptr<views::View>, gfx::Vector2d>
      animating_views_start_offsets_;
  gfx::SlideAnimation drag_start_animation_;

  DragAxes drag_axes_;
  const DragLayout drag_layout_;

  base::ScopedObservation<views::View, views::ViewObserver>
      host_view_observation_{this};

  base::ScopedMultiSourceObservation<views::View, views::ViewObserver>
      dragged_view_observations_{this};

  TabDragScrollHandler scroll_handler_;

  // The horizontal coordinate of the last tab reorder in container coordinates.
  // Used to prevent jitter when dragging tabs horizontally.
  std::optional<int> last_move_drag_x_ = std::nullopt;

  std::optional<base::CallbackListSubscription> on_scrolled_subscription_ =
      std::nullopt;

  base::OnceClosureList on_will_destroy_callback_list_;

  // True while resetting drag state in ResetDragState().
  bool is_resetting_drag_state_ = false;
};

#endif  // CHROME_BROWSER_UI_VIEWS_TABS_COMMON_DRAGGED_TABS_CONTAINER_H_
