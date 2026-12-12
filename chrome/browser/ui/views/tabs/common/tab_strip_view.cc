// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/tabs/common/tab_strip_view.h"

#include <algorithm>

#include "base/auto_reset.h"
#include "base/callback_list.h"
#include "base/check_deref.h"
#include "base/check_op.h"
#include "base/functional/bind.h"
#include "base/location.h"
#include "base/memory/raw_ptr.h"
#include "base/metrics/histogram_macros.h"
#include "base/scoped_multi_source_observation.h"
#include "base/time/time.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_element_identifiers.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/color/chrome_color_id.h"
#include "chrome/browser/ui/layout_constants.h"
#include "chrome/browser/ui/tabs/features.h"
#include "chrome/browser/ui/tabs/horizontal_tab_strip_metrics.h"
#include "chrome/browser/ui/tabs/tab_group_model.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/tabs/tab_style.h"
#include "chrome/browser/ui/ui_features.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/frame/frame_separator.h"
#include "chrome/browser/ui/views/tabs/common/pinned_tab_container_view.h"
#include "chrome/browser/ui/views/tabs/common/root_tab_collection_node.h"
#include "chrome/browser/ui/views/tabs/common/tab_collection_node.h"
#include "chrome/browser/ui/views/tabs/common/tab_collection_z_order_manager.h"
#include "chrome/browser/ui/views/tabs/common/tab_group_view.h"
#include "chrome/browser/ui/views/tabs/common/tab_strip_collection_controller.h"
#include "chrome/browser/ui/views/tabs/common/tab_strip_utils.h"
#include "chrome/browser/ui/views/tabs/common/tab_strip_view_layout.h"
#include "chrome/browser/ui/views/tabs/common/unpinned_tab_container_view.h"
#include "chrome/browser/ui/views/tabs/dragging/tab_drag_controller.h"
#include "chrome/browser/ui/views/tabs/horizontal/horizontal_tab_strip_overflow_indicator_view.h"
#include "chrome/browser/ui/views/tabs/horizontal/tab_scroll_button_container.h"
#include "chrome/browser/ui/views/tabs/hovercard/tab_hover_card_controller.h"
#include "chrome/browser/ui/views/tabs/vertical/vertical_tab_strip_scroll_bar.h"
#include "chrome/common/pref_names.h"
#include "components/prefs/pref_service.h"
#include "components/tabs/public/tab_group.h"
#include "content/public/browser/navigation_controller.h"
#include "ui/accessibility/ax_enums.mojom.h"
#include "ui/accessibility/platform/assistive_tech.h"
#include "ui/accessibility/platform/ax_platform.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/compositor/layer.h"
#include "ui/gfx/geometry/insets.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "ui/views/background.h"
#include "ui/views/controls/scroll_view.h"
#include "ui/views/layout/layout_types.h"
#include "ui/views/layout/proposed_layout.h"
#include "ui/views/view.h"
#include "ui/views/view_class_properties.h"
#include "ui/views/view_targeter.h"
#include "ui/views/view_targeter_delegate.h"
#include "ui/views/view_utils.h"
#include "ui/views/widget/widget.h"

// Excludes visible leading and seam overflow indicator overlaps from
// scroll view hit-testing so events pass through to the overlapping view.
class TabStripView::ScrollViewTargeter : public views::ViewTargeterDelegate {
 public:
  explicit ScrollViewTargeter(const TabStripView* tab_strip_view)
      : tab_strip_view_(tab_strip_view) {
    CHECK(tab_strip_view_);
  }
  ScrollViewTargeter(const ScrollViewTargeter&) = delete;
  ScrollViewTargeter& operator=(const ScrollViewTargeter&) = delete;
  ~ScrollViewTargeter() override = default;

  bool DoesIntersectRect(const views::View* target,
                         const gfx::Rect& rect) const override {
    gfx::Rect hit_bounds = target->GetLocalBounds();
    if (target == tab_strip_view_->pinned_tabs_scroll_view_) {
      const int left_inset =
          (tab_strip_view_->pinned_left_overflow_indicator_ &&
           tab_strip_view_->pinned_left_overflow_indicator_->GetVisible())
              ? tab_strip_view_->pinned_left_overflow_indicator_->overlap()
              : 0;
      const int right_inset =
          tab_strip_view_->pinned_right_overflow_indicator_
              ? tab_strip_view_->pinned_right_overflow_indicator_->overlap()
              : 0;
      hit_bounds.Inset(gfx::Insets::TLBR(0, left_inset, 0, right_inset));
    } else if (target == tab_strip_view_->unpinned_tabs_scroll_view_ &&
               tab_strip_view_->unpinned_left_overflow_indicator_) {
      const bool has_pinned =
          tab_strip_view_->pinned_tabs_scroll_view_ &&
          tab_strip_view_->pinned_tabs_scroll_view_->width() > 0;
      const int left_inset =
          (has_pinned ||
           tab_strip_view_->unpinned_left_overflow_indicator_->GetVisible())
              ? tab_strip_view_->unpinned_left_overflow_indicator_->overlap()
              : 0;
      hit_bounds.Inset(gfx::Insets::TLBR(0, left_inset, 0, 0));
    }
    return target->GetMirroredRect(hit_bounds).Intersects(rect);
  }

 private:
  const raw_ptr<const TabStripView> tab_strip_view_;
};

class TabStripView::TargetViewsTracker : public views::ViewObserver {
 public:
  explicit TargetViewsTracker(TabStripOrientation orientation)
      : orientation_(orientation) {}
  TargetViewsTracker(const TargetViewsTracker&) = delete;
  TargetViewsTracker& operator=(const TargetViewsTracker&) = delete;
  ~TargetViewsTracker() override = default;

  // ViewObserver:
  void OnViewIsDeleting(views::View* observed_view) override {
    RemoveView(observed_view);
  }
  void OnViewRemovedFromWidget(views::View* observed_view) override {
    RemoveView(observed_view);
  }
  void OnViewBoundsChanged(views::View* observed_view) override {
    CheckTrackedViewsSize();
  }
  void OnViewPreferredSizeChanged(views::View* observed_view) override {
    CheckTrackedViewsSize();
  }

  void SetViews(views::View* primary_view,
                views::View* secondary_view = nullptr) {
    Clear();
    if (primary_view) {
      primary_view_ = primary_view;
      observations_.AddObservation(primary_view);
    }
    if (secondary_view && secondary_view != primary_view) {
      secondary_view_ = secondary_view;
      observations_.AddObservation(secondary_view);
    }
  }

  void RemoveView(views::View* view) {
    if (!view || !observations_.IsObservingSource(view)) {
      return;
    }
    if (view == primary_view_) {
      primary_view_ = nullptr;
    }
    if (view == secondary_view_) {
      secondary_view_ = nullptr;
    }
    observations_.RemoveObservation(view);
    if (!observations_.IsObservingAnySource()) {
      on_reached_target_size_cb_.Reset();
    }
  }

  void RemoveViewsInContainer(const views::View* container) {
    if (!container) {
      return;
    }
    if (primary_view_ && container->Contains(primary_view_)) {
      RemoveView(primary_view_);
    }
    if (secondary_view_ && container->Contains(secondary_view_)) {
      RemoveView(secondary_view_);
    }
  }

