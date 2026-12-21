// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/tabs/common/tab_group_view.h"

#include <algorithm>

#include "chrome/browser/ui/animation/browser_animation_controller.h"
#include "chrome/browser/ui/animation/browser_animation_types.h"
#include "chrome/browser/ui/browser_commands.h"
#include "chrome/browser/ui/browser_window/public/browser_window_features.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/tabs/tab_enums.h"
#include "chrome/browser/ui/tabs/tab_group_data.h"
#include "chrome/browser/ui/tabs/tab_style.h"
#include "chrome/browser/ui/tabs/vertical_tab_strip_state_controller.h"
#include "chrome/browser/ui/views/animations/focus_mode_animations.h"
#include "chrome/browser/ui/views/frame/browser_frame_view.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/tabs/common/child_view_targeter_delegate.h"
#include "chrome/browser/ui/views/tabs/common/dragged_tabs_container.h"
#include "chrome/browser/ui/views/tabs/common/split_tab_view.h"
#include "chrome/browser/ui/views/tabs/common/tab_collection_animating_layout_manager.h"
#include "chrome/browser/ui/views/tabs/common/tab_collection_node.h"
#include "chrome/browser/ui/views/tabs/common/tab_group_header_view.h"
#include "chrome/browser/ui/views/tabs/common/tab_group_highlight_view.h"
#include "chrome/browser/ui/views/tabs/common/tab_group_line_view.h"
#include "chrome/browser/ui/views/tabs/common/tab_group_style.h"
#include "chrome/browser/ui/views/tabs/common/tab_group_unfocus_button.h"
#include "chrome/browser/ui/views/tabs/common/tab_group_view_horizontal_layout.h"
#include "chrome/browser/ui/views/tabs/common/tab_group_view_vertical_layout.h"
#include "chrome/browser/ui/views/tabs/common/tab_strip_collection_controller.h"
#include "chrome/browser/ui/views/tabs/common/tab_strip_utils.h"
#include "chrome/browser/ui/views/tabs/common/tab_strip_view.h"
#include "chrome/browser/ui/views/tabs/common/tab_view.h"
#include "chrome/browser/ui/views/tabs/common/unpinned_tab_container_view.h"
#include "chrome/browser/ui/views/tabs/horizontal/horizontal_tab_closing_helper.h"
#include "chrome/browser/ui/views/tabs/hovercard/tab_hover_card_controller.h"
#include "chrome/browser/ui/views/tabs/shared/tab_strip_types.h"
#include "chrome/browser/ui/views/tabs/tab_style_views.h"
#include "components/tabs/public/tab_collection_storage.h"
#include "components/tabs/public/tab_group.h"
#include "components/tabs/public/tab_group_tab_collection.h"
#include "content/public/browser/navigation_controller.h"
#include "ui/base/class_property.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/base/models/list_selection_model.h"
#include "ui/gfx/animation/tween.h"
#include "ui/gfx/geometry/outsets.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/views/controls/button/label_button.h"
#include "ui/views/controls/scroll_view.h"
#include "ui/views/layout/delegating_layout_manager.h"
#include "ui/views/layout/layout_manager_base.h"
#include "ui/views/layout/proposed_layout.h"
#include "ui/views/view.h"
#include "ui/views/view_class_properties.h"
#include "ui/views/view_hierarchy_changed_details.h"
#include "ui/views/view_targeter.h"
#include "ui/views/view_utils.h"
#include "ui/views/widget/widget.h"

namespace {

// Set on child views of TabGroupView while they hold a layer reference so that
// `group_highlight_` can paint into a sibling layer below them without being
// clipped to `TabGroupView`'s bounds.
DEFINE_UI_CLASS_PROPERTY_KEY(bool, kHoldsGroupDragLayerKey, false)

void AcquireGroupDragLayer(views::View* view) {
  if (!view->GetProperty(kHoldsGroupDragLayerKey)) {
    view->SetProperty(kHoldsGroupDragLayerKey, true);
    AcquireViewLayer(view);
  }
}

void ReleaseGroupDragLayer(views::View* view) {
  if (view->GetProperty(kHoldsGroupDragLayerKey)) {
    view->ClearProperty(kHoldsGroupDragLayerKey);
    ReleaseViewLayer(view);
  }
}

TabGroup* GetTabGroupFromNode(TabCollectionNode* node) {
  CHECK(node);
  return static_cast<tabs::TabGroupTabCollection*>(node->GetTabCollection())
      ->GetTabGroup();
}

std::unique_ptr<TabGroupView::LayoutManager> CreateTabGroupViewLayout(
    TabStripOrientation orientation) {
  if (orientation == TabStripOrientation::kVertical) {
    return std::make_unique<TabGroupViewVerticalLayout>();
  }
  return std::make_unique<TabGroupViewHorizontalLayout>();
}
}  // namespace

