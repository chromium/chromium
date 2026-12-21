// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/tabs/common/tab_collection_animating_layout_manager.h"

#include <algorithm>
#include <vector>

#include "base/auto_reset.h"
#include "base/check_deref.h"
#include "base/containers/flat_map.h"
#include "chrome/browser/ui/views/tabs/common/tab_strip_layout_utils.h"
#include "chrome/browser/ui/views/tabs/common/tab_strip_utils.h"
#include "third_party/abseil-cpp/absl/container/inlined_vector.h"
#include "ui/base/class_property.h"
#include "ui/compositor/layer.h"
#include "ui/gfx/animation/animation.h"
#include "ui/gfx/animation/tween.h"
#include "ui/views/controls/scroll_view.h"
#include "ui/views/view.h"
#include "ui/views/view_class_properties.h"
#include "ui/views/view_tracker.h"
#include "ui/views/view_utils.h"

DEFINE_UI_CLASS_PROPERTY_TYPE(
    TabCollectionAnimatingLayoutManager::SourceLayoutInfo*)

DEFINE_UI_CLASS_PROPERTY_KEY(bool, kHasAnimatingLayoutManagerKey, false)

DEFINE_UI_CLASS_PROPERTY_KEY(bool,
                             kIgnoredByAnimatingBoundsCalculationsKey,
                             false)

namespace {

// Views of removed TabCollectionNodes may temporarily remain in the View tree
// to allow them to animate-out. This property is used to ensure these views
// are removed from the View tree once they are no longer required.
DEFINE_UI_CLASS_PROPERTY_KEY(bool, kPendingDeletion, false)

// Stores explicit starting logical bounds for an added or reparented View in
// the top-level animating container's coordinate space (instead of animating in
// from empty bounds). Used for views reparented between collections, newly
// created containers seeded from the combined bounds of their initial children
// (e.g. SplitTabView), and newly created views seeded with explicit starting
// bounds (e.g. the new tab created by chrome::NewSplitTab).
DEFINE_OWNED_UI_CLASS_PROPERTY_KEY(gfx::Rect, kAnimationStartBounds)

// Stores optional source layout information of the associated View. Used for
// collection move animations.
DEFINE_OWNED_UI_CLASS_PROPERTY_KEY(
    TabCollectionAnimatingLayoutManager::SourceLayoutInfo,
    kSourceLayoutInfo)

// Set while a layout manager holds a layer reference on the associated View
// for an add, remove, or collection move animation. See AcquireViewLayer().
DEFINE_UI_CLASS_PROPERTY_KEY(bool, kHoldsLayoutAnimationLayer, false)

// Acquires a layer reference for `view` on behalf of layout animations, if one
// is not already held. A view may be prepared for more than one animation
// before the first one completes (e.g. added and then removed), but layout
// animations only ever hold a single reference per view.
void AcquireLayoutAnimationLayer(views::View* view) {
  if (!view->GetProperty(kHoldsLayoutAnimationLayer)) {
    view->SetProperty(kHoldsLayoutAnimationLayer, true);
    AcquireViewLayer(view);
  }
}

// Releases the layer reference taken by AcquireLayoutAnimationLayer(), if any.
void ReleaseLayoutAnimationLayer(views::View* view) {
  if (view->GetProperty(kHoldsLayoutAnimationLayer)) {
    view->ClearProperty(kHoldsLayoutAnimationLayer);
    ReleaseViewLayer(view);
  }
}

// `view`'s layer if a layout animation holds it, else null. Opacity is only
// written to such layers so another holder's fade (e.g. a focus transition)
// is not overwritten when `view` moves or snaps.
ui::Layer* GetLayoutAnimationLayer(views::View* view) {
  return view->GetProperty(kHoldsLayoutAnimationLayer) ? view->layer()
                                                       : nullptr;
}

TabCollectionAnimatingLayoutManager* GetParentAnimatingLayoutManager(
    const views::View* view) {
  if (!view || !view->parent() ||
      !view->parent()->GetProperty(kHasAnimatingLayoutManagerKey)) {
    return nullptr;
  }
  return static_cast<TabCollectionAnimatingLayoutManager*>(
      view->parent()->GetLayoutManager());
}

TabCollectionAnimatingLayoutManager* GetTopLevelAnimatingLayoutManager(
    TabCollectionAnimatingLayoutManager* manager) {
  while (auto* parent_layout_manager =
             GetParentAnimatingLayoutManager(manager->host_view())) {
    manager = parent_layout_manager;
  }
  return manager;
}

const views::View* GetTopLevelAnimatingHostView(const views::View* host) {
  while (const auto* parent_layout_manager =
             GetParentAnimatingLayoutManager(host)) {
    host = parent_layout_manager->host_view();
  }
  return host;
}

gfx::Rect ConvertScreenRectToTopHostLogical(const views::View* view,
                                            const gfx::Rect& bounds_in_screen) {
  const views::View* top_host = GetTopLevelAnimatingHostView(view);
  return top_host->GetMirroredRect(
      views::View::ConvertRectFromScreen(top_host, bounds_in_screen));
}

void RemoveViewFromChildLayouts(
    const views::View* view,
    views::ProposedLayout::ChildLayoutList& child_layouts) {
  auto to_erase = std::ranges::remove_if(
      child_layouts, [view](const views::ChildLayout& layout) {
        return layout.child_view == view;
      });
  child_layouts.erase(to_erase.begin(), to_erase.end());
}

void SortChildLayoutsByMidpointX(
    views::ProposedLayout::ChildLayoutList& child_layouts) {
  std::stable_sort(
      child_layouts.begin(), child_layouts.end(),
      [](const views::ChildLayout& lhs, const views::ChildLayout& rhs) {
        const int lhs_midpoint = lhs.bounds.x() + lhs.bounds.width() / 2;
        const int rhs_midpoint = rhs.bounds.x() + rhs.bounds.width() / 2;
        return lhs_midpoint < rhs_midpoint;
      });
}

}  // namespace

TabCollectionAnimatingLayoutManager::SourceLayoutInfo::SourceLayoutInfo() =
    default;
TabCollectionAnimatingLayoutManager::SourceLayoutInfo::~SourceLayoutInfo() =
    default;

bool TabCollectionAnimatingLayoutManager::Delegate::
    ShouldAnimateOpacityForAddAndRemove(const views::View& child_view) const {
  return false;
}

void TabCollectionAnimatingLayoutManager::Delegate::OnAnimationEnded() {}

TabCollectionAnimatingLayoutManager::AnimationCoordinator::AnimationCoordinator(
    views::View& view)
    : views::AnimationDelegateViews(&view) {
  animation_.SetSlideDuration(
      gfx::Animation::RichAnimationDuration(base::Milliseconds(200)));
  animation_.SetTweenType(gfx::Tween::EASE_IN_OUT);
}

TabCollectionAnimatingLayoutManager::AnimationCoordinator::
    ~AnimationCoordinator() = default;

void TabCollectionAnimatingLayoutManager::AnimationCoordinator::RegisterManager(
    TabCollectionAnimatingLayoutManager* manager) {
  if (!std::ranges::contains(managers_, manager)) {
    managers_.push_back(manager);
  }
}

