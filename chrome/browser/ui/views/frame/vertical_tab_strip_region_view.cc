// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/frame/vertical_tab_strip_region_view.h"

#include <algorithm>
#include <optional>
#include <utility>

#include "base/callback_list.h"
#include "base/functional/bind.h"
#include "base/i18n/number_formatting.h"
#include "base/i18n/rtl.h"
#include "base/memory/raw_ref.h"
#include "base/metrics/histogram_functions.h"
#include "base/metrics/user_metrics.h"
#include "base/metrics/user_metrics_action.h"
#include "base/numerics/safe_conversions.h"
#include "base/time/time.h"
#include "chrome/browser/ui/actions/chrome_action_id.h"
#include "chrome/browser/ui/animation/browser_animation_controller.h"
#include "chrome/browser/ui/animation/browser_animation_types.h"
#include "chrome/browser/ui/browser_actions.h"
#include "chrome/browser/ui/browser_element_identifiers.h"
#include "chrome/browser/ui/browser_window/public/browser_window_features.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/color/chrome_color_id.h"
#include "chrome/browser/ui/layout_constants.h"
#include "chrome/browser/ui/omnibox/omnibox_tab_helper.h"
#include "chrome/browser/ui/tabs/features.h"
#include "chrome/browser/ui/tabs/hover_tab_selector.h"
#include "chrome/browser/ui/tabs/organizer/organizer_panel_controller.h"
#include "chrome/browser/ui/tabs/organizer/organizer_panel_utils.h"
#include "chrome/browser/ui/tabs/tab_group_model.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/tabs/vertical_tab_strip_state.h"
#include "chrome/browser/ui/tabs/vertical_tab_strip_state_controller.h"
#include "chrome/browser/ui/ui_features.h"
#include "chrome/browser/ui/views/animations/tab_strip_animations.h"
#include "chrome/browser/ui/views/frame/base_tab_strip_region_view.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/frame/custom_corners_background.h"
#include "chrome/browser/ui/views/frame/frame_separator.h"
#include "chrome/browser/ui/views/frame/safe_invoke/safe_invoke.h"
#include "chrome/browser/ui/views/frame/shadow_frame_view.h"
#include "chrome/browser/ui/views/frame/tab_strip_region_view.h"
#include "chrome/browser/ui/views/tabs/common/pinned_tab_container_view.h"
#include "chrome/browser/ui/views/tabs/common/root_tab_collection_node.h"
#include "chrome/browser/ui/views/tabs/common/tab_collection_node.h"
#include "chrome/browser/ui/views/tabs/common/tab_drag_handler.h"
#include "chrome/browser/ui/views/tabs/common/tab_strip_collection_controller.h"
#include "chrome/browser/ui/views/tabs/common/tab_strip_view.h"
#include "chrome/browser/ui/views/tabs/common/tab_view.h"
#include "chrome/browser/ui/views/tabs/common/unpinned_tab_container_view.h"
#include "chrome/browser/ui/views/tabs/organizer/organizer_panel_view.h"
#include "chrome/browser/ui/views/tabs/shared/drop_arrow.h"
#include "chrome/browser/ui/views/tabs/vertical/top_container_button.h"
#include "chrome/browser/ui/views/tabs/vertical/vertical_tab_strip_bottom_container.h"
#include "chrome/browser/ui/views/tabs/vertical/vertical_tab_strip_focus_swipe_controller.h"
#include "chrome/browser/ui/views/tabs/vertical/vertical_tab_strip_top_container.h"
#include "chrome/browser/ui/web_applications/app_browser_controller.h"
#include "chrome/grit/generated_resources.h"
#include "components/tabs/public/tab_group.h"
#include "components/tabs/public/tab_interface.h"
#include "ui/base/dragdrop/os_exchange_data.h"
#include "ui/base/interaction/element_tracker.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/compositor/layer.h"
#include "ui/display/screen.h"
#include "ui/events/event.h"
#include "ui/gfx/geometry/point.h"
#include "ui/views/controls/button/label_button.h"
#include "ui/views/controls/focus_ring.h"
#include "ui/views/controls/resize_area.h"
#include "ui/views/focus/focus_manager.h"
#include "ui/views/focus/focus_search.h"
#include "ui/views/interaction/element_tracker_views.h"
#include "ui/views/layout/delegating_layout_manager.h"
#include "ui/views/layout/flex_layout.h"
#include "ui/views/layout/flex_layout_types.h"
#include "ui/views/layout/flex_layout_view.h"
#include "ui/views/layout/layout_types.h"
#include "ui/views/layout/proposed_layout.h"
#include "ui/views/view.h"
#include "ui/views/view_class_properties.h"
#include "ui/views/view_utils.h"

namespace {
constexpr int kResizeAreaWidth = 5;
constexpr int kCollapsedResizeAreaWidth = 2;
constexpr int kKeyboardResizeWidth = 50;
constexpr int kSnapDistance = 15;

// Shadow is used in expand-on-hover mode. Shadow radius and opacity are dynamic
// and set by the layout.
constexpr int kExpandOnHoverShadowElevation = 4;
constexpr ShadowFrameView::ShadowAlpha kExpandOnHoverShadowAlpha(
    {.light_key = 0.3,
     .light_ambient = 0.0,
     .dark_key = 0.6,
     .dark_ambient = 0.0});

// This is the minimum time before EOH can be triggered.
constexpr base::TimeDelta kVerticalTabsExpandOnHoverVelocityHeuristicDelay =
    base::Milliseconds(50);
// This in the minimum number of samples needed to calculate the heuristic.
constexpr int kVerticalTabsExpandOnHoverVelocityHeuristicMinSamples = 3;
// The interval with which to sample the mouse position to supplement mouse move
// events.
constexpr base::TimeDelta kVerticalTabsExpandOnHoverVelocityHeuristicInterval =
    base::Milliseconds(10);
// Threshold for the ratio of dp/ms of horizontal movement before EOH is
// triggered.
constexpr double kVerticalTabsExpandOnHoverVelocityHeuristicThreshold = 0.25;
// When distance from edge is set, only evaluate that parameter until this delay
// is reached.
constexpr base::TimeDelta kVerticalTabsExpandOnHoverVelocityHeuristicEdgeDelay =
    base::Milliseconds(200);

}  // namespace