// static
float TabGroupView::GetFocusSwitchPhaseProgress(float progress,
                                                bool is_incoming) {
  constexpr float kHandoff = kFocusSwitchHandoffProgress;
  return is_incoming
             ? std::clamp((progress - kHandoff) / (1.0f - kHandoff), 0.0f, 1.0f)
             : std::clamp(progress / kHandoff, 0.0f, 1.0f);
}

TabGroupView::TabGroupView(TabCollectionNode* collection_node)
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
      tab_group_visual_data_(
          *GetTabGroupFromNode(collection_node_)->visual_data()),
      is_ephemeral_(GetTabGroupFromNode(collection_node_)->is_ephemeral()),
      unfocus_header_(AddChildView(
          std::make_unique<TabGroupUnfocusButton>(*this, orientation_))),
      group_header_(AddChildView(std::make_unique<TabGroupHeaderView>(
          *this,
          orientation_,
          collection_node_->GetController()->GetStateController(),
          &tab_group_visual_data_))),
      group_highlight_(
          orientation_ == TabStripOrientation::kHorizontal
              ? AddChildView(std::make_unique<TabGroupHighlightView>())
              : nullptr),
      group_line_(AddChildView(std::make_unique<TabGroupLineView>(*this))),
      layout_manager_(*SetLayoutManager(std::make_unique<
                                        TabCollectionAnimatingLayoutManager>(
          CreateTabGroupViewLayout(orientation_),
          *this,
          *collection_node_->GetController(),
          collection_node->GetController()->animation_coordinator(),
          orientation_ == TabStripOrientation::kHorizontal
              ? TabCollectionAnimatingLayoutManager::AnimationAxis::kHorizontal
              : TabCollectionAnimatingLayoutManager::AnimationAxis::kVertical,
          /*animate_host_size=*/false))) {
  if (orientation_ == TabStripOrientation::kHorizontal) {
    SetEventTargeter(std::make_unique<views::ViewTargeter>(
        std::make_unique<ChildViewTargeterDelegate>(gfx::Outsets::VH(
            0, TabGroupStyle::GetHeaderHorizontalHitMargin()))));
  }

  collection_node->set_remove_child_from_node(base::BindRepeating(
      &TabCollectionAnimatingLayoutManager::AnimateAndDestroyChildView,
      base::Unretained(&layout_manager_.get())));
  collection_node->set_attach_child_to_node(base::BindRepeating(
      &TabGroupView::AttachChildView, base::Unretained(this)));
  collection_node->set_detach_child_from_node(base::BindRepeating(
      &TabGroupView::DetachChildView, base::Unretained(this)));

  node_destroyed_subscription_ =
      collection_node_->RegisterWillDestroyCallback(base::BindOnce(
          &TabGroupView::ResetCollectionNode, base::Unretained(this)));

  if (orientation_ == TabStripOrientation::kVertical) {
    auto* state_controller =
        collection_node_->GetController()->GetStateController();
    CHECK(state_controller);
    collapsed_state_changed_subscription_ =
        state_controller->RegisterOnCollapseChanged(base::BindRepeating(
            &TabGroupView::OnCollapseStateChanged, base::Unretained(this)));
  }

  focus_animation_subscription_ =
      collection_node_->GetController()
          ->GetBrowserAnimationController()
          ->Subscribe(
              FocusModeAnimations::kFocusMode,
              base::BindRepeating(&TabGroupView::OnFocusAnimationUpdated,
                                  base::Unretained(this)));

  TabGroup* const tab_group = GetTabGroupFromNode(collection_node_);

  tab_group_data_observer_ =
      std::make_unique<tabs::TabGroupDataObserver>(tab_group);
  tab_group_data_changed_subscription_ =
      tab_group_data_observer_->RegisterTabGroupDataChangedCallback(
          base::BindRepeating(&TabGroupView::OnDataChanged,
                              base::Unretained(this)));
  OnDataChanged();
}

TabGroupView::~TabGroupView() {
  for (views::View* child : children()) {
    ReleaseGroupDragLayer(child);
  }
}

int TabGroupView::LayoutManager::GetCrossoverWidth() const {
  return TabGroupView().GetMinimumSize().width();
}

void TabGroupView::LayoutManager::OnInstalled(views::View* host) {
  CHECK(IsViewClass<class TabGroupView>(host));
}

const TabGroupView& TabGroupView::LayoutManager::TabGroupView() const {
  return static_cast<const class TabGroupView&>(*host_view());
}

void TabGroupView::AddedToWidget() {
  paint_as_active_subscription_ =
      GetWidget()->RegisterPaintAsActiveChangedCallback(base::BindRepeating(
          &TabGroupView::OnDataChanged, base::Unretained(this)));
}

void TabGroupView::RemovedFromWidget() {
  paint_as_active_subscription_ = {};
}

