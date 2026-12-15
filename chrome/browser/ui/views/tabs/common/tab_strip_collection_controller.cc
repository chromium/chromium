// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/tabs/common/tab_strip_collection_controller.h"

#include <algorithm>
#include <memory>
#include <string_view>
#include <utility>
#include <variant>

#include "base/check_deref.h"
#include "base/i18n/rtl.h"
#include "base/memory/weak_ptr.h"
#include "base/metrics/histogram_functions.h"
#include "base/metrics/user_metrics.h"
#include "base/metrics/user_metrics_action.h"
#include "chrome/browser/sessions/session_restore.h"
#include "chrome/browser/tab_group_sync/tab_group_sync_service_factory.h"
#include "chrome/browser/ui/animation/browser_animation_controller.h"
#include "chrome/browser/ui/animation/browser_animation_types.h"
#include "chrome/browser/ui/browser_command_controller.h"
#include "chrome/browser/ui/browser_commands.h"
#include "chrome/browser/ui/browser_element_identifiers.h"
#include "chrome/browser/ui/browser_window/public/browser_window_features.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/color/chrome_color_id.h"
#include "chrome/browser/ui/startup/startup_browser_creator.h"
#include "chrome/browser/ui/tabs/saved_tab_groups/saved_tab_group_utils.h"
#include "chrome/browser/ui/tabs/split_tab_util.h"
#include "chrome/browser/ui/tabs/tab_enums.h"
#include "chrome/browser/ui/tabs/tab_group_model.h"
#include "chrome/browser/ui/tabs/tab_group_strings.h"
#include "chrome/browser/ui/tabs/tab_group_theme.h"
#include "chrome/browser/ui/tabs/tab_menu_model.h"
#include "chrome/browser/ui/tabs/tab_menu_model_delegate.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/tabs/tab_strip_model_delegate.h"
#include "chrome/browser/ui/tabs/vertical_tab_strip_state_controller.h"
#include "chrome/browser/ui/ui_features.h"
#include "chrome/browser/ui/views/animations/focus_mode_animations.h"
#include "chrome/browser/ui/views/frame/browser_frame_view.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/frame/glass_frame_service.h"
#include "chrome/browser/ui/views/frame/tab_strip_region_view.h"
#include "chrome/browser/ui/views/tabs/common/root_tab_collection_node.h"
#include "chrome/browser/ui/views/tabs/common/tab_collection_node.h"
#include "chrome/browser/ui/views/tabs/common/tab_drag_handler.h"
#include "chrome/browser/ui/views/tabs/common/tab_group_view.h"
#include "chrome/browser/ui/views/tabs/common/tab_strip_view.h"
#include "chrome/browser/ui/views/tabs/common/tab_view.h"
#include "chrome/browser/ui/views/tabs/groups/tab_group_editor_bubble_view.h"
#include "chrome/browser/ui/views/tabs/horizontal/horizontal_tab_closing_helper.h"
#include "chrome/browser/ui/views/tabs/tab/tab_context_menu_controller.h"
#include "chrome/grit/generated_resources.h"
#include "components/tab_groups/tab_group_id.h"
#include "components/tabs/public/tab_context_menu_command.h"
#include "components/tabs/public/tab_group.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/peak_gpu_memory_tracker_factory.h"
#include "extensions/buildflags/buildflags.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/compositor/compositor.h"
#include "ui/views/focus/focus_manager.h"
#include "ui/views/interaction/element_tracker_views.h"
#include "ui/views/view.h"
#include "ui/views/view_utils.h"
#include "ui/views/widget/widget.h"

#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
#include "chrome/browser/agents/agent_service.h"
#include "chrome/browser/agents/agent_service_factory.h"
#endif  // BUILDFLAG(ENABLE_EXTENSIONS_CORE)

#if BUILDFLAG(IS_CHROMEOS)
#include "chrome/browser/ash/boca/on_task/on_task_locked_controller.h"
#include "chrome/browser/ui/chromeos/locked_state/locked_state_controller.h"
#include "chrome/browser/ui/web_applications/app_browser_controller.h"
#include "chrome/common/chrome_features.h"
#include "chromeos/ash/experiences/system_web_apps/types/system_web_app_delegate.h"
#endif  // BUILDFLAG(IS_CHROMEOS)

TabStripCollectionController::TabStripCollectionController(
    TabStripModel* model,
    BrowserView* browser_view,
    RootTabCollectionNode& root_node,
    TabDragHandler& drag_handler,
    TabHoverCardController* hover_card_controller,
    TabStripOrientation orientation)
    : model_(model),
      browser_view_(browser_view),
      root_node_(root_node),
      drag_handler_(drag_handler),
      hover_card_controller_(hover_card_controller),
      animation_coordinator_(CHECK_DEREF(browser_view)) {
  CHECK(browser_view_);

  if (orientation == TabStripOrientation::kHorizontal) {
    tab_closing_helper_ =
        std::make_unique<HorizontalTabClosingHelper>(root_node);
  }

  if (GlassFrameService* service = GlassFrameService::GetInstance()) {
    glass_frame_service_subscription_ =
        service->RegisterGlassFrameEligibilityChangedCallback(
            browser_view_->browser(),
            base::BindRepeating(
                &TabStripCollectionController::OnGlassFrameEligibilityChanged,
                base::Unretained(this)));
    OnGlassFrameEligibilityChanged(
        service->IsBrowserWindowEligible(browser_view_->browser()));
  }

  // Subscribers are notified in subscription order. This must run before any
  // tab group or container view subscribes, since those views read
  // `GetFocusTransition()` from their own callbacks and rely on it already
  // being cleared when the motion ends.
  focus_animation_subscription_ = GetBrowserAnimationController()->Subscribe(
      FocusModeAnimations::kFocusMode,
      base::BindRepeating(
          &TabStripCollectionController::OnFocusAnimationUpdated,
          base::Unretained(this)));
}