// Focus traversable used while the organizer panel is embedded so Tab /
// Shift+Tab cycles within `VerticalTabStripRegionView` (excluding
// `content_area_view_` during the open animation) without relying on
// `AccessiblePaneView`'s pane-navigation-only `pane_has_focus_` state.
class VerticalTabStripRegionView::OrganizerPanelFocusTraversable
    : public views::FocusTraversable,
      public views::FocusSearch {
 public:
  explicit OrganizerPanelFocusTraversable(
      VerticalTabStripRegionView& region_view)
      : views::FocusSearch(&region_view,
                           /*cycle=*/true,
                           /*accessibility_mode=*/false),
        region_view_(region_view) {}
  OrganizerPanelFocusTraversable(const OrganizerPanelFocusTraversable&) =
      delete;
  OrganizerPanelFocusTraversable& operator=(
      const OrganizerPanelFocusTraversable&) = delete;
  ~OrganizerPanelFocusTraversable() override = default;

  // views::FocusTraversable:
  views::FocusSearch* GetFocusSearch() override { return this; }
  views::FocusTraversable* GetFocusTraversableParent() override {
    return nullptr;
  }
  views::View* GetFocusTraversableParentView() override { return nullptr; }

  // views::FocusSearch:
  views::View* FindNextFocusableView(
      views::View* starting_view,
      SearchDirection search_direction,
      TraversalDirection traversal_direction,
      StartingViewPolicy check_starting_view,
      AnchoredDialogPolicy can_go_into_anchored_dialog,
      views::FocusTraversable** focus_traversable,
      views::View** focus_traversable_view) override {
    auto is_in_content_area = [&](views::View* view) {
      views::View* candidate = view ? view : *focus_traversable_view;
      return candidate && region_view_->content_area_view_ &&
             region_view_->content_area_view_->Contains(candidate);
    };

    views::View* next = views::FocusSearch::FindNextFocusableView(
        starting_view, search_direction, traversal_direction,
        check_starting_view, can_go_into_anchored_dialog, focus_traversable,
        focus_traversable_view);
    if (!is_in_content_area(next)) {
      return next;
    }

    // Skip `content_area_view_` (and any dialog/`FocusTraversable` anchored
    // inside it) in one step by resuming from its adjacent focus sibling.
    *focus_traversable = nullptr;
    *focus_traversable_view = nullptr;
    views::View* sibling =
        search_direction == SearchDirection::kForwards
            ? region_view_->content_area_view_->GetNextFocusableView()
            : region_view_->content_area_view_->GetPreviousFocusableView();
    next = views::FocusSearch::FindNextFocusableView(
        sibling, search_direction, TraversalDirection::kDown,
        StartingViewPolicy::kCheckStartingView, can_go_into_anchored_dialog,
        focus_traversable, focus_traversable_view);
    if (is_in_content_area(next)) {
      *focus_traversable = nullptr;
      *focus_traversable_view = nullptr;
      return nullptr;
    }
    return next;
  }

 private:
  const raw_ref<VerticalTabStripRegionView> region_view_;
};

DEFINE_CLASS_CUSTOM_ELEMENT_EVENT_TYPE(VerticalTabStripRegionView,
                                       kAnimationCompletedEvent);

VerticalTabStripRegionView::VerticalTabStripRegionView(
    tabs::VerticalTabStripStateController* state_controller,
    actions::ActionItem* root_action_item,
    BrowserView* browser_view)
    : BaseTabStripRegionView(browser_view,
                             root_action_item,
                             TabStripOrientation::kVertical),
      resize_area_width_(kResizeAreaWidth),
      state_controller_(state_controller) {
  // For z-ordering purposes this needs to be on a layer.
  SetPaintToLayer();
  // Because corners may be transparent, this must be set to false.
  layer()->SetFillsBoundsOpaquely(false);

  SetLayoutManager(std::make_unique<views::DelegatingLayoutManager>(this));

  // Create child views.
  top_button_container_ =
      AddChildView(std::make_unique<VerticalTabStripTopContainer>(
          state_controller_, root_action_item, browser_view->browser()));

  auto content_area_view = std::make_unique<views::FlexLayoutView>();
  content_area_view->SetOrientation(views::LayoutOrientation::kVertical);
  content_area_view->SetCollapseMargins(true);
  content_area_view->SetDefault(
      views::kFlexBehaviorKey,
      views::FlexSpecification(views::LayoutOrientation::kVertical,
                               views::MinimumFlexSizeRule::kPreferred,
                               views::MaximumFlexSizeRule::kPreferred));
  content_area_view->SetProperty(
      views::kFlexBehaviorKey,
      views::FlexSpecification(content_area_view->GetDefaultFlexRule()));
  content_area_view_ = AddChildView(std::move(content_area_view));
  content_area_view_->SetPaintToLayer();
  content_area_view_->layer()->SetFillsBoundsOpaquely(false);

  // --------------
  // Views that go into the content area below

  const int region_horizontal_padding =
      GetLayoutConstant(LayoutConstant::kVerticalTabStripHorizontalPadding);

  auto* const top_button_separator =
      content_area_view_->AddChildView(std::make_unique<FrameSeparator>());
  // The TopContainer handles the padding distance to the separator so that we
  // can control how far it is in the various states.
  top_button_separator->SetProperty(
      views::kMarginsKey, gfx::Insets::VH(0, region_horizontal_padding));
  top_button_separator->SetColorId(kColorTabDividerFrameActive);
  top_button_separator->SetInactiveColorId(kColorTabDividerFrameInactive);
  top_button_separator_ = top_button_separator;

  bottom_button_container_ = content_area_view_->AddChildView(
      std::make_unique<VerticalTabStripBottomContainer>(
          state_controller_, root_action_item, browser_view->browser(),
          base::BindRepeating(
              &VerticalTabStripRegionView::RecordNewTabButtonPressed,
              base::Unretained(this))));
  bottom_button_container_->SetProperty(
      views::kFlexBehaviorKey,
      views::FlexSpecification(views::MinimumFlexSizeRule::kPreferred,
                               views::MaximumFlexSizeRule::kUnbounded));
  bottom_button_container_->SetProperty(
      views::kMarginsKey,
      gfx::Insets::TLBR(
          GetLayoutConstant(
              LayoutConstant::kVerticalTabStripCollapsedVerticalPadding),
          region_horizontal_padding, 0, region_horizontal_padding));

  gemini_button_ =
      content_area_view_->AddChildView(std::make_unique<views::View>());

  // Views that go into the content area above
  // --------------

  resize_area_ = AddChildView(std::make_unique<views::ResizeArea>(this));
  resize_area_->SetProperty(views::kViewIgnoredByLayoutKey, true);
  resize_area_->SetFocusBehavior(views::View::FocusBehavior::ACCESSIBLE_ONLY);
  views::FocusRing::Install(resize_area_);
  resize_area_->GetViewAccessibility().SetName(
      l10n_util::GetStringUTF16(IDS_VERTICAL_RESIZE_AREA));
  resize_area_->GetViewAccessibility().SetRole(ax::mojom::Role::kSlider);

  state_controller_->SetDelegate(this);
  target_collapse_state_ = state_controller_->GetState();
  OnCollapseStateChanged(state_controller_->GetCollapseState());
  collapsed_state_changed_subscription_ =
      state_controller_->RegisterOnCollapseChanged(base::BindRepeating(
          &VerticalTabStripRegionView::OnCollapseStateChanged,
          base::Unretained(this)));

  SetProperty(views::kElementIdentifierKey, kTabStripRegionElementId);

  SetBackground(std::make_unique<CustomCornersBackground>(
      *this, *browser_view,
      /*primary_color=*/CustomCornersBackground::FrameTheme(),
      /*corner_color=*/CustomCornersBackground::ToolbarTheme()));

  shadow_frame_ = AddChildView(std::make_unique<ShadowFrameView>(
      kExpandOnHoverShadowElevation, kExpandOnHoverShadowAlpha));
  shadow_frame_->SetProperty(views::kViewIgnoredByLayoutKey, true);

  if (base::FeatureList::IsEnabled(features::kTabGroupsFocusing)) {
    focus_swipe_controller_ =
        std::make_unique<VerticalTabStripFocusSwipeController>(this);
  }

  SetNotifyEnterExitOnChild(true);
}