void TabCollectionAnimatingLayoutManager::AnimationCoordinator::
    UnregisterManager(TabCollectionAnimatingLayoutManager* manager) {
  const bool was_animating = manager->is_animating_;
  manager->is_animating_ = false;
  std::erase(managers_, manager);
  if (was_animating && !HasAnimatingManagers()) {
    animation_.Reset(1.0);
    starting_offset_ = 0.0;
    current_offset_ = 1.0;
    NotifyAnimationStateChanged(false);
  }
}

void TabCollectionAnimatingLayoutManager::AnimationCoordinator::
    StartOrUpdateAnimation(
        TabCollectionAnimatingLayoutManager* requesting_manager) {
  // If we haven't actually rendered a frame yet since the shared animation
  // started or retargeted in this UI turn, synchronize `requesting_manager`
  // with the current turn's `starting_offset_`.
  if (animation_.is_animating() && current_offset_ == starting_offset_) {
    if (!requesting_manager->is_animating_) {
      requesting_manager->SetStartingLayoutToCurrent();
      requesting_manager->is_animating_ = true;
    }
    return;
  }

  constexpr double kResetAnimationThreshold = 0.8;
  if (!HasAnimatingManagers() || current_offset_ > kResetAnimationThreshold) {
    // Either no managers are currently animating, or we are far enough along
    // that we should start a "fresh" animation from 0% to avoid awkward
    // slow-downs at the end of the curve. Re-baseline all active managers to
    // 0.0 so they continue smoothly along the reset curve.
    starting_offset_ = 0.0;
    current_offset_ = 0.0;
    requesting_manager->is_animating_ = true;
    for (TabCollectionAnimatingLayoutManager* manager : managers_) {
      if (manager->is_animating_) {
        manager->SetStartingLayoutToCurrent();
      }
    }
    animation_.Reset(0.0);
    animation_.SetSlideDuration(
        gfx::Animation::RichAnimationDuration(base::Milliseconds(200)));
    // Notify before `Show()`: under reduced motion `Show()` ends synchronously
    // and notifies `false`, so notifying after would leave
    // `last_notified_animating_state_` stuck at `true`.
    NotifyAnimationStateChanged(true);
    animation_.Show();
  } else {
    // We are still early in the animation. Simply update the starting offset
    // and re-baseline all active managers to `current_offset_`. The animation
    // remains running and we calculate a new slope in `GetCurrentProgress()`.
    starting_offset_ = current_offset_;
    requesting_manager->is_animating_ = true;
    for (TabCollectionAnimatingLayoutManager* manager : managers_) {
      if (manager->is_animating_) {
        manager->SetStartingLayoutToCurrent();
      }
    }
    if (!animation_.is_animating()) {
      // Notify before `Show()` for the same reduced-motion ordering reason.
      NotifyAnimationStateChanged(true);
      animation_.Show();
    }
  }
}

void TabCollectionAnimatingLayoutManager::AnimationCoordinator::StopAnimation(
    TabCollectionAnimatingLayoutManager* manager) {
  if (!manager->is_animating_) {
    return;
  }
  manager->is_animating_ = false;
  if (!HasAnimatingManagers()) {
    animation_.Reset(1.0);
    starting_offset_ = 0.0;
    current_offset_ = 1.0;
  }
  manager->OnAnimationEnded();
  if (!HasAnimatingManagers()) {
    NotifyAnimationStateChanged(false);
  }
}

void TabCollectionAnimatingLayoutManager::AnimationCoordinator::
    StopAllAnimationsForTesting() {
  animation_.Reset(1.0);
  AnimationEnded(nullptr);
}

void TabCollectionAnimatingLayoutManager::AnimationCoordinator::
    CancelAllAnimations() {
  animation_.Reset(1.0);
  starting_offset_ = 0.0;
  current_offset_ = 1.0;

  // Snapshot `managers_` because removing pending-delete views below can
  // destroy nested managers and mutate `managers_`.
  absl::InlinedVector<TabCollectionAnimatingLayoutManager*, 8> manager_snapshot(
      managers_.begin(), managers_.end());
  // Suppress target recalculations on every manager before ending animations
  // or removing views so callbacks cannot trigger cascading work.
  for (TabCollectionAnimatingLayoutManager* manager : manager_snapshot) {
    manager->suppress_recalculate_target_ = true;
  }

  for (TabCollectionAnimatingLayoutManager* manager : manager_snapshot) {
    if (!std::ranges::contains(managers_, manager)) {
      continue;
    }
    const bool was_animating = std::exchange(manager->is_animating_, false);
    manager->ClearLayoutCaches();
    if (!manager->host_view()) {
      continue;
    }
    // Clear metadata and notify delegates even when stopping mid-animation so
    // layers are released and collapsed groups hide their children if close-all
    // is canceled.
    manager->ClearViewAnimationMetadata();
    if (was_animating) {
      manager->delegate_->OnAnimationEnded();
    }
    if (!std::ranges::contains(managers_, manager) || !manager->host_view()) {
      continue;
    }
    manager->RemoveNonAnimatingPendingDeleteViews();
  }

  for (TabCollectionAnimatingLayoutManager* manager : manager_snapshot) {
    if (std::ranges::contains(managers_, manager)) {
      manager->suppress_recalculate_target_ = false;
    }
  }

  NotifyAnimationStateChanged(false);
}

void TabCollectionAnimatingLayoutManager::AnimationCoordinator::
    InvalidateAllManagers() {
  absl::InlinedVector<TabCollectionAnimatingLayoutManager*, 8> manager_snapshot(
      managers_.begin(), managers_.end());
  // Suppress target recalculations on all managers while invalidating nested
  // managers so their `needs_layout_` flags and layout caches are cleared
  // without triggering redundant target recalculations via parent invalidation.
  for (TabCollectionAnimatingLayoutManager* manager : manager_snapshot) {
    manager->suppress_recalculate_target_ = true;
  }

  for (TabCollectionAnimatingLayoutManager* manager : manager_snapshot) {
    if (!std::ranges::contains(managers_, manager) || !manager->host_view()) {
      continue;
    }
    if (GetTopLevelAnimatingLayoutManager(manager) != manager) {
      manager->InvalidateHost(/*mark_layouts_changed=*/true);
    }
  }

  for (TabCollectionAnimatingLayoutManager* manager : manager_snapshot) {
    if (std::ranges::contains(managers_, manager)) {
      manager->suppress_recalculate_target_ = false;
    }
  }

  for (TabCollectionAnimatingLayoutManager* manager : manager_snapshot) {
    if (!std::ranges::contains(managers_, manager) || !manager->host_view()) {
      continue;
    }
    if (GetTopLevelAnimatingLayoutManager(manager) == manager) {
      manager->InvalidateHost(/*mark_layouts_changed=*/true);
    }
  }
}

base::CallbackListSubscription TabCollectionAnimatingLayoutManager::
    AnimationCoordinator::RegisterOnAnimationStateChangedCallback(
        AnimationStateChangedCallback callback) {
  return on_animation_state_changed_callbacks_.Add(std::move(callback));
}