void TabGroupView::ViewHierarchyChanged(
    const views::ViewHierarchyChangedDetails& details) {
  TabCollectionZOrderManager::ViewHierarchyChanged(details);
  if (details.parent != this) {
    return;
  }
  if (!details.is_add) {
    ReleaseGroupDragLayer(details.child);
    return;
  }
  UpdateGroupDragChildLayers();
}

void TabGroupView::OnThemeChanged() {
  views::View::OnThemeChanged();
  OnDataChanged();
}

void TabGroupView::OnBoundsChanged(const gfx::Rect& previous_bounds) {
  TabCollectionZOrderManager::OnBoundsChanged(previous_bounds);
  if (orientation_ != TabStripOrientation::kHorizontal || !parent()) {
    return;
  }
  // The header's separators are painted by the parent and extend past this
  // view's bounds, so repaint the parent around both the previous and the new
  // bounds, not only inside them.
  const gfx::Outsets separator_outsets =
      gfx::Outsets::VH(0, TabGroupStyle::GetLeadingGroupHeaderPadding());
  for (const gfx::Rect& group_bounds : {previous_bounds, bounds()}) {
    gfx::Rect dirty_rect = parent()->GetMirroredRect(group_bounds);
    dirty_rect.Outset(separator_outsets);
    parent()->SchedulePaintInRect(dirty_rect);
  }
}

void TabGroupView::OnGestureEvent(ui::GestureEvent* event) {
  if (event->type() == ui::EventType::kGestureLongTap) {
    ui::GestureEvent converted_event(*event, static_cast<views::View*>(this),
                                     static_cast<views::View*>(group_header_));
    group_header_->OnGestureEvent(&converted_event);
    event->SetHandled();
  }
}

void TabGroupView::ToggleCollapsedState(
    ToggleTabGroupCollapsedStateOrigin origin) {
  // If the group is in the process of being closed, then ignore updates.
  if (!collection_node_) {
    return;
  }
  CHECK(!IsGroupFocused());

  const bool is_currently_collapsed = IsCollapsed();
  std::optional<int> new_override;
  CloseTabSource source = CloseTabSource::kFromMouse;

  // When collapsing a group via mouse or touch, lock remaining tab widths by
  // entering tab closing mode so tabs do not expand under the cursor.
  // Otherwise, exit closing mode when expanding or toggling via keyboard/menu.
  if (auto* closing_helper = GetTabClosingHelper()) {
    if (!is_currently_collapsed &&
        (origin == ToggleTabGroupCollapsedStateOrigin::kMouse ||
         origin == ToggleTabGroupCollapsedStateOrigin::kGesture)) {
      source = origin == ToggleTabGroupCollapsedStateOrigin::kMouse
                   ? CloseTabSource::kFromMouse
                   : CloseTabSource::kFromTouch;
      int current_override =
          closing_helper->override_available_width_for_tabs().value_or(
              closing_helper->GetUnpinnedContainerWidth());
      // Collapsing a trailing group adds trailing header padding; otherwise it
      // reduces trailing overlap from `GetTabOverlap()` to header overlap.
      const int collapsed_trailing_space =
          closing_helper->IsLastVisibleUnpinnedChild(collection_node_)
              ? TabGroupStyle::GetTrailingGroupHeaderPadding()
              : TabStyle::Get()->GetTabOverlap() -
                    TabGroupStyle::GetOverlapAdjustment();
      new_override = current_override - width() +
                     group_header_->GetPreferredSize({}).width() +
                     collapsed_trailing_space;
    } else {
      closing_helper->ExitTabClosingMode();
    }
  }

  auto allow_animation =
      collection_node_->GetController()->ScopedAnimateLayout();
  collection_node_->GetController()->ToggleTabGroupCollapsedState(
      GetTabGroupFromNode(collection_node_), origin);

  if (new_override.has_value()) {
    if (auto* closing_helper = GetTabClosingHelper()) {
      closing_helper->MaybeEnterTabClosingMode(new_override, source);
    }
  }
  InvalidateLayout();
}

std::unique_ptr<views::Widget> TabGroupView::ShowGroupEditorBubble(
    bool stop_context_menu_propagation) {
  // If the group is in the process of being closed, then ignore updates.
  if (!collection_node_) {
    return nullptr;
  }

  // When the tab strip is collapsed, anchor to the group header, otherwise
  // anchor to the editor bubble button.
  views::View* anchor_view =
      (!group_header_->editor_bubble_button() ||
       GetTabStripCollapseState() !=
           tabs::VerticalTabStripCollapseState::kExpanded)
          ? views::AsViewClass<views::View>(group_header_)
          : views::AsViewClass<views::View>(
                group_header_->editor_bubble_button());
  return collection_node_->GetController()->ShowGroupEditorBubble(
      GetTabGroupFromNode(collection_node_)->id(), anchor_view,
      stop_context_menu_propagation);
}