VerticalTabStripRegionView::~VerticalTabStripRegionView() {
  for (const auto& lock : hover_locks_) {
    lock->ClearRegionViewOnDestruction();
  }
  hover_locks_.clear();

  // Prevent dangling pointer.
  state_controller_->SetDelegate(nullptr);
}

bool VerticalTabStripRegionView::IsAnimatingSize() const {
  return BrowserAnimationController::From(browser_view()->browser())
      ->IsAnimating(TabStripAnimations::kVerticalTabStrip);
}

bool VerticalTabStripRegionView::IsAnimatingOrResizing() const {
  return IsAnimatingSize() || starting_width_on_resize_.has_value();
}

void VerticalTabStripRegionView::OnAnimationProgressed(
    const BrowserAnimationController* controller,
    BrowserAnimationUpdate status) {
  switch (status) {
    case BrowserAnimationUpdate::kStarted: {
      const auto motion =
          controller->GetCurrentMotion(TabStripAnimations::kVerticalTabStrip);
      if (motion == TabStripAnimations::kExpand) {
        update_state_controller_collapsed_callback_.Run(false);
      }
      hover_card_animation_lock_ =
          hover_card_controller()->GetHoverCardHideLock();
      if (tab_strip_view()) {
        tab_strip_view()->SetIsAnimatingSize(true);
      }
      break;
    }
    case BrowserAnimationUpdate::kProgressed:
      InvalidateLayout();
      break;
    case BrowserAnimationUpdate::kEnded: {
      hover_card_animation_lock_.reset();
      if (tab_strip_view()) {
        tab_strip_view()->SetIsAnimatingSize(false);
      }
      const auto motion =
          controller->GetCurrentMotion(TabStripAnimations::kVerticalTabStrip);
      if (motion == TabStripAnimations::kCollapse ||
          motion == TabStripAnimations::kExpand) {
        views::ElementTrackerViews::GetInstance()->NotifyCustomEvent(
            kAnimationCompletedEvent, this);
      }
      if (motion == TabStripAnimations::kCollapse) {
        update_state_controller_collapsed_callback_.Run(true);
      }
      InvalidateLayout();
      break;
    }
    case BrowserAnimationUpdate::kCanceled:
      hover_card_animation_lock_.reset();
      if (tab_strip_view()) {
        tab_strip_view()->SetIsAnimatingSize(false);
      }

      // If the collapse animation is cancelled by requesting the tabstrip to
      // expand, then we will not receive a BrowserAnimationUpdate::kEnded event
      // which is usually where we update collapsed state of the controller to
      // true.
      // The current motion in the animation controller has already been cleared
      // at this point, so instead check that the target collapse state is
      // expanded. As a result, this also gets executed when cancelling expand
      // on hover animations, but since the collapse state must have already
      // been true in that case, this would be a no-op.
      if (!target_collapse_state_.collapsed) {
        update_state_controller_collapsed_callback_.Run(true);
      }
      break;
  }
}

bool VerticalTabStripRegionView::IsPositionInWindowCaption(
    const gfx::Point& point) {
  // Check the resize area first, it should always take precedence over other
  // children regardless of order.
  if (resize_area_->GetVisible() && IsHitInView(resize_area_, point)) {
    return false;
  }

  if (IsHitInView(top_button_container_, point)) {
    gfx::Point point_in_child = point;
    views::View::ConvertPointToTarget(this, top_button_container_,
                                      &point_in_child);
    return top_button_container_->IsPositionInWindowCaption(point_in_child);
  }

  if (content_area_view_->GetVisible() &&
      IsHitInView(bottom_button_container_, point)) {
    gfx::Point point_in_child = point;
    views::View::ConvertPointToTarget(this, bottom_button_container_,
                                      &point_in_child);
    return bottom_button_container_->IsPositionInWindowCaption(point_in_child);
  }

  if (organizer_panel_view_ && organizer_panel_view_->GetVisible() &&
      IsHitInView(organizer_panel_view_, point)) {
    const gfx::Point point_in_child =
        views::View::ConvertPointToTarget(this, organizer_panel_view_, point);
    if (auto* panel = views::AsViewClass<OrganizerPanelView>(
            organizer_panel_view_.get())) {
      if (panel->IsPositionInWindowCaption(point_in_child)) {
        return true;
      }
    }
    return false;
  }

  // For any of the other children, absorb the click as non window caption.
  for (views::View* child : children()) {
    if (!child->GetVisible()) {
      continue;
    }
    if (child == content_area_view_) {
      for (views::View* grandchild : child->children()) {
        if (grandchild->GetVisible() && IsHitInView(grandchild, point)) {
          return false;
        }
      }
    } else if (IsHitInView(child, point)) {
      return false;
    }
  }

  // If the click doesn't fall under any view,then it counts as window caption.
  return true;
}

void VerticalTabStripRegionView::SetToolbarHeightForLayout(int toolbar_height) {
  top_button_container_->SetToolbarHeightForLayout(toolbar_height);
}

void VerticalTabStripRegionView::SetCaptionButtonWidthForLayout(
    int caption_button_width) {
  top_button_container_->SetCaptionButtonWidthForLayout(caption_button_width);
}

void VerticalTabStripRegionView::SetIsExitingExpandOnHoverForLayout(
    bool is_exiting_expand_on_hover) {
  top_button_container_->SetIsExitingExpandOnHoverForLayout(
      is_exiting_expand_on_hover);
}

void VerticalTabStripRegionView::SetTransitionButtonOpacity(float opacity) {
  if (views::LabelButton* label_button =
          top_button_container_->GetCollapseButton()) {
    auto* button = static_cast<TopContainerButton*>(label_button);
    button->layer()->SetOpacity(opacity);

    if (opacity == 0.0f) {
      button->ApplyPendingIcon();
    }
    if (opacity == 1.0f) {
      button->SetDelayIconUpdates(false);
      button->ApplyPendingIcon();
    }
  }
}

bool VerticalTabStripRegionView::WillWrapDueToOverflow(
    int available_width) const {
  return top_button_container_->WillWrapDueToOverflow(available_width);
}

void VerticalTabStripRegionView::AddedToWidget() {
  BaseTabStripRegionView::AddedToWidget();
  paint_as_active_subscription_ =
      GetWidget()->RegisterPaintAsActiveChangedCallback(base::BindRepeating(
          &VerticalTabStripRegionView::HandlePaintAsActiveChanged,
          base::Unretained(this)));
  if (GetFocusManager()) {
    GetFocusManager()->AddFocusChangeListener(&focus_listener_);
  }
}

void VerticalTabStripRegionView::RemovedFromWidget() {
  paint_as_active_timer_.Stop();
  paint_as_active_subscription_ = {};
  if (GetFocusManager()) {
    GetFocusManager()->RemoveFocusChangeListener(&focus_listener_);
  }
  BaseTabStripRegionView::RemovedFromWidget();
}