double
TabCollectionAnimatingLayoutManager::AnimationCoordinator::GetCurrentProgress()
    const {
  double denominator = 1.0 - starting_offset_;
  double percent = (current_offset_ - starting_offset_) / denominator;
  return std::clamp(percent, 0.0, 1.0);
}

void TabCollectionAnimatingLayoutManager::AnimationCoordinator::
    AnimationProgressed(const gfx::Animation* animation) {
  if (current_offset_ == animation->GetCurrentValue()) {
    return;
  }
  current_offset_ = animation->GetCurrentValue();
  for (TabCollectionAnimatingLayoutManager* manager : managers_) {
    if (manager->is_animating_) {
      manager->OnAnimationProgressed();
    }
  }
}

void TabCollectionAnimatingLayoutManager::AnimationCoordinator::AnimationEnded(
    const gfx::Animation* animation) {
  current_offset_ = 1.0;
  starting_offset_ = 0.0;
  absl::InlinedVector<TabCollectionAnimatingLayoutManager*, 8>
      animating_managers;
  for (TabCollectionAnimatingLayoutManager* manager : managers_) {
    if (manager->is_animating_) {
      manager->is_animating_ = false;
      animating_managers.push_back(manager);
    }
  }
  for (TabCollectionAnimatingLayoutManager* manager : animating_managers) {
    if (std::ranges::contains(managers_, manager)) {
      manager->OnAnimationEnded();
    }
  }
  if (!HasAnimatingManagers()) {
    NotifyAnimationStateChanged(false);
  }
}

bool TabCollectionAnimatingLayoutManager::AnimationCoordinator::
    HasAnimatingManagers() const {
  return std::ranges::any_of(
      managers_, &TabCollectionAnimatingLayoutManager::is_animating);
}

void TabCollectionAnimatingLayoutManager::AnimationCoordinator::
    NotifyAnimationStateChanged(bool is_animating) {
  if (last_notified_animating_state_ == is_animating) {
    return;
  }
  last_notified_animating_state_ = is_animating;
  on_animation_state_changed_callbacks_.Notify(is_animating);
}

TabCollectionAnimatingLayoutManager::TabCollectionAnimatingLayoutManager(
    std::unique_ptr<LayoutManagerBase> target_layout_manager,
    Delegate& delegate,
    Controller& controller,
    AnimationCoordinator& animation_coordinator,
    AnimationAxis animation_axis,
    bool animate_host_size)
    : target_layout_manager_(
          CHECK_DEREF(AddOwnedLayout(std::move(target_layout_manager)))),
      controller_(controller),
      animation_coordinator_(animation_coordinator),
      delegate_(delegate),
      animation_axis_(animation_axis),
      animate_host_size_(animate_host_size) {
  animation_coordinator_->RegisterManager(this);
}

TabCollectionAnimatingLayoutManager::~TabCollectionAnimatingLayoutManager() {
  animation_coordinator_->UnregisterManager(this);
}

bool TabCollectionAnimatingLayoutManager::OnViewAdded(views::View* host,
                                                      views::View* view) {
  // Do not attempt to animate opacity for views with explicit animation start
  // bounds (e.g. reparented views) or while layout is suppressed.
  if (!controller_->ShouldSuppressLayout() &&
      !view->GetProperty(kAnimationStartBounds) &&
      !controller_->IsViewDragging(*view) &&
      delegate_->ShouldAnimateOpacityForAddAndRemove(*view)) {
    // Added views should animate opacity from invisible to fully opaque.
    AcquireLayoutAnimationLayer(view);
    view->layer()->SetOpacity(0.0f);
  }
  return LayoutManagerBase::OnViewAdded(host, view);
}

bool TabCollectionAnimatingLayoutManager::OnViewRemoved(views::View* host,
                                                        views::View* view) {
  ClearViewAnimationMetadataForView(view);
  // Prune removed views immediately from cached layouts, lookup maps, and
  // horizontal X-offset caches so reparented or destroyed views cannot dangle
  // before the next layout pass.
  start_view_layout_map_.erase(view);
  target_view_layout_map_.erase(view);
  RemoveViewFromChildLayouts(view, starting_layout_.child_layouts);
  RemoveViewFromChildLayouts(view, target_layout_.child_layouts);
  RemoveViewFromChildLayouts(view, current_layout_.child_layouts);
  if (animation_axis_ == AnimationAxis::kHorizontal) {
    adding_views_start_x_ = std::nullopt;
    closing_views_target_x_ = std::nullopt;
  }
  return LayoutManagerBase::OnViewRemoved(host, view);
}

gfx::Size TabCollectionAnimatingLayoutManager::GetPreferredSize(
    const views::View* host) const {
  // While animating have preferred size reflect the actual computed content
  // size of the current layout along the animation axis. Do so to ensure
  // animations are not clipped when animating-out a view at the edge of the
  // scroll view - and to ensure adjacent children in parent views sit flush
  // with this view while animating if they do not employ their own animating
  // layout manager.
  gfx::Size target_preferred_size =
      target_layout_manager_->GetPreferredSize(host);
  if (animate_host_size_ && is_animating_ && !controller_->IsDragging()) {
    if (IsVerticalOrWrappingVertically()) {
      target_preferred_size.set_height(current_layout_content_size_);
    } else {
      target_preferred_size.set_width(current_layout_content_size_);
    }
  }
  return target_preferred_size;
}

gfx::Size TabCollectionAnimatingLayoutManager::GetPreferredSize(
    const views::View* host,
    const views::SizeBounds& available_size) const {
  // While animating have preferred size reflect the actual computed content
  // size of the current layout along the animation axis. Do so to ensure
  // animations are not clipped when animating-out a view at the edge of the
  // scroll view - and to ensure adjacent children in parent views sit flush
  // with this view while animating if they do not employ their own animating
  // layout manager.
  gfx::Size target_preferred_size =
      target_layout_manager_->GetPreferredSize(host, available_size);
  if (animate_host_size_ && is_animating_ && !controller_->IsDragging()) {
    if (IsVerticalOrWrappingVertically()) {
      target_preferred_size.set_height(current_layout_content_size_);
    } else {
      target_preferred_size.set_width(current_layout_content_size_);
    }
  }
  return target_preferred_size;
}

gfx::Size TabCollectionAnimatingLayoutManager::GetTargetPreferredSize() const {
  return target_layout_manager_->GetPreferredSize(host_view());
}

// static
bool TabCollectionAnimatingLayoutManager::IsViewAnimating(views::View* view) {
  return view && view->GetProperty(kHasAnimatingLayoutManagerKey) &&
         static_cast<TabCollectionAnimatingLayoutManager*>(
             view->GetLayoutManager())
             ->is_animating();
}

// static
void TabCollectionAnimatingLayoutManager::HoldLayerWhileParentAnimates(
    views::View* view) {
  if (IsViewAnimating(view->parent())) {
    AcquireLayoutAnimationLayer(view);
  }
}

// static
void TabCollectionAnimatingLayoutManager::ReleaseAnimationLayer(
    views::View* view) {
  if (ui::Layer* const layer = GetLayoutAnimationLayer(view)) {
    // Restore full opacity before releasing; another holder may keep the layer
    // alive.
    layer->SetOpacity(1.0f);
  }
  ReleaseLayoutAnimationLayer(view);
}