bool TabGroupView::ShouldAnimateOpacityForAddAndRemove(
    const views::View& child_view) const {
  if (orientation_ == TabStripOrientation::kHorizontal) {
    return false;
  }
  // Only animate opacity for tab views.
  return views::IsViewClass<TabView>(&child_view);
}

int TabGroupView::GetCrossoverWidth() const {
  return static_cast<const TabGroupView::LayoutManager*>(
             layout_manager_->target_layout_manager())
      ->GetCrossoverWidth();
}

void TabGroupView::OnAnimationEnded() {
  // For collapsed tab groups update child visibility only once animations have
  // completed. This allows tabs to remain visible as the group animates closed.
  if (tab_group_visual_data_.is_collapsed()) {
    UpdateChildVisibilityForCollapseState(true);
  }
}

bool TabGroupView::IsValid() const {
  return collection_node_;
}

void TabGroupView::AttachChildView(std::unique_ptr<views::View> child_view,
                                   const gfx::Rect& previous_bounds_in_screen) {
  if (IsCollapsed()) {
    // When child views are added to a group when in collapsed state,
    // expand it to reveal the newly added views.
    ToggleCollapsedState(ToggleTabGroupCollapsedStateOrigin::kMenuAction);
  }
  layout_manager_->AnimateAndReparentView(std::move(child_view),
                                          previous_bounds_in_screen);
  OnTabCountChanged();
}

std::unique_ptr<views::View> TabGroupView::DetachChildView(
    views::View* child_view) {
  if (IsCollapsed()) {
    // The child views are invisible in collapsed state. When child views
    // are detached from the group while collapsed, reset its visibility.
    child_view->SetVisible(true);
  }
  auto removed = RemoveChildViewT(child_view);
  OnTabCountChanged();
  return removed;
}

void TabGroupView::OnTabCountChanged() {
  if (!IsValid() || !GetTabGroup().is_ephemeral()) {
    return;
  }
  group_header_->OnTabCountChanged();
  if (unfocus_header_) {
    unfocus_header_->UpdateAccessibleName();
  }
}

void TabGroupView::ResetCollectionNode() {
  HideHoverCard(HoverCardUpdateType::kTabRemoved);
  focus_animation_subscription_ = {};
  node_destroyed_subscription_ = {};
  collapsed_state_changed_subscription_ = {};
  tab_group_data_changed_subscription_ = {};
  tab_group_data_observer_.reset();
  collection_node_ = nullptr;
  is_group_dragging_ = false;
  if (group_highlight_) {
    // Avoid triggering a layout invalidation on the parent container while
    // this view is being torn down or queued for animated removal.
    views::ManualLayoutUtil(&layout_manager_.get())
        .SetViewHidden(group_highlight_, true);
  }
  UpdateGroupDragChildLayers();
}

void TabGroupView::OnDataChanged() {
  // If the group is in the process of being closed, then ignore updates.
  if (!collection_node_) {
    return;
  }

  const tabs::TabGroupData& tab_group_data =
      tab_group_data_observer_->tab_group_data();
  is_ephemeral_ = GetTabGroupFromNode(collection_node_)->is_ephemeral();
  was_focused_ = IsGroupFocused();
  const bool has_collapse_state_changed =
      tab_group_visual_data_.is_collapsed() !=
      tab_group_data.visual_data.is_collapsed();
  tab_group_visual_data_ = tab_group_data.visual_data;
  if (unfocus_header_) {
    const bool is_agent_group =
        !is_ephemeral_ && !tab_group_data.agent_icon.IsEmpty();
    unfocus_header_->SetVisible(ShouldShowUnfocusButton());
    unfocus_header_->SetGroupColorData(tab_group_visual_data_.color(),
                                       is_ephemeral_, is_agent_group);
    unfocus_header_->UpdateAccessibleName();
  }
  group_header_->OnDataChanged(tab_group_data);

  const bool is_dragging =
      is_group_dragging_ ||
      collection_node_->GetController()->IsViewDragging(*this);
  std::optional<base::AutoReset<bool>> allow_animation;
  if (has_collapse_state_changed && !was_focused_ && !is_dragging) {
    allow_animation.emplace(
        collection_node_->GetController()->ScopedAnimateLayout());
  }

  // If the tab group is not collapsed (or if we are not animating the collapse)
  // update child visibility immediately.
  if (!tab_group_visual_data_.is_collapsed() || is_dragging ||
      !collection_node_->GetController()->ShouldAnimateLayout()) {
    UpdateChildVisibilityForCollapseState(
        tab_group_visual_data_.is_collapsed());
  }

  if (group_highlight_) {
    group_highlight_->SetVisible(ShouldShowGroupHighlight());
    group_highlight_->SchedulePaint();
  }
  UpdateGroupDragChildLayers();
  group_line_->SchedulePaint();
  // Collapsed, focused and paint-as-active state affect the header separators.
  SchedulePaintSeparators();
  // Group color and agent state also affect the active tab's group stroke.
  for (const auto& child_node : collection_node_->children()) {
    if (views::View* child_view = child_node->view()) {
      child_view->SchedulePaint();
    }
  }

  InvalidateLayout();
}

