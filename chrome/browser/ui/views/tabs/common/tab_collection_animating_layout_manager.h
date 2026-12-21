// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_VIEWS_TABS_COMMON_TAB_COLLECTION_ANIMATING_LAYOUT_MANAGER_H_
#define CHROME_BROWSER_UI_VIEWS_TABS_COMMON_TAB_COLLECTION_ANIMATING_LAYOUT_MANAGER_H_

#include <memory>
#include <vector>

#include "base/callback_list.h"
#include "base/containers/flat_map.h"
#include "base/containers/flat_set.h"
#include "base/functional/callback_forward.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/raw_ref.h"
#include "ui/gfx/animation/slide_animation.h"
#include "ui/gfx/geometry/vector2d.h"
#include "ui/views/animation/animation_delegate_views.h"
#include "ui/views/layout/layout_manager_base.h"
#include "ui/views/layout/proposed_layout.h"
#include "ui/views/view_tracker.h"

// A simple LayoutManager for TabCollectionNode containers that animates changes
// to child view bounds. It wraps another LayoutManager (the
// target_layout_manager) which calculates the desired final positions. When the
// target layout changes, this manager animates the transition.
class TabCollectionAnimatingLayoutManager : public views::LayoutManagerBase {
 public:
  // Coordinates animations across all `TabCollectionAnimatingLayoutManager`
  // instances in a tab strip in lockstep using a single `gfx::SlideAnimation`.
  class AnimationCoordinator : public views::AnimationDelegateViews {
   public:
    explicit AnimationCoordinator(views::View& view);
    AnimationCoordinator(const AnimationCoordinator&) = delete;
    AnimationCoordinator& operator=(const AnimationCoordinator&) = delete;
    ~AnimationCoordinator() override;

    void RegisterManager(TabCollectionAnimatingLayoutManager* manager);
    void UnregisterManager(TabCollectionAnimatingLayoutManager* manager);

    // Prepares the animation coordinator and synchronizes active managers for a
    // new target layout on `requesting_manager`, then ensures the animation is
    // running.
    void StartOrUpdateAnimation(
        TabCollectionAnimatingLayoutManager* requesting_manager);

    // Marks `manager` as no longer animating and stops the underlying animation
    // if no other registered managers are animating.
    void StopAnimation(TabCollectionAnimatingLayoutManager* manager);

    // Stops all running animations across all registered managers and resets
    // animation progress to the end state.
    void StopAllAnimationsForTesting();

    // Cancels all running animations across all registered managers, clears
    // layout caches and animation metadata, and removes pending-delete views
    // without triggering layout recalculations.
    void CancelAllAnimations();

    // Schedules a single top-down layout invalidation across all registered
    // managers (invalidating nested managers first without redundant target
    // recalculations). Used when resuming layout after bulk suppression.
    void InvalidateAllManagers();

    using AnimationStateChangedCallback =
        base::RepeatingCallback<void(bool is_animating)>;

    // Registers a callback invoked with `is_animating` when the coordinator
    // transitions between animating and idle states. `true` is dispatched
    // immediately before `animation_.Show()` starts so reduced-motion
    // transitions (which end synchronously inside `Show()`) emit `true` then
    // `false` in order.
    base::CallbackListSubscription RegisterOnAnimationStateChangedCallback(
        AnimationStateChangedCallback callback);

    double current_offset() const { return current_offset_; }
    double starting_offset() const { return starting_offset_; }
    double GetCurrentProgress() const;
    bool IsAnimating() const { return animation_.is_animating(); }

    // views::AnimationDelegateViews:
    void AnimationProgressed(const gfx::Animation* animation) override;
    void AnimationEnded(const gfx::Animation* animation) override;

   private:
    bool HasAnimatingManagers() const;
    void NotifyAnimationStateChanged(bool is_animating);

    gfx::SlideAnimation animation_{this};
    std::vector<raw_ptr<TabCollectionAnimatingLayoutManager>> managers_;
    base::RepeatingCallbackList<void(bool)>
        on_animation_state_changed_callbacks_;
    // Last animating state dispatched to callbacks, used to deduplicate
    // mid-animation retargets.
    bool last_notified_animating_state_ = false;
    // Where in the animation the last layout recalculation happened.
    double starting_offset_ = 0.0;
    // The current animation progress.
    double current_offset_ = 1.0;
  };

  // Controls along which axis view bounds are animated during animate-in and
  // animate-out transitions.
  enum class AnimationAxis {
    kVertical,
    kHorizontal,
    kHorizontalWrappingVertically,
  };

  // Represents how animations should progress along the animation axis.
  enum class AnimationDirection { kStartToEnd, kEndToStart };