gfx::Size TabCollectionAnimatingLayoutManager::GetMinimumSize(
    const views::View* host) const {
  return target_layout_manager_->GetMinimumSize(host);
}

int TabCollectionAnimatingLayoutManager::GetPreferredHeightForWidth(
    const views::View* host,
    int width) const {
  return target_layout_manager_->GetPreferredHeightForWidth(host, width);
}

void TabCollectionAnimatingLayoutManager::OnLayoutChanged() {
  LayoutManagerBase::OnLayoutChanged();
  if (suppress_recalculate_target_ || controller_->ShouldSuppressLayout() ||
      GetTopLevelAnimatingLayoutManager(this) != this) {
    // `View::InvalidateLayout()` always bubbles up to `parent()`, whose own
    // `OnLayoutChanged()` will trigger the single top-down
    // `PropagateRecalculateTarget()` pass once ancestor caches are cleared.
    return;
  }
  // If a new layout target was computed ensure we recalculate and update the
  // current layout to ensure layout metadata is available for preferred size
  // calculations. Running this once to compute metadata is more efficient than
  // having preferred size methods interpolating layout on each function call.
  PropagateRecalculateTarget();
}

void TabCollectionAnimatingLayoutManager::OnAnimationProgressed() {
  // Pre-calculate the interpolated `current_layout_` and content height for
  // this frame so that `GetPreferredSize()` returns the correct bounds during
  // animation when queried by the parent.
  UpdateCurrentLayout();
  InvalidateHostForAnimation();
}

void TabCollectionAnimatingLayoutManager::OnAnimationEnded() {
  InvalidateHostForAnimation();

  // Clear any View-specific metadata and state no longer needed once the most
  // recent animation has finished.
  ClearViewAnimationMetadata();
  delegate_->OnAnimationEnded();
}

void TabCollectionAnimatingLayoutManager::InvalidateHostForAnimation() {
  // Do not invalidate target layouts on ancestor animating containers as the
  // animation progresses or ends; only the animating layout manager requires
  // invalidation.
  base::AutoReset<bool> suppress(
      &GetTopLevelAnimatingLayoutManager(this)->suppress_recalculate_target_,
      true);
  InvalidateHost(/*mark_layouts_changed=*/false);
}

// static.
void TabCollectionAnimatingLayoutManager::SetSourceLayoutInfo(
    views::View* view_to_reparent,
    std::unique_ptr<SourceLayoutInfo> source_layout_info) {
  view_to_reparent->SetProperty(kSourceLayoutInfo,
                                std::move(source_layout_info));
}

// static
void TabCollectionAnimatingLayoutManager::MergeAnimationStartBounds(
    views::View* view,
    const gfx::Rect& start_bounds_in_screen) {
  auto* parent_layout_manager = GetParentAnimatingLayoutManager(view);
  if (!parent_layout_manager || !view->GetWidget() ||
      parent_layout_manager->controller_->ShouldSuppressLayout() ||
      parent_layout_manager->controller_->IsViewDragging(*view) ||
      start_bounds_in_screen.IsEmpty()) {
    return;
  }
  const gfx::Rect start_bounds_in_top_host = ConvertScreenRectToTopHostLogical(
      parent_layout_manager->host_view(), start_bounds_in_screen);
  if (gfx::Rect* existing_bounds = view->GetProperty(kAnimationStartBounds)) {
    existing_bounds->Union(start_bounds_in_top_host);
  } else {
    view->SetProperty(kAnimationStartBounds, start_bounds_in_top_host);
  }
  if (ui::Layer* const layer = GetLayoutAnimationLayer(view)) {
    // OnViewAdded() may have initialized a newly added view's opacity to 0
    // before explicit start bounds were merged; views with explicit start
    // bounds do not fade in during InterpolateLayout().
    layer->SetOpacity(1.0f);
  }
}

views::ProposedLayout
TabCollectionAnimatingLayoutManager::CalculateProposedLayout(
    const views::SizeBounds& size_bounds) const {
  // If we are animating, return the current interpolated state. Otherwise,
  // return the target state.
  return is_animating_ ? current_layout_ : target_layout_;
}

void TabCollectionAnimatingLayoutManager::LayoutImpl() {
  if (controller_->ShouldSuppressLayout()) {
    return;
  }
  // Recalculate the target layout if the available size bounds changed (e.g.
  // when the host or parent container is resized without invalidating layout),
  // or if the host (or an animating ancestor) started dragging mid-animation
  // and needs to snap to target immediately.
  if (GetAvailableHostSize() != last_target_size_bounds_ ||
      (is_animating_ && IsHostOrAnimatingAncestorDragging())) {
    RecalculateTarget();
  }

  if (is_animating_) {
    UpdateCurrentLayout();
    ApplyLayout(current_layout_);
  } else {
    // Ensure we are snapped to target.
    current_layout_ = target_layout_;
    SetStartingLayout(target_layout_);
    ApplyLayout(target_layout_);
    RemoveNonAnimatingPendingDeleteViews();
    ClearViewAnimationMetadata();
  }
}

void TabCollectionAnimatingLayoutManager::OnInstalled(views::View* host) {
  LayoutManagerBase::OnInstalled(host);
  host->SetProperty(kHasAnimatingLayoutManagerKey, true);
  if (controller_->ShouldSuppressLayout()) {
    return;
  }
  RecalculateTarget();
}

void TabCollectionAnimatingLayoutManager::SetStartingLayout(
    const views::ProposedLayout& starting_layout) {
  if (&starting_layout_ != &starting_layout) {
    starting_layout_ = starting_layout;
  }
  // Drop views no longer included in layout (including views currently being
  // removed during `ViewRemoved()`, which are still momentarily in
  // `host_view()->children()`) so both the layout and lookup map stay valid.
  auto to_erase = std::ranges::remove_if(
      starting_layout_.child_layouts, [this](const auto& layout) {
        return !IsChildIncludedInLayout(layout.child_view.get(),
                                        /*include_hidden=*/true);
      });
  starting_layout_.child_layouts.erase(to_erase.begin(), to_erase.end());

  // Map view pointers to their starting layouts.
  std::vector<ChildViewLayoutMap::value_type> start_bounds_pairs;
  start_bounds_pairs.reserve(starting_layout_.child_layouts.size());
  for (const views::ChildLayout& layout : starting_layout_.child_layouts) {
    start_bounds_pairs.emplace_back(layout.child_view.get(), layout);
  }
  start_view_layout_map_ = ChildViewLayoutMap(std::move(start_bounds_pairs));

  if (animation_axis_ == AnimationAxis::kHorizontal) {
    adding_views_start_x_ = std::nullopt;
    closing_views_target_x_ = std::nullopt;
  }
}