void TabGroupView::OnFocusAnimationUpdated(
    const BrowserAnimationController* controller,
    BrowserAnimationUpdate status) {
  const FocusTransitionRole role = GetFocusTransitionRole();
  if (role == FocusTransitionRole::kNone) {
    if (is_focus_animating_ || was_focused_ != IsGroupFocused()) {
      FinishFocusAnimation();
    }
    return;
  }

  is_focus_animating_ = true;

  const auto value = [&](BrowserAnimationSequence sequence) {
    return static_cast<float>(
        controller->GetCurrentValue(FocusModeAnimations::kFocusMode, sequence)
            .value());
  };
  const float progress = value(FocusModeAnimations::kProgress);

  if (role == FocusTransitionRole::kSwitchingFocus) {
    const auto transition =
        collection_node_->GetController()->GetFocusTransition();
    const bool is_incoming = GetTabGroup().id() == transition->target_group;
    const float phase_progress =
        GetFocusSwitchPhaseProgress(progress, is_incoming);
    const TabGroupFocusAnimationState state{
        .progress = 1.0f,
        .content_opacity = is_incoming ? phase_progress : 1.0f - phase_progress,
        .content_horizontal_offset = GetFocusSwitchSlideOffset(),
        .blend_color_id = is_incoming ? transition->previous_group_color
                                      : transition->target_group_color,
        .blend_is_agent = is_incoming ? transition->previous_group_is_agent
                                      : transition->target_group_is_agent,
        .color_blend = is_incoming ? 1.0f - progress : progress};
    group_header_->SetFocusAnimationState(state);
    unfocus_header_->SetFocusAnimationState(state);
  } else {
    const float label_opacity =
        value(FocusModeAnimations::kUnfocusLabelOpacity);
    group_header_->SetFocusAnimationState(
        {.progress = progress,
         .content_opacity = is_ephemeral_ ? label_opacity : 1.0f});
    unfocus_header_->SetFocusAnimationState(
        {.progress = progress, .content_opacity = label_opacity});
    group_line_->SetOpacity(value(FocusModeAnimations::kUnrelatedTabsOpacity));
  }

  if (group_highlight_) {
    group_highlight_->SetVisible(ShouldShowGroupHighlight());
  }
  UpdateGroupDragChildLayers();
  InvalidateLayout();
}

TabGroupView::FocusTransitionRole TabGroupView::GetFocusTransitionRole() const {
  if (!IsValid()) {
    return FocusTransitionRole::kNone;
  }
  const auto transition =
      collection_node_->GetController()->GetFocusTransition();
  if (!transition.has_value()) {
    return FocusTransitionRole::kNone;
  }
  const tab_groups::TabGroupId group_id = GetTabGroup().id();
  if (transition->previous_group.has_value()) {
    return (transition->target_group == group_id ||
            transition->previous_group == group_id)
               ? FocusTransitionRole::kSwitchingFocus
               : FocusTransitionRole::kNone;
  }
  return transition->target_group == group_id
             ? FocusTransitionRole::kDirectFocus
             : FocusTransitionRole::kNone;
}

void TabGroupView::FinishFocusAnimation() {
  is_focus_animating_ = false;
  group_header_->SetFocusAnimationState({});
  unfocus_header_->SetFocusAnimationState({});
  group_line_->SetOpacity(1.0f);
  OnDataChanged();
}

void TabGroupView::OnCollapseStateChanged(
    tabs::VerticalTabStripCollapseState state) {
  InvalidateLayout();
}

void TabGroupView::SetIsCollapsed(bool is_collapsed) {
  if (is_collapsed_ == is_collapsed) {
    return;
  }
  is_collapsed_ = is_collapsed;
  InvalidateLayout();
  // The header's separators depend on the collapsed state.
  SchedulePaintSeparators();
}

void TabGroupView::UpdateChildVisibilityForCollapseState(bool collapsed) {
  // Collection node may not exist at this point during browser shutdown.
  if (!collection_node_) {
    return;
  }
  SetIsCollapsed(collapsed);
  for (auto* child : collection_node_->GetDirectChildren()) {
    child->SetVisible(!collapsed);
  }
}

void TabGroupView::UpdateGroupDragChildLayers() {
  if (ShouldShowGroupHighlight()) {
    for (views::View* child : children()) {
      if (child == group_highlight_ ||
          (child != unfocus_header_ &&
           (!is_collapsed_ || child == group_header_))) {
        AcquireGroupDragLayer(child);
      } else {
        ReleaseGroupDragLayer(child);
      }
    }
    ReorderLayers();
    return;
  }
  for (views::View* child : children()) {
    ReleaseGroupDragLayer(child);
  }
}