  // Holds source layout information for views moved between TabCollectionNodes.
  // This is used for the initial layout and animation in the destination
  // collection, after which it is discarded and the view follows the layout
  // rules of its destination layout manager.
  struct SourceLayoutInfo {
    SourceLayoutInfo();
    SourceLayoutInfo(const SourceLayoutInfo&) = delete;
    SourceLayoutInfo& operator=(const SourceLayoutInfo&) = delete;
    ~SourceLayoutInfo();

    // Optional override for the axis along which the moved view should animate.
    // If unset host parameters will be used instead.
    std::optional<AnimationAxis> animation_axis;

    // The direction the moved view should animate.
    AnimationDirection animation_direction = AnimationDirection::kEndToStart;

    // Optional surviving sibling view in the destination container whose target
    // bounds anchor a horizontal animate-out transition (e.g. closing one tab
    // of a side-by-side split).
    views::ViewTracker anchor_view;
  };

  class Delegate {
   public:
    virtual bool ShouldAnimateOpacityForAddAndRemove(
        const views::View& child_view) const;
    virtual void OnAnimationEnded();

   protected:
    virtual ~Delegate() = default;
  };

  class Controller {
   public:
    virtual bool IsDragging() const = 0;
    virtual bool IsViewDragging(const views::View& child_view) const = 0;
    virtual bool ShouldAnimateLayout() const = 0;
    virtual bool ShouldSuppressLayout() const = 0;
    virtual void InvalidateHoverState() = 0;

   protected:
    virtual ~Controller() = default;
  };

  TabCollectionAnimatingLayoutManager(
      std::unique_ptr<LayoutManagerBase> target_layout_manager,
      Delegate& delegate,
      Controller& controller,
      AnimationCoordinator& animation_coordinator,
      AnimationAxis animation_axis = AnimationAxis::kVertical,
      bool animate_host_size = false);
  TabCollectionAnimatingLayoutManager(
      const TabCollectionAnimatingLayoutManager&) = delete;
  TabCollectionAnimatingLayoutManager& operator=(
      const TabCollectionAnimatingLayoutManager&) = delete;
  ~TabCollectionAnimatingLayoutManager() override;

  // LayoutManagerBase:
  bool OnViewAdded(views::View* host, views::View* view) override;
  bool OnViewRemoved(views::View* host, views::View* view) override;
  gfx::Size GetPreferredSize(const views::View* host) const override;
  gfx::Size GetPreferredSize(
      const views::View* host,
      const views::SizeBounds& available_size) const override;
  gfx::Size GetMinimumSize(const views::View* host) const override;
  int GetPreferredHeightForWidth(const views::View* host,
                                 int width) const override;
  void OnLayoutChanged() override;

  // Used by clients to directly set `SourceLayoutInfo` on `view_to_reparent`
  // before it is added to its destination container.
  static void SetSourceLayoutInfo(
      views::View* view_to_reparent,
      std::unique_ptr<SourceLayoutInfo> source_layout_info);

  // Seeds or unions `kAnimationStartBounds` on `view` (converted to the
  // top-level animating container's logical coordinate space) so that a newly
  // created container view (such as `SplitTabView`) can animate from the
  // combined starting bounds of the children it replaces.
  static void MergeAnimationStartBounds(
      views::View* view,
      const gfx::Rect& start_bounds_in_screen);

  // Recalculates the target layout and updates the starting layout for
  // `views_to_snap` so they snap to their target bounds without animating.
  void SnapViewsToTargetLayout(
      const std::vector<const views::View*>& views_to_snap);

  // Animates the removal of `child_view` from the `host_view()` associated with
  // this layout manager. `child_view` will be destroyed by the layout manager
  // asynchronously.
  void AnimateAndDestroyChildView(views::View* child_view);

  // Animates and reparents `view_to_reparent` from `previous_bounds_in_screen`
  // to target bounds in `host_view()`. If `previous_bounds_in_screen` is empty,
  // adds the view to animate in from default empty bounds.
  void AnimateAndReparentView(std::unique_ptr<views::View> view_to_reparent,
                              const gfx::Rect& previous_bounds_in_screen);

  // Adds `view_to_add` to `host_view()` and animates it from explicit
  // `start_bounds_in_screen` (including zero-width or zero-height edge rects)
  // to its target bounds without fading opacity from zero.
  void AnimateAndAddViewFromBounds(std::unique_ptr<views::View> view_to_add,
                                   const gfx::Rect& start_bounds_in_screen);

  const views::ProposedLayout& target_layout() const { return target_layout_; }

  // Returns the target preferred size that `host_view()` will occupy once
  // current animations complete.
  gfx::Size GetTargetPreferredSize() const;

  // Returns whether `view` has an animating
  // TabCollectionAnimatingLayoutManager.
  static bool IsViewAnimating(views::View* view);