void TabCollectionAnimatingLayoutManager::SetTargetLayout(
    const views::ProposedLayout& target_layout) {
  if (&target_layout_ != &target_layout) {
    target_layout_ = target_layout;
  }
  // Drop views no longer included in layout (including views currently being
  // removed during `ViewRemoved()`, which are still momentarily in
  // `host_view()->children()`) so both the layout and lookup map stay valid.
  auto to_erase = std::ranges::remove_if(
      target_layout_.child_layouts, [this](const auto& layout) {
        return !IsChildIncludedInLayout(layout.child_view.get(),
                                        /*include_hidden=*/true);
      });
  target_layout_.child_layouts.erase(to_erase.begin(), to_erase.end());

  // Map view pointers to their target layouts.
  std::vector<ChildViewLayoutMap::value_type> target_bounds_pairs;
  target_bounds_pairs.reserve(target_layout_.child_layouts.size());
  for (const views::ChildLayout& layout : target_layout_.child_layouts) {
    target_bounds_pairs.emplace_back(layout.child_view.get(), layout);
  }
  target_view_layout_map_ = ChildViewLayoutMap(std::move(target_bounds_pairs));

  if (animation_axis_ == AnimationAxis::kHorizontal) {
    adding_views_start_x_ = std::nullopt;
    closing_views_target_x_ = std::nullopt;
  }
}

void TabCollectionAnimatingLayoutManager::SetStartingLayoutToCurrent() {
  if (animation_axis_ == AnimationAxis::kHorizontal) {
    // `CalculateClosingViewsTargetX()` assumes the child layouts of
    // starting_layout_ are sorted. Typically starting_layout_ is set from
    // GetProposedLayout which is in model order, however current_layout_ is an
    // interpolated layout based on the order of `host_view()->children()`. Sort
    // the child layouts of `current_layout_` based on their x-position.
    SortChildLayoutsByMidpointX(current_layout_.child_layouts);
  }
  SetStartingLayout(current_layout_);
}

void TabCollectionAnimatingLayoutManager::UpdateCurrentLayout() {
  const double percent =
      is_animating_ ? animation_coordinator_->GetCurrentProgress() : 1.0;
  current_layout_ = InterpolateLayout(percent);
}

views::SizeBounds TabCollectionAnimatingLayoutManager::GetAvailableHostSize()
    const {
  if (!host_view()) {
    return views::SizeBounds();
  }

  // Calculate the target layout with unbounded height for vertical or
  // horizontal-wrapping-vertically axes, or bounded by available parent width
  // for horizontal axis, to support dynamic tab shrinking and scrolling.
  if (IsVerticalOrWrappingVertically()) {
    if (const auto* parent_layout_manager =
            GetParentAnimatingLayoutManager(host_view())) {
      if (auto it =
              parent_layout_manager->target_view_layout_map_.find(host_view());
          it != parent_layout_manager->target_view_layout_map_.end() &&
          it->second.bounds.width() > 0) {
        return views::SizeBounds(it->second.bounds.width(), {});
      }
    }
    return views::SizeBounds(std::max(host_view()->width(), 0), {});
  }

  // For horizontal layouts, top-level containers in a ScrollView calculate
  // target layouts using the available space allocated to the scroll view so
  // tabs can expand to their preferred width rather than being constrained to
  // the host's mid-animation width. Nested animating containers (e.g. tab
  // groups) use their target bounds in the parent container. Other containers
  // that do not animate their own host width fall back to their host view
  // width.
  views::SizeBound available_width;
  if (const auto* parent_layout_manager =
          GetParentAnimatingLayoutManager(host_view())) {
    if (auto it =
            parent_layout_manager->target_view_layout_map_.find(host_view());
        it != parent_layout_manager->target_view_layout_map_.end() &&
        it->second.bounds.width() > 0) {
      available_width = views::SizeBound(it->second.bounds.width());
    }
  } else if (const auto* scroll_view =
                 views::ScrollView::GetScrollViewForContents(
                     const_cast<views::View*>(host_view()))) {
    if (scroll_view->parent()) {
      const views::SizeBounds available_size =
          scroll_view->parent()->GetAvailableSize(scroll_view);
      if (available_size.width().is_bounded() &&
          available_size.width().value() > 0) {
        available_width = available_size.width();
      }
    }
    if (!available_width.is_bounded()) {
      const int viewport_width = scroll_view->GetVisibleRect().width();
      if (viewport_width > 0) {
        available_width = views::SizeBound(viewport_width);
      } else if (scroll_view->width() > 0) {
        available_width = views::SizeBound(scroll_view->width());
      }
    }
  } else if (!animate_host_size_ && host_view()->width() > 0) {
    available_width = views::SizeBound(host_view()->width());
  }
  return views::SizeBounds(available_width, std::max(host_view()->height(), 0));
}

void TabCollectionAnimatingLayoutManager::PropagateRecalculateTarget() {
  if (!host_view()) {
    return;
  }
  if (RecalculateTarget()) {
    UpdateCurrentLayout();
  }
  for (views::View* child : host_view()->children()) {
    if (IsChildIncludedInLayout(child, /*include_hidden=*/true) &&
        child->GetProperty(kHasAnimatingLayoutManagerKey)) {
      static_cast<TabCollectionAnimatingLayoutManager*>(
          child->GetLayoutManager())
          ->PropagateRecalculateTarget();
    }
  }
}

bool TabCollectionAnimatingLayoutManager::RecalculateTarget() {
  if (!host_view()) {
    return false;
  }

  const views::SizeBounds size_bounds = GetAvailableHostSize();
  last_target_size_bounds_ = size_bounds;
  views::ProposedLayout new_target =
      target_layout_manager_->GetProposedLayout(size_bounds, PassKey());

  const bool is_host_dragging = IsHostOrAnimatingAncestorDragging();

  // If the layout hasn't changed, we are done unless this container (or an
  // animating ancestor) is being dragged while an animation is in progress, in
  // which case fall through to snap immediately to target.
  if (new_target == target_layout_ && !(is_animating_ && is_host_dragging)) {
    return false;
  }

  controller_->InvalidateHoverState();

  const int current_cross_axis = IsVerticalOrWrappingVertically()
                                     ? current_layout_.host_size.width()
                                     : current_layout_.host_size.height();
  const int target_cross_axis = IsVerticalOrWrappingVertically()
                                    ? new_target.host_size.width()
                                    : new_target.host_size.height();
  const auto* parent_layout_manager =
      GetParentAnimatingLayoutManager(host_view());
  const bool is_existing_or_seeded_in_parent =
      parent_layout_manager &&
      (parent_layout_manager->start_view_layout_map_.contains(host_view()) ||
       host_view()->GetProperty(kAnimationStartBounds) != nullptr);
  // Snap on cross-axis changes (top-level resizes or initial layout of a newly
  // attached container whose unattached layout may still have non-zero padding
  // width), except when a nested container already existed in the parent's
  // starting layout or was seeded with explicit animation start bounds and is
  // resizing within an animating parent (e.g. a vertical split tab reflowing
  // inside an animating pinned grid or moving into/out of a group).
  const bool cross_axis_changed =
      current_cross_axis != target_cross_axis &&
      !(is_existing_or_seeded_in_parent &&
        parent_layout_manager->is_animating_ && current_cross_axis > 0);
  const bool started_in_current_turn =
      is_animating_ && animation_coordinator_->current_offset() ==
                           animation_coordinator_->starting_offset();
  // Snap immediately if this host view (or an animating ancestor) is being
  // dragged so dragged containers (e.g. collapsed tab groups or split tabs
  // attached across windows) immediately lay out at their target bounds while
  // `ShouldAnimateLayout()` remains true for non-dragged sibling views.
  if ((!controller_->ShouldAnimateLayout() && !started_in_current_turn) ||
      is_host_dragging || cross_axis_changed) {
    current_layout_ = new_target;
    SetStartingLayout(new_target);
    SetTargetLayout(new_target);
    animation_coordinator_->StopAnimation(this);
    return true;
  }

  SetTargetLayout(new_target);
  animation_coordinator_->StartOrUpdateAnimation(this);
  return true;
}