bool TabGroupView::IsCollapsed() const {
  return tab_group_visual_data_.is_collapsed();
}

TabStyle::SeparatorOpacities TabGroupView::GetSeparatorOpacities() const {
  if (!collection_node_ || !collection_node_->GetController()) {
    return {};
  }
  const TabStripCollectionController* const controller =
      collection_node_->GetController();
  // Use the collapsed state the group is laid out with: while the collapse
  // animation runs, the group's tabs are still visible. In focus mode, and
  // while entering or leaving it, only the focused group is shown, expanded.
  const bool is_collapsed = is_collapsed_ &&
                            !controller->GetFocusedGroup().has_value() &&
                            !controller->GetFocusTransition().has_value();
  const bool is_dragging = !GetVisible() || !group_header_->GetVisible() ||
                           controller->IsViewDragging(*this);

  // Find the tab following this group in the model. It only affects the
  // separator of a collapsed group, so skip the lookup otherwise.
  const TabStyleViewDelegate* adjacent_tab = nullptr;
  if (const tabs::TabInterface* last_tab =
          is_collapsed ? GetTabGroup().GetLastTab() : nullptr) {
    if (const TabCollectionNode* adjacent_node =
            controller->GetAdjacentTab(last_tab, /*leading=*/false)) {
      if (const auto* tab_view =
              views::AsViewClass<TabView>(adjacent_node->view())) {
        adjacent_tab = tab_view->tab_styling()->delegate();
      }
    }
  }

  return TabGroupStyle::GetSeparatorOpacities(
      is_collapsed, is_dragging, controller->GetTabCount(), adjacent_tab);
}

gfx::Rect TabGroupView::GetSeparatorReferenceBounds() const {
  // Unlike a tab, the header's bounds only cover the chip. Place the header's
  // separators as if it were a tab spanning the chip plus the tab overlap on
  // each side, so they line up with the separators painted by tabs.
  const gfx::Rect header_bounds = group_header_->GetMirroredBounds();
  const int padding = TabGroupStyle::GetLeadingGroupHeaderPadding();
  return gfx::Rect(header_bounds.x() - padding, 0,
                   header_bounds.width() + 2 * padding,
                   TabStyle::Get()->GetStandardHeight());
}

void TabGroupView::SchedulePaintSeparators() {
  if (orientation_ != TabStripOrientation::kHorizontal || !parent()) {
    return;
  }
  parent()->SchedulePaintInRect(
      ConvertRectToParent(GetSeparatorReferenceBounds()));
}

views::ScrollView* TabGroupView::GetScrollViewForContainer() const {
  if (!collection_node_) {
    return nullptr;
  }
  return views::ScrollView::GetScrollViewForContents(
      const_cast<views::View*>(parent()));
}

void TabGroupView::SnapViewsToTargetLayout(
    const std::vector<const views::View*>& views_to_snap) {
  layout_manager_->SnapViewsToTargetLayout(views_to_snap);
}

const views::ProposedLayout& TabGroupView::GetLayoutForDrag() const {
  return layout_manager_->target_layout();
}

const TabCollectionNode* TabGroupView::GetCollectionNodeFromView(
    const views::View& view) const {
  if (auto* tab_view = views::AsViewClass<TabView>(&view)) {
    return tab_view->collection_node();
  } else if (auto* split_tab_view = views::AsViewClass<SplitTabView>(&view)) {
    return split_tab_view->collection_node();
  }
  return nullptr;
}

std::optional<BrowserRootView::DropIndex> TabGroupView::GetLinkDropIndex(
    const gfx::Point& loc_in_group) {
  if (!collection_node_) {
    return std::nullopt;
  }
  const bool is_horizontal = orientation_ == TabStripOrientation::kHorizontal;

  // Use the position along drag axis to find the child view being dragged over.
  const int header_end = is_horizontal ? group_header_->bounds().right()
                                       : group_header_->bounds().bottom();
  const int loc_coord =
      is_horizontal ? GetMirroredXInView(loc_in_group.x()) : loc_in_group.y();
  const int header_center = is_horizontal
                                ? group_header_->bounds().CenterPoint().x()
                                : group_header_->bounds().CenterPoint().y();

  if (loc_coord < header_end) {
    // Determine whether the drop is on the leading or trailing half of the
    // header.
    const bool is_leading = loc_coord < header_center;
    return GetDragHandler().GetLinkDropIndexForNode(
        *collection_node_, is_leading
                               ? std::make_optional(DragPositionHint::kBefore)
                               : std::nullopt);
  }

  for (const auto& child_node : collection_node_->children()) {
    auto* view = child_node->view();
    CHECK(view);
    const int view_end =
        is_horizontal ? view->bounds().right() : view->bounds().bottom();
    if (loc_coord > view_end) {
      continue;
    }

    gfx::Point loc_in_child =
        views::View::ConvertPointToTarget(this, view, loc_in_group);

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
          views::View::ConvertPointToTarget(this, split_view, loc_in_group);
      return split_view->GetLinkDropIndex(loc_in_split);
    } else {
      hint = std::nullopt;
    }
    return GetDragHandler().GetLinkDropIndexForNode(*child_node, hint);
  }

  // Fallback to the end of the group.
  return GetDragHandler().GetLinkDropIndexForNode(*collection_node_,
                                                  DragPositionHint::kAfter);
}