  void Clear() {
    primary_view_ = nullptr;
    secondary_view_ = nullptr;
    observations_.RemoveAllObservations();
    on_reached_target_size_cb_.Reset();
  }

  views::View* primary_view() const { return primary_view_; }
  views::View* secondary_view() const { return secondary_view_; }
  bool empty() const { return !observations_.IsObservingAnySource(); }

  // Returns true if all tracked views are at their target size based on
  // orientation.
  bool AreViewsAtTargetSize() const {
    for (views::View* view : {primary_view_.get(), secondary_view_.get()}) {
      if (!view) {
        continue;
      }
      if (orientation_ == TabStripOrientation::kVertical) {
        if (view->height() != view->GetPreferredSize().height()) {
          return false;
        }
      } else {
        if (view->width() != GetTabStripViewTargetBounds(view).width()) {
          return false;
        }
      }
    }
    return true;
  }

  void SetOnReachedTargetSizeCallback(
      base::OnceClosure on_reached_target_size_cb) {
    on_reached_target_size_cb_ = std::move(on_reached_target_size_cb);
    CheckTrackedViewsSize();
  }

 private:
  void CheckTrackedViewsSize() {
    if (observations_.IsObservingAnySource() && AreViewsAtTargetSize() &&
        on_reached_target_size_cb_) {
      std::move(on_reached_target_size_cb_).Run();
    }
  }

  const TabStripOrientation orientation_;
  raw_ptr<views::View> primary_view_ = nullptr;
  raw_ptr<views::View> secondary_view_ = nullptr;
  base::OnceClosure on_reached_target_size_cb_;
  base::ScopedMultiSourceObservation<views::View, views::ViewObserver>
      observations_{this};
};

TabStripView::TabStripView(RootTabCollectionNode* collection_node)
    : orientation_(collection_node->orientation()),
      collection_node_(CHECK_DEREF(collection_node)),
      are_separators_hidden_(ShouldHideSeparators()),
      target_views_tracker_(
          std::make_unique<TargetViewsTracker>(orientation_)) {
  // Paint to a layer and mask to bounds to prevent tabs from overflowing and
  // drawing outside the window boundaries on Linux when the window is small.
  // This is configured here rather than a higher-level container so that drop
  // shadows are not clipped.
  SetPaintToLayer();
  layer()->SetFillsBoundsOpaquely(false);
  layer()->SetMasksToBounds(true);

  SetLayoutManager(std::make_unique<TabStripViewLayout>(orientation_));
  SetProperty(views::kElementIdentifierKey, kTabStripElementId);
  GetViewAccessibility().SetRole(ax::mojom::Role::kTabList);
  GetViewAccessibility().SetIsMultiselectable(true);

  pinned_tabs_scroll_view_ = AddChildView(std::make_unique<views::ScrollView>(
      views::ScrollView::ScrollWithLayers::kEnabled));
  SetScrollViewProperties(pinned_tabs_scroll_view_);

  auto* const tabs_separator = AddChildView(std::make_unique<FrameSeparator>());
  tabs_separator->SetColorId(kColorTabDividerFrameActive);
  tabs_separator->SetInactiveColorId(kColorTabDividerFrameInactive);
  tabs_separator_ = tabs_separator;

  unpinned_tabs_scroll_view_ = AddChildView(std::make_unique<views::ScrollView>(
      views::ScrollView::ScrollWithLayers::kEnabled));
  SetScrollViewProperties(unpinned_tabs_scroll_view_);

  if (orientation_ == TabStripOrientation::kHorizontal) {
    unpinned_tab_scroll_type_recorder_ =
        std::make_unique<tabs::UnpinnedTabScrollTypeRecorder>(
            unpinned_tabs_scroll_view_);
    unpinned_tab_scrollable_state_recorder_ =
        std::make_unique<tabs::UnpinnedTabScrollableStateRecorder>(
            unpinned_tabs_scroll_view_);
    tab_scroll_button_container_ =
        AddChildView(std::make_unique<TabScrollButtonContainer>(
            collection_node_->GetController()->GetBrowserView()->browser()));
    tab_scroll_button_container_->SetScrollView(unpinned_tabs_scroll_view_);
  }

  collection_node->set_add_child_to_node(base::BindRepeating(
      &TabStripView::AddScrollViewContents, base::Unretained(this)));

  collection_node->set_remove_child_from_node(base::BindRepeating(
      &TabStripView::RemoveScrollViewContents, base::Unretained(this)));

  if (tab_scroll_button_container_) {
    callback_subscriptions_.emplace_back(
        tab_scroll_button_container_->AddVisibleChangedCallback(
            base::BindRepeating(&TabStripView::OnScrollButtonsVisibilityChanged,
                                base::Unretained(this))));
    callback_subscriptions_.emplace_back(
        tab_scroll_button_container_->RegisterOnMouseEnteredCallback(
            base::BindRepeating(&TabStripView::HideHoverCard,
                                base::Unretained(this),
                                HoverCardUpdateType::kHover)));
    if (PrefService* prefs = GetPrefs()) {
      pref_change_registrar_.Init(prefs);
      pref_change_registrar_.Add(
          prefs::kTabScrollButtonsPinnedToTabstrip,
          base::BindRepeating(&TabStripView::InvalidateLayout,
                              base::Unretained(this), false));
    }
  }

  callback_subscriptions_.emplace_back(
      CHECK_DEREF(collection_node_->GetController())
          .animation_coordinator()
          .RegisterOnAnimationStateChangedCallback(
              base::BindRepeating(&TabStripView::OnLayoutAnimationStateChanged,
                                  base::Unretained(this))));

  SetNotifyEnterExitOnChild(true);
}

TabStripView::~TabStripView() {
  if (pinned_tabs_scroll_view_) {
    pinned_tabs_scroll_view_->SetEventTargeter(nullptr);
  }
  if (unpinned_tabs_scroll_view_) {
    unpinned_tabs_scroll_view_->SetEventTargeter(nullptr);
  }
  pinned_left_overflow_indicator_ = nullptr;
  pinned_right_overflow_indicator_ = nullptr;
  unpinned_left_overflow_indicator_ = nullptr;
  unpinned_right_overflow_indicator_ = nullptr;
  if (tab_scroll_button_container_) {
    tab_scroll_button_container_->SetScrollView(nullptr);
  }
}

void TabStripView::Layout(PassKey) {
  {
    // Suppress mid-layout UpdateScrollViewLayers() callbacks from
    // BeforeApplyLayout() / ScrollView::Layout() while bounds are stale.
    base::AutoReset<bool> in_layout(&is_in_layout_, true);
    LayoutSuperclass<views::View>(this);
  }
  UpdateScrollViewLayers();
  if (tab_scroll_button_container_) {
    // ScrollView layout can update the scroll range or clamp the offset without
    // firing scroll callbacks.
    tab_scroll_button_container_->UpdateButtonStates();
  }
}

views::View::Views TabStripView::GetChildrenInZOrder() {
  views::View::Views children = views::View::GetChildrenInZOrder();
  if (orientation_ == TabStripOrientation::kHorizontal &&
      ShouldDrawPinnedAboveUnpinned()) {
    auto pinned_it = std::ranges::find(children, pinned_tabs_scroll_view_);
    auto unpinned_it = std::ranges::find(children, unpinned_tabs_scroll_view_);
    if (pinned_it != children.end() && unpinned_it != children.end() &&
        pinned_it < unpinned_it) {
      std::iter_swap(pinned_it, unpinned_it);
    }
  }
  return children;
}