void TabCollectionAnimatingLayoutManager::SnapViewsToTargetLayout(
    const std::vector<const views::View*>& views_to_snap) {
  InvalidateHost(/*mark_layouts_changed=*/true);
  for (const auto* view : views_to_snap) {
    const auto* target_child_layout = target_layout_.GetLayoutFor(view);
    if (!target_child_layout) {
      continue;
    }
    auto* starting_child_layout = starting_layout_.GetLayoutFor(view);
    if (starting_child_layout) {
      starting_child_layout->bounds = target_child_layout->bounds;
    } else {
      starting_layout_.child_layouts.push_back(*target_child_layout);
    }
  }
  if (!views_to_snap.empty() && animation_axis_ == AnimationAxis::kHorizontal) {
    SortChildLayoutsByMidpointX(starting_layout_.child_layouts);
  }
  SetStartingLayout(starting_layout_);
  SetTargetLayout(target_layout_);
  UpdateCurrentLayout();
}

void TabCollectionAnimatingLayoutManager::AnimateAndDestroyChildView(
    views::View* child_view) {
  CHECK(std::ranges::contains(host_view()->children(), child_view),
        base::NotFatalUntil::M162);
  if (controller_->ShouldSuppressLayout()) {
    host_view()->RemoveChildViewT(child_view);
    return;
  }
  child_view->SetCanProcessEventsWithinSubtree(false);
  child_view->SetFocusBehavior(views::View::FocusBehavior::NEVER);
  child_view->SetProperty(kPendingDeletion, true);

  if (delegate_->ShouldAnimateOpacityForAddAndRemove(*child_view)) {
    // Removed views should animate opacity from fully opaque to invisible.
    AcquireLayoutAnimationLayer(child_view);
    child_view->layer()->SetOpacity(1.0f);
  }

  InvalidateHost(/*mark_layouts_changed=*/true);
}

void TabCollectionAnimatingLayoutManager::AnimateAndReparentView(
    std::unique_ptr<views::View> view_to_reparent,
    const gfx::Rect& previous_bounds_in_screen) {
  if (previous_bounds_in_screen.IsEmpty()) {
    host_view()->AddChildView(std::move(view_to_reparent));
    return;
  }
  AnimateAndAddViewFromBounds(std::move(view_to_reparent),
                              previous_bounds_in_screen);
}

void TabCollectionAnimatingLayoutManager::AnimateAndAddViewFromBounds(
    std::unique_ptr<views::View> view_to_add,
    const gfx::Rect& start_bounds_in_screen) {
  // Ensure `kAnimationStartBounds` metadata is set before adding `view_to_add`
  // so view-added lifecycle hooks have the necessary information to determine
  // whether the view has explicit starting bounds or should animate in from
  // default empty bounds. Skip layer allocation and bounds conversion while
  // layout is suppressed (e.g. split tabs unsplitting during close-all).
  const bool should_animate_from_bounds =
      !controller_->ShouldSuppressLayout() &&
      !controller_->IsViewDragging(*view_to_add);
  if (should_animate_from_bounds) {
    AcquireLayoutAnimationLayer(view_to_add.get());
    view_to_add->SetProperty(
        kAnimationStartBounds,
        ConvertScreenRectToTopHostLogical(host_view(), start_bounds_in_screen));
  }
  views::View* const added_view =
      host_view()->AddChildView(std::move(view_to_add));
  if (should_animate_from_bounds) {
    // Keep the view's bounds aligned with its starting screen position so a
    // subsequent reparent in the same layout turn (e.g. moving a tab into a
    // group and then into a split) reads accurate screen bounds, while keeping
    // any synchronous layout in-tree.
    added_view->SetBoundsRect(
        host_view()->GetMirroredRect(views::View::ConvertRectFromScreen(
            host_view(), start_bounds_in_screen)));
  }
}

gfx::Rect TabCollectionAnimatingLayoutManager::HostAnimationOffsets::
    InterpolateChildBounds(double value,
                           const gfx::Rect& start_bounds,
                           const gfx::Rect& target_bounds) const {
  return gfx::Tween::RectValueBetween(value, start_bounds + start,
                                      target_bounds + target) -
         current;
}

gfx::Rect TabCollectionAnimatingLayoutManager::GetChildStartBounds(
    const views::View* child_view,
    const gfx::Rect& target_bounds,
    const HostAnimationOffsets& host_offsets) const {
  if (!is_animating_ || controller_->IsViewDragging(*child_view)) {
    return target_bounds;
  }
  if (auto start_it = start_view_layout_map_.find(child_view);
      start_it != start_view_layout_map_.end()) {
    return start_it->second.bounds;
  }
  if (const gfx::Rect* animation_start_bounds =
          child_view->GetProperty(kAnimationStartBounds)) {
    return *animation_start_bounds - host_offsets.start;
  }
  gfx::Rect initial_bounds = target_bounds;
  if (animation_axis_ == AnimationAxis::kVertical) {
    initial_bounds.set_height(0);
  } else {
    initial_bounds.set_width(0);
  }
  if (animation_axis_ == AnimationAxis::kHorizontal) {
    CalculateAddingViewsStartX();
    if (auto it = adding_views_start_x_->find(child_view);
        it != adding_views_start_x_->end()) {
      initial_bounds.set_x(it->second);
    }
  }
  return initial_bounds;
}

TabCollectionAnimatingLayoutManager::HostAnimationOffsets
TabCollectionAnimatingLayoutManager::GetHostAnimationOffsets(
    double value) const {
  const auto* parent_layout_manager =
      GetParentAnimatingLayoutManager(host_view());
  if (!parent_layout_manager) {
    return {};
  }
  const HostAnimationOffsets parent_offsets =
      parent_layout_manager->GetHostAnimationOffsets(value);
  auto target_it =
      parent_layout_manager->target_view_layout_map_.find(host_view());
  const gfx::Rect target_bounds =
      target_it != parent_layout_manager->target_view_layout_map_.end()
          ? target_it->second.bounds
          : host_view()->bounds();
  const gfx::Rect start_bounds =
      target_it != parent_layout_manager->target_view_layout_map_.end()
          ? parent_layout_manager->GetChildStartBounds(
                host_view(), target_bounds, parent_offsets)
          : target_bounds;
  const gfx::Vector2d start =
      parent_offsets.start + start_bounds.OffsetFromOrigin();
  const gfx::Vector2d target =
      parent_offsets.target + target_bounds.OffsetFromOrigin();
  return {
      .start = start,
      .target = target,
      .current = gfx::Vector2d(
          gfx::Tween::LinearIntValueBetween(value, start.x(), target.x()),
          gfx::Tween::LinearIntValueBetween(value, start.y(), target.y())),
  };
}