TabStripCollectionController::~TabStripCollectionController() {
  if (context_menu_controller_.get()) {
    context_menu_controller_.reset();
  }
}

int TabStripCollectionController::GetTabCount() const {
  return model_->count();
}

const tabs::TabInterface* TabStripCollectionController::GetActiveTab() const {
  return model_->GetActiveTab();
}

const TabCollectionNode* TabStripCollectionController::GetAdjacentTab(
    const tabs::TabInterface* tab,
    bool leading) const {
  std::optional<int> maybe_index = model_->GetIndexOfTab(tab);
  if (!maybe_index.has_value()) {
    return nullptr;
  }

  int adjacent_index =
      leading ? maybe_index.value() - 1 : maybe_index.value() + 1;
  if (!model_->ContainsIndex(adjacent_index)) {
    return nullptr;
  }

  const tabs::TabInterface* adjacent_tab =
      model_->GetTabAtIndex(adjacent_index);

  TabCollectionNode* adjacent_node =
      adjacent_tab ? root_node_->GetNodeForHandle(adjacent_tab->GetHandle())
                   : nullptr;
  return adjacent_node;
}

std::optional<tab_groups::TabGroupId>
TabStripCollectionController::GetFocusedGroup() const {
  return model_->GetFocusedGroup();
}

bool TabStripCollectionController::IsGroupCollapsed(
    const tab_groups::TabGroupId& group_id) const {
  return model_->SupportsTabGroups() && model_->IsGroupCollapsed(group_id);
}

std::optional<SkColor> TabStripCollectionController::GetGroupColor(
    const tabs::TabInterface* tab_interface) const {
  std::optional<tab_groups::TabGroupId> group_id = tab_interface->GetGroup();
  if (!group_id.has_value() || !model_->SupportsTabGroups()) {
    return std::nullopt;
  }

  const TabGroupModel* group_model = model_->group_model();
  const TabGroup* group = (group_model->ContainsTabGroup(group_id.value()))
                              ? group_model->GetTabGroup(group_id.value())
                              : nullptr;
  if (!group || !group->visual_data()) {
    return std::nullopt;
  }

  const auto* color_provider = browser_view_->GetColorProvider();
  if (!color_provider) {
    return std::nullopt;
  }

  if (IsAgentGroup(group)) {
    return color_provider->GetColor(
        kColorTabGroupAgentHeaderBackgroundGradientStart);
  }

  return color_provider->GetColor(GetTabGroupTabStripColorId(
      group->visual_data()->color(),
      browser_view_->GetWidget()
          ? browser_view_->GetWidget()->ShouldPaintAsActive()
          : true));
}

void TabStripCollectionController::ShiftTabNext(
    const tabs::TabInterface* tab_interface) {
  ShiftTabRelative(tab_interface, 1);
}

void TabStripCollectionController::ShiftTabPrevious(
    const tabs::TabInterface* tab_interface) {
  ShiftTabRelative(tab_interface, -1);
}

void TabStripCollectionController::ExtendSelectionNext(
    const tabs::TabInterface* tab_interface,
    const TabStripUserGestureDetails& gesture_detail) {
  ExtendSelectionRelative(tab_interface, /*leading=*/false, gesture_detail);
}

void TabStripCollectionController::ExtendSelectionPrevious(
    const tabs::TabInterface* tab_interface,
    const TabStripUserGestureDetails& gesture_detail) {
  ExtendSelectionRelative(tab_interface, /*leading=*/true, gesture_detail);
}

void TabStripCollectionController::ShiftGroupPrevious(
    const tab_groups::TabGroupId& group) {
  ShiftGroupRelative(group, -1);
}

void TabStripCollectionController::ShiftGroupNext(
    const tab_groups::TabGroupId& group) {
  ShiftGroupRelative(group, 1);
}

void TabStripCollectionController::MoveTabFirst(
    const tabs::TabInterface* tab_interface) {
  const std::optional<int> start_index = model_->GetIndexOfTab(tab_interface);
  if (!start_index.has_value()) {
    return;
  }

  std::optional<tab_groups::TabGroupId> focused_group = GetFocusedGroup();
  int target_index = 0;
  if (focused_group.has_value() && tab_interface->GetGroup() == focused_group) {
    const TabGroup* group =
        model_->group_model()->GetTabGroup(focused_group.value());
    if (!group) {
      return;
    }
    target_index = group->ListTabs().start();
  } else if (!model_->IsTabPinned(start_index.value())) {
    while (target_index < start_index && model_->IsTabPinned(target_index)) {
      ++target_index;
    }
  }

  if (!model_->ContainsIndex(target_index)) {
    return;
  }

  if (target_index != start_index.value()) {
    model_->MoveWebContentsAt(start_index.value(), target_index,
                              /*select_after_move=*/false);
  }

  // The tab may unintentionally land in the first group in the tab strip, so we
  // remove the group to ensure consistent behavior. Even if the tab is already
  // at the front, it should "move" out of its current group.
  if (tab_interface->GetGroup().has_value() &&
      tab_interface->GetGroup() != focused_group) {
    model_->RemoveFromGroup({target_index});
  }

  browser_view_->GetViewAccessibility().AnnounceText(
      l10n_util::GetStringUTF16(IDS_TAB_AX_ANNOUNCE_MOVED_FIRST));
}