void TabStripView::AddedToWidget() {
  views::Widget* const widget = GetWidget();
  widget_observation_.Observe(widget);
  if (tab_scroll_button_container_) {
    if (views::FocusManager* focus_manager = GetFocusManager()) {
      focus_manager->AddFocusChangeListener(this);
    }
  }
  if (widget->IsVisible()) {
    is_first_window_presentation_ = false;
  }
}

void TabStripView::RemovedFromWidget() {
  scroll_hover_refresh_timer_.Stop();
  if (tab_scroll_button_container_) {
    if (views::FocusManager* focus_manager = GetFocusManager()) {
      focus_manager->RemoveFocusChangeListener(this);
    }
  }
  widget_observation_.Reset();
}

void TabStripView::OnMouseEntered(const ui::MouseEvent& event) {
  mouse_entered_tabstrip_time_ = base::TimeTicks::Now();
  has_reported_time_mouse_entered_to_switch_ = false;
}

void TabStripView::OnMouseExited(const ui::MouseEvent& event) {
  scroll_hover_refresh_timer_.Stop();
  HideHoverCard(HoverCardUpdateType::kHover);
}

void TabStripView::OnBoundsChanged(const gfx::Rect& previous_bounds) {
  if (previous_bounds.size() != size()) {
    collection_node_->GetController()->InvalidateHoverState();
    HideHoverCard(HoverCardUpdateType::kAnimating);
  }
}

void TabStripView::OnWidgetActivationChanged(views::Widget* widget,
                                             bool active) {
  if (active &&
      ui::AXPlatform::GetInstance().active_assistive_tech() ==
          ui::AssistiveTech::kJaws &&
      ui::AXPlatform::GetInstance().JawsNeedsTabSelectionEvent()) {
    // When the browser window is activated, set the accessible selection and
    // fire a selection event on the currently active tab to help older
    // versions of JAWS restore per-tab settings when switching windows.
    if (const tabs::TabInterface* active_tab =
            collection_node_->GetController()->GetActiveTab()) {
      if (TabCollectionNode* active_node =
              collection_node_->GetNodeForHandle(active_tab->GetHandle())) {
        if (views::View* active_view = active_node->view()) {
          active_view->GetViewAccessibility().SetIsSelected(true);
          active_view->GetViewAccessibility().NotifyEvent(
              ax::mojom::Event::kSelection, true);
        }
      }
    }
  }

  HideHoverCard(HoverCardUpdateType::kEvent);
}

void TabStripView::OnWidgetVisibilityChanged(views::Widget* widget,
                                             bool visible) {
  if (visible && is_first_window_presentation_) {
    is_first_window_presentation_ = false;
    // Only scroll-in the active tab for the first window presentation.
    OnActiveTabChanged(collection_node_->GetController()->GetActiveTab());
  }
}

void TabStripView::OnWidgetBoundsChanged(views::Widget* widget,
                                         const gfx::Rect& new_bounds) {
  SynthesizeMouseMoveWithoutHoverCardUpdate(widget,
                                            collection_node_->GetController());
}

void TabStripView::OnDidChangeFocus(views::View* focused_before,
                                    views::View* focused_now) {
  if (focused_now && tab_scroll_button_container_ &&
      tab_scroll_button_container_->Contains(focused_now)) {
    HideHoverCard(HoverCardUpdateType::kFocus);
  }
}

void TabStripView::OnChildrenAdded(const tabs::TabCollectionNodes& handles) {
  UpdateSeparatorVisibility();

  const tabs::TabInterface* active_tab =
      collection_node_->GetController()->GetActiveTab();
  if (is_first_window_presentation_ || !active_tab) {
    return;
  }

  const tabs::TabInterface* last_new_tab = nullptr;
  for (const auto& handle : handles) {
    if (const auto* tab_handle = std::get_if<tabs::TabHandle>(&handle)) {
      tabs::TabInterface* new_tab = tab_handle->Get();
      if (new_tab && new_tab != active_tab) {
        last_new_tab = new_tab;
      }
    }
  }

  if (last_new_tab) {
    ScrollToFitTabs(active_tab, last_new_tab);
  }
}

void TabStripView::OnChildrenRemoved() {
  if (collection_node_->GetController()->IsClosingAllTabs()) {
    return;
  }
  UpdateSeparatorVisibility();
}

void TabStripView::InvalidateZOrder() {
  auto invalidate_node = [](this const auto& self,
                            const TabCollectionNode& node) -> void {
    for (const auto& child : node.children()) {
      self(*child);
    }
    if (auto* z_order_manager =
            views::AsViewClass<TabCollectionZOrderManager>(node.view())) {
      z_order_manager->InvalidateZOrder();
    }
  };
  invalidate_node(*collection_node_);
}

void TabStripView::OnChildMoved(TabCollectionNode* moved_node) {
  CHECK(moved_node);

  if (is_first_window_presentation_ ||
      collection_node_->GetController()->GetDragHandler().IsDragging()) {
    return;
  }

  const tabs::TabInterface* active_tab =
      collection_node_->GetController()->GetActiveTab();

  bool is_active_tab = false;
  if (active_tab) {
    if (moved_node->type() == TabCollectionNode::Type::TAB) {
      is_active_tab = (moved_node->GetTabInterface() == active_tab);
    } else if (moved_node->type() == TabCollectionNode::Type::SPLIT) {
      is_active_tab = moved_node->Contains(active_tab->GetHandle());
    }
  }

  const views::View* focused_view =
      GetFocusManager() ? GetFocusManager()->GetFocusedView() : nullptr;
  views::View* view = moved_node->view();
  bool has_focus = view && focused_view && view->Contains(focused_view);

  if (is_active_tab || has_focus) {
    switch (moved_node->type()) {
      case TabCollectionNode::Type::TAB: {
        OnActiveTabChanged(moved_node->GetTabInterface());
        break;
      }
      case TabCollectionNode::Type::SPLIT:
      case TabCollectionNode::Type::GROUP:
        ScrollToFitViews(view, nullptr);
        break;
      case TabCollectionNode::Type::TABSTRIP:
      case TabCollectionNode::Type::PINNED:
      case TabCollectionNode::Type::UNPINNED:
        break;
    }
  }
}

void TabStripView::OnActiveTabChanged(const tabs::TabInterface* active_tab) {
  if (!active_tab) {
    return;
  }

  // Expand group if the activated tab is within a collapsed group unless
  // we are header dragging the collapsed group.
  TabStripCollectionController* const controller =
      collection_node_->GetController();
  const TabDragController* const drag_controller =
      controller->GetDragHandler().GetDragController();
  if (active_tab->GetGroup().has_value() &&
      (!drag_controller ||
       drag_controller->group_header_id() != active_tab->GetGroup())) {
    const TabGroup* const tab_group =
        active_tab->GetBrowserWindowInterface()
            ->GetTabStripModel()
            ->group_model()
            ->GetTabGroup(active_tab->GetGroup().value());
    if (tab_group && tab_group->visual_data()->is_collapsed()) {
      controller->ToggleTabGroupCollapsedState(
          tab_group, ToggleTabGroupCollapsedStateOrigin::kTabsSelected);
    }
  }

  if (!is_first_window_presentation_ &&
      !controller->GetDragHandler().IsDragging()) {
    TabCollectionNode* activated_node =
        collection_node_->GetNodeForHandle(active_tab->GetHandle());
    CHECK(activated_node);
    ScrollToFitViews(activated_node->view(), nullptr);
  }
}