  // If `view`'s parent is animating, takes a layer reference on `view` on
  // behalf of that animation, released when it ends. Lets another holder (e.g.
  // tab dragging) release its own reference without the layer disappearing
  // mid-animation.
  static void HoldLayerWhileParentAnimates(views::View* view);

  // Releases any layer reference currently held on `view` by a layout
  // animation, restoring full opacity first in case another holder keeps the
  // layer alive. Callers should only invoke this when the layout animation is
  // not expected to fade `view`'s opacity.
  static void ReleaseAnimationLayer(views::View* view);

  bool is_animating() const { return is_animating_; }
  AnimationCoordinator& animation_coordinator() {
    return *animation_coordinator_;
  }
  const AnimationCoordinator& animation_coordinator() const {
    return *animation_coordinator_;
  }

  views::LayoutManagerBase* target_layout_manager() {
    return &*target_layout_manager_;
  }
  const views::LayoutManagerBase* target_layout_manager() const {
    return &*target_layout_manager_;
  }

 protected:
  // LayoutManagerBase:
  views::ProposedLayout CalculateProposedLayout(
      const views::SizeBounds& size_bounds) const override;
  void LayoutImpl() override;
  void OnInstalled(views::View* host) override;

 private:
  // Invoked by `AnimationCoordinator` as the shared animation progresses or
  // ends.
  void OnAnimationProgressed();
  void OnAnimationEnded();

  // Invalidates the host view to schedule a layout pass for an animation update
  // without recalculating target layouts on ancestor animating containers.
  void InvalidateHostForAnimation();

  // Sets `starting_layout_` and `target_layout_` respectively. Clients must
  // set these via the below helpers to ensure `start_view_bounds_map_` and
  // `target_view_set_` reflect the current layout state.
  void SetStartingLayout(const views::ProposedLayout& starting_layout);
  void SetTargetLayout(const views::ProposedLayout& target_layout);

  // Sets `starting_layout_` to `current_layout_`. For horizontal tabs,
  // `current_layout_` is sorted first.
  void SetStartingLayoutToCurrent();

  // Updates `current_layout_` to reflect the current state of
  // `animation_coordinator_`.
  void UpdateCurrentLayout();

  // Returns the available `SizeBounds` used to calculate `target_layout_`.
  views::SizeBounds GetAvailableHostSize() const;

  // Recalculates the target layout for this manager and any nested child
  // animating layout managers top-down.
  void PropagateRecalculateTarget();

  // Recalculates the target layout and starts/updates animation if necessary.
  // Returns true if a new target layout was computed.
  // Note: This is called via `PropagateRecalculateTarget()` in
  // `OnLayoutChanged()` to ensure preferred size calculations immediately
  // reflect the new target layout state.
  bool RecalculateTarget();

  // Interpolates between `starting_layout_` and `target_layout_` based on
  // current `animation_coordinator_` progress.
  // TODO(crbug.com/552080931): Reconsider how this function works, so that
  // `current_layout_content_size_` and `closing_views_target_x_` don't have to
  // be mutable.
  views::ProposedLayout InterpolateLayout(double value) const;

  // For horizontal tabs, the positions of adding views shift based on the
  // surrounding views. Precompute the starting x-position for those views.
  // Needs to be called after the starting or target layouts change.
  void CalculateAddingViewsStartX() const;

  // For horizontal tabs, the positions of closing views shift based on the
  // surrounding views. Precompute the target x-position for those views. Needs
  // to be called after the starting or target layouts change.
  void CalculateClosingViewsTargetX() const;

  // Returns true if `host_view()` or any ancestor using a
  // `TabCollectionAnimatingLayoutManager` is currently being dragged.
  bool IsHostOrAnimatingAncestorDragging() const;

  // Returns true if the animation axis is vertical or wraps vertically.
  bool IsVerticalOrWrappingVertically() const;

  // Removes and destroys any views marked for deletion that are no longer
  // needed for animated effects. This is called after a new layout has been
  // calculated.
  void RemoveNonAnimatingPendingDeleteViews();

  // Clears any child view metadata and state relevant only for the most
  // recent animation sequence, e.g. any state needed to animate Views moving
  // between independent TabCollectionNodes. Invoked after the current
  // `animation_coordinator_` animation has ended.
  void ClearViewAnimationMetadata();

  // Clears cached layouts and lookup maps so removed views cannot leave
  // dangling pointers or incur repeated pruning during fast removal.
  void ClearLayoutCaches();

  // Start, target, and current logical offsets of `host_view()` in the
  // top-level animating container's coordinate space.
  struct HostAnimationOffsets {
    gfx::Vector2d start;
    gfx::Vector2d target;
    gfx::Vector2d current;

    gfx::Rect InterpolateChildBounds(double value,
                                     const gfx::Rect& start_bounds,
                                     const gfx::Rect& target_bounds) const;
  };