void TabStripCollectionController::MoveTabLast(
    const tabs::TabInterface* tab_interface) {
  const std::optional<int> maybe_start_index =
      model_->GetIndexOfTab(tab_interface);
  if (!maybe_start_index.has_value()) {
    return;
  }

  const int start_index = maybe_start_index.value();

  std::optional<tab_groups::TabGroupId> focused_group = GetFocusedGroup();
  int target_index;
  if (focused_group.has_value() && tab_interface->GetGroup() == focused_group) {
    const TabGroup* group =
        model_->group_model()->GetTabGroup(focused_group.value());
    if (!group) {
      return;
    }
    target_index = group->ListTabs().end() - 1;
  } else if (model_->IsTabPinned(start_index)) {
    int temp_index = start_index + 1;
    while (temp_index < model_->count() && model_->IsTabPinned(temp_index)) {
      ++temp_index;
    }
    target_index = temp_index - 1;
  } else {
    target_index = model_->count() - 1;
  }

  if (!model_->ContainsIndex(target_index)) {
    return;
  }

  if (target_index != start_index) {
    model_->MoveWebContentsAt(start_index, target_index,
                              /*select_after_move=*/false);
  }

  // The tab may unintentionally land in the last group in the tab strip, so we
  // remove the group to ensure consistent behavior. Even if the tab is already
  // at the back, it should "move" out of its current group.
  if (tab_interface->GetGroup().has_value() &&
      tab_interface->GetGroup() != focused_group) {
    model_->RemoveFromGroup({target_index});
  }

  browser_view_->GetViewAccessibility().AnnounceText(
      l10n_util::GetStringUTF16(IDS_TAB_AX_ANNOUNCE_MOVED_LAST));
}

void TabStripCollectionController::SelectTab(
    const tabs::TabInterface* tab_interface,
    const TabStripUserGestureDetails& gesture_detail) {
  if (!tab_interface ||
      model_->GetIndexOfTab(tab_interface) == TabStripModel::kNoTab) {
    return;
  }

  tabs::TabHandle target_handle = tab_interface->GetHandle();
  if (!model_->IsTabInForeground(target_handle)) {
    RecordMetricsOnTabSelectionChange(tab_interface->GetGroup());
  }

  std::optional<split_tabs::SplitTabId> split_id = tab_interface->GetSplit();
  if (split_id.has_value()) {
    const int last_active_index =
        split_tabs::GetIndexOfLastActiveTab(model_, split_id.value());
    target_handle = model_->GetTabAtIndex(last_active_index)->GetHandle();
  }

  views::Widget* widget = browser_view_ ? browser_view_->GetWidget() : nullptr;
  std::unique_ptr<viz::PeakGpuMemoryTracker> tracker;
  if (model_->GetActiveTab() != target_handle.Get() && widget &&
      widget->GetCompositor()) {
    tracker = content::PeakGpuMemoryTrackerFactory::Create(
        viz::PeakGpuMemoryTracker::Usage::CHANGE_TAB);
  }

  model_->ActivateTab(target_handle, gesture_detail);

  if (tracker) {
    if (views::Widget* post_activate_widget =
            browser_view_ ? browser_view_->GetWidget() : nullptr;
        post_activate_widget && post_activate_widget->GetCompositor()) {
      post_activate_widget->GetCompositor()
          ->RequestSuccessfulPresentationTimeForNextFrame(base::BindOnce(
              [](std::unique_ptr<viz::PeakGpuMemoryTracker> tracker,
                 const viz::FrameTimingDetails& frame_timing_details) {
                // This callback will be ran once the ui::Compositor presents
                // the next frame. The destruction of `tracker` will get the
                // peak GPU memory and record a histogram.
              },
              std::move(tracker)));
    } else {
      tracker->Cancel();
    }
  }
}

void TabStripCollectionController::CloseTab(
    const tabs::TabInterface* tab_interface,
    CloseTabSource source) {
  base::OnceCallback<void(CloseTabSource)> on_approved =
      tab_closing_helper_
          ? base::BindOnce(
                &HorizontalTabClosingHelper::MaybeEnterTabClosingMode,
                base::Unretained(tab_closing_helper_.get()), std::nullopt)
          : base::NullCallback();
  model_->delegate()->CloseTab(tab_interface, source, std::move(on_approved));
}

void TabStripCollectionController::ToggleSelected(
    const tabs::TabInterface* tab_interface) {
  if (!tab_interface ||
      model_->GetIndexOfTab(tab_interface) == TabStripModel::kNoTab) {
    return;
  }

  const tabs::TabHandle handle = tab_interface->GetHandle();
  if (tab_interface->IsSelected()) {
    model_->DeselectTab(handle);
  } else {
    model_->SelectTab(handle);
  }
}

void TabStripCollectionController::AddSelectionFromAnchorTo(
    const tabs::TabInterface* tab_interface) {
  const int tab_index = model_->GetIndexOfTab(tab_interface);
  if (tab_index == TabStripModel::kNoTab) {
    return;
  }

  ExpandCollapsedGroupsInSelectionRange(tab_index);
  model_->AddSelectionFromAnchorTo(tab_interface->GetHandle());
}

void TabStripCollectionController::ExtendSelectionTo(
    const tabs::TabInterface* tab_interface) {
  const int tab_index = model_->GetIndexOfTab(tab_interface);
  if (tab_index == TabStripModel::kNoTab) {
    return;
  }

  ExpandCollapsedGroupsInSelectionRange(tab_index);
  model_->ExtendSelectionTo(tab_interface->GetHandle());
}

const ui::ListSelectionModel& TabStripCollectionController::GetSelectionModel()
    const {
  return model_->selection_model().GetListSelectionModel();
}