void TabStripView::OnTabDragEnded() {
  ScrollToFitTabs(collection_node_->GetController()->GetActiveTab(), nullptr);
  if (views::View* primary_view = target_views_tracker_->primary_view()) {
    if (pinned_tabs_container_view_->Contains(primary_view)) {
      pinned_tabs_scroll_view_->InvalidateLayout();
    } else if (unpinned_tabs_container_view_->Contains(primary_view)) {
      unpinned_tabs_scroll_view_->InvalidateLayout();
    }
  }
}

void TabStripView::ScrollToFitTabs(const tabs::TabInterface* active_tab,
                                   const tabs::TabInterface* new_tab) {
  if (!active_tab && !new_tab) {
    return;
  }

  if (collection_node_->GetController()->GetDragHandler().IsDragging()) {
    return;
  }

  TabCollectionNode* active_node =
      active_tab ? collection_node_->GetNodeForHandle(active_tab->GetHandle())
                 : nullptr;
  TabCollectionNode* new_node =
      new_tab ? collection_node_->GetNodeForHandle(new_tab->GetHandle())
              : nullptr;

  ScrollToFitViews(active_node ? active_node->view() : nullptr,
                   new_node ? new_node->view() : nullptr);
}

void TabStripView::ScrollToFitViews(views::View* view1, views::View* view2) {
  views::View* primary_view = (view1 && Contains(view1)) ? view1 : nullptr;
  views::View* secondary_view = (view2 && Contains(view2)) ? view2 : nullptr;
  if (!primary_view && !secondary_view) {
    return;
  }

  // If a scroll request is active, restore normal overflow visuals and clear
  // pending callbacks before servicing the new target views.
  if (!target_views_tracker_->empty()) {
    EnableOverflowVisuals(pinned_tabs_scroll_view_);
    EnableOverflowVisuals(unpinned_tabs_scroll_view_);
  }

  target_views_tracker_->SetViews(primary_view, secondary_view);

  bool has_pinned = false;
  bool has_unpinned = false;
  if (primary_view) {
    if (pinned_tabs_container_view_->Contains(primary_view)) {
      has_pinned = true;
    } else {
      has_unpinned = true;
    }
  }
  if (secondary_view) {
    if (pinned_tabs_container_view_->Contains(secondary_view)) {
      has_pinned = true;
    } else {
      has_unpinned = true;
    }
  }

  if (has_pinned) {
    pinned_tabs_scroll_view_->RegisterPostLayoutCallback(base::BindRepeating(
        &TabStripView::EnsureViewsVisibleInViewportPostLayout,
        base::Unretained(this)));
  }
  if (has_unpinned) {
    unpinned_tabs_scroll_view_->RegisterPostLayoutCallback(base::BindRepeating(
        &TabStripView::EnsureViewsVisibleInViewportPostLayout,
        base::Unretained(this)));
  }
}

void TabStripView::RecordMousePressedInTab() {
  if (mouse_entered_tabstrip_time_.has_value() &&
      !has_reported_time_mouse_entered_to_switch_) {
    if (orientation_ == TabStripOrientation::kVertical) {
      DEPRECATED_UMA_HISTOGRAM_MEDIUM_TIMES(
          "TabStrip.Vertical.TimeToSwitch",
          base::TimeTicks::Now() - mouse_entered_tabstrip_time_.value());
    } else {
      DEPRECATED_UMA_HISTOGRAM_MEDIUM_TIMES(
          "TabStrip.TimeToSwitch",
          base::TimeTicks::Now() - mouse_entered_tabstrip_time_.value());
    }
    has_reported_time_mouse_entered_to_switch_ = true;
  }
}

bool TabStripView::IsFocusInTabStrip() {
  return GetFocusManager() && Contains(GetFocusManager()->GetFocusedView());
}

views::View* TabStripView::GetPrimaryScrollTargetForTesting() const {
  return target_views_tracker_ ? target_views_tracker_->primary_view()
                               : nullptr;
}

views::View* TabStripView::GetSecondaryScrollTargetForTesting() const {
  return target_views_tracker_ ? target_views_tracker_->secondary_view()
                               : nullptr;
}

PinnedTabContainerView* TabStripView::GetPinnedTabsContainer() const {
  return pinned_tabs_container_view_;
}

UnpinnedTabContainerView* TabStripView::GetUnpinnedTabsContainer() const {
  return unpinned_tabs_container_view_;
}

TabScrollButtonContainer* TabStripView::GetScrollButtonContainer() const {
  return tab_scroll_button_container_;
}

bool TabStripView::IsTabScrollButtonsPinned() const {
  PrefService* prefs = GetPrefs();
  return prefs ? prefs->GetBoolean(prefs::kTabScrollButtonsPinnedToTabstrip)
               : true;
}

void TabStripView::SetLeadingOverlap(int leading_overlap) {
  if (leading_overlap != leading_overlap_) {
    leading_overlap_ = leading_overlap;
    UpdateScrollViewLayers();
  }
}

void TabStripView::SetTrailingOverlap(int trailing_overlap) {
  if (trailing_overlap != trailing_overlap_) {
    trailing_overlap_ = trailing_overlap;
    InvalidateLayout(/*avoid_propagate_during_layout=*/true);
  }
}

gfx::Rect TabStripView::GetUnmirroredScrollViewUnmaskedBounds(
    const views::ScrollView* scroll_view) const {
  CHECK(scroll_view);
  gfx::Rect bounds = scroll_view->GetLocalBounds();
  if (orientation_ != TabStripOrientation::kHorizontal) {
    return bounds;
  }

  int left_inset = 0;
  int right_inset = 0;
  if (scroll_view == pinned_tabs_scroll_view_) {
    if (pinned_left_overflow_indicator_ &&
        pinned_left_overflow_indicator_->GetVisible()) {
      left_inset = pinned_left_overflow_indicator_->overlap();
    }
    if (pinned_right_overflow_indicator_ &&
        pinned_right_overflow_indicator_->GetVisible()) {
      right_inset = pinned_right_overflow_indicator_->overlap();
    }
  } else if (scroll_view == unpinned_tabs_scroll_view_) {
    if (unpinned_left_overflow_indicator_ &&
        unpinned_left_overflow_indicator_->GetVisible()) {
      left_inset = unpinned_left_overflow_indicator_->overlap();
    }
  }
  bounds.Inset(gfx::Insets::TLBR(0, left_inset, 0, right_inset));
  return bounds;
}

gfx::Rect TabStripView::GetScrollViewUnmaskedBounds(
    const views::ScrollView* scroll_view) const {
  CHECK(scroll_view);
  return scroll_view->GetMirroredRect(
      GetUnmirroredScrollViewUnmaskedBounds(scroll_view));
}