views::ProposedLayout VerticalTabStripRegionView::CalculateProposedLayout(
    const views::SizeBounds& size_bounds) const {
  views::ProposedLayout layout;

  // Get some constants that will be used for calculations.
  const auto horizontal_padding =
      GetLayoutConstant(LayoutConstant::kVerticalTabStripHorizontalPadding);
  const auto vertical_padding = GetLayoutConstant(
      LayoutConstant::kVerticalTabStripUncollapsedVerticalPadding);

  const bool blending_with_organizer_tray =
      !organizer_panel_view_ && organizer_panel_show_percent_ > 0.0;
  const int blend_target_width = state_controller_->IsCollapsed()
                                     ? tabs::kVerticalTabStripCollapsedWidth
                                     : state_controller_->GetUncollapsedWidth();

  views::SizeBounds button_available_size = size_bounds;
  if (blending_with_organizer_tray) {
    button_available_size.set_width(blend_target_width -
                                    2 * horizontal_padding);
  } else if (button_available_size.width().is_bounded()) {
    button_available_size.set_width(button_available_size.width() -
                                    2 * horizontal_padding);
  }
  const gfx::Size button_size =
      top_button_container_->GetPreferredSize(button_available_size);
  const gfx::Size tab_strip_size =
      tab_strip_view() ? tab_strip_view()->GetPreferredSize() : gfx::Size();
  const gfx::Size organizer_panel_size =
      organizer_panel_view_ ? organizer_panel_view_->GetPreferredSize()
                            : gfx::Size();

  // Host size will be based on given bounds, or on preferred sizes if not
  // specified.
  layout.host_size = gfx::Size(
      size_bounds.width().value_or(
          std::max({button_size.width() + 2 * horizontal_padding,
                    tab_strip_size.width(), organizer_panel_size.width()})),
      size_bounds.height().value_or(
          button_size.height() +
          std::max(tab_strip_size.height(), organizer_panel_size.height()) +
          vertical_padding));
  gfx::Rect available(layout.host_size);

  // There's a bit of padding at the bottom of the tabstrip.
  available.Inset(gfx::Insets::TLBR(0, 0, vertical_padding, 0));

  // Lay out the top button container.
  layout.child_layouts.push_back(
      {.child_view = top_button_container_.get(),
       .visible = true,
       .bounds = gfx::Rect(
           horizontal_padding, 0,
           blending_with_organizer_tray
               ? button_size.width()
               : std::max(0, available.width() - 2 * horizontal_padding),
           button_size.height())});
  available.Inset(gfx::Insets::TLBR(button_size.height(), 0, 0, 0));

  // Just so that there's never a zero-size tabstrip.
  available.set_height(std::max(1, available.height()));

  // Lay out the contents and organizer panels (if present) in the remaining
  // space. A region that is entirely slid out of the visible area is hidden.
  if (blending_with_organizer_tray) {
    available.set_width(blend_target_width);
  }
  layout.child_layouts.push_back(
      {.child_view = content_area_view_.get(),
       .visible = organizer_panel_show_percent_ < 1.0,
       .bounds = available});
  if (organizer_panel_view_) {
    gfx::Rect organizer_bounds = available;
    constexpr int kOrganizerPanelSlideDistance = 24;
    const int adjustment = base::ClampRound(
        kOrganizerPanelSlideDistance * (1.0 - organizer_panel_show_percent_));
    organizer_bounds.Offset(-adjustment, 0);
    layout.child_layouts.push_back(
        {.child_view = organizer_panel_view_.get(),
         .visible = organizer_panel_show_percent_ > 0.0,
         .bounds = organizer_bounds});
  }

  return layout;
}

void VerticalTabStripRegionView::Layout(PassKey) {
  LayoutSuperclass<BaseTabStripRegionView>(this);

  // Manually position the resize area as it overlaps views handled by the flex
  // layout.
  resize_area_->SetBoundsRect(gfx::Rect(bounds().right() - resize_area_width_,
                                        0, resize_area_width_,
                                        bounds().height()));
  resize_area_->SetVisible(ShouldShowResizeArea());
  shadow_frame_->SetBoundsRect(GetLocalBounds());

  // Ensure that we update the drop arrow position so that it does not render in
  // the collapsed state when expand on hover is active.
  if (drop_arrow()) {
    drop_arrow()->SetIndex(drop_arrow()->index());
  }
}

gfx::Size VerticalTabStripRegionView::GetMinimumSize() const {
  auto min_size = BaseTabStripRegionView::GetMinimumSize();
  min_size.set_width((state_controller_->IsCollapsed() || IsAnimatingSize())
                         ? tabs::kVerticalTabStripCollapsedWidth
                         : tabs::kVerticalTabStripUncollapsedMinWidth);
  return min_size;
}

gfx::Size VerticalTabStripRegionView::CalculatePreferredSize(
    const views::SizeBounds& available_size) const {
  auto size = BaseTabStripRegionView::CalculatePreferredSize(available_size);
  const auto* controller =
      BrowserAnimationController::From(browser_view()->browser());
  const auto motion =
      controller->GetCurrentMotion(TabStripAnimations::kVerticalTabStrip);
  const int expand_amount =
      std::max(0, target_collapse_state_.uncollapsed_width -
                      tabs::kVerticalTabStripCollapsedWidth);
  const double expand_percent =
      *controller->GetCurrentValue(TabStripAnimations::kVerticalTabStrip,
                                   TabStripAnimations::kTabStripWidth);
  size.set_width(tabs::kVerticalTabStripCollapsedWidth +
                 (motion == TabStripAnimations::kExpand
                      ? std::floor<double>
                      : std::ceil<double>)(expand_amount * expand_percent));
  return size;
}

bool VerticalTabStripRegionView::OnKeyPressed(const ui::KeyEvent& event) {
  if (resize_area_->HasFocus()) {
    int resize_amount = 0;

    if (event.key_code() == ui::VKEY_LEFT) {
      resize_amount =
          base::i18n::IsRTL() ? kKeyboardResizeWidth : -kKeyboardResizeWidth;
    } else if (event.key_code() == ui::VKEY_RIGHT) {
      resize_amount =
          base::i18n::IsRTL() ? -kKeyboardResizeWidth : kKeyboardResizeWidth;
    }

    if (resize_amount != 0) {
      OnResize(resize_amount, /*done_resizing=*/true);

      float tab_strip_width = width();
      float total_width = GetWidget()->GetRootView()->width();

      int tab_strip_percentage = (tab_strip_width / total_width) * 100;
      int content_percentage = 100 - tab_strip_percentage;

      resize_area_->GetViewAccessibility().AnnounceText(
          l10n_util::GetStringFUTF16(IDS_VERTICAL_TAB_RESIZE_ACCESSIBLE_ALERT,
                                     base::FormatPercent(tab_strip_percentage),
                                     base::FormatPercent(content_percentage)));

      return true;
    }
  }

  return BaseTabStripRegionView::OnKeyPressed(event);
}

void VerticalTabStripRegionView::OnMouseEntered(const ui::MouseEvent& event) {
  if (mouse_exit_timer_.IsRunning()) {
    mouse_exit_timer_.Stop();
    return;
  }
  UpdateExpandOnHoverState(true);
}