void TabStripCollectionController::ToggleTabGroupCollapsedState(
    const TabGroup* group,
    ToggleTabGroupCollapsedStateOrigin origin) {
  if (model_->closing_all()) {
    return;
  }

  bool is_currently_collapsed = group->visual_data()->is_collapsed();
  bool should_toggle_group = true;

  // We use a WeakPtr because switching the active tab or adding
  // a new tab during a collapse operation can trigger the automatic
  // closure of the group, which synchronously destroys the TabGroup.
  base::WeakPtr<const TabGroup> weak_group = group->AsWeakPtr();

  tabs::TabInterface* active_tab = model_->GetActiveTab();
  if (!is_currently_collapsed && active_tab) {
    if (active_tab->GetGroup() == group->id()) {
      // If the active tab is in the group that is toggling to collapse, the
      // active tab should switch to the next available tab. If there are no
      // available tabs for the active tab to switch to, a new tab will
      // be created.
      const std::optional<int> next_active =
          model_->GetNextExpandedActiveTab(group->id());

      if (next_active.has_value()) {
        model_->ActivateTabAt(
            next_active.value(),
            TabStripUserGestureDetails(
                TabStripUserGestureDetails::GestureType::kOther));
      } else {
        // Create a new tab that will automatically be activated
        should_toggle_group = false;
        // In the "collapse group" scenario, we want the new tab to be created
        // outside of any group to avoid it being collapsed immediately.
        model_->delegate()->AddTabAt(GURL(), -1, true);
      }
    } else {
      // If the active tab is not in the group that is toggling to collapse,
      // reactive the active tab to deselect any other potentially selected
      // tabs.
      SelectTab(active_tab,
                TabStripUserGestureDetails(
                    TabStripUserGestureDetails::GestureType::kOther));
    }
  }

  if (!weak_group) {
    return;
  }

  if (origin != ToggleTabGroupCollapsedStateOrigin::kMenuAction ||
      should_toggle_group) {
    if (is_currently_collapsed && tab_closing_helper_) {
      tab_closing_helper_->ExitTabClosingMode();
    }
    model_->ChangeTabGroupVisuals(
        group->id(),
        tab_groups::TabGroupVisualData(group->visual_data()->title(),
                                       group->visual_data()->color(),
                                       !is_currently_collapsed),
        group->IsCustomized());
  }

  const bool is_implicit_action =
      origin == ToggleTabGroupCollapsedStateOrigin::kMenuAction ||
      origin == ToggleTabGroupCollapsedStateOrigin::kTabsSelected;
  if (!is_implicit_action) {
    if (is_currently_collapsed) {
      base::RecordAction(
          base::UserMetricsAction("TabGroups_TabGroupHeader_Expanded"));
    } else {
      base::RecordAction(
          base::UserMetricsAction("TabGroups_TabGroupHeader_Collapsed"));
    }
  }
}

void TabStripCollectionController::ShowTabContextMenu(
    TabCollectionNode* collection_node,
    const gfx::Point& point,
    ui::mojom::MenuSourceType source_type) {
  const tabs::TabInterface* tab = collection_node->GetTabInterface();
  if (!model_->ContainsTab(tab)) {
    return;
  }

  const tabs::TabHandle handle = tab->GetHandle();
  context_menu_controller_ =
      std::make_unique<TabContextMenuController>(handle, this);

  auto model = std::make_unique<TabMenuModel>(
      context_menu_controller_.get(),
      TabMenuModelDelegate::From(browser_view_->browser()), model_, handle);

  CHECK(browser_view_->tab_strip_view());
  expand_on_hover_lock_ = browser_view_->tab_strip_view()->GetExpandOnHoverLock(
      ExpandOnHoverLockType::kKeepCurrentState);

  // `base::Unretained(this)` is safe because `context_menu_controller_` is
  // owned by `this`, ensuring the callback cannot outlive `this`.
  auto on_menu_closed =
      base::BindRepeating(&TabStripCollectionController::OnTabContextMenuClosed,
                          base::Unretained(this));

  TabMenuModel* model_ptr = model.get();
  context_menu_controller_->LoadModel(std::move(model), model_ptr,
                                      std::move(on_menu_closed));

  context_menu_controller_->RunMenuAt(point, source_type,
                                      collection_node->view()->GetWidget());
  base::UmaHistogramEnumeration("TabStrip.Tab.Views.ActivationAction",
                                TabActivationTypes::kContextMenu);
}

void TabStripCollectionController::ShowGroupEditorBubble(
    const TabCollectionNode* group_node) {
  auto* group_header_view =
      views::AsViewClass<TabGroupView>(group_node->view())->group_header();
  group_header_view->ShowContextMenuForViewImpl(
      group_header_view, gfx::Point(), ui::mojom::MenuSourceType::kNone);
}

std::unique_ptr<views::Widget>
TabStripCollectionController::ShowGroupEditorBubble(
    const tab_groups::TabGroupId& group_id,
    views::View* anchor_view,
    bool stop_context_menu_propagation) {
  return TabGroupEditorBubbleView::Show(
      browser_view_->browser(), group_id,
      /*anchor_view=*/anchor_view, /*anchor_rect=*/std::nullopt,
      /*stop_context_menu_propagation=*/stop_context_menu_propagation);
}

tab_groups::TabGroupSyncService*
TabStripCollectionController::GetTabGroupSyncService() {
  return tab_groups::TabGroupSyncServiceFactory::GetForProfile(
      browser_view_->GetProfile());
}

tabs::VerticalTabStripStateController*
TabStripCollectionController::GetStateController() {
  return const_cast<tabs::VerticalTabStripStateController*>(
      std::as_const(*this).GetStateController());
}

const tabs::VerticalTabStripStateController*
TabStripCollectionController::GetStateController() const {
  return tabs::VerticalTabStripStateController::From(browser_view_->browser());
}

bool TabStripCollectionController::IsContextMenuCommandChecked(
    TabStripModel::ContextMenuCommand command_id) {
  return false;
}

bool TabStripCollectionController::IsContextMenuCommandEnabled(
    tabs::TabInterface* tab,
    TabStripModel::ContextMenuCommand command_id) {
  return model_->IsContextMenuCommandEnabled(
      tab ? tab->GetHandle() : tabs::TabHandle::Null(), command_id);
}

bool TabStripCollectionController::IsContextMenuCommandAlerted(
    TabStripModel::ContextMenuCommand command_id) {
  return false;
}

void TabStripCollectionController::ExecuteContextMenuCommand(
    tabs::TabInterface* tab,
    TabStripModel::ContextMenuCommand command_id,
    int event_flags) {
  model_->ExecuteContextMenuCommand(
      tab ? tab->GetHandle() : tabs::TabHandle::Null(), command_id);
}