void TabStripView::UpdateScrollViewViewportClip(
    views::ScrollView* scroll_view) {
  CHECK(scroll_view);
  views::View* const contents = scroll_view->contents();
  if (!contents) {
    return;
  }
  views::View* const viewport = contents->parent();
  CHECK(viewport);
  ui::Layer* const viewport_layer = viewport->layer();
  CHECK(viewport_layer);

  const gfx::Rect unmasked_bounds =
      GetUnmirroredScrollViewUnmaskedBounds(scroll_view);
  if (unmasked_bounds == scroll_view->GetLocalBounds()) {
    viewport_layer->SetClipRect(gfx::Rect());
    return;
  }
  if (unmasked_bounds.IsEmpty()) {
    // An empty clip rect means unclipped, so use a 1x1 rect at (-2, -2),
    // safely outside the (0, 0) origin, to clip the entire viewport.
    constexpr gfx::Rect kFullyClippedRect(-2, -2, 1, 1);
    viewport_layer->SetClipRect(kFullyClippedRect);
    return;
  }
  viewport_layer->SetClipRect(unmasked_bounds);
}

void TabStripView::SetCollapsedState(bool is_collapsed) {
  if (is_collapsed != is_collapsed_) {
    is_collapsed_ = is_collapsed;
    InvalidateLayout();
  }
}

void TabStripView::SetIsAnimatingSize(bool is_animating) {
  for (views::ScrollView* scroll_view :
       {pinned_tabs_scroll_view_, unpinned_tabs_scroll_view_}) {
    // Scrollbars are not visible in the horizontal orientation so only update
    // for the vertical orientation.
    if (scroll_view && orientation_ == TabStripOrientation::kVertical) {
      if (auto* scroll_bar = views::AsViewClass<VerticalTabStripScrollBar>(
              scroll_view->vertical_scroll_bar())) {
        scroll_bar->SetIsAnimatingSize(is_animating);
      }
    }
  }
}

bool TabStripView::IsPositionInWindowCaption(const gfx::Point& point) {
  for (views::View* child : children()) {
    if (!child->GetVisible()) {
      continue;
    }

    gfx::Point point_in_child = point;
    ConvertPointToTarget(this, child, &point_in_child);
    if (!child->HitTestPoint(point_in_child)) {
      continue;
    }

    if (TabScrollButtonContainer* scroll_button_container =
            views::AsViewClass<TabScrollButtonContainer>(child)) {
      return scroll_button_container->IsPositionInWindowCaption(point_in_child);
    }

    auto* scroll_view = views::AsViewClass<views::ScrollView>(child);
    if (!scroll_view) {
      return true;
    }

    if (scroll_view->vertical_scroll_bar()->GetVisible()) {
      gfx::Point point_in_sb = point_in_child;
      ConvertPointToTarget(scroll_view, scroll_view->vertical_scroll_bar(),
                           &point_in_sb);
      if (scroll_view->vertical_scroll_bar()->HitTestPoint(point_in_sb)) {
        return false;
      }
    }

    if (scroll_view->contents()) {
      gfx::Point point_in_content = point_in_child;
      ConvertPointToTarget(scroll_view, scroll_view->contents(),
                           &point_in_content);
      if (scroll_view->contents()->HitTestPoint(point_in_content)) {
        return false;
      }
    }
    return true;
  }

  return true;
}

views::View* TabStripView::AddScrollViewContents(
    std::unique_ptr<views::View> view) {
  if (auto* container =
          views::AsViewClass<UnpinnedTabContainerView>(view.get())) {
    CHECK(!unpinned_tabs_container_view_);
    unpinned_tabs_container_view_ = container;
    if (orientation_ == TabStripOrientation::kHorizontal) {
      unpinned_leading_edge_paint_scheduled_subscription_ =
          container->RegisterLeadingEdgePaintScheduledCallback(
              base::BindRepeating(
                  &TabStripView::SchedulePaintPinnedTrailingSeparator,
                  base::Unretained(this)));
    }
    views::View* const added =
        unpinned_tabs_scroll_view_->SetContents(std::move(view));
    UpdateScrollViewViewportClip(unpinned_tabs_scroll_view_);
    return added;
  }
  // `view` should only ever be UnpinnedTabContainerView or
  // PinnedTabContainerView.
  auto* container = views::AsViewClass<PinnedTabContainerView>(view.get());
  CHECK(container);
  CHECK(!pinned_tabs_container_view_);
  pinned_tabs_container_view_ = container;
  views::View* const added =
      pinned_tabs_scroll_view_->SetContents(std::move(view));
  UpdateScrollViewViewportClip(pinned_tabs_scroll_view_);
  return added;
}

void TabStripView::RemoveScrollViewContents(views::View* view) {
  CHECK(view);
  CHECK(view->parent());
  CHECK(view->parent()->layer());
  if (views::IsViewClass<UnpinnedTabContainerView>(view)) {
    CHECK_EQ(view, unpinned_tabs_container_view_);
    unpinned_leading_edge_paint_scheduled_subscription_ = {};
    view->parent()->layer()->SetClipRect(gfx::Rect());
    unpinned_tabs_container_view_ = nullptr;
    unpinned_tabs_scroll_view_->SetContents(nullptr);
    return;
  }
  if (views::IsViewClass<PinnedTabContainerView>(view)) {
    CHECK_EQ(view, pinned_tabs_container_view_);
    view->parent()->layer()->SetClipRect(gfx::Rect());
    pinned_tabs_container_view_ = nullptr;
    pinned_tabs_scroll_view_->SetContents(nullptr);
    return;
  }
  // `view` should only ever be UnpinnedTabContainerView or
  // PinnedTabContainerView.
  NOTREACHED();
}