views::ProposedLayout TabCollectionAnimatingLayoutManager::InterpolateLayout(
    double value) const {
  views::ProposedLayout result;

  // Assume the host size snaps to its target size for the duration of the
  // animation.
  result.host_size = target_layout_.host_size;

  // Update the previously computed total content size. Initialize it to the
  // interpolated host size along the animation axis to prevent the layout from
  // shrinking momentarily when tabs are swapping positions (e.g., reordering
  // tabs).
  if (IsVerticalOrWrappingVertically()) {
    current_layout_content_size_ =
        gfx::Tween::IntValueBetween(value, starting_layout_.host_size.height(),
                                    target_layout_.host_size.height());
  } else {
    current_layout_content_size_ =
        gfx::Tween::IntValueBetween(value, starting_layout_.host_size.width(),
                                    target_layout_.host_size.width());
  }

  auto get_animation_axis_end = [this](const gfx::Rect& bounds) {
    return IsVerticalOrWrappingVertically() ? bounds.bottom() : bounds.right();
  };

  if (animation_axis_ == AnimationAxis::kHorizontal) {
    CalculateAddingViewsStartX();
    CalculateClosingViewsTargetX();
  }

  const HostAnimationOffsets host_offsets = GetHostAnimationOffsets(value);

  for (views::View* child_view : host_view()->children()) {
    if (!IsChildIncludedInLayout(child_view, /*include_hidden=*/true)) {
      continue;
    }
    auto target_it = target_view_layout_map_.find(child_view);
    if (target_it != target_view_layout_map_.end()) {
      views::ChildLayout interpolated_child = target_it->second;

      const bool is_dragging = controller_->IsViewDragging(*child_view);
      const bool is_moved = start_view_layout_map_.contains(child_view);
      if (!is_dragging) {
        // Interpolate moved children from their starting layout and added
        // children from explicit starting bounds or empty bounds.
        interpolated_child.bounds = host_offsets.InterpolateChildBounds(
            value,
            GetChildStartBounds(child_view, target_it->second.bounds,
                                host_offsets),
            target_it->second.bounds);
      }
      if (ui::Layer* const layer = GetLayoutAnimationLayer(child_view)) {
        if (!is_dragging && !is_moved) {
          if (!child_view->GetProperty(kAnimationStartBounds)) {
            layer->SetOpacity(static_cast<float>(value));
          }
        } else if (layer->opacity() != 1.0f) {
          // Ensure dragging views and previously added views that are now
          // moved mid-animation snap to being opaque.
          layer->SetOpacity(1.0f);
        }
      }
      if (!interpolated_child.bounds.IsEmpty()) {
        current_layout_content_size_ =
            std::max(current_layout_content_size_,
                     get_animation_axis_end(interpolated_child.bounds));
      }
      result.child_layouts.push_back(interpolated_child);
      continue;
    }

    // Animate-out only pending delete views that were present in the previous
    // layout.
    auto start_it = start_view_layout_map_.find(child_view);
    if (start_it != start_view_layout_map_.end() &&
        child_view->GetProperty(kPendingDeletion)) {
      // Removed child.
      // Pending delete Views will remain in the Views hierarchy until they are
      // no longer needed for animation (i.e. they are no longer in
      // `starting_layout_`), at which point they will be removed by
      // `RemoveNonAnimatingPendingDeleteViews()`.
      views::ChildLayout interpolated_child = start_it->second;
      gfx::Rect target_bounds = start_it->second.bounds;
      if (animation_axis_ == AnimationAxis::kVertical) {
        target_bounds.set_height(0);
      } else {
        target_bounds.set_width(0);
      }
      if (animation_axis_ == AnimationAxis::kHorizontal) {
        if (auto it = closing_views_target_x_->find(child_view);
            it != closing_views_target_x_->end()) {
          target_bounds.set_x(it->second);
        }
      }
      interpolated_child.bounds = host_offsets.InterpolateChildBounds(
          value, start_it->second.bounds, target_bounds);
      if (ui::Layer* const layer = GetLayoutAnimationLayer(child_view)) {
        layer->SetOpacity(static_cast<float>(1.0 - value));
      }

      if (!interpolated_child.bounds.IsEmpty()) {
        current_layout_content_size_ =
            std::max(current_layout_content_size_,
                     get_animation_axis_end(interpolated_child.bounds));
      }
      result.child_layouts.push_back(interpolated_child);
      continue;
    }

    // Animate out any child views moved into `host_view()` with their
    // TabCollectioNode subsequently destroyed before a layout and animation has
    // had the chance to occur. In such cases where the child view's
    // TabCollectionNode is destroyed it will not appear in proposed layouts
    // (which are based on the current TabStripCollection model). This can occur
    // in compound model updates involving moving tabs into their parent
    // collection after which the tab and its source collection are destroyed.
    // Note: Guard against container views that update target layouts without
    // directly removing the view children from the view tree. This can happen
    // during teardown for e.g. where a container node is reset and animated
    // away before removing and/or animating out its children. The target layout
    // of the container in this case would have no view children since its
    // TabCollectionNode is destroyed, despite these views still being present
    // in the start layout.
    gfx::Rect* animation_start_bounds =
        child_view->GetProperty(kAnimationStartBounds);
    CHECK(!target_view_layout_map_.contains(child_view),
          base::NotFatalUntil::M162);
    if (animation_start_bounds &&
        !start_view_layout_map_.contains(child_view)) {
      const gfx::Rect start_bounds =
          *animation_start_bounds - host_offsets.start;
      const gfx::Rect target_bounds =
          GetReparentedClosingTargetBounds(child_view, start_bounds);

      views::ChildLayout interpolated_child;
      interpolated_child.visible = child_view->GetVisible();
      interpolated_child.child_view = child_view;
      interpolated_child.bounds = host_offsets.InterpolateChildBounds(
          value, start_bounds, target_bounds);

      if (!interpolated_child.bounds.IsEmpty()) {
        current_layout_content_size_ =
            std::max(current_layout_content_size_,
                     get_animation_axis_end(interpolated_child.bounds));
      }
      result.child_layouts.push_back(interpolated_child);
    }
  }

  return result;
}