bool TabStripCollectionController::GetContextMenuAccelerator(
    int command_id,
    ui::Accelerator* accelerator) {
#if BUILDFLAG(IS_CHROMEOS)
  auto* browser = browser_view_->browser();
  auto* system_app =
      web_app::AppBrowserController::From(browser)
          ? web_app::AppBrowserController::From(browser)->system_app()
          : nullptr;
  if (system_app && !system_app->ShouldShowTabContextMenuShortcut(
                        browser->GetProfile(),
                        static_cast<tabs::TabContextMenuCommand>(command_id))) {
    return false;
  }
#endif  // BUILDFLAG(IS_CHROMEOS)

  int browser_cmd;
  return TabStripModel::ContextMenuCommandToBrowserCommand(command_id,
                                                           &browser_cmd) &&
         browser_view_->GetWidget()->GetAccelerator(browser_cmd, accelerator);
}

void TabStripCollectionController::OnTabContextMenuClosed() {
  expand_on_hover_lock_.reset();
}

void TabStripCollectionController::TabGroupFocusChanged(
    std::optional<tab_groups::TabGroupId> new_focused_group_id,
    std::optional<tab_groups::TabGroupId> old_focused_group_id) {
  CHECK(browser_view_);
  CHECK(new_focused_group_id.has_value() || old_focused_group_id.has_value());

  BrowserAnimationController* const anim_controller =
      GetBrowserAnimationController();
  focus_transition_.reset();
  const bool should_animate = ShouldAnimateLayout();
  const bool is_entering = new_focused_group_id.has_value();

  // Each sequence of `kEnter` starts from its persisted value. After a direct
  // switch between groups that value is the focused resting state, so reset
  // to the unfocused resting values first. The layouts invalidated by that
  // reset must snap: this runs inside the model notification's
  // `ScopedAnimateLayout()`, and the real motion starts right below.
  if (is_entering && old_focused_group_id.has_value()) {
    base::AutoReset<bool> snap_layout(&is_animating_layout_change_, false);
    anim_controller->Reset(FocusModeAnimations::kFocusMode,
                           FocusModeAnimations::kExit);
  }

  focus_transition_ =
      FocusTransition{.target_group = is_entering ? *new_focused_group_id
                                                  : *old_focused_group_id};
  if (is_entering && old_focused_group_id.has_value()) {
    TabGroupModel* const group_model = model_->group_model();
    const TabGroup* const previous_group =
        group_model->GetTabGroup(*old_focused_group_id);
    const TabGroup* const target_group =
        group_model->GetTabGroup(*new_focused_group_id);
    focus_transition_->previous_group = *old_focused_group_id;
    if (!previous_group->is_ephemeral()) {
      focus_transition_->previous_group_color =
          previous_group->visual_data()->color();
      focus_transition_->previous_group_is_agent = IsAgentGroup(previous_group);
    }
    focus_transition_->target_group_color =
        target_group->visual_data()->color();
    focus_transition_->target_group_is_agent = IsAgentGroup(target_group);
    focus_transition_->target_follows_previous =
        model_->GetIndexOfTab(target_group->GetFirstTab()) >
        model_->GetIndexOfTab(previous_group->GetFirstTab());
  }

  if (tab_closing_helper_) {
    tab_closing_helper_->ExitTabClosingMode();
  }

  const auto motion =
      is_entering ? FocusModeAnimations::kEnter : FocusModeAnimations::kExit;
  if (should_animate) {
    if (!is_entering && !ephemeral_group_removal_lock_) {
      ephemeral_group_removal_lock_ =
          model_->TakeEphemeralGroupRemovalLock(*old_focused_group_id);
    }
    base::AutoReset<bool> starting(&focus_transition_->is_starting_focus_motion,
                                   true);
    // A direct switch between groups plays `kEnter` but is logged separately.
    const bool is_direct_switch =
        is_entering && old_focused_group_id.has_value();
    anim_controller->Start(
        FocusModeAnimations::kFocusMode, motion,
        /*group_histogram_override=*/GetFocusAnimationHistogramGroupPrefix(),
        /*motion_histogram_override=*/
        is_direct_switch ? std::make_optional<std::string_view>(
                               FocusModeAnimations::kSwitchMotionHistogramName)
                         : std::nullopt);
  } else {
    anim_controller->Reset(FocusModeAnimations::kFocusMode, motion);
  }

  if (auto* tab_strip_view = browser_view_->tab_strip_view()) {
    tab_strip_view->OnTabGroupFocusChanged(new_focused_group_id,
                                           old_focused_group_id);
  }
  if (auto* browser_widget = browser_view_->browser_widget()) {
    UpdateFocusModeTheme(new_focused_group_id);
    browser_widget->ThemeChanged();
    if (auto* frame_view = browser_widget->GetFrameView()) {
      frame_view->SchedulePaint();
    }
  }
}

void TabStripCollectionController::UpdateFocusModeTheme(
    std::optional<tab_groups::TabGroupId> group_id) {
  std::optional<SkColor> color;
  if (group_id.has_value() && model_ && model_->group_model() &&
      model_->group_model()->ContainsTabGroup(group_id.value())) {
    if (model_->IsEphemeralTabGroup(group_id.value())) {
      return;
    }
    const TabGroup* group =
        model_->group_model()->GetTabGroup(group_id.value());
    if (group && group->visual_data()) {
      const auto* color_provider =
          browser_view_ ? browser_view_->GetColorProvider() : nullptr;
      if (color_provider) {
        color = color_provider->GetColor(
            GetTabGroupDialogColorId(group->visual_data()->color()));
      }
    }
  }

  if (browser_view_ && browser_view_->browser_widget()) {
    browser_view_->browser_widget()->SetUserColorOverride(color);
  }
}