void TabStripView::SetScrollViewProperties(views::ScrollView* scroll_view) {
  scroll_view->SetUseContentsPreferredSize(true);
  scroll_view->SetBackgroundColor(std::nullopt);
  if (orientation_ == TabStripOrientation::kVertical) {
    scroll_view->SetHorizontalScrollBarMode(
        views::ScrollView::ScrollBarMode::kDisabled);
    scroll_view->SetOverflowGradientMask(
        views::ScrollView::GradientDirection::kVertical);
    scroll_view->SetVerticalScrollBar(
        std::make_unique<VerticalTabStripScrollBar>(
            collection_node_->GetController()->GetStateController()));
  } else {
    scroll_view->SetHorizontalScrollBarMode(
        views::ScrollView::ScrollBarMode::kHiddenButEnabled);
    scroll_view->SetVerticalScrollBarMode(
        views::ScrollView::ScrollBarMode::kDisabled);
    scroll_view->SetTreatAllScrollEventsAsHorizontal(true);
    scroll_view->SetDrawOverflowIndicator(false);

    auto left_indicator =
        std::make_unique<HorizontalTabStripOverflowIndicatorView>(
            views::OverflowIndicatorAlignment::kLeft);
    HorizontalTabStripOverflowIndicatorView* const left_indicator_ptr =
        left_indicator.get();
    if (scroll_view == pinned_tabs_scroll_view_) {
      pinned_left_overflow_indicator_ = left_indicator_ptr;
    } else if (scroll_view == unpinned_tabs_scroll_view_) {
      unpinned_left_overflow_indicator_ = left_indicator_ptr;
    }
    scroll_view->SetCustomOverflowIndicator(
        views::OverflowIndicatorAlignment::kLeft, std::move(left_indicator),
        HorizontalTabStripOverflowIndicatorView::GetMaxTotalThickness(),
        /*fills_opaquely=*/false);
    callback_subscriptions_.emplace_back(
        left_indicator_ptr->AddVisibleChangedCallback(base::BindRepeating(
            &TabStripView::UpdateScrollViewLayers, base::Unretained(this))));

    auto right_indicator =
        std::make_unique<HorizontalTabStripOverflowIndicatorView>(
            views::OverflowIndicatorAlignment::kRight);
    if (scroll_view == pinned_tabs_scroll_view_) {
      pinned_right_overflow_indicator_ = right_indicator.get();
    } else if (scroll_view == unpinned_tabs_scroll_view_) {
      unpinned_right_overflow_indicator_ = right_indicator.get();
    }
    scroll_view->SetCustomOverflowIndicator(
        views::OverflowIndicatorAlignment::kRight, std::move(right_indicator),
        scroll_view == pinned_tabs_scroll_view_
            ? HorizontalTabStripOverflowIndicatorView::GetMaxTotalThickness()
            : HorizontalTabStripOverflowIndicatorView::kShadowThickness,
        /*fills_opaquely=*/false);
    if (scroll_view == pinned_tabs_scroll_view_) {
      callback_subscriptions_.emplace_back(
          pinned_right_overflow_indicator_->AddVisibleChangedCallback(
              base::BindRepeating(&TabStripView::UpdateScrollViewLayers,
                                  base::Unretained(this))));
    }
    scroll_view->SetEventTargeter(std::make_unique<views::ViewTargeter>(
        std::make_unique<ScrollViewTargeter>(this)));
  }
  callback_subscriptions_.emplace_back(
      scroll_view->AddContentsScrolledCallback(base::BindRepeating(
          &TabStripView::OnContentsScrolled, base::Unretained(this))));
}

PrefService* TabStripView::GetPrefs() const {
  BrowserView* browser_view =
      collection_node_->GetController()->GetBrowserView();
  if (!browser_view || !browser_view->browser()) {
    return nullptr;
  }
  Profile* profile = browser_view->browser()->GetProfile();
  return profile ? profile->GetPrefs() : nullptr;
}

void TabStripView::EnsureViewsVisibleInViewportPostLayout(
    views::ScrollView* scroll_view) {
  // Explicitly re-register only as needed.
  scroll_view->RegisterPostLayoutCallback(base::DoNothing());

  // Guard against views being removed from the tree between frames. Dragging a
  // view out of the visible bounds will also trigger a scroll naturally.
  if (!target_views_tracker_ || target_views_tracker_->empty() ||
      collection_node_->GetController()->GetDragHandler().IsDragging()) {
    EnableOverflowVisuals(scroll_view);
    return;
  }

  gfx::Rect combined_bounds;
  bool has_valid_views = false;

  for (views::View* view : {target_views_tracker_->primary_view(),
                            target_views_tracker_->secondary_view()}) {
    if (view && Contains(view) && scroll_view->contents()->Contains(view)) {
      gfx::Rect view_bounds = GetBoundsInScrollViewContents(view, scroll_view);
      if (!has_valid_views) {
        combined_bounds = view_bounds;
        has_valid_views = true;
      } else {
        combined_bounds.Union(view_bounds);
      }
    }
  }

  if (!has_valid_views) {
    EnableOverflowVisuals(scroll_view);
    return;
  }

  const bool is_vertical = orientation_ == TabStripOrientation::kVertical;

  // Handle the case where the scroll view is currently not in an overflow
  // state. In such a case the tracked views will be visible in the scroll
  // view's viewport without scrolling.
  const bool is_overflowing =
      is_vertical ? scroll_view->IsVerticalContentOverflowing()
                  : scroll_view->IsHorizontalContentOverflowing();
  if (!is_overflowing) {
    // It may be the case that a tracked view is not at its target height
    // (i.e. it was activated as it is being animated in). In such a case
    // disable overflow visuals to prevent jank that can occur if content view
    // bounds are changed in quick succession.
    if (!target_views_tracker_->AreViewsAtTargetSize()) {
      DisableOverflowVisuals(scroll_view);
      target_views_tracker_->SetOnReachedTargetSizeCallback(
          base::BindOnce(&TabStripView::EnsureViewsVisibleInViewportPostLayout,
                         base::Unretained(this), scroll_view));
    } else {
      // Always exit with overflow visuals enabled.
      EnableOverflowVisuals(scroll_view);
    }
    return;
  }

  gfx::Rect opaque_visible_rect =
      GetOpaqueVisibleRectForScrollTarget(scroll_view, combined_bounds);

  // If the combined bounds don't fit in the viewport, fall back to prioritizing
  // the active (primary) tab. If the primary tab belongs to a different scroll
  // view (e.g. pinned tab while checking the unpinned scroll view),
  // `Contains(primary_view)` is false, safely skipping this fallback check for
  // this scroll view.
  const int combined_size =
      is_vertical ? combined_bounds.height() : combined_bounds.width();
  const int viewport_size =
      is_vertical ? opaque_visible_rect.height() : opaque_visible_rect.width();
  if (combined_size > viewport_size && !target_views_tracker_->empty()) {
    views::View* primary_view = target_views_tracker_->primary_view();
    if (primary_view && scroll_view->contents()->Contains(primary_view)) {
      combined_bounds =
          GetBoundsInScrollViewContents(primary_view, scroll_view);
      opaque_visible_rect =
          GetOpaqueVisibleRectForScrollTarget(scroll_view, combined_bounds);
    }
  }

  // Determine the adjustment required to fit the combined target views bounds
  // into the visible content view bounds.
  gfx::Rect adjusted_bounds = combined_bounds;
  adjusted_bounds.AdjustToFit(scroll_view->GetVisibleRect());

  // Calculate the required scroll offset for the visible content bounds (the
  // reverse of the target bounds adjustment).
  const int diff = is_vertical ? combined_bounds.y() - adjusted_bounds.y()
                               : combined_bounds.x() - adjusted_bounds.x();

  // Calculate the required scroll offset taking into account configured
  // overflow gradients. This is deliberately more than is needed and may or
  // may not apply depending on view position.
  gfx::Rect overflow_adjusted_bounds = combined_bounds;
  overflow_adjusted_bounds.AdjustToFit(opaque_visible_rect);
  int diff_avoid_overflow_gradient =
      is_vertical ? combined_bounds.y() - overflow_adjusted_bounds.y()
                  : combined_bounds.x() - overflow_adjusted_bounds.x();
  if (diff != 0 && diff_avoid_overflow_gradient == 0) {
    diff_avoid_overflow_gradient = diff;
  }

  const gfx::PointF scroll_offset =
      is_vertical
          ? gfx::PointF(0, static_cast<float>(diff_avoid_overflow_gradient))
          : gfx::PointF(static_cast<float>(diff_avoid_overflow_gradient), 0);

  if (diff != 0) {
    // Disable overflow visuals to avoid visual artifacts while scrolling.
    DisableOverflowVisuals(scroll_view);
    scroll_view->ScrollByOffset(scroll_offset);
    scroll_view->RegisterPostLayoutCallback(base::BindRepeating(
        &TabStripView::EnsureViewsVisibleInViewportPostLayout,
        base::Unretained(this)));
    scroll_view->InvalidateLayout();
  } else {
    // Request a final scroll to ensure the tracked views are moved beyond the
    // overflow gradient if necessary.
    if (!scroll_offset.IsOrigin()) {
      scroll_view->ScrollByOffset(scroll_offset);
    }
    EnableOverflowVisuals(scroll_view);
  }
}