  // Returns `child_view`'s starting bounds in `host_view()`'s logical
  // coordinate space for the current animation (given `target_bounds` in
  // `host_view()`'s space and `host_offsets` in the top-level animating
  // container's space). Shared by `InterpolateLayout()` and
  // `GetHostAnimationOffsets()` so both use a single source of truth.
  gfx::Rect GetChildStartBounds(const views::View* child_view,
                                const gfx::Rect& target_bounds,
                                const HostAnimationOffsets& host_offsets) const;

  // Returns `host_view()`'s start, target, and current logical offsets in the
  // top-level animating container's coordinate space (zero vectors for the
  // top-level container itself). Used to interpolate child bounds in top-level
  // space before converting back to local coordinates, avoiding +/-1px rounding
  // jitter on stationary children and parabolic overshoot on reparented
  // children across arbitrary nesting depths.
  HostAnimationOffsets GetHostAnimationOffsets(double value) const;

  // Computes the animate-out target bounds for a reparented child view whose
  // `TabCollectionNode` was destroyed before a layout pass occurred (e.g.
  // closing one tab of a split).
  gfx::Rect GetReparentedClosingTargetBounds(
      const views::View* child_view,
      const gfx::Rect& start_bounds) const;

  // Clears any metadata specific to the animating layout manager from `view`.
  void ClearViewAnimationMetadataForView(views::View* view);

  // The layout manager that defines the goal state.
  const raw_ref<LayoutManagerBase> target_layout_manager_;

  // Controller providing drag and animation policy state for this layout
  // manager.
  const raw_ref<Controller> controller_;

  // Shared animation coordinator driving this layout manager.
  const raw_ref<AnimationCoordinator> animation_coordinator_;

  // Whether this layout manager is currently animating toward `target_layout_`.
  bool is_animating_ = false;

  // When true, `OnLayoutChanged()` skips calling `RecalculateTarget()` during
  // host invalidations that only schedule a layout pass for animation frames.
  bool suppress_recalculate_target_ = false;

  // The `SizeBounds` used the last time `RecalculateTarget()` ran.
  views::SizeBounds last_target_size_bounds_;

  // Layout states.
  views::ProposedLayout starting_layout_;  // State at start of animation.
  views::ProposedLayout target_layout_;    // Goal state.
  views::ProposedLayout current_layout_;   // Current interpolated state.

  // Precomputed maps for starting and target layouts for fast lookup. Updated
  // in `SetStartingLayout()` and `SetTargetLayout()`.
  using ChildViewLayoutMap =
      base::flat_map<raw_ptr<const views::View>, views::ChildLayout>;
  ChildViewLayoutMap start_view_layout_map_;
  ChildViewLayoutMap target_view_layout_map_;

  using ChildViewXMap = base::flat_map<raw_ptr<const views::View>, int>;
  // Precomputed starting x values for adding tabs. When this is std::nullopt,
  // it represents an invalidated cache that needs to be recomputed. Only used
  // when `animation_axis_` is `kHorizontal`.
  mutable std::optional<ChildViewXMap> adding_views_start_x_ = std::nullopt;
  // Precomputed target x values for closing tabs. When this is std::nullopt, it
  // represents an invalidated cache that needs to be recomputed. Only used when
  // `animation_axis_` is `kHorizontal`.
  mutable std::optional<ChildViewXMap> closing_views_target_x_ = std::nullopt;

  const raw_ref<Delegate> delegate_;

  // The axis along which bounds for animate-in and animate-out transitions are
  // interpolated.
  AnimationAxis animation_axis_;

  // Stores the content size (height for vertical, width for horizontal) of the
  // `current_layout_`. Recomputed on each call to `InterpolateLayout()`.
  // Mutable since this is a cached artifact of calculating `current_layout_`
  // and does not affect logical constness.
  mutable int current_layout_content_size_ = 0;

  // True if the manager should animate its preferred size, i.e. the manager
  // will update the host's preferred size to match the layout calculated in
  // `current_layout_`. This should be used only when the host's parent is not
  // using an animating layout manager and instead snaps the host immediately
  // to its target size. In such cases animating the host's preferred size
  // avoids clipping close / fade-out animations.
  const bool animate_host_size_ = false;
};

extern const ui::ClassProperty<bool>* const kHasAnimatingLayoutManagerKey;

// Denotes that a view is not part of the sequential order of views in the
// animation axis, so that it will be ignored by `CalculateAddingViewsStartX()`
// and `CalculateClosingViewsTargetX()`.
extern const ui::ClassProperty<bool>* const
    kIgnoredByAnimatingBoundsCalculationsKey;

#endif  // CHROME_BROWSER_UI_VIEWS_TABS_COMMON_TAB_COLLECTION_ANIMATING_LAYOUT_MANAGER_H_