void VerticalTabStripRegionView::OnMouseMoved(const ui::MouseEvent& event) {
  if (mouse_exit_timer_.IsRunning()) {
    mouse_exit_timer_.Stop();
  }
  UpdateExpandOnHoverState(true);
}

void VerticalTabStripRegionView::OnMouseExited(const ui::MouseEvent& event) {
  HandleMouseExited();
}

views::FocusTraversable* VerticalTabStripRegionView::GetPaneFocusTraversable() {
  if (ShouldTrapFocusForOrganizerPanel()) {
    if (!organizer_focus_traversable_) {
      organizer_focus_traversable_ =
          std::make_unique<OrganizerPanelFocusTraversable>(*this);
    }
    return organizer_focus_traversable_.get();
  }
  return BaseTabStripRegionView::GetPaneFocusTraversable();
}

bool VerticalTabStripRegionView::AcceleratorPressed(
    const ui::Accelerator& accelerator) {
  // `AccessiblePaneView` registers Escape and arrow/Home/End accelerators on
  // pane entry. Ignore them while trapping focus for the organizer panel so
  // `OrganizerPanelView` handles Escape and focus cannot escape or enter
  // `content_area_view_`.
  if (ShouldTrapFocusForOrganizerPanel()) {
    return false;
  }
  return BaseTabStripRegionView::AcceleratorPressed(accelerator);
}

views::View* VerticalTabStripRegionView::GetDefaultFocusableChild() {
  if (ShouldTrapFocusForOrganizerPanel()) {
    return organizer_panel_view_;
  }
  return BaseTabStripRegionView::GetDefaultFocusableChild();
}

void VerticalTabStripRegionView::SetOrganizerPanelView(
    std::unique_ptr<views::View> panel_view) {
  CHECK(!organizer_panel_view_);
  panel_view->SetVisible(false);
  organizer_panel_view_ =
      AddChildViewAt(std::move(panel_view), *GetIndexOf(content_area_view_));
}

std::unique_ptr<views::View>
VerticalTabStripRegionView::TakeOrganizerPanelView() {
  CHECK(organizer_panel_view_);
  organizer_panel_show_percent_ = 0.0;
  // Since we mess with the opacity when animating the panel in/out, return it
  // to 100%.
  organizer_panel_view_->layer()->SetOpacity(1.0f);
  return RemoveChildViewT(std::exchange(organizer_panel_view_, nullptr));
}

bool VerticalTabStripRegionView::HasOrganizerPanelView() const {
  return organizer_panel_view_ != nullptr;
}

bool VerticalTabStripRegionView::ShouldTrapFocusForOrganizerPanel() const {
  if (!organizer_panel_view_ || !organizer_panel_view_->GetVisible()) {
    return false;
  }
  auto* const controller =
      OrganizerPanelController::From(browser_view()->browser());
  return controller && controller->IsOrganizerPanelEmbeddedInVerticalTabStrip();
}

void VerticalTabStripRegionView::HandleMouseExited() {
  // On Windows, we get mouse exit events when moving between the caption area
  // and client as well as when we transition between web contents area
  // underneath the expanded on hover overlay to outside it.
#if BUILDFLAG(IS_WIN)
  constexpr base::TimeDelta kMouseExitDebounceTimer = base::Milliseconds(100);
  if (IsMouseHovered()) {
    mouse_exit_timer_.Start(
        FROM_HERE, kMouseExitDebounceTimer,
        base::BindOnce(&VerticalTabStripRegionView::HandleMouseExited,
                       base::Unretained(this)));
    return;
  }
#endif
  UpdateExpandOnHoverState(false);
}

std::unique_ptr<ExpandOnHoverLock>
VerticalTabStripRegionView::GetExpandOnHoverLock(
    ExpandOnHoverLockType lock_type) {
  return std::make_unique<VerticalTabStripExpandOnHoverLock>(this, lock_type);
}

void VerticalTabStripRegionView::HandleDragUpdate(
    const std::optional<BrowserRootView::DropIndex>& index) {
  SetLinkDropArrow(index);
  UpdateExpandOnHoverState(true);
  if (is_expanded_on_hover_ && !link_drag_lock_) {
    link_drag_lock_ =
        GetExpandOnHoverLock(ExpandOnHoverLockType::kKeepCurrentState);
  }
}

void VerticalTabStripRegionView::HandleDragExited() {
  SetLinkDropArrow(std::nullopt);
  link_drag_lock_.reset();
  UpdateExpandOnHoverState(false);
}

gfx::Point VerticalTabStripRegionView::GetLinkDropArrowPosition(
    const BrowserRootView::DropIndex& drop_index,
    DropArrow::Direction* direction) {
  int target_x = GetBoundsInScreen().x();
  int target_y = 0;

  // By default have the arrow outside of the browser window pointing towards
  // the tab strip.
  *direction = base::i18n::IsRTL() ? DropArrow::Direction::kLeft
                                   : DropArrow::Direction::kRight;

  const bool replace_index =
      drop_index.relative_to_index ==
      BrowserRootView::DropIndex::RelativeToIndex::kReplaceIndex;

  if (drop_index.index < tab_strip_model()->count()) {
    tabs::TabInterface* tab =
        tab_strip_model()->GetTabAtIndex(drop_index.index);
    views::View* target_view = GetTabViewAt(drop_index.index);
    if (!target_view) {
      return GetBoundsInScreen().origin();
    }

    // In the expanded view, pinned and split tabs will have an arrow pointing
    // down at the tab. We don't support dropping a tab in the middle of a
    // split view.
    if ((tab->IsPinned() || (tab->IsSplit() && replace_index)) &&
        !state_controller_->IsCollapsed()) {
      if (replace_index) {
        target_x = target_view->GetBoundsInScreen().CenterPoint().x();
      } else {
        target_x = base::i18n::IsRTL()
                       ? target_view->GetBoundsInScreen().right()
                       : target_view->GetBoundsInScreen().x();
      }
      target_y = target_view->GetBoundsInScreen().y();
      *direction = DropArrow::Direction::kDown;
    } else if (replace_index) {
      // When a tab is being replaced, point at the middle of the tab.
      target_y = target_view->GetBoundsInScreen().CenterPoint().y();
    } else {
      // Otherwise, we are pointing at the slot before the tab.
      if (IsDropBeforeGroupHeader(drop_index, tab)) {
        // Drop before the group header.
        views::View* header_view = GetGroupHeaderView(tab->GetGroup().value());
        target_y =
            (header_view ? header_view : target_view)->GetBoundsInScreen().y();
      } else {
        target_y = target_view->GetBoundsInScreen().y();
      }
    }
  } else {
    // Drop at the end of the unpinned container.
    if (auto* unpinned_container = GetUnpinnedTabsContainer()) {
      target_y = unpinned_container->GetBoundsInScreen().bottom();
    } else {
      target_y = tab_strip_view()->GetBoundsInScreen().bottom();
    }
  }

  // In RTL, shift `target_x` to the other side of the tab strip.
  if (*direction == DropArrow::Direction::kLeft) {
    target_x += GetBoundsInScreen().width();
  }

  return gfx::Point(target_x, target_y);
}