void TabStripView::EnableOverflowVisuals(views::ScrollView* scroll_view) {
  // Override the post-layout callback to prevent any scheduled scroll requests
  // from running.
  scroll_view->RegisterPostLayoutCallback(base::DoNothing());
  if (orientation_ == TabStripOrientation::kVertical) {
    scroll_view->SetDrawOverflowIndicator(true);
    scroll_view->SetVerticalScrollBarMode(
        views::ScrollView::ScrollBarMode::kEnabled);

    // Restore normal VerticalTabStripScrollBar scrollbar behavior.
    if (auto* scroll_bar = views::AsViewClass<VerticalTabStripScrollBar>(
            scroll_view->vertical_scroll_bar())) {
      scroll_bar->SetIsAnimatingSize(false);
    }
  }

  // Reset the active view as it is no longer needed after post-activation
  // adjustment for viewport visibility is complete.
  if (target_views_tracker_) {
    target_views_tracker_->RemoveViewsInContainer(scroll_view->contents());
  }
  scroll_view->InvalidateLayout();
}

void TabStripView::DisableOverflowVisuals(views::ScrollView* scroll_view) {
  // If in the vertical orientation also hide scrollbar visuals. This is not
  // needed for horizontal since the scrollbar is not shown.
  if (orientation_ == TabStripOrientation::kVertical) {
    scroll_view->SetDrawOverflowIndicator(false);
    scroll_view->SetVerticalScrollBarMode(
        views::ScrollView::ScrollBarMode::kHiddenButEnabled);

    // Suppress scrollbar visuals to avoid artifacts as views are resized to
    // target bounds whilst simultaneously scrolling to target.
    if (auto* scroll_bar = views::AsViewClass<VerticalTabStripScrollBar>(
            scroll_view->vertical_scroll_bar())) {
      scroll_bar->SetIsAnimatingSize(true);
    }
  }
}

gfx::Rect TabStripView::GetBoundsInScrollViewContents(
    views::View* view,
    views::ScrollView* scroll_view) {
  gfx::Rect bounds = GetTabStripViewTargetBounds(view);
  for (views::View* v = view->parent(); v && v != scroll_view->contents();
       v = v->parent()) {
    bounds = views::View::ConvertRectToTarget(v, v->parent(), bounds);
  }
  return bounds;
}

const HorizontalTabStripOverflowIndicatorView* TabStripView::GetLeftIndicator(
    const views::ScrollView* scroll_view) const {
  return scroll_view == pinned_tabs_scroll_view_
             ? pinned_left_overflow_indicator_.get()
             : unpinned_left_overflow_indicator_.get();
}

const HorizontalTabStripOverflowIndicatorView* TabStripView::GetRightIndicator(
    const views::ScrollView* scroll_view) const {
  return scroll_view == pinned_tabs_scroll_view_
             ? pinned_right_overflow_indicator_.get()
             : unpinned_right_overflow_indicator_.get();
}

gfx::Insets TabStripView::GetHorizontalOverflowIndicatorInsets(
    const views::ScrollView* scroll_view) const {
  if (orientation_ != TabStripOrientation::kHorizontal || !scroll_view) {
    return gfx::Insets();
  }

  const auto* left_indicator = GetLeftIndicator(scroll_view);
  const auto* right_indicator = GetRightIndicator(scroll_view);
  const bool has_pinned =
      pinned_tabs_scroll_view_ && pinned_tabs_scroll_view_->width() > 0;
  const int container_overlap = GetSeamContainerOverlap();
  const bool pinned_right_visible =
      pinned_right_overflow_indicator_ &&
      pinned_right_overflow_indicator_->GetVisible();
  const int leading_overlap =
      std::clamp(leading_overlap_, 0,
                 HorizontalTabStripOverflowIndicatorView::GetMaxOverlap());
  const int left_overlap =
      (scroll_view == unpinned_tabs_scroll_view_ && has_pinned)
          ? (pinned_right_visible ? container_overlap - container_overlap / 2
                                  : container_overlap)
          : leading_overlap;
  const int right_overlap =
      scroll_view == pinned_tabs_scroll_view_ ? container_overlap / 2 : 0;
  return gfx::Insets::TLBR(
      0,
      left_indicator
          ? left_overlap +
                HorizontalTabStripOverflowIndicatorView::kShadowThickness
          : 0,
      0,
      right_indicator
          ? right_overlap +
                HorizontalTabStripOverflowIndicatorView::kShadowThickness
          : 0);
}

gfx::Rect TabStripView::GetOpaqueVisibleRectForScrollTarget(
    views::ScrollView* scroll_view,
    const gfx::Rect& target_bounds) const {
  gfx::Rect opaque_visible_rect = scroll_view->GetOpaqueVisibleRect();
  if (orientation_ == TabStripOrientation::kVertical) {
    return opaque_visible_rect;
  }

  // `ScrollView::GetOpaqueVisibleRect()` only accounts for gradient masks
  // (used by vertical tabs). For horizontal tabs, inset by the painted width
  // of any visible custom overflow indicators (or indicators that will become
  // visible after scrolling `target_bounds` into view) so scrolled-to-fit tabs
  // clear both the indicator shadow and overlap inset.
  const gfx::Rect visible_rect = scroll_view->GetVisibleRect();
  const auto* left_indicator = GetLeftIndicator(scroll_view);
  const auto* right_indicator = GetRightIndicator(scroll_view);
  const gfx::Insets max_insets =
      GetHorizontalOverflowIndicatorInsets(scroll_view);
  const int left_indicator_width =
      left_indicator
          ? std::min(max_insets.left(), std::max(0, target_bounds.x()))
          : 0;
  const int right_indicator_width =
      right_indicator ? std::min(max_insets.right(),
                                 std::max(0, scroll_view->contents()->width() -
                                                 target_bounds.right()))
                      : 0;
  const bool will_show_left =
      left_indicator &&
      (left_indicator->GetVisible() ||
       target_bounds.right() > visible_rect.right() - right_indicator_width);
  const bool will_show_right =
      right_indicator &&
      (right_indicator->GetVisible() ||
       target_bounds.x() < visible_rect.x() + left_indicator_width);
  opaque_visible_rect.Inset(
      gfx::Insets::TLBR(0, will_show_left ? left_indicator_width : 0, 0,
                        will_show_right ? right_indicator_width : 0));
  return opaque_visible_rect;
}

int TabStripView::GetSeamContainerOverlap() const {
  if (!pinned_tabs_scroll_view_ || pinned_tabs_scroll_view_->width() <= 0 ||
      !unpinned_tabs_scroll_view_ || unpinned_tabs_scroll_view_->width() <= 0) {
    return 0;
  }
  return std::clamp(pinned_tabs_scroll_view_->bounds().right() -
                        unpinned_tabs_scroll_view_->bounds().x(),
                    0, TabStyle::Get()->GetTabOverlap());
}