void TabGroupView::InitHeaderDrag(const ui::LocatedEvent& event) {
  CHECK(collection_node_);
  const ui::ListSelectionModel original_selection_model =
      collection_node_->GetController()->GetSelectionModel();
  GetDragHandler().InitializeDrag(*collection_node_, original_selection_model,
                                  event);
}

bool TabGroupView::ContinueHeaderDrag(const ui::LocatedEvent& event) {
  return GetDragHandler().ContinueDrag(*group_header_, event);
}

void TabGroupView::CancelHeaderDrag() {
  GetDragHandler().EndDrag(EndDragReason::kCancel);
}

const TabGroup& TabGroupView::GetTabGroup() const {
  CHECK(collection_node_);
  return *GetTabGroupFromNode(collection_node_);
}

const tabs::TabGroupData& TabGroupView::GetTabGroupData() const {
  CHECK(tab_group_data_observer_);
  return tab_group_data_observer_->tab_group_data();
}

void TabGroupView::UpdateHoverCard(HoverCardUpdateType update_type) const {
  if (!collection_node_ || !group_header_) {
    return;
  }

  if (TabHoverCardController* hover_card_controller =
          collection_node_->GetController()->GetHoverCardController()) {
    hover_card_controller->UpdateHoverCard(group_header_, update_type);
  }
}

void TabGroupView::HideHoverCard(HoverCardUpdateType update_type) const {
  if (!collection_node_) {
    return;
  }

  if (TabHoverCardController* hover_card_controller =
          collection_node_->GetController()->GetHoverCardController()) {
    hover_card_controller->UpdateHoverCard(nullptr, update_type);
  }
}

bool TabGroupView::IsFocusInTabStrip() {
  auto* tab_strip_view = GetTabStripView(this);
  return tab_strip_view && tab_strip_view->IsFocusInTabStrip();
}

std::unique_ptr<ExpandOnHoverLock> TabGroupView::AcquireExpandOnHoverLock() {
  if (!collection_node_ || !collection_node_->GetController()) {
    return nullptr;
  }

  BrowserView* browser_view =
      collection_node_->GetController()->GetBrowserView();
  CHECK(browser_view);
  CHECK(browser_view->tab_strip_view());
  return browser_view->tab_strip_view()->GetExpandOnHoverLock(
      ExpandOnHoverLockType::kKeepCurrentState);
}

std::unique_ptr<TabHoverCardController::ScopedHideHoverCardLock>
TabGroupView::AcquireHoverCardHideLock() {
  if (!collection_node_ || !collection_node_->GetController()) {
    return nullptr;
  }

  if (TabHoverCardController* hover_card_controller =
          collection_node_->GetController()->GetHoverCardController()) {
    return hover_card_controller->GetHoverCardHideLock();
  }
  return nullptr;
}

void TabGroupView::ShiftGroupPrevious() {
  if (!collection_node_) {
    return;
  }
  const TabGroup* group = GetTabGroupFromNode(collection_node_);
  collection_node_->GetController()->ShiftGroupPrevious(group->id());
}

void TabGroupView::ShiftGroupNext() {
  if (!collection_node_) {
    return;
  }
  const TabGroup* group = GetTabGroupFromNode(collection_node_);
  collection_node_->GetController()->ShiftGroupNext(group->id());
}

bool TabGroupView::IsGroupFocused() const {
  if (!collection_node_ || !collection_node_->GetController()) {
    return false;
  }
  return collection_node_->GetController()->GetFocusedGroup() ==
         GetTabGroup().id();
}

bool TabGroupView::ShouldUseFocusedHeaderStyle() const {
  // Ephemeral groups only exist focused, or briefly while animating out of
  // focus, so their headers keep the focused style for their whole lifetime.
  // During a direct switch between groups, the outgoing group also keeps its
  // focused header style while the container shrinks it away.
  return is_ephemeral_ || IsGroupFocused() ||
         GetFocusTransitionRole() == FocusTransitionRole::kSwitchingFocus;
}