#if BUILDFLAG(IS_CHROMEOS)
bool TabStripCollectionController::IsLockedForOnTask() const {
  if (features::IsUseUnifiedLockedStateControllerEnabled()) {
    return !chromeos::LockedStateController::From(browser_view_->browser())
                ->GetCapabilities()
                .allow_tab_modification;
  }
  return ash::boca::OnTaskLockedController::From(browser_view_->browser())
      ->is_locked_for_on_task();
}
#endif  // BUILDFLAG(IS_CHROMEOS)

void TabStripCollectionController::TabKeyboardFocusChangedTo(
    const tabs::TabInterface* tab) {
  std::optional<int> tab_index;
  if (tab) {
    tab_index = model_->GetIndexOfTab(tab);
  }

  chrome::BrowserCommandController::From(browser_view_->browser())
      ->TabKeyboardFocusChangedTo(tab_index);
}

void TabStripCollectionController::RecordMetricsOnTabSelectionChange(
    std::optional<tab_groups::TabGroupId> group) {
  base::UmaHistogramEnumeration("TabStrip.Tab.Views.ActivationAction",
                                TabActivationTypes::kTab);

  if (!group) {
    return;
  }

  base::RecordAction(base::UserMetricsAction("TabGroups_SwitchGroupedTab"));

  if (!tab_groups::SavedTabGroupUtils::SupportsSharedTabGroups()) {
    return;
  }

  tab_groups::TabGroupSyncService* tab_group_service =
      tab_groups::TabGroupSyncServiceFactory::GetForProfile(
          browser_view_->browser()->GetProfile());

  if (!tab_group_service) {
    return;
  }

  std::optional<tab_groups::SavedTabGroup> saved_group =
      tab_group_service->GetGroup(group.value());
  if (saved_group && saved_group->collaboration_id()) {
    base::RecordAction(
        base::UserMetricsAction("TabGroups.Shared.SwitchGroupedTab"));
  }
}

void TabStripCollectionController::ExpandCollapsedGroupsInSelectionRange(
    int target_index) {
  if (!model_->SupportsTabGroups()) {
    return;
  }

  const std::optional<size_t> anchor = GetSelectionModel().anchor();
  const int anchor_index =
      anchor.has_value() ? static_cast<int>(anchor.value()) : target_index;
  const int start_index = std::min(anchor_index, target_index);
  const int end_index = std::max(anchor_index, target_index);
  for (int i = start_index; i <= end_index; ++i) {
    const std::optional<tab_groups::TabGroupId> group_id =
        model_->GetTabGroupForTab(i);
    if (group_id.has_value() && IsGroupCollapsed(group_id.value())) {
      ToggleTabGroupCollapsedState(
          model_->group_model()->GetTabGroup(group_id.value()),
          ToggleTabGroupCollapsedStateOrigin::kTabsSelected);
    }
  }
}

void TabStripCollectionController::ShiftTabRelative(
    const tabs::TabInterface* tab_interface,
    int offset) {
  CHECK_EQ(1, std::abs(offset))
      << "Offset must be 1 or -1 to shift tab up or down.";
  const std::optional<int> maybe_start_index =
      model_->GetIndexOfTab(tab_interface);
  if (!maybe_start_index.has_value()) {
    return;
  }

  const int start_index = maybe_start_index.value();
  int target_index = start_index + offset;

  const auto old_group = tab_interface->GetGroup();
  std::optional<tab_groups::TabGroupId> focused_group = GetFocusedGroup();
  if (!model_->ContainsIndex(target_index) ||
      model_->IsTabPinned(start_index) != model_->IsTabPinned(target_index)) {
    // Even if we've reached the boundary of where the tab could go, it may
    // still be able to "move" out of its current group.
    if (old_group.has_value() && old_group != focused_group) {
      AnnounceTabRemovedFromGroup(old_group.value());
      model_->RemoveFromGroup({start_index});
    }
    return;
  }

  // If the tab is at a group boundary and the group is expanded, instead of
  // actually moving the tab just change its group membership.
  std::optional<tab_groups::TabGroupId> target_group =
      model_->GetTabGroupForTab(target_index);
  if (old_group != target_group) {
    // Do not allow tabs to enter or exit the focused tab group.
    if (focused_group.has_value() &&
        (old_group == focused_group || target_group == focused_group)) {
      return;
    }

    if (old_group.has_value()) {
      AnnounceTabRemovedFromGroup(old_group.value());
      model_->RemoveFromGroup({start_index});
      return;
    } else if (target_group.has_value()) {
      // If the tab is at a group boundary and the group is collapsed, treat the
      // collapsed group as a tab and find the next available slot for the tab
      // to move to.
      const TabGroup* group =
          model_->group_model()->GetTabGroup(target_group.value());
      if (group && group->visual_data()->is_collapsed()) {
        int candidate_index = target_index + offset;
        while (model_->ContainsIndex(candidate_index) &&
               model_->GetTabGroupForTab(candidate_index) == target_group) {
          candidate_index += offset;
        }
        if (model_->ContainsIndex(candidate_index)) {
          target_index = candidate_index - offset;
        } else {
          target_index = offset < 0 ? 0 : model_->count() - 1;
        }
      } else {
        tabs::TabInterface* tab = model_->GetTabAtIndex(start_index);
        views::View* tab_view =
            tab ? root_node_->GetNodeForHandle(tab->GetHandle())->view()
                : nullptr;
        // Read before adding the tab to the group so that the group description
        // isn't the tab we just added.
        AnnounceTabAddedToGroup(target_group.value());
        model_->AddToExistingGroup({start_index}, target_group.value());
        if (tab_view) {
          views::ElementTrackerViews::GetInstance()->NotifyCustomEvent(
              kTabGroupedCustomEventId, tab_view);
        }
        return;
      }
    }
  }

  model_->MoveWebContentsAt(start_index, target_index, false);
  int message_id;
  if (root_node_->orientation() == TabStripOrientation::kHorizontal) {
    message_id = ((offset > 0) ^ base::i18n::IsRTL())
                     ? IDS_TAB_AX_ANNOUNCE_MOVED_RIGHT
                     : IDS_TAB_AX_ANNOUNCE_MOVED_LEFT;
  } else {
    message_id = (offset > 0) ? IDS_TAB_AX_ANNOUNCE_MOVED_DOWN
                              : IDS_TAB_AX_ANNOUNCE_MOVED_UP;
  }
  browser_view_->GetViewAccessibility().AnnounceText(
      l10n_util::GetStringUTF16(message_id));
}