bool TabStripView::ShouldDrawPinnedAboveUnpinned() const {
  const bool unpinned_left_visible =
      unpinned_left_overflow_indicator_ &&
      unpinned_left_overflow_indicator_->GetVisible();
  const bool pinned_right_visible =
      pinned_right_overflow_indicator_ &&
      pinned_right_overflow_indicator_->GetVisible();
  if (unpinned_left_visible != pinned_right_visible) {
    return unpinned_left_visible;
  }

  return false;
}

void TabStripView::UpdateScrollViewLayers() {
  if (orientation_ != TabStripOrientation::kHorizontal || is_in_layout_) {
    return;
  }

  const int leading_overlap =
      std::clamp(leading_overlap_, 0,
                 HorizontalTabStripOverflowIndicatorView::GetMaxOverlap());
  const bool has_pinned =
      pinned_tabs_scroll_view_ && pinned_tabs_scroll_view_->width() > 0;
  const int container_overlap = GetSeamContainerOverlap();
  const bool pinned_right_visible =
      pinned_right_overflow_indicator_ &&
      pinned_right_overflow_indicator_->GetVisible();
  const bool unpinned_left_visible =
      unpinned_left_overflow_indicator_ &&
      unpinned_left_overflow_indicator_->GetVisible();
  const int seam_pinned_overlap =
      (unpinned_left_visible && !pinned_right_visible) ? 0
                                                       : container_overlap / 2;
  const int seam_unpinned_overlap = container_overlap - seam_pinned_overlap;
  if (pinned_left_overflow_indicator_) {
    pinned_left_overflow_indicator_->SetOverlap(leading_overlap);
  }
  if (pinned_right_overflow_indicator_) {
    pinned_right_overflow_indicator_->SetOverlap(seam_pinned_overlap);
  }
  if (unpinned_left_overflow_indicator_) {
    unpinned_left_overflow_indicator_->SetOverlap(
        has_pinned ? seam_unpinned_overlap : leading_overlap);
  }
  UpdateScrollViewViewportClip(pinned_tabs_scroll_view_);
  UpdateScrollViewViewportClip(unpinned_tabs_scroll_view_);

  if (pinned_tabs_scroll_view_) {
    pinned_tabs_scroll_view_->SetPreferredViewportMargins(
        GetHorizontalOverflowIndicatorInsets(pinned_tabs_scroll_view_));
  }
  if (unpinned_tabs_scroll_view_) {
    unpinned_tabs_scroll_view_->SetPreferredViewportMargins(
        GetHorizontalOverflowIndicatorInsets(unpinned_tabs_scroll_view_));
  }

  const bool draw_pinned_above_unpinned = ShouldDrawPinnedAboveUnpinned();
  if (draw_pinned_above_unpinned != is_drawing_pinned_above_unpinned_) {
    is_drawing_pinned_above_unpinned_ = draw_pinned_above_unpinned;
    ReorderLayers();
  }
}

void TabStripView::OnContentsScrolled() {
  UpdateScrollViewLayers();
  HideHoverCard(HoverCardUpdateType::kAnimating);
  ScheduleHoverStateRefreshAfterScroll();
}

void TabStripView::ScheduleHoverStateRefreshAfterScroll() {
  if (!IsMouseHovered()) {
    scroll_hover_refresh_timer_.Stop();
    return;
  }
  constexpr base::TimeDelta kScrollHoverRefreshDelay = base::Milliseconds(100);
  scroll_hover_refresh_timer_.Start(
      FROM_HERE, kScrollHoverRefreshDelay,
      base::BindOnce(&TabStripView::RefreshHoverStateAfterScroll,
                     base::Unretained(this)));
}

void TabStripView::RefreshHoverStateAfterScroll() {
  if (IsMouseHovered()) {
    SynthesizeMouseMoveWithoutHoverCardUpdate(
        GetWidget(), collection_node_->GetController());
  }
}

void TabStripView::HideHoverCard(HoverCardUpdateType update_type) {
  if (TabHoverCardController* hover_card_controller =
          collection_node_->GetController()->GetHoverCardController()) {
    hover_card_controller->UpdateHoverCard(nullptr, update_type);
  }
}

void TabStripView::OnLayoutAnimationStateChanged(bool is_animating) {
  if (is_animating) {
    if (TabHoverCardController* hover_card_controller =
            collection_node_->GetController()->GetHoverCardController();
        hover_card_controller && !layout_animation_hover_card_lock_) {
      layout_animation_hover_card_lock_ =
          hover_card_controller->GetHoverCardHideLock();
    }
  } else {
    layout_animation_hover_card_lock_.reset();
  }
}

void TabStripView::OnScrollButtonsVisibilityChanged() {
  // Only scroll to the active tab if a scroll request isn't already pending
  // (e.g. from adding or activating a tab) to avoid overwriting any tracked
  // secondary target view.
  if (tab_scroll_button_container_->GetVisible() &&
      target_views_tracker_->empty()) {
    ScrollToFitTabs(collection_node_->GetController()->GetActiveTab(), nullptr);
  }
}

bool TabStripView::ShouldHideSeparators() const {
  return orientation_ == TabStripOrientation::kHorizontal &&
         features::IsTabStripDeclutterEnabled() &&
         collection_node_->GetController()->GetTabCount() >=
             TabStyle::kTabStripDeclutterMinTabsForSeparatorHide;
}

void TabStripView::UpdateSeparatorVisibility() {
  const bool should_hide_separators = ShouldHideSeparators();
  if (are_separators_hidden_ == should_hide_separators) {
    return;
  }

  are_separators_hidden_ = should_hide_separators;
  CHECK(pinned_tabs_container_view_);
  CHECK(unpinned_tabs_container_view_);
  pinned_tabs_container_view_->SchedulePaint();
  unpinned_tabs_container_view_->SchedulePaint();
}

void TabStripView::SchedulePaintPinnedTrailingSeparator() {
  CHECK_EQ(orientation_, TabStripOrientation::kHorizontal);
  if (tabs::IsNewHorizontalPinnedTabStylingEnabled() ||
      ShouldHideSeparators()) {
    return;
  }
  TabCollectionNode* const pinned_node =
      collection_node_->GetChildNodeOfType(TabCollectionNode::Type::PINNED);
  if (!pinned_node || pinned_node->children().empty()) {
    return;
  }
  // Schedule paint on the last pinned tab view's trailing overlap rather than
  // the container's trailing edge, since `last_view` may temporarily paint to
  // its own layer during animations.
  TabCollectionNode* last_pinned = pinned_node->children().back().get();
  if (last_pinned->type() == TabCollectionNode::Type::SPLIT &&
      !last_pinned->children().empty()) {
    last_pinned = last_pinned->children().back().get();
  }
  views::View& last_view = CHECK_DEREF(last_pinned->view());
  const int strip_width =
      std::min(TabStyle::Get()->GetTabOverlap(), last_view.width());
  if (strip_width > 0 && last_view.height() > 0) {
    last_view.SchedulePaintInRect(last_view.GetMirroredRect(gfx::Rect(
        last_view.width() - strip_width, 0, strip_width, last_view.height())));
  }
}

BEGIN_METADATA(TabStripView)
END_METADATA