void VerticalTabStripRegionView::OnResize(int resize_amount,
                                          bool done_resizing) {
  CHECK(tab_strip_view());
  tab_strip_view()->SetIsAnimatingSize(!done_resizing);
  if (!starting_width_on_resize_.has_value()) {
    starting_width_on_resize_ = width();
    state_controller_->SetIsResizing(true);
  }
  bool previously_collapsed = target_collapse_state_.collapsed;
  const int proposed_width = starting_width_on_resize_.value() + resize_amount;
  if (done_resizing) {
    starting_width_on_resize_ = std::nullopt;
    state_controller_->SetIsResizing(false);
  }

  tabs::VerticalTabStripState new_state;
  new_state.collapsed =
      proposed_width <= tabs::kVerticalTabStripCollapseSnapWidth;
  new_state.uncollapsed_width = target_collapse_state_.uncollapsed_width;
  if (!new_state.collapsed) {
    new_state.uncollapsed_width =
        std::clamp(proposed_width, tabs::kVerticalTabStripUncollapsedMinWidth,
                   tabs::kVerticalTabStripUncollapsedMaxWidth);
    if (std::abs(new_state.uncollapsed_width -
                 tabs::kVerticalTabStripDefaultUncollapsedWidth) <
        kSnapDistance) {
      new_state.uncollapsed_width =
          tabs::kVerticalTabStripDefaultUncollapsedWidth;
    }
    if (done_resizing) {
      // We only want to save the uncollapsed width to the state controller if
      // the user has lifted their mouse, otherwise dragging the resize area to
      // collapse will cause a subsequent collapse button click to only expand
      // to the minimum expanded width, and not to the starting width of the
      // drag-to-collapse operation.
      state_controller_->SetUncollapsedWidth(new_state.uncollapsed_width);
    }
  } else if (done_resizing) {
    // If we are done resizing while in collapsed state, update the target state
    // to use the uncollapsed width from the state controller.
    new_state.uncollapsed_width = state_controller_->GetUncollapsedWidth();
  }

  if (done_resizing) {
    resize_area_->SetVisible(ShouldShowResizeArea());
    base::RecordAction(base::UserMetricsAction(
        new_state.collapsed ? "VerticalTabs_TabStrip_ResizeToCollapsed"
                            : "VerticalTabs_TabStrip_ResizeToUncollapsed"));
    base::UmaHistogramCounts1000("Tabs.VerticalTabs.TabStripSize",
                                 new_state.collapsed
                                     ? tabs::kVerticalTabStripCollapsedWidth
                                     : new_state.uncollapsed_width);
  }

  target_collapse_state_ = new_state;

  if (previously_collapsed != target_collapse_state_.collapsed) {
    state_controller_->RequestCollapse(target_collapse_state_.collapsed);
  } else if (!target_collapse_state_.collapsed && !IsAnimatingSize()) {
    // If we are still in the expanding animation, invalidating the layout will
    // happen in AnimationProgressed, instead of here.
    InvalidateLayout();
  } else if (done_resizing && !IsAnimatingSize()) {
    // If a drag-to-collapse animation finishes before the mouse is released
    // over a tab, there will not be another scheduled layout so manually
    // refresh the hover state.
    MaybeRefreshHoverState();
  }
}

void VerticalTabStripRegionView::SetCollapsedStateUpdatedCallback(
    base::RepeatingCallback<void(bool)> callback) {
  update_state_controller_collapsed_callback_ = std::move(callback);
}

bool VerticalTabStripRegionView::IsCollapsing() {
  return BrowserAnimationController::From(browser_view()->browser())
             ->GetCurrentMotion(TabStripAnimations::kVerticalTabStrip) ==
         TabStripAnimations::kCollapse;
}

void VerticalTabStripRegionView::RequestCollapse(bool collapse) {
  target_collapse_state_.collapsed = collapse;
  if (collapse) {
    suppress_expand_on_hover_ = IsCollapseButtonHovered();
    ResetExpandOnHoverTimers();
  } else {
    suppress_expand_on_hover_ = false;
  }
  // Do not trigger the animation before tab_strip_view() is set, as the region
  // view only subscribes to animation updates once tab_strip_view() has been
  // attached. target_collapse_state_ is still set so that when
  // SetTabStripView() is eventually called, the region view and all child
  // views initialize directly in the target collapse state.
  if (!tab_strip_view()) {
    return;
  }
  const auto motion =
      collapse ? TabStripAnimations::kCollapse : TabStripAnimations::kExpand;
  BrowserAnimationController::From(browser_view()->browser())
      ->Start(TabStripAnimations::kVerticalTabStrip, motion);
}

void VerticalTabStripRegionView::SetOrganizerPanelShowPercent(double percent) {
  if (organizer_panel_show_percent_ == percent) {
    return;
  }
  organizer_panel_show_percent_ = percent;
  InvalidateLayout(/*avoid_propagate_during_layout=*/true);
}

void VerticalTabStripRegionView::UpdatePanelClipAndOpacity() {
  if (organizer_panel_view_) {
    auto* const bg = background()->AsA<CustomCornersBackground>();
    bg->ClipViewToBackground(organizer_panel_view_);
    organizer_panel_view_->layer()->SetOpacity(organizer_panel_show_percent_);
  }
  content_area_view_->layer()->SetOpacity(1.0 - organizer_panel_show_percent_);
}

VerticalTabStripRegionView::RegionViewFocusListener::RegionViewFocusListener(
    VerticalTabStripRegionView* region_view)
    : region_view_(region_view) {}

void VerticalTabStripRegionView::RegionViewFocusListener::OnDidChangeFocus(
    views::View* focused_before,
    views::View* focused_now) {
  if ((focused_before && region_view_->Contains(focused_before)) ||
      (focused_now && region_view_->Contains(focused_now))) {
    region_view_->UpdateExpandOnHoverState();
  }
}

void VerticalTabStripRegionView::AddTabStripView(
    std::unique_ptr<views::View> view) {
  view->SetProperty(
      views::kFlexBehaviorKey,
      views::FlexSpecification(views::MinimumFlexSizeRule::kScaleToMinimum,
                               views::MaximumFlexSizeRule::kPreferred));
  view->SetProperty(
      views::kMarginsKey,
      gfx::Insets::VH(
          GetLayoutConstant(
              LayoutConstant::kVerticalTabStripCollapsedVerticalPadding),
          0));

  views::View* const content_parent =
      content_area_view_ ? content_area_view_.get() : this;
  std::optional<size_t> separator_index =
      content_parent->GetIndexOf(top_button_separator_);
  CHECK(separator_index.has_value());
  content_parent->AddChildViewAt(std::move(view), separator_index.value() + 1);

  // Pre-set the animation values to the appropriate state.
  auto* const animation_controller =
      BrowserAnimationController::From(browser_view()->browser());
  animation_controller->Reset(TabStripAnimations::kVerticalTabStrip,
                              target_collapse_state_.collapsed
                                  ? TabStripAnimations::kCollapse
                                  : TabStripAnimations::kExpand);

  on_animation_update_subscription_ = animation_controller->Subscribe(
      TabStripAnimations::kVerticalTabStrip,
      base::BindRepeating(&VerticalTabStripRegionView::OnAnimationProgressed,
                          base::Unretained(this)));

  expand_on_hover_enabled_changed_subscription_ =
      state_controller_->RegisterOnExpandOnHoverEnabledChanged(
          base::BindRepeating(
              &VerticalTabStripRegionView::OnExpandOnHoverEnabledChanged,
              base::Unretained(this)));

  OnCollapseStateChanged(state_controller_->GetCollapseState());
}