void TabStripCollectionController::ExtendSelectionRelative(
    const tabs::TabInterface* tab_interface,
    bool leading,
    const TabStripUserGestureDetails& gesture_detail) {
  CHECK(tab_interface);
  const TabCollectionNode* adjacent_node =
      GetAdjacentTab(tab_interface, leading);
  if (!adjacent_node) {
    return;
  }

  TabView* adjacent_tab_view =
      views::AsViewClass<TabView>(adjacent_node->view());
  CHECK(adjacent_tab_view);

  const TabCollectionNode* start_node =
      root_node_->GetNodeForHandle(tab_interface->GetHandle());
  CHECK(start_node);
  views::View* start_view = start_node->view();
  CHECK(start_view);
  views::FocusManager* focus_manager = browser_view_->GetFocusManager();
  CHECK(focus_manager);
  TabStripRegionView* tab_strip_view = browser_view_->tab_strip_view();
  CHECK(tab_strip_view);
  const bool had_focus = start_view->Contains(focus_manager->GetFocusedView());
  const bool had_pane_focus = had_focus && tab_strip_view->pane_has_focus();
  if (!tab_interface->IsSelected()) {
    SelectTab(tab_interface, gesture_detail);
  }
  ExtendSelectionTo(adjacent_tab_view->GetTabInterface());
  base::RecordAction(
      base::UserMetricsAction("TabMultiSelect_ExtendSelectionTo"));

  if (!had_focus) {
    return;
  }
  if (had_pane_focus) {
    tab_strip_view->SetPaneFocus(adjacent_tab_view);
  } else {
    focus_manager->SetFocusedViewWithReason(
        adjacent_tab_view,
        views::FocusManager::FocusChangeReason::kFocusTraversal);
  }
}

void TabStripCollectionController::ShiftGroupRelative(
    const tab_groups::TabGroupId& group,
    int offset) {
  if (GetFocusedGroup() == group) {
    return;
  }

  CHECK_EQ(1, std::abs(offset))
      << "Offset must be 1 or -1 to shift the group up or down.";

  const TabGroup* tab_group = model_->group_model()->GetTabGroup(group);
  if (!tab_group) {
    return;
  }
  gfx::Range tabs_in_group = tab_group->ListTabs();

  const int start_index = tabs_in_group.start();
  const int index_of_skipped_over_tab =
      offset == 1 ? tabs_in_group.end() : start_index - 1;

  if (!model_->ContainsIndex(start_index) ||
      !model_->ContainsIndex(index_of_skipped_over_tab)) {
    return;
  }

  if (model_->IsTabPinned(index_of_skipped_over_tab)) {
    return;
  }

  // Avoid moving into the middle of another group by accounting for its size.
  std::optional<tab_groups::TabGroupId> target_group =
      model_->GetTabGroupForTab(index_of_skipped_over_tab);
  if (target_group.has_value()) {
    CHECK_NE(target_group.value(), group)
        << "The target group must be different from the current group to move.";
  }

  const int num_skipped_tabs = target_group.has_value()
                                   ? model_->group_model()
                                         ->GetTabGroup(target_group.value())
                                         ->ListTabs()
                                         .length()
                                   : 1;

  const int target_index = start_index + offset * num_skipped_tabs;
  model_->MoveGroupTo(group, target_index);
}

void TabStripCollectionController::AnnounceTabAddedToGroup(
    tab_groups::TabGroupId group_id) {
  auto* group = model_->group_model()->GetTabGroup(group_id);
  const std::u16string group_title = group->visual_data()->title();
  const std::u16string contents_string =
      tab_groups::GetGroupContentString(group);
  browser_view_->GetViewAccessibility().AnnounceText(
      group_title.empty()
          ? l10n_util::GetStringFUTF16(
                IDS_TAB_AX_ANNOUNCE_TAB_ADDED_TO_UNNAMED_GROUP, contents_string)
          : l10n_util::GetStringFUTF16(
                IDS_TAB_AX_ANNOUNCE_TAB_ADDED_TO_NAMED_GROUP, group_title,
                contents_string));
}

void TabStripCollectionController::AnnounceTabRemovedFromGroup(
    tab_groups::TabGroupId group_id) {
  auto* group = model_->group_model()->GetTabGroup(group_id);
  const std::u16string group_title = group->visual_data()->title();
  const std::u16string contents_string =
      tab_groups::GetGroupContentString(group);
  browser_view_->GetViewAccessibility().AnnounceText(
      group_title.empty()
          ? l10n_util::GetStringFUTF16(
                IDS_TAB_AX_ANNOUNCE_TAB_REMOVED_FROM_UNNAMED_GROUP,
                contents_string)
          : l10n_util::GetStringFUTF16(
                IDS_TAB_AX_ANNOUNCE_TAB_REMOVED_FROM_NAMED_GROUP, group_title,
                contents_string));
}

BrowserWindowInterface*
TabStripCollectionController::GetBrowserWindowInterface() const {
  return browser_view_->browser();
}

BrowserFrameView* TabStripCollectionController::GetBrowserFrameView() const {
  return browser_view_->browser_widget()
             ? browser_view_->browser_widget()->GetFrameView()
             : nullptr;
}

BrowserAnimationController*
TabStripCollectionController::GetBrowserAnimationController() const {
  return BrowserAnimationController::From(browser_view_->browser());
}