gfx::Rect TabCollectionAnimatingLayoutManager::GetReparentedClosingTargetBounds(
    const views::View* child_view,
    const gfx::Rect& start_bounds) const {
  gfx::Rect target_bounds = start_bounds;
  SourceLayoutInfo* source_layout_info =
      child_view->GetProperty(kSourceLayoutInfo);
  if (!source_layout_info) {
    if (animation_axis_ == AnimationAxis::kVertical) {
      target_bounds.set_height(0);
    } else {
      target_bounds.set_width(0);
    }
    return target_bounds;
  }

  if (source_layout_info->animation_axis.value_or(animation_axis_) ==
      AnimationAxis::kVertical) {
    if (source_layout_info->animation_direction ==
        AnimationDirection::kStartToEnd) {
      target_bounds.set_y(start_bounds.bottom());
    }
    target_bounds.set_height(0);
    return target_bounds;
  }

  // Horizontal animate-out (e.g. closing a tab from a side-by-side split).
  // Anchor the closing tab to its surviving sibling's target bounds
  // (preserving tab overlap in horizontal strips) so it tracks the surviving
  // tab without overshooting into neighboring tabs when tabs resize or shift.
  const bool is_start_to_end = source_layout_info->animation_direction ==
                               AnimationDirection::kStartToEnd;
  if (const views::View* anchor_view = source_layout_info->anchor_view.view()) {
    if (auto anchor_it = target_view_layout_map_.find(anchor_view);
        anchor_it != target_view_layout_map_.end() &&
        anchor_it->second.visible &&
        !anchor_view->GetProperty(kIgnoredByAnimatingBoundsCalculationsKey)) {
      const gfx::Rect& anchor_target_bounds = anchor_it->second.bounds;
      const int overlap =
          animation_axis_ == AnimationAxis::kHorizontal
              ? std::clamp(is_start_to_end
                               ? GetChildOverlap(anchor_view, child_view)
                               : GetChildOverlap(child_view, anchor_view),
                           0,
                           std::min(start_bounds.width(),
                                    anchor_target_bounds.width()))
              : 0;
      target_bounds.set_y(anchor_target_bounds.y());
      target_bounds.set_x(is_start_to_end
                              ? anchor_target_bounds.right() - overlap
                              : anchor_target_bounds.x());
      target_bounds.set_width(overlap);
      return target_bounds;
    }
  }

  if (is_start_to_end) {
    target_bounds.set_x(start_bounds.right());
  }
  target_bounds.set_width(0);
  return target_bounds;
}

void TabCollectionAnimatingLayoutManager::CalculateAddingViewsStartX() const {
  if (adding_views_start_x_.has_value()) {
    return;
  }
  // For each contiguous range of adding views, set the starting x of those
  // adding views based on the bounds previous non-adding view.
  ChildViewXMap::container_type adding_views_start_x;
  std::optional<ChildViewLayoutMap::const_iterator> prev_start_it;
  std::optional<int> current_range_start_x;

  for (const auto& target_layout : target_layout_.child_layouts) {
    views::View* curr_view = target_layout.child_view;
    if (curr_view->GetProperty(kIgnoredByAnimatingBoundsCalculationsKey)) {
      continue;
    }
    if (auto curr_start_it = start_view_layout_map_.find(curr_view);
        curr_start_it != start_view_layout_map_.end()) {
      prev_start_it = curr_start_it;
      current_range_start_x.reset();
    } else {
      if (!current_range_start_x.has_value()) {
        current_range_start_x =
            prev_start_it.has_value()
                ? prev_start_it.value()->second.bounds.right() -
                      GetChildOverlap(prev_start_it.value()->first, curr_view)
                : GetLeadingChildPadding(curr_view);
      }
      adding_views_start_x.emplace_back(curr_view, *current_range_start_x);
    }
  }
  adding_views_start_x_.emplace(std::move(adding_views_start_x));
}

void TabCollectionAnimatingLayoutManager::CalculateClosingViewsTargetX() const {
  if (closing_views_target_x_.has_value()) {
    return;
  }
  // For each contiguous range of closing views, set the target x of those
  // closing views based on the bounds of the previous non-closing view.
  ChildViewXMap::container_type closing_views_target_x;
  std::optional<ChildViewLayoutMap::const_iterator> prev_target_it;
  std::optional<int> current_range_target_x;

  for (const auto& start_layout : starting_layout_.child_layouts) {
    views::View* curr_view = start_layout.child_view;
    if (curr_view->GetProperty(kIgnoredByAnimatingBoundsCalculationsKey)) {
      continue;
    }
    if (auto curr_target_it = target_view_layout_map_.find(curr_view);
        curr_target_it != target_view_layout_map_.end()) {
      prev_target_it = curr_target_it;
      current_range_target_x.reset();
    } else {
      if (!current_range_target_x.has_value()) {
        current_range_target_x =
            prev_target_it.has_value()
                ? prev_target_it.value()->second.bounds.right() -
                      GetChildOverlap(prev_target_it.value()->first, curr_view)
                : GetLeadingChildPadding(curr_view);
      }
      closing_views_target_x.emplace_back(curr_view, *current_range_target_x);
    }
  }
  closing_views_target_x_.emplace(std::move(closing_views_target_x));
}

void TabCollectionAnimatingLayoutManager::
    RemoveNonAnimatingPendingDeleteViews() {
  // Collect all children marked as pending delete.
  std::vector<std::pair<views::View*, bool>> pending_delete_child_view_pairs;
  pending_delete_child_view_pairs.reserve(host_view()->children().size());
  for (views::View* child : host_view()->children()) {
    if (child->GetProperty(kPendingDeletion)) {
      pending_delete_child_view_pairs.emplace_back(child, true);
    }
  }

  // Early return if there are no pending-delete children to remove.
  if (pending_delete_child_view_pairs.empty()) {
    return;
  }

  // Create a map of pending delete child views, with the value indicating
  // whether the view is absent from `starting_layout_` and should be removed.
  base::flat_map<views::View*, bool> pending_delete_child_view_map(
      std::move(pending_delete_child_view_pairs));

  // Ensure that any pending delete views still in `starting_layout_` are
  // retained.
  for (const views::ChildLayout& layout : starting_layout_.child_layouts) {
    auto it = pending_delete_child_view_map.find(layout.child_view);
    if (it != pending_delete_child_view_map.end()) {
      it->second = false;
    }
  }

  // Remove any pending delete views no longer in `starting_layout_`.
  for (auto& [child, should_remove] : pending_delete_child_view_map) {
    if (should_remove) {
      host_view()->RemoveChildViewT(child);
    }
  }
}

void TabCollectionAnimatingLayoutManager::ClearViewAnimationMetadata() {
  for (views::View* child_view : host_view()->children()) {
    ClearViewAnimationMetadataForView(child_view);
  }
}

void TabCollectionAnimatingLayoutManager::ClearLayoutCaches() {
  starting_layout_ = views::ProposedLayout();
  target_layout_ = views::ProposedLayout();
  current_layout_ = views::ProposedLayout();
  start_view_layout_map_.clear();
  target_view_layout_map_.clear();
  adding_views_start_x_.reset();
  closing_views_target_x_.reset();
  last_target_size_bounds_ = views::SizeBounds();
  current_layout_content_size_ = 0;
}

void TabCollectionAnimatingLayoutManager::ClearViewAnimationMetadataForView(
    views::View* view) {
  ReleaseLayoutAnimationLayer(view);
  view->ClearProperty(kAnimationStartBounds);
  view->ClearProperty(kSourceLayoutInfo);
}

bool TabCollectionAnimatingLayoutManager::IsHostOrAnimatingAncestorDragging()
    const {
  for (const TabCollectionAnimatingLayoutManager* manager = this; manager;
       manager = GetParentAnimatingLayoutManager(manager->host_view())) {
    if (manager->controller_->IsViewDragging(*manager->host_view())) {
      return true;
    }
  }
  return false;
}

bool TabCollectionAnimatingLayoutManager::IsVerticalOrWrappingVertically()
    const {
  return animation_axis_ == AnimationAxis::kVertical ||
         animation_axis_ == AnimationAxis::kHorizontalWrappingVertically;
}