std::unique_ptr<views::View> VerticalTabStripRegionView::RemoveTabStripView(
    views::View* view) {
  on_animation_update_subscription_.reset();
  expand_on_hover_enabled_changed_subscription_.reset();
  omnibox_tab_helper_observation_.Reset();
  ResetExpandOnHoverTimers();
  is_expanded_on_hover_ = false;
  return BaseTabStripRegionView::RemoveTabStripView(view);
}

void VerticalTabStripRegionView::OnCollapseStateChanged(
    tabs::VerticalTabStripCollapseState state) {
  // Apply padding immediately at the start of the animation by including
  // the collapsing state.
  bool collapsed = state != tabs::VerticalTabStripCollapseState::kExpanded;

  resize_area_->SetVisible(ShouldShowResizeArea());

  resize_area_width_ = collapsed ? kCollapsedResizeAreaWidth : kResizeAreaWidth;

  if (tab_strip_view()) {
    tab_strip_view()->SetCollapsedState(collapsed);
  }

  if ((state == tabs::VerticalTabStripCollapseState::kCollapsing) ||
      (state == tabs::VerticalTabStripCollapseState::kExpanded &&
       IsAnimatingSize())) {
    const bool will_wrap = WillWrapDueToOverflow(
        uncollapsed_width() -
        2 * GetLayoutConstant(
                LayoutConstant::kVerticalTabStripHorizontalPadding));

    if (!will_wrap) {
      if (views::LabelButton* label_button =
              top_button_container_->GetCollapseButton()) {
        static_cast<TopContainerButton*>(label_button)
            ->SetDelayIconUpdates(true);
      }
    }
  }

  if (state == tabs::VerticalTabStripCollapseState::kExpanded ||
      state == tabs::VerticalTabStripCollapseState::kCollapsed) {
    UpdateExpandOnHoverState();
  }
}

bool VerticalTabStripRegionView::IsCollapseButtonHovered() const {
  return SafeInvoke(top_button_container_.get())
      .Then(&VerticalTabStripTopContainer::GetCollapseButton)
      .Then(&views::View::IsMouseHovered)
      .value_or(false);
}

gfx::Rect VerticalTabStripRegionView::GetTabStripDraggableBounds() const {
  // Tabs should be draggable from the top of the tab strip to the bottom of the
  // tab strip's max size, saving space for the bottom button container and
  // padding.
  gfx::Rect tab_strip_draggable_bounds = tab_strip_view()->GetBoundsInScreen();
  tab_strip_draggable_bounds.set_height(
      GetBoundsInScreen().bottom() -
      bottom_button_container_->GetMinimumSize().height() -
      GetLayoutConstant(
          LayoutConstant::kVerticalTabStripUncollapsedVerticalPadding) -
      tab_strip_draggable_bounds.y());
  return tab_strip_draggable_bounds;
}

bool VerticalTabStripRegionView::ShouldShowResizeArea() const {
  CHECK(state_controller_);
  CHECK(resize_area_);
  if (organizer_panel_show_percent_ > 0.0) {
    return false;
  }
  const bool collapsed = state_controller_->GetCollapseState() !=
                         tabs::VerticalTabStripCollapseState::kExpanded;
  return !collapsed || !state_controller_->IsExpandOnHoverEnabled() ||
         resize_area_->is_resizing();
}

void VerticalTabStripRegionView::OnExpandOnHoverEnabledChanged(bool enabled) {
  resize_area_->SetVisible(ShouldShowResizeArea());
  UpdateExpandOnHoverState();
}

void VerticalTabStripRegionView::HandlePaintAsActiveChanged() {
  constexpr base::TimeDelta kPaintAsActiveDebounceDelay =
      base::Milliseconds(50);
  if (GetWidget() && !GetWidget()->ShouldPaintAsActive()) {
    paint_as_active_timer_.Start(
        FROM_HERE, kPaintAsActiveDebounceDelay,
        base::BindOnce(&VerticalTabStripRegionView::UpdateExpandOnHoverState,
                       base::Unretained(this), /*hovered=*/std::nullopt));
    return;
  }

  paint_as_active_timer_.Stop();
  UpdateExpandOnHoverState(/*hovered=*/std::nullopt);
}

void VerticalTabStripRegionView::UpdateExpandOnHoverState(
    std::optional<bool> hovered) {
  // If not collapsed, then we shouldn't be in or entering the expand on hover
  // state.
  if (!state_controller_->ShouldDisplayVerticalTabs() ||
      !state_controller_->IsCollapsed()) {
    ResetExpandOnHoverTimers();
    is_expanded_on_hover_ = false;
    return;
  }

  if (suppress_expand_on_hover_ && !IsCollapseButtonHovered()) {
    suppress_expand_on_hover_ = false;
  }

  // If the force collapse lock is held, collapse the tab strip.
  if (force_collapse_lock_count_ > 0) {
    if (is_expanded_on_hover_) {
      AnimateExpandOnHover(/*expand=*/false);
    }
    return;
  }

  // If the current state lock is held, reset the timers and wait.
  if (keep_current_state_lock_count_ > 0) {
    ResetExpandOnHoverTimers();
    return;
  }

  // If the keep expanded lock is held, expand the tab strip.
  if (keep_expanded_lock_count_ > 0) {
    if (!is_expanded_on_hover_) {
      AnimateExpandOnHover(/*expand=*/true);
    }
    return;
  }

  // If the window becomes inactive, then we should not enter the expand on
  // hover state or exit it if already expanded. We evaluate this after the
  // locks because IsFrameActive can also return false when a WebUI bubble is
  // open.
  if (GetWidget() && !GetWidget()->ShouldPaintAsActive()) {
    if (is_expanded_on_hover_ && !paint_as_active_timer_.IsRunning()) {
      AnimateExpandOnHover(/*expand=*/false);
    } else {
      ResetExpandOnHoverTimers();
    }
    return;
  }

  const bool should_expand =
      !suppress_expand_on_hover_ &&
      state_controller_->IsExpandOnHoverEnabled() &&
      (hovered.value_or(IsMouseHovered()) ||
       (GetFocusManager() && Contains(GetFocusManager()->GetFocusedView())));

  if (!should_expand) {
    if (is_expanded_on_hover_ && keep_current_state_lock_count_ == 0) {
      AnimateExpandOnHover(/*expand=*/false);
    } else {
      ResetExpandOnHoverTimers();
    }
    return;
  }

  // If the region is already expanded, do nothing.
  if (is_expanded_on_hover_) {
    return;
  }

  if (!hover_card_animation_lock_) {
    hover_card_animation_lock_ =
        hover_card_controller()->GetHoverCardHideLock();
  }

  CalculateMouseVelocityForExpandOnHover();
}