std::string_view
TabStripCollectionController::GetFocusAnimationHistogramGroupPrefix() const {
  switch (root_node_->orientation()) {
    case TabStripOrientation::kHorizontal:
      return FocusModeAnimations::kHistogramGroupPrefixHorizontal;
    case TabStripOrientation::kVertical:
      return FocusModeAnimations::kHistogramGroupPrefixVertical;
  }
}

void TabStripCollectionController::OnFocusAnimationUpdated(
    const BrowserAnimationController* controller,
    BrowserAnimationUpdate status) {
  switch (status) {
    case BrowserAnimationUpdate::kStarted:
    case BrowserAnimationUpdate::kProgressed:
      break;
    case BrowserAnimationUpdate::kCanceled:
      // `Start()` cancels the motion it interrupts; `focus_transition_` already
      // describes the new transition then, so only an external cancel ends it.
      if (focus_transition_.has_value() &&
          !focus_transition_->is_starting_focus_motion) {
        EndFocusTransition();
      }
      break;
    case BrowserAnimationUpdate::kEnded:
      EndFocusTransition();
      break;
  }
}

void TabStripCollectionController::EndFocusTransition() {
  // Release the lock while `ShouldAnimateLayout()` is still false, so the
  // layout change caused by the group's dissolution snaps rather than
  // animating a second time.
  ephemeral_group_removal_lock_.RunAndReset();
  focus_transition_.reset();
  InvalidateHoverState();
}

bool TabStripCollectionController::IsAgentGroup(const TabGroup* group) const {
  if (!group || group->is_ephemeral()) {
    return false;
  }
#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
  if (Profile* profile = browser_view_->GetProfile()) {
    agents::AgentService* agent_service =
        agents::AgentServiceFactory::GetForProfile(profile);
    return agent_service && agent_service->GetAgentForTabGroup(
                                group->GetCollectionHandle()) != nullptr;
  }
#endif  // BUILDFLAG(ENABLE_EXTENSIONS_CORE)
  return false;
}

std::optional<TabStripCollectionController::FocusTransition>
TabStripCollectionController::GetFocusTransition() const {
  return focus_transition_;
}

void TabStripCollectionController::OnGlassFrameEligibilityChanged(
    bool is_eligible) {
  is_glass_frame_ = is_eligible;
  browser_view_->tab_strip_view()->OnGlassFrameEligibilityChanged(is_eligible);
}

int TabStripCollectionController::GetStrokeThickness() const {
  return browser_view_ && browser_view_->ShouldDrawTabStrokes() ? 1 : 0;
}

bool TabStripCollectionController::CanPaintThrobberToLayer() const {
  // Disable layer-painting of throbbers if dragging, if any tab animation is
  // in progress, or in fullscreen.
  const views::Widget* widget =
      browser_view_ ? browser_view_->GetWidget() : nullptr;
  return widget && !drag_handler_->IsDragging() &&
         !animation_coordinator_.IsAnimating() && !widget->IsFullscreen();
}

base::AutoReset<bool> TabStripCollectionController::ScopedAnimateLayout() {
  return base::AutoReset<bool>(&is_animating_layout_change_, true);
}

void TabStripCollectionController::OnWillCloseAllTabs() {
  if (is_closing_all_tabs_) {
    return;
  }
  is_closing_all_tabs_ = true;
  animation_coordinator_.CancelAllAnimations();
  if (tab_closing_helper_) {
    // Clear closing mode without scheduling a layout pass or animation.
    tab_closing_helper_->ResetTabClosingMode();
  }
}

void TabStripCollectionController::OnCloseAllTabsStopped() {
  if (!is_closing_all_tabs_) {
    return;
  }
  is_closing_all_tabs_ = false;
  animation_coordinator_.InvalidateAllManagers();
  if (auto* tab_strip_view =
          views::AsViewClass<TabStripView>(root_node_->view())) {
    tab_strip_view->InvalidateZOrder();
  }
}

void TabStripCollectionController::OnWillReset() {
  is_resetting_ = true;
  animation_coordinator_.CancelAllAnimations();
  if (tab_closing_helper_) {
    tab_closing_helper_->ResetTabClosingMode();
  }
}

void TabStripCollectionController::OnResetComplete() {
  is_resetting_ = false;
}

void TabStripCollectionController::OnHoverStateRefreshed() {
  hover_state_needs_refresh_ = false;
}

bool TabStripCollectionController::IsDragging() const {
  return drag_handler_->IsDragging();
}

bool TabStripCollectionController::IsViewDragging(
    const views::View& child_view) const {
  return drag_handler_->IsViewDragging(child_view);
}

bool TabStripCollectionController::ShouldAnimateLayout() const {
  if (ShouldSuppressLayout()) {
    return false;
  }
  if (StartupBrowserCreator::InSynchronousProfileLaunch()) {
    return false;
  }
  // Don't animate anything if the containing window isn't visible yet.
  const views::Widget* widget =
      browser_view_ ? browser_view_->GetWidget() : nullptr;
  if (!widget || !widget->IsVisible()) {
    return false;
  }
  Profile* profile = GetBrowserView()->browser()->GetProfile();
  CHECK(profile);
  if (SessionRestore::IsRestoring(profile)) {
    return false;
  }
  if (!drag_handler_->detached_drag_range().is_empty()) {
    return false;
  }
  if (focus_transition_.has_value()) {
    return false;
  }
  return is_animating_layout_change_ || drag_handler_->IsDragging();
}

bool TabStripCollectionController::ShouldSuppressLayout() const {
  return is_closing_all_tabs_ || is_resetting_;
}

bool TabStripCollectionController::ShouldSuppressZOrderUpdates() const {
  return ShouldSuppressLayout();
}

void TabStripCollectionController::InvalidateHoverState() {
  // While dragging, the mouse is always over an active tab, so hover state
  // does not need to be refreshed.
  if (IsDragging()) {
    return;
  }
  hover_state_needs_refresh_ = true;
}