float TabGroupView::GetFocusProgress() const {
  switch (GetFocusTransitionRole()) {
    case FocusTransitionRole::kSwitchingFocus:
      return 1.0f;
    case FocusTransitionRole::kDirectFocus:
      return static_cast<float>(
          collection_node_->GetController()
              ->GetBrowserAnimationController()
              ->GetCurrentValue(FocusModeAnimations::kFocusMode,
                                FocusModeAnimations::kProgress)
              .value());
    case FocusTransitionRole::kNone:
      return IsGroupFocused() ? 1.0f : 0.0f;
  }
}

void TabGroupView::SetIsGroupDragging(bool is_dragging) {
  CHECK(!is_dragging || collection_node_);
  if (is_group_dragging_ == is_dragging) {
    return;
  }
  is_group_dragging_ = is_dragging;
  if (is_dragging && tab_group_visual_data_.is_collapsed()) {
    UpdateChildVisibilityForCollapseState(true);
  }
  if (group_highlight_) {
    group_highlight_->SetVisible(ShouldShowGroupHighlight());
  }
  UpdateGroupDragChildLayers();
  InvalidateLayout();
}

bool TabGroupView::ShouldShowGroupHighlight() const {
  return orientation_ == TabStripOrientation::kHorizontal &&
         is_group_dragging_ && !is_ephemeral_ && !IsGroupFocused() &&
         GetFocusTransitionRole() == FocusTransitionRole::kNone;
}

bool TabGroupView::ShouldShowGroupLine() const {
  return !is_ephemeral_ && !is_collapsed_ && GetFocusProgress() < 1.0f;
}

bool TabGroupView::ShouldShowUnfocusButton() const {
  return IsGroupFocused() ||
         GetFocusTransitionRole() != FocusTransitionRole::kNone;
}

int TabGroupView::GetFocusSwitchSlideOffset() const {
  if (GetFocusTransitionRole() != FocusTransitionRole::kSwitchingFocus ||
      (orientation_ == TabStripOrientation::kVertical &&
       GetTabStripCollapseState() !=
           tabs::VerticalTabStripCollapseState::kExpanded)) {
    return 0;
  }
  const TabStripCollectionController* const controller =
      collection_node_->GetController();
  const auto transition = controller->GetFocusTransition();
  // `kSwitchingFocus` implies a transition between two groups.
  CHECK(transition.has_value() && transition->previous_group.has_value());
  const float progress =
      static_cast<float>(controller->GetBrowserAnimationController()
                             ->GetCurrentValue(FocusModeAnimations::kFocusMode,
                                               FocusModeAnimations::kProgress)
                             .value());

  const bool is_incoming = GetTabGroup().id() == transition->target_group;
  // Content slides toward the side the incoming group is on: when the outgoing
  // group precedes the incoming one in the strip, the outgoing content slides
  // out to the left and the incoming content slides in from the right.
  const int direction = transition->target_follows_previous ? 1 : -1;
  const float phase_progress =
      GetFocusSwitchPhaseProgress(progress, is_incoming);
  return is_incoming
             ? gfx::Tween::LinearIntValueBetween(
                   phase_progress, direction * kFocusSwitchSlideOffset, 0)
             : gfx::Tween::LinearIntValueBetween(
                   phase_progress, 0, -direction * kFocusSwitchSlideOffset);
}

bool TabGroupView::IsUnfocusButtonFocused() const {
  return unfocus_header_ && unfocus_header_->HasFocus();
}

bool TabGroupView::CanShowEditorBubbleButton() const {
  return orientation_ == TabStripOrientation::kVertical &&
         (GetTabStripCollapseState() ==
              tabs::VerticalTabStripCollapseState::kExpanded ||
          width() > tabs::kVerticalTabStripCollapsedWidth);
}

bool TabGroupView::IsFrameCondensed() const {
  if (!collection_node_ || !collection_node_->GetController()) {
    return false;
  }
  const BrowserFrameView* frame_view =
      collection_node_->GetController()->GetBrowserFrameView();
  return frame_view && frame_view->IsFrameCondensed();
}

int TabGroupView::GetLeadingHitMargin() const {
  if (!unfocus_header_ || !unfocus_header_->GetVisible() ||
      unfocus_header_->size().IsEmpty()) {
    return TabGroupStyle::GetHeaderHorizontalHitMargin();
  }
  return std::max(0, group_header_->x() - unfocus_header_->bounds().right());
}

HorizontalTabClosingHelper* TabGroupView::GetTabClosingHelper() const {
  if (collection_node_ && collection_node_->GetController()) {
    return collection_node_->GetController()->tab_closing_helper();
  }
  return nullptr;
}

void TabGroupView::ExitFocusMode() {
  if (!collection_node_ || !collection_node_->GetController()) {
    return;
  }
  BrowserView* browser_view =
      collection_node_->GetController()->GetBrowserView();
  if (browser_view) {
    chrome::ExitFocusMode(browser_view->browser(),
                          TabGroupFocusExitReason::kHeaderUnfocusButton);
  }
}

BEGIN_METADATA(TabGroupView)
END_METADATA