void VerticalTabStripRegionView::OnMouseVelocityHeuristicInterval() {
  const bool should_expand =
      state_controller_->IsExpandOnHoverEnabled() &&
      (IsMouseHovered() ||
       (GetFocusManager() && Contains(GetFocusManager()->GetFocusedView())));

  if (!should_expand || is_expanded_on_hover_) {
    ResetExpandOnHoverTimers();
    return;
  }

  CalculateMouseVelocityForExpandOnHover();
}

void VerticalTabStripRegionView::CalculateMouseVelocityForExpandOnHover() {
  gfx::Point current_point = display::Screen::Get()->GetCursorScreenPoint();
  ConvertPointFromScreen(this, &current_point);

  // If this is the first mouse event within the region, initialize values.
  if (!time_at_expand_on_hover_timer_start_.has_value()) {
    point_at_expand_on_hover_timer_start_ = current_point;
    time_at_expand_on_hover_timer_start_ = base::TimeTicks::Now();
    expand_on_hover_heuristic_samples_ = 1;
    expand_on_hover_heuristic_timer_.Start(
        FROM_HERE, kVerticalTabsExpandOnHoverVelocityHeuristicInterval,
        base::BindRepeating(
            &VerticalTabStripRegionView::OnMouseVelocityHeuristicInterval,
            base::Unretained(this)));
    return;
  }

  // Reset the timer so it will trigger if a mouse event isn't received in the
  // specified interval.
  expand_on_hover_heuristic_timer_.Reset();

  // Increment the number of samples received.
  expand_on_hover_heuristic_samples_ += 1;

  const int dx = std::abs(current_point.x() -
                          (*point_at_expand_on_hover_timer_start_).x());
  const base::TimeDelta dt =
      base::TimeTicks::Now() - *time_at_expand_on_hover_timer_start_;

  // Wait a minimum amount of time before potentially expanding. This also
  // avoids divide by zero errors because this param is at least 0.
  if (dt <= kVerticalTabsExpandOnHoverVelocityHeuristicDelay) {
    return;
  }

  // If the mouse is close to the inside edge, wait longer till the mouse is
  // more fully inside the tab strip.
  const int distance_from_inside_edge =
      std::abs(current_point.x() - GetContentsBounds().right());
  if (dt <= kVerticalTabsExpandOnHoverVelocityHeuristicEdgeDelay &&
      distance_from_inside_edge <=
          GetLayoutConstant(
              LayoutConstant::kVerticalTabStripHorizontalPadding)) {
    return;
  }

  if (expand_on_hover_heuristic_samples_ >=
          kVerticalTabsExpandOnHoverVelocityHeuristicMinSamples &&
      static_cast<double>(dx) / dt.InMilliseconds() <
          kVerticalTabsExpandOnHoverVelocityHeuristicThreshold) {
    AnimateExpandOnHover(/*expand=*/true);
  }
}

void VerticalTabStripRegionView::ResetExpandOnHoverTimers() {
  hover_card_animation_lock_.reset();

  expand_on_hover_heuristic_timer_.Stop();
  time_at_expand_on_hover_timer_start_ = std::nullopt;
  point_at_expand_on_hover_timer_start_ = std::nullopt;
  expand_on_hover_heuristic_samples_ = 0;
}

void VerticalTabStripRegionView::AnimateExpandOnHover(bool expand) {
  is_expanded_on_hover_ = expand;
  ResetExpandOnHoverTimers();

  if (expand) {
    expand_on_hover_start_time_ = base::TimeTicks::Now();
    base::RecordAction(
        base::UserMetricsAction("VerticalTabs_ExpandOnHover_Show"));
  } else {
    if (expand_on_hover_start_time_.has_value()) {
      base::UmaHistogramLongTimes(
          "Tabs.VerticalTabs.ExpandOnHover.ShowDuration",
          base::TimeTicks::Now() - expand_on_hover_start_time_.value());
      expand_on_hover_start_time_.reset();
    }
    base::RecordAction(
        base::UserMetricsAction("VerticalTabs_ExpandOnHover_Hide"));
  }

  BrowserAnimationController::From(browser_view()->browser())
      ->Start(TabStripAnimations::kVerticalTabStrip,
              expand ? TabStripAnimations::kExpandOnHover
                     : TabStripAnimations::kCollapseOnHover);
}

void VerticalTabStripRegionView::RegisterExpandOnHoverLock(
    VerticalTabStripExpandOnHoverLock* lock) {
  hover_locks_.insert(lock);
  ExpandOnHoverLockType lock_type = lock->lock_type();
  switch (lock_type) {
    case ExpandOnHoverLockType::kForceCollapse: {
      force_collapse_lock_count_++;
      break;
    }
    case ExpandOnHoverLockType::kKeepCurrentState: {
      keep_current_state_lock_count_++;
      break;
    }
    case ExpandOnHoverLockType::kKeepExpanded: {
      keep_expanded_lock_count_++;
      break;
    }
  }
  UpdateExpandOnHoverState();
}

void VerticalTabStripRegionView::UnregisterExpandOnHoverLock(
    VerticalTabStripExpandOnHoverLock* lock) {
  hover_locks_.erase(lock);
  ExpandOnHoverLockType lock_type = lock->lock_type();
  switch (lock_type) {
    case ExpandOnHoverLockType::kForceCollapse: {
      CHECK_GT(force_collapse_lock_count_, 0);
      force_collapse_lock_count_--;
      if (force_collapse_lock_count_ == 0) {
        UpdateExpandOnHoverState();
      }
      break;
    }
    case ExpandOnHoverLockType::kKeepCurrentState: {
      CHECK_GT(keep_current_state_lock_count_, 0);
      keep_current_state_lock_count_--;
      if (keep_current_state_lock_count_ == 0) {
        UpdateExpandOnHoverState();
      }
      break;
    }
    case ExpandOnHoverLockType::kKeepExpanded: {
      CHECK_GT(keep_expanded_lock_count_, 0);
      keep_expanded_lock_count_--;
      if (keep_expanded_lock_count_ == 0) {
        UpdateExpandOnHoverState();
      }
      break;
    }
  }
}

void VerticalTabStripRegionView::OnOmniboxPopupVisibilityChanged(bool is_open) {
  if (is_open) {
    if (!omnibox_open_lock_) {
      omnibox_open_lock_ =
          GetExpandOnHoverLock(ExpandOnHoverLockType::kForceCollapse);
      UpdateExpandOnHoverState();
    }
  } else {
    omnibox_open_lock_.reset();
  }
}

void VerticalTabStripRegionView::OnActiveTabChanged(
    const tabs::TabInterface* active_tab) {
  BaseTabStripRegionView::OnActiveTabChanged(active_tab);
  omnibox_tab_helper_observation_.Reset();
  OnOmniboxPopupVisibilityChanged(false);

  if (active_tab) {
    OmniboxTabHelper* const tab_helper =
        OmniboxTabHelper::FromWebContents(active_tab->GetContents());
    if (tab_helper) {
      omnibox_tab_helper_observation_.Observe(tab_helper);
    }
  }
}

BEGIN_METADATA(VerticalTabStripRegionView)
END_METADATA
