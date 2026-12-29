// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/tabs/tab_strip_model.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <map>
#include <memory>
#include <optional>
#include <ranges>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "base/check.h"
#include "base/check_op.h"
#include "base/containers/flat_map.h"
#include "base/containers/span.h"
#include "base/containers/to_vector.h"
#include "base/dcheck_is_on.h"
#include "base/debug/crash_logging.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/metrics/histogram_functions.h"
#include "base/metrics/histogram_macros.h"
#include "base/metrics/user_metrics.h"
#include "base/metrics/user_metrics_action.h"
#include "base/notimplemented.h"
#include "base/notreached.h"
#include "base/numerics/safe_conversions.h"
#include "base/observer_list.h"
#include "base/trace_event/common/trace_event_common.h"
#include "base/trace_event/trace_event.h"
#include "base/types/pass_key.h"
#include "build/build_config.h"
#include "chrome/app/chrome_command_ids.h"
#include "chrome/browser/content_settings/host_content_settings_map_factory.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_panel_controller.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_utils.h"
#include "chrome/browser/extensions/tab_helper.h"
#include "chrome/browser/glic/public/glic_enabling.h"
#include "chrome/browser/lifetime/browser_shutdown.h"
#include "chrome/browser/metrics/critical_user_journeys/features.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/pwc/privileged_web_contents.h"
#include "chrome/browser/reading_list/reading_list_model_factory.h"
#include "chrome/browser/resource_coordinator/tab_helper.h"
#include "chrome/browser/search/search.h"
#include "chrome/browser/send_tab_to_self/send_tab_to_self_util.h"
#include "chrome/browser/ui/bookmarks/bookmark_utils.h"
#include "chrome/browser/ui/browser_command_controller.h"
#include "chrome/browser/ui/browser_commands.h"
#include "chrome/browser/ui/browser_element_identifiers.h"
#include "chrome/browser/ui/browser_window.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/global_browser_collection.h"
#include "chrome/browser/ui/interaction/browser_elements.h"
#include "chrome/browser/ui/send_tab_to_self/send_tab_to_self_bubble.h"
#include "chrome/browser/ui/tab_ui_helper.h"
#include "chrome/browser/ui/tabs/alert/tab_alert_controller.h"
#include "chrome/browser/ui/tabs/split_tab_metrics.h"
#include "chrome/browser/ui/tabs/tab_change_type.h"
#include "chrome/browser/ui/tabs/tab_close_types_data.h"
#include "chrome/browser/ui/tabs/tab_copy_links_helper.h"
#include "chrome/browser/ui/tabs/tab_enums.h"
#include "chrome/browser/ui/tabs/tab_group_desktop.h"
#include "chrome/browser/ui/tabs/tab_group_model.h"
#include "chrome/browser/ui/tabs/tab_model.h"
#include "chrome/browser/ui/tabs/tab_muted_utils.h"
#include "chrome/browser/ui/tabs/tab_strip_focus_announcer.h"
#include "chrome/browser/ui/tabs/tab_strip_model_delegate.h"
#include "chrome/browser/ui/tabs/tab_strip_model_observer.h"
#include "chrome/browser/ui/tabs/tab_strip_model_selection_state.h"
#include "chrome/browser/ui/tabs/tab_strip_user_gesture_details.h"
#include "chrome/browser/ui/tabs/tab_utils.h"
#include "chrome/browser/ui/tabs/vertical_tab_strip_metrics.h"
#include "chrome/browser/ui/tabs/vertical_tab_strip_state_controller.h"
#include "chrome/browser/ui/thumbnails/thumbnail_tab_helper.h"
#include "chrome/browser/ui/toasts/api/toast_id.h"
#include "chrome/browser/ui/toasts/toast_controller.h"
#include "chrome/browser/ui/ui_features.h"
#include "chrome/browser/ui/user_education/browser_user_education_interface.h"
#include "chrome/browser/ui/web_applications/web_app_dialog_utils.h"
#include "chrome/browser/ui/web_applications/web_app_launch_utils.h"
#include "chrome/browser/ui/web_applications/web_app_tabbed_utils.h"
#include "chrome/common/chrome_features.h"
#include "chrome/grit/generated_resources.h"
#include "components/commerce/core/commerce_utils.h"
#include "components/content_settings/core/browser/host_content_settings_map.h"
#include "components/content_settings/core/common/content_settings.h"
#include "components/content_settings/core/common/content_settings_types.h"
#include "components/contextual_tasks/public/features.h"
#include "components/feature_engagement/public/feature_constants.h"
#include "components/reading_list/core/reading_list_model.h"
#include "components/sessions/core/session_id.h"
#include "components/split_tabs/split_tab_id.h"
#include "components/split_tabs/split_tab_visual_data.h"
#include "components/split_tabs/split_update_type.h"
#include "components/tab_groups/tab_group_id.h"
#include "components/tab_groups/tab_group_visual_data.h"
#include "components/tabs/public/pinned_tab_collection.h"
#include "components/tabs/public/split_tab_collection.h"
#include "components/tabs/public/split_tab_data.h"
#include "components/tabs/public/tab_alert.h"
#include "components/tabs/public/tab_collection.h"
#include "components/tabs/public/tab_collection_types.h"
#include "components/tabs/public/tab_group.h"
#include "components/tabs/public/tab_group_tab_collection.h"
#include "components/tabs/public/tab_interface.h"
#include "components/tabs/public/tab_strip_collection.h"
#include "components/tabs/public/unpinned_tab_collection.h"
#include "components/web_modal/web_contents_modal_dialog_manager.h"
#include "content/public/browser/browser_thread.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/reload_type.h"
#include "content/public/browser/render_process_host.h"
#include "content/public/browser/render_widget_host.h"
#include "content/public/browser/render_widget_host_view.h"
#include "content/public/browser/web_contents.h"
#include "content/public/common/url_constants.h"
#include "media/base/media_switches.h"
#include "third_party/abseil-cpp/absl/container/flat_hash_set.h"
#include "third_party/perfetto/include/perfetto/tracing/traced_value.h"
#include "ui/base/interaction/element_identifier.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/models/list_selection_model.h"
#include "ui/base/page_transition_types.h"
#include "ui/gfx/range/range.h"

using base::UserMetricsAction;
using content::WebContents;

namespace {

TabGroupModelFactory* factory_instance = nullptr;

// Works similarly to base::AutoReset but checks for access from the wrong
// thread as well as ensuring that the previous value of the re-entrancy guard
// variable was false.
class ReentrancyCheck {
 public:
  explicit ReentrancyCheck(bool* guard_flag) : guard_flag_(guard_flag) {
    ValidateNotReentrant(guard_flag_);
    *guard_flag_ = true;
  }

  ~ReentrancyCheck() { *guard_flag_ = false; }

  static void ValidateNotReentrant(bool* guard_flag) {
    CHECK_CURRENTLY_ON(content::BrowserThread::UI);
    CHECK(!*guard_flag);
  }

 private:
  const raw_ptr<bool> guard_flag_;
};

// Defers `TabInterface::RegisterSplitChanged()` notifications for the given
// tabs until this scope exits so listeners never observe partial split state.
class ScopedSplitUpdate {
 public:
  ScopedSplitUpdate(base::PassKey<TabStripModel> passkey,
                    base::span<tabs::TabInterface* const> tabs)
      : passkey_(passkey) {
    handles_.reserve(tabs.size());
    for (tabs::TabInterface* tab : tabs) {
      handles_.push_back(tab->GetHandle());
      static_cast<tabs::TabModel*>(tab)->BeginSplitUpdate(passkey_);
    }
  }

  ScopedSplitUpdate(const ScopedSplitUpdate&) = delete;
  ScopedSplitUpdate& operator=(const ScopedSplitUpdate&) = delete;

  ~ScopedSplitUpdate() {
    for (tabs::TabHandle handle : handles_) {
      if (tabs::TabInterface* tab = handle.Get()) {
        static_cast<tabs::TabModel*>(tab)->EndSplitUpdate(passkey_);
      }
    }
  }

 private:
  base::PassKey<TabStripModel> passkey_;
  std::vector<tabs::TabHandle> handles_;
};

// Returns true if the specified transition is one of the types that cause the
// opener relationships for the tab in which the transition occurred to be
// forgotten. This is generally any navigation that isn't a link click (i.e.
// any navigation that can be considered to be the start of a new task distinct
// from what had previously occurred in that tab).
bool ShouldForgetOpenersForTransition(ui::PageTransition transition) {
  return ui::PageTransitionCoreTypeIs(transition, ui::PAGE_TRANSITION_TYPED) ||
         ui::PageTransitionCoreTypeIs(transition,
                                      ui::PAGE_TRANSITION_AUTO_BOOKMARK) ||
         ui::PageTransitionCoreTypeIs(transition,
                                      ui::PAGE_TRANSITION_GENERATED) ||
         ui::PageTransitionCoreTypeIs(transition,
                                      ui::PAGE_TRANSITION_KEYWORD) ||
         ui::PageTransitionCoreTypeIs(transition,
                                      ui::PAGE_TRANSITION_AUTO_TOPLEVEL);
}

void RecordToggleFocusGroupMetrics(bool is_unfocus,
                                   bool is_non_group,
                                   size_t non_group_tabs_count = 0) {
  if (is_unfocus) {
    base::RecordAction(UserMetricsAction("TabContextMenu_UnfocusTabGroup"));
    return;
  }

  base::RecordAction(UserMetricsAction(is_non_group
                                           ? "TabContextMenu_FocusNonGroupTabs"
                                           : "TabContextMenu_FocusTabGroup"));
  if (is_non_group) {
    base::UmaHistogramCounts1000("TabGroups.Focus.NonGroupTabsCount",
                                 non_group_tabs_count);
  }
}

bool IsGroupFocusEntryPoint(TabGroupFocusEntryPoint entry_point) {
  switch (entry_point) {
    case TabGroupFocusEntryPoint::kEditorBubble:
    case TabGroupFocusEntryPoint::kTabContextMenu:
    case TabGroupFocusEntryPoint::kBookmarksBarContextMenu:
    case TabGroupFocusEntryPoint::kAppMenu:
    case TabGroupFocusEntryPoint::kOrganizerPanel:
      return true;
    case TabGroupFocusEntryPoint::kTabContextMenuSingleTab:
    case TabGroupFocusEntryPoint::kTabContextMenuMultiTab:
      return false;
  }
}

bool ShouldActivateWindowForContextMenuCommand(
    TabStripModel::ContextMenuCommand command_id) {
  switch (command_id) {
    case TabStripModel::CommandCloseTab:
    case TabStripModel::CommandCloseOtherTabs:
    case TabStripModel::CommandCloseTabsToRight:
    case TabStripModel::CommandCloseAllTabs:
      return false;
    case TabStripModel::CommandNewTabToRight:
    case TabStripModel::CommandReload:
    case TabStripModel::CommandDuplicate:
    case TabStripModel::CommandTogglePinned:
    case TabStripModel::CommandToggleGrouped:
    case TabStripModel::CommandToggleSiteMuted:
    case TabStripModel::CommandSendTabToSelf:
    case TabStripModel::CommandAddToReadLater:
    case TabStripModel::CommandAddToNewGroup:
    case TabStripModel::CommandAddToExistingGroup:
    case TabStripModel::CommandAddToNewGroupFromMenuItem:
    case TabStripModel::CommandAddToSplit:
    case TabStripModel::CommandSwapWithActiveSplit:
    case TabStripModel::CommandArrangeSplit:
    case TabStripModel::CommandRemoveFromGroup:
    case TabStripModel::CommandMoveToExistingWindow:
    case TabStripModel::CommandMoveTabsToNewWindow:
    case TabStripModel::CommandCopyURL:
    case TabStripModel::CommandGoBack:
    case TabStripModel::CommandToggleVertical:
    case TabStripModel::CommandGlicShare:
    case TabStripModel::CommandGlicCreateNewChat:
    case TabStripModel::CommandGlicSwitchToRecentConversation:
    case TabStripModel::CommandGlicUnshare:
    case TabStripModel::CommandAiModeShare:
    case TabStripModel::CommandAiModeCreateNewThread:
    case TabStripModel::CommandAiModeUnshare:
    case TabStripModel::CommandToggleFocusGroup:
    case TabStripModel::CommandCopyLinks:
      return true;
  }
}

void MaybeActivateBrowserWindow(TabStripModelDelegate* delegate) {
  BrowserWindowInterface* const browser = delegate->GetBrowserWindowInterface();
  if (!browser) {
    return;
  }

  ui::BaseWindow* const window = browser->GetWindow();
  if (window && !window->IsActive()) {
    window->Activate();
  }
}

// Whether an ephemeral group exiting focus mode for `reason` may be kept
// alive by `TabStripModel::TakeEphemeralGroupRemovalLock()`. False for exits
// that are part of a structural mutation whose caller needs the group
// removed first.
bool CanLockEphemeralGroupOnExit(
    std::optional<TabGroupFocusExitReason> reason) {
  if (!reason.has_value()) {
    return true;
  }
  switch (*reason) {
    // Exits that are part of a structural mutation: the caller continues on
    // the assumption that the ephemeral group's tabs are ungrouped (e.g.
    // `DetachTabsAndCollectionsForInsertion()` detaches them as loose tabs).
    case TabGroupFocusExitReason::kGroupClosed:
    case TabGroupFocusExitReason::kGroupUngrouped:
    case TabGroupFocusExitReason::kLastTabClosed:
    case TabGroupFocusExitReason::kGroupHeaderDraggedIn:
    case TabGroupFocusExitReason::kActiveTabGroupOperation:
    case TabGroupFocusExitReason::kGroupCreated:
    case TabGroupFocusExitReason::kGroupDetached:
    case TabGroupFocusExitReason::kLastTabRemovedFromGroup:
      return false;
    case TabGroupFocusExitReason::kEditorBubble:
    case TabGroupFocusExitReason::kUnpinActiveTab:
    case TabGroupFocusExitReason::kTabContextMenu:
    case TabGroupFocusExitReason::kBookmarksBarContextMenu:
    case TabGroupFocusExitReason::kAppMenu:
    case TabGroupFocusExitReason::kOrganizerPanel:
    case TabGroupFocusExitReason::kHeaderUnfocusButton:
    case TabGroupFocusExitReason::kTabOutsideGroupActivated:
      return true;
  }
}

// Whether exiting focus mode for `reason` should show the focus-exited toast.
bool ShouldShowFocusExitToast(std::optional<TabGroupFocusExitReason> reason) {
  if (!reason.has_value()) {
    return false;
  }
  switch (*reason) {
    case TabGroupFocusExitReason::kTabOutsideGroupActivated:
    case TabGroupFocusExitReason::kUnpinActiveTab:
    case TabGroupFocusExitReason::kActiveTabGroupOperation:
    case TabGroupFocusExitReason::kGroupHeaderDraggedIn:
      return true;
    case TabGroupFocusExitReason::kEditorBubble:
    case TabGroupFocusExitReason::kGroupClosed:
    case TabGroupFocusExitReason::kGroupUngrouped:
    case TabGroupFocusExitReason::kLastTabClosed:
    case TabGroupFocusExitReason::kTabContextMenu:
    case TabGroupFocusExitReason::kBookmarksBarContextMenu:
    case TabGroupFocusExitReason::kGroupCreated:
    case TabGroupFocusExitReason::kAppMenu:
    case TabGroupFocusExitReason::kOrganizerPanel:
    case TabGroupFocusExitReason::kHeaderUnfocusButton:
    case TabGroupFocusExitReason::kGroupDetached:
    case TabGroupFocusExitReason::kLastTabRemovedFromGroup:
      return false;
  }
  NOTREACHED();
}

ui::CustomElementEventType GetFocusCujEntryEvent(
    TabGroupFocusEntryPoint entry_point) {
  switch (entry_point) {
    case TabGroupFocusEntryPoint::kEditorBubble:
      return kFocusModeEnteredGroupViaEditorBubbleEventId;
    case TabGroupFocusEntryPoint::kTabContextMenu:
      return kFocusModeEnteredGroupViaTabContextMenuEventId;
    case TabGroupFocusEntryPoint::kBookmarksBarContextMenu:
    case TabGroupFocusEntryPoint::kAppMenu:
    case TabGroupFocusEntryPoint::kOrganizerPanel:
      return kFocusModeEnteredGroupViaSavedGroupMenuEventId;
    case TabGroupFocusEntryPoint::kTabContextMenuSingleTab:
      return kFocusModeEnteredSingleTabEventId;
    case TabGroupFocusEntryPoint::kTabContextMenuMultiTab:
      return kFocusModeEnteredMultiTabEventId;
  }
}

ui::CustomElementEventType GetFocusCujExitEvent(
    std::optional<TabGroupFocusExitReason> reason,
    base::TimeDelta duration) {
  if (!reason.has_value()) {
    return kFocusModeExitedInvoluntarilyEventId;
  }
  switch (*reason) {
    case TabGroupFocusExitReason::kHeaderUnfocusButton:
    case TabGroupFocusExitReason::kEditorBubble:
    case TabGroupFocusExitReason::kTabContextMenu:
    case TabGroupFocusExitReason::kBookmarksBarContextMenu:
    case TabGroupFocusExitReason::kAppMenu:
    case TabGroupFocusExitReason::kOrganizerPanel:
      return duration < metrics::kFocusModeMinCompletionDwell.Get()
                 ? kFocusModeExitedEarlyEventId
                 : kFocusModeCompletedEventId;
    case TabGroupFocusExitReason::kLastTabClosed:
    case TabGroupFocusExitReason::kGroupClosed:
      return kFocusModeCompletedEventId;
    case TabGroupFocusExitReason::kTabOutsideGroupActivated:
    case TabGroupFocusExitReason::kUnpinActiveTab:
    case TabGroupFocusExitReason::kGroupUngrouped:
    case TabGroupFocusExitReason::kActiveTabGroupOperation:
    case TabGroupFocusExitReason::kGroupHeaderDraggedIn:
    case TabGroupFocusExitReason::kGroupCreated:
    case TabGroupFocusExitReason::kGroupDetached:
    case TabGroupFocusExitReason::kLastTabRemovedFromGroup:
      return kFocusModeExitedInvoluntarilyEventId;
  }
}

void NotifyFocusCujEvent(BrowserWindowInterface* browser,
                         ui::CustomElementEventType event_type) {
  if (!base::FeatureList::IsEnabled(metrics::kFocusModeJourney)) {
    return;
  }
  if (auto* const elements =
          browser ? BrowserElements::From(browser) : nullptr) {
    elements->NotifyEvent(kBrowserViewElementId, event_type);
  }
}

}  // namespace

TabGroupModelFactory::TabGroupModelFactory() {
  CHECK(!factory_instance, base::NotFatalUntil::M162);
  factory_instance = this;
}

// static
TabGroupModelFactory* TabGroupModelFactory::GetInstance() {
  if (!factory_instance) {
    factory_instance = new TabGroupModelFactory();
  }
  return factory_instance;
}

std::unique_ptr<TabGroupModel> TabGroupModelFactory::Create() {
  return std::make_unique<TabGroupModel>();
}

DetachedTabCollection::DetachedTabCollection(
    std::variant<std::unique_ptr<tabs::TabGroupTabCollection>,
                 std::unique_ptr<tabs::SplitTabCollection>> collection,
    std::optional<int> active_index,
    bool pinned)
    : collection_(std::move(collection)),
      active_index_(active_index),
      pinned_(pinned) {}

DetachedTabCollection::~DetachedTabCollection() = default;
DetachedTabCollection::DetachedTabCollection(DetachedTabCollection&&) = default;

DetachedTab::DetachedTab(int index_before_any_removals,
                         int index_at_time_of_removal,
                         bool was_pinned_at_time_of_removal,
                         std::unique_ptr<tabs::TabModel> tab,
                         TabRemovedReason remove_reason,
                         tabs::TabInterface::DetachReason tab_detach_reason,
                         std::optional<SessionID> id)
    : tab(std::move(tab)),
      index_before_any_removals(index_before_any_removals),
      index_at_time_of_removal(index_at_time_of_removal),
      was_pinned_at_time_of_removal(was_pinned_at_time_of_removal),
      remove_reason(remove_reason),
      tab_detach_reason(tab_detach_reason),
      id(id) {}
DetachedTab::~DetachedTab() = default;
DetachedTab::DetachedTab(DetachedTab&&) = default;

// Holds all state necessary to send notifications for detached tabs.
struct TabStripModel::DetachNotifications {
  explicit DetachNotifications(
      const tabs::TabStripModelSelectionState& selection_state)
      : old_selection_state(selection_state.AsDetached()) {}
  DetachNotifications(const DetachNotifications&) = delete;
  DetachNotifications& operator=(const DetachNotifications&) = delete;
  ~DetachNotifications() = default;

  // The WebContents that were recently detached. Observers need to be notified
  // about these. These must be updated after construction.
  std::vector<std::unique_ptr<DetachedTab>> detached_tab;

  // The selection state prior to any tabs being detached.
  const tabs::TabStripModelSelectionState old_selection_state;
};

///////////////////////////////////////////////////////////////////////////////
// TabStripModel, public:

constexpr int TabStripModel::kNoTab;

TabStripModel::TabStripModel(TabStripModelDelegate* delegate,
                             Profile* profile,
                             TabGroupModelFactory* group_model_factory)
    : delegate_(delegate), profile_(profile), selection_model_(this) {
  CHECK(delegate_, base::NotFatalUntil::M162);

  contents_data_ = std::make_unique<tabs::TabStripCollection>(false);

  if (group_model_factory) {
    group_model_ = group_model_factory->Create();
  }
}

TabStripModel::~TabStripModel() {
  for (auto& observer : observers_) {
    observer.ModelDestroyed(TabStripModelObserver::ModelPasskey(), this);
  }
}

void TabStripModel::SetTabStripUI(TabStripModelObserver* observer) {
  CHECK(!tab_strip_ui_was_set_, base::NotFatalUntil::M162);

  std::vector<TabStripModelObserver*> new_observers{observer};
  for (auto& old_observer : observers_) {
    new_observers.push_back(&old_observer);
  }

  observers_.Clear();

  for (auto* new_observer : new_observers) {
    observers_.AddObserver(new_observer);
  }

  observer->StartedObserving(TabStripModelObserver::ModelPasskey(), this);
  tab_strip_ui_was_set_ = true;
}

void TabStripModel::AddObserver(TabStripModelObserver* observer) {
  observers_.AddObserver(observer);
  observer->StartedObserving(TabStripModelObserver::ModelPasskey(), this);
}

void TabStripModel::RemoveObserver(TabStripModelObserver* observer) {
  observer->StoppedObserving(TabStripModelObserver::ModelPasskey(), this);

  // Reset `tab_strip_ui_was_set_` flag if it is the first observer in the list.
  // The `SetTabStripUI` function ensures it is the first observer added.
  if (tab_strip_ui_was_set_ && !observers_.empty() &&
      &*observers_.begin() == observer) {
    tab_strip_ui_was_set_ = false;
  }

  observers_.RemoveObserver(observer);
}

int TabStripModel::count() const {
  return contents_data_->TabCountRecursive();
}

bool TabStripModel::empty() const {
  return contents_data_->TabCountRecursive() == 0;
}

bool TabStripModel::ContainsIndex(int index) const {
  return index >= 0 && index < count();
}

bool TabStripModel::ContainsTab(const tabs::TabInterface* tab) const {
  return tab && static_cast<const tabs::TabModel*>(tab)->owning_model() == this;
}

bool TabStripModel::ContainsTab(tabs::TabHandle handle) const {
  return ContainsTab(handle.Get());
}

void TabStripModel::AppendWebContents(std::unique_ptr<WebContents> contents,
                                      bool foreground) {
  InsertWebContentsAt(
      count(), std::move(contents),
      foreground ? (ADD_INHERIT_OPENER | ADD_ACTIVE) : ADD_NONE);
}

void TabStripModel::AppendTab(std::unique_ptr<tabs::TabModel> tab,
                              bool foreground) {
  InsertDetachedTabAt(
      count(), std::move(tab),
      foreground ? (ADD_INHERIT_OPENER | ADD_ACTIVE) : ADD_NONE);
}

int TabStripModel::InsertWebContentsAt(
    int index,
    std::unique_ptr<WebContents> contents,
    int add_types,
    std::optional<tab_groups::TabGroupId> group) {
  return InsertDetachedTabAt(
      index, std::make_unique<tabs::TabModel>(std::move(contents), this),
      add_types, group);
}

int TabStripModel::InsertDetachedTabAt(
    int index,
    std::unique_ptr<tabs::TabModel> tab,
    int add_types,
    std::optional<tab_groups::TabGroupId> group) {
  ReentrancyCheck reentrancy_check(&reentrancy_guard_);
  tab->OnAddedToModel(this);

  // Ensure the insertion index stays within the group's range to preserve
  // group contiguity when adding a tab into a group.
  if (group_model_ && group.has_value()) {
    const TabGroup* tab_group = group_model_->GetTabGroup(group.value());
    if (tab_group) {
      gfx::Range grouped_tabs = tab_group->ListTabs();
      if (grouped_tabs.length() > 0) {
        index = std::clamp(index, static_cast<int>(grouped_tabs.start()),
                           static_cast<int>(grouped_tabs.end()));
      }
    }
  }

  return InsertTabAtImpl(index, std::move(tab), add_types, group);
}

std::unique_ptr<content::WebContents> TabStripModel::DiscardWebContents(
    content::WebContents* contents,
    std::unique_ptr<WebContents> new_contents) {
  ReentrancyCheck reentrancy_check(&reentrancy_guard_);

  delegate()->WillAddWebContents(new_contents.get());

  int index = GetIndexOfWebContents(contents);
  CHECK_NE(index, kNoTab);

  FixOpeners(index);

  TabStripSelectionChange selection = CreateSelectionChange(selection_model_);
  WebContents* raw_new_contents = new_contents.get();
  std::unique_ptr<WebContents> old_contents =
      GetTabModelAtIndex(index)->DiscardContents(std::move(new_contents));

  // When the active WebContents is replaced send out a selection notification
  // too. We do this as nearly all observers need to treat a replacement of the
  // selected contents as the selection changing.
  if (active_index() == index) {
    selection.reason = TabStripModelObserver::CHANGE_REASON_REPLACED;
  }

  TabStripModelChange::Replace replace;
  replace.tab = GetTabAtIndex(index);
  replace.handle = replace.tab->GetHandle();
  replace.old_contents = old_contents.get();
  replace.new_contents = raw_new_contents;
  replace.index = index;
  TabStripModelChange change(replace);
  OnChange(change, selection);

  return old_contents;
}

std::unique_ptr<tabs::TabModel> TabStripModel::DetachTabAtForInsertion(
    int index) {
  auto dt = DetachTabWithReasonAt(
      index, TabRemovedReason::kInsertedIntoOtherTabStrip,
      tabs::TabInterface::DetachReason::kInsertIntoOtherWindow);
  return std::move(dt->tab);
}

std::unique_ptr<tabs::TabModel> TabStripModel::DetachTabForInsertion(
    tabs::TabHandle tab) {
  const int index = GetIndexOfTab(tab);
  CHECK_NE(index, kNoTab);
  return DetachTabAtForInsertion(index);
}

std::unique_ptr<content::WebContents>
TabStripModel::DetachWebContentsAtForInsertion(int index,
                                               TabRemovedReason reason) {
  auto dt = DetachTabWithReasonAt(index, reason,
                                  tabs::TabInterface::DetachReason::kDelete);
  return tabs::TabModel::DestroyAndTakeWebContents(std::move(dt->tab));
}

std::unique_ptr<content::WebContents>
TabStripModel::DetachWebContentsForInsertion(tabs::TabHandle tab,
                                             TabRemovedReason reason) {
  const int index = GetIndexOfTab(tab);
  CHECK_NE(index, kNoTab);
  return DetachWebContentsAtForInsertion(index, reason);
}

void TabStripModel::DetachAndDeleteWebContentsAt(int index) {
  // Drops the returned unique pointer.
  DetachTabWithReasonAt(index, TabRemovedReason::kDeleted,
                        tabs::TabInterface::DetachReason::kDelete);
}

void TabStripModel::DetachAndDeleteWebContents(tabs::TabHandle tab) {
  const int index = GetIndexOfTab(tab);
  CHECK_NE(index, kNoTab);
  DetachAndDeleteWebContentsAt(index);
}

std::vector<std::variant<std::unique_ptr<DetachedTab>,
                         std::unique_ptr<DetachedTabCollection>>>
TabStripModel::DetachTabsAndCollectionsForInsertion(
    const std::vector<int>& tab_indices) {
  std::vector<tabs::TabHandle> tabs = base::ToVector(
      GetTabsAtIndices(tab_indices), &tabs::TabInterface::GetHandle);
  return DetachTabsAndCollectionsForInsertion(tabs);
}

std::vector<std::variant<std::unique_ptr<DetachedTab>,
                         std::unique_ptr<DetachedTabCollection>>>
TabStripModel::DetachTabsAndCollectionsForInsertion(
    const std::vector<tabs::TabHandle>& tabs) {
  // Resolve `tabs` into deduplicated `TabInterface`s in tab-strip order.
  std::vector<int> sorted_indices = GetSortedIndicesForTabs(tabs);
  sorted_indices.erase(
      std::unique(sorted_indices.begin(), sorted_indices.end()),
      sorted_indices.end());
  std::vector<tabs::TabInterface*> tab_interfaces =
      GetTabsAtIndices(sorted_indices);

  std::vector<tab_groups::TabGroupId> groups_to_move =
      GetGroupsDestroyedFromRemovingTabs(tab_interfaces);
  // A group kept alive by a removal lock may not be detached; its holder must
  // release it first.
  CHECK(!locked_ephemeral_group_.has_value() ||
        !std::ranges::contains(groups_to_move, *locked_ephemeral_group_));

  // Ensures that ephemeral groups can't be moved to another tab strip, which
  // could cause accidental promotion to a permanent group.
  if (std::optional<tab_groups::TabGroupId> focused_group = GetFocusedGroup();
      focused_group.has_value() && IsEphemeralTabGroup(*focused_group) &&
      std::ranges::contains(groups_to_move, *focused_group)) {
    ExitFocusModeImpl(TabGroupFocusExitReason::kGroupDetached);
    std::erase(groups_to_move, *focused_group);
  }

  std::vector<tabs::TabHandle> sorted_handles =
      base::ToVector(tab_interfaces, &tabs::TabInterface::GetHandle);

  std::vector<std::variant<std::unique_ptr<DetachedTab>,
                           std::unique_ptr<DetachedTabCollection>>>
      owned_tabs_and_collections;

  for (tabs::TabHandle handle : sorted_handles) {
    tabs::TabInterface* tab_interface = handle.Get();
    if (!ContainsTab(tab_interface)) {
      // Already moved as part of its group or split.
      continue;
    }

    const std::optional<tab_groups::TabGroupId> group =
        tab_interface->GetGroup();
    if (std::ranges::contains(groups_to_move, group)) {
      owned_tabs_and_collections.emplace_back(
          DetachTabGroupForInsertion(group.value()));
    } else if (tab_interface->IsSplit()) {
      owned_tabs_and_collections.emplace_back(
          DetachSplitTabForInsertion(tab_interface->GetSplit().value()));
    } else {
      owned_tabs_and_collections.emplace_back(DetachTabWithReasonAt(
          GetIndexOfTab(tab_interface),
          TabRemovedReason::kInsertedIntoOtherTabStrip,
          tabs::TabInterface::DetachReason::kInsertIntoOtherWindow));
    }
  }

  return owned_tabs_and_collections;
}

std::unique_ptr<DetachedTab> TabStripModel::DetachTabWithReasonAt(
    int index,
    TabRemovedReason web_contents_remove_reason,
    tabs::TabInterface::DetachReason tab_detach_reason) {
  ReentrancyCheck reentrancy_check(&reentrancy_guard_);

  CHECK_NE(GetActiveTab(), nullptr) << "Activate the TabStripModel by "
                                       "selecting at least one tab before "
                                       "trying to detach web contents.";
  tabs::TabModel* tab_model = GetTabModelAtIndex(index);
  if (index == active_index() && !closing_all_) {
    tab_model->WillDeactivate(base::PassKey<TabStripModel>());
  }
  if (tab_model->IsVisible()) {
    tab_model->WillBecomeHidden(base::PassKey<TabStripModel>());
  }
  tab_model->WillDetach(base::PassKey<TabStripModel>(), tab_detach_reason);

  DetachNotifications notifications(selection_model_);
  auto dt = DetachTabImpl(index, index,
                          /*create_historical_tab=*/false,
                          web_contents_remove_reason, tab_detach_reason);
  notifications.detached_tab.push_back(std::move(dt));
  SendDetachWebContentsNotifications(&notifications);
  return std::move(notifications.detached_tab[0]);
}

std::unique_ptr<DetachedTabCollection>
TabStripModel::DetachTabGroupForInsertion(
    const tab_groups::TabGroupId group_id) {
  ReentrancyCheck reentrancy_check(&reentrancy_guard_);

  CHECK(group_model_);
  CHECK(group_model_->ContainsTabGroup(group_id));
  CHECK(!IsEphemeralTabGroup(group_id));
  CHECK(locked_ephemeral_group_ != group_id);

  std::map<split_tabs::SplitTabId, std::vector<tabs::TabHandle>>
      splits_in_group;

  std::optional<int> active_index_in_collection;
  int index = 0;
  for (tabs::TabInterface* tab :
       *contents_data_->GetTabGroupCollection(group_id)) {
    if (tab->IsActivated()) {
      active_index_in_collection = index;
    }
    if (tab->IsSplit()) {
      split_tabs::SplitTabId split_id = tab->GetSplit().value();
      if (!splits_in_group.contains(split_id)) {
        splits_in_group[split_id] = GetTabHandlesInSplit(split_id);
      }
    }
    index++;
  }

  // Exit focus mode before detaching the collection. DetachTabCollectionImpl()
  // moves selection to a remaining tab outside `group_id`, which implicitly
  // clears `selection_model_.focused_group_` and would cause a subsequent
  // ExitFocusMode() call to early-return without recording the exit reason.
  if (selection_model_.focused_group() == group_id) {
    ExitFocusModeImpl(TabGroupFocusExitReason::kGroupDetached);
  }

  std::unique_ptr<tabs::TabCollection> detached_collection =
      DetachTabCollectionImpl(
          contents_data_->GetTabGroupCollection(group_id),
          base::BindOnce(&tabs::TabStripCollection::RemoveTabCollection,
                         base::Unretained(contents_data_.get()),
                         contents_data_->GetTabGroupCollection(group_id)),
          base::BindOnce(&TabStripModel::NotifyTabGroupDetached,
                         base::Unretained(this),
                         contents_data_->GetTabGroupCollection(group_id),
                         splits_in_group));

  return std::make_unique<DetachedTabCollection>(
      base::WrapUnique(static_cast<tabs::TabGroupTabCollection*>(
          detached_collection.release())),
      active_index_in_collection, false);
}

std::unique_ptr<DetachedTabCollection>
TabStripModel::DetachSplitTabForInsertion(
    const split_tabs::SplitTabId split_id) {
  ReentrancyCheck reentrancy_check(&reentrancy_guard_);

  CHECK(GetSplitData(split_id));

  std::vector<tabs::TabHandle> tabs_in_split = GetTabHandlesInSplit(split_id);
  const bool previous_pinned_state = tabs_in_split[0].Get()->IsPinned();
  const std::optional<tab_groups::TabGroupId> previous_group_state =
      tabs_in_split[0].Get()->GetGroup();

  std::optional<int> active_index_in_collection;
  int index = 0;
  for (tabs::TabInterface* tab :
       *contents_data_->GetSplitTabCollection(split_id)) {
    if (tab->IsActivated()) {
      active_index_in_collection = index;
      break;
    }
    index++;
  }

  std::unique_ptr<tabs::TabCollection> detached_collection =
      DetachTabCollectionImpl(
          contents_data_->GetSplitTabCollection(split_id),
          base::BindOnce(&tabs::TabStripCollection::RemoveTabCollection,
                         base::Unretained(contents_data_.get()),
                         contents_data_->GetSplitTabCollection(split_id)),
          base::BindOnce(&TabStripModel::NotifySplitTabDetached,
                         base::Unretained(this),
                         contents_data_->GetSplitTabCollection(split_id),
                         tabs_in_split, previous_group_state));

  return std::make_unique<DetachedTabCollection>(
      base::WrapUnique(static_cast<tabs::SplitTabCollection*>(
          detached_collection.release())),
      active_index_in_collection, previous_pinned_state);
}

gfx::Range TabStripModel::InsertDetachedSplitTabAt(
    std::unique_ptr<DetachedTabCollection> split,
    int index,
    bool pinned,
    std::optional<tab_groups::TabGroupId> group_id) {
  ReentrancyCheck reentrancy_check(&reentrancy_guard_);
  if (pinned && selection_model_.focused_group().has_value()) {
    had_pinned_tabs_in_focus_session_ = true;
  }
  CHECK(std::holds_alternative<std::unique_ptr<tabs::SplitTabCollection>>(
      split->collection_));

  // If an active split is inserted outside the focused group (and is not a
  // pinned split allowed in focus mode), drop focus mode so the active tab is
  // visible and selection invariants hold.
  const std::optional<tab_groups::TabGroupId> focused_group = GetFocusedGroup();
  if (split->active_index_.has_value() && focused_group.has_value() &&
      group_id != focused_group && !pinned) {
    ExitFocusModeImpl(TabGroupFocusExitReason::kTabOutsideGroupActivated);
  }

  std::unique_ptr<tabs::SplitTabCollection> split_collection_unique_ptr =
      std::move(std::get<std::unique_ptr<tabs::SplitTabCollection>>(
          split->collection_));

  tabs::SplitTabCollection* split_collection =
      split_collection_unique_ptr.get();

  // Check a split with the same id is not present in the `contents_data_`.
  CHECK(!contents_data_->GetSplitTabCollection(
      split_collection->GetSplitTabId()));

  // Notify tab is added to model.
  for (tabs::TabInterface* tab : *split_collection) {
    static_cast<tabs::TabModel*>(tab)->OnAddedToModel(this);
  }

  return InsertDetachedCollectionImpl(
      split_collection, split->active_index_,
      base::BindOnce(&tabs::TabStripCollection::InsertTabCollectionAt,
                     base::Unretained(contents_data_.get()),
                     std::move(split_collection_unique_ptr), index, pinned,
                     group_id),
      base::BindOnce(&TabStripModel::NotifySplitTabAttached,
                     base::Unretained(this), split_collection));
}

gfx::Range TabStripModel::InsertDetachedTabGroupAt(
    std::unique_ptr<DetachedTabCollection> group,
    int index) {
  ReentrancyCheck reentrancy_check(&reentrancy_guard_);
  CHECK(group_model_);
  CHECK(std::holds_alternative<std::unique_ptr<tabs::TabGroupTabCollection>>(
      group->collection_));

  ExitFocusModeImpl(TabGroupFocusExitReason::kGroupHeaderDraggedIn);

  std::unique_ptr<tabs::TabGroupTabCollection> group_collection_unique_ptr =
      std::move(std::get<std::unique_ptr<tabs::TabGroupTabCollection>>(
          group->collection_));

  tabs::TabGroupTabCollection* group_collection =
      group_collection_unique_ptr.get();

  CHECK(!group_model_->ContainsTabGroup(group_collection->GetTabGroupId()));

  // Notify tab is added to model.
  for (tabs::TabInterface* tab : *(group_collection)) {
    static_cast<tabs::TabModel*>(tab)->OnAddedToModel(this);
  }

  index = ConstrainInsertionIndex(index, false);

  return InsertDetachedCollectionImpl(
      group_collection, group->active_index_,
      base::BindOnce(&TabStripModel::InsertDetachedTabGroupImpl,
                     base::Unretained(this),
                     std::move(group_collection_unique_ptr), index),
      base::BindOnce(&TabStripModel::NotifyTabGroupAttached,
                     base::Unretained(this), group_collection));
}

tabs::TabModel* TabStripModel::GetTabModelAtIndex(int index) const {
  return static_cast<tabs::TabModel*>(GetTabAtIndex(index));
}

tabs::TabModel* TabStripModel::GetActiveTabModel() const {
  return static_cast<tabs::TabModel*>(GetActiveTab());
}

void TabStripModel::OnChange(const TabStripModelChange& change,
                             const TabStripSelectionChange& selection) {
  CompleteModelUpdateTransaction();
  OnActiveTabChanged(selection);

  for (auto& observer : observers_) {
    observer.OnTabStripModelChanged(this, change, selection);
  }

  if (selection.active_tab_changed() && selection.new_state.active_tab()) {
    GetActiveTabModel()->DidEnterForeground(base::PassKey<TabStripModel>());
  }
}

TabStripModelChange::Remove TabStripModel::ProcessTabsForDetach(
    gfx::Range tab_indices) {
  TabStripModelChange::Remove remove;
  tabs::TabModel* active_tab_model = GetTabModelAtIndex(active_index());
  for (int index = tab_indices.end() - 1;
       index >= static_cast<int>(tab_indices.start()); index--) {
    tabs::TabModel* tab = GetTabModelAtIndex(index);

    // If the tab is active, notify it that it's going to be deactivated:
    if (tab == active_tab_model) {
      tab->WillDeactivate(base::PassKey<TabStripModel>());
    }
    // If the tab is visible, notify it that it's going to be hidden:
    if (tab->IsVisible()) {
      tab->WillBecomeHidden(base::PassKey<TabStripModel>());
    }

    // Tell the tab it’s being detached (inserted into another window).
    tab->WillDetach(base::PassKey<TabStripModel>(),
                    tabs::TabInterface::DetachReason::kInsertIntoOtherWindow);

    // Notify observers that the tab will be removed.
    for (auto& observer : observers_) {
      observer.OnTabWillBeRemoved(tab->GetHandle());
    }

    // Fix opener relationships before removing the tab.
    FixOpeners(index);

    // Record this removal in the `Remove` event payload.
    remove.contents.emplace_back(
        tab, index, TabRemovedReason::kInsertedIntoOtherTabStrip,
        tabs::TabInterface::DetachReason::kInsertIntoOtherWindow, std::nullopt);
  }

  return remove;
}

void TabStripModel::UpdateSelectionModelForCollectionDetach(
    const std::vector<tabs::TabInterface*>& already_detached_tabs,
    int detach_start_index,
    std::optional<int> next_selected_index,
    bool active_tab_removed) {
  selection_model_.InvalidateListSelectionModel(base::PassKey<TabStripModel>());
  const bool closed_all_tabs = (count() == 0);

  if (closed_all_tabs) {
    selection_model_.Clear();
  } else {
    // Remove all the selected tabs from the model.
    for (int i = detach_start_index + already_detached_tabs.size() - 1;
         i >= detach_start_index; --i) {
      selection_model_.RemoveTabFromSelection(
          already_detached_tabs[i - detach_start_index]);
    }

    if (active_tab_removed) {
      if (!selection_model_.empty()) {
        tabs::TabInterface* first_selected_tab = GetFirstSelectedTab();
        selection_model_.SetActiveTab(first_selected_tab);
        selection_model_.SetAnchorTab(first_selected_tab);
      } else {
        SetSelectedIndex(selection_model_, next_selected_index.value());
      }
    }
  }
}

std::unique_ptr<tabs::TabCollection> TabStripModel::DetachTabCollectionImpl(
    tabs::TabCollection* collection,
    base::OnceCallback<std::unique_ptr<tabs::TabCollection>()>
        execute_detach_collection_operation,
    base::OnceClosure execute_tabs_notify_observer_operation) {
  // Get Tabs and Indices in collection
  std::vector<tabs::TabInterface*> tabs_in_collection =
      collection->GetTabsRecursive();

  const int collection_start_index =
      GetIndexOfTab(collection->GetTabAtIndexRecursive(0));

  gfx::Range tab_indices =
      gfx::Range(collection_start_index,
                 collection_start_index + tabs_in_collection.size());
  std::optional<int> next_selected_index =
      DetermineNewSelectedIndex(collection);

  tabs::TabModel* active_tab_model = GetActiveTabModel();
  tabs::TabStripModelSelectionState old_selection_model = selection_model_;
  bool selected_tabs_removed =
      std::find_if(tabs_in_collection.begin(), tabs_in_collection.end(),
                   [&](tabs::TabInterface* t) {
                     return old_selection_model.IsSelected(t);
                   }) != tabs_in_collection.end();
  bool active_tab_removed =
      std::find(tabs_in_collection.begin(), tabs_in_collection.end(),
                static_cast<tabs::TabInterface*>(active_tab_model)) !=
      tabs_in_collection.end();

  TabStripSelectionChange selection =
      CreateSelectionChange(old_selection_model);
  // Pass the indices vector from above.
  TabStripModelChange::Remove remove = ProcessTabsForDetach(tab_indices);

  // Call the callback for detaching collection.
  std::unique_ptr<tabs::TabCollection> detached_collection =
      std::move(execute_detach_collection_operation).Run();

  // Pass the indices vector from above.
  UpdateSelectionModelForCollectionDetach(
      tabs_in_collection, collection_start_index, next_selected_index,
      active_tab_removed);

  // Call the callback for collection detached.
  std::move(execute_tabs_notify_observer_operation).Run();

  // Notify tab is removed from model
  for (tabs::TabInterface* tab : *collection) {
    static_cast<tabs::TabModel*>(tab)->OnRemovedFromModel();
  }

  // TODO(crbug.com/418764233): Integrate with
  // SendDetachWebContentsNotifications
  TabStripModelChange change(std::move(remove));
  UpdateNewSelectionState(selection, selection_model_);
  selection.reason = TabStripModelObserver::CHANGE_REASON_NONE;
  selection.selected_tabs_were_removed = selected_tabs_removed;

  OnChange(change, selection);

  if (empty()) {
    for (auto& observer : observers_) {
      observer.TabStripEmpty();
    }
  }

  return detached_collection;
}

gfx::Range TabStripModel::InsertDetachedCollectionImpl(
    tabs::TabCollection* collection,
    std::optional<int> active_index,
    base::OnceClosure execute_insert_detached_tabs_operation,
    base::OnceClosure execute_tabs_notify_observer_operation) {
  for (const tabs::TabInterface* tab : *collection) {
    delegate()->WillAddWebContents(tab->GetContents());
  }

  const bool tab_strip_empty_initially = empty();

  // Add the collection.
  std::move(execute_insert_detached_tabs_operation).Run();
  selection_model_.InvalidateListSelectionModel(base::PassKey<TabStripModel>());

  int collection_insertion_index =
      GetIndexOfTab(collection->GetTabAtIndexRecursive(0));

  TabStripSelectionChange selection = CreateSelectionChange(selection_model_);
  if (active_index.has_value()) {
    SetSelectedIndex(selection_model_,
                     collection_insertion_index + active_index.value());
  } else if (tab_strip_empty_initially) {
    SetSelectedIndex(selection_model_, collection_insertion_index);
  }

  for (tabs::TabInterface* tab : *collection) {
    static_cast<tabs::TabModel*>(tab)->DidInsert(
        base::PassKey<TabStripModel>());
  }

  // Send add notifications for tabs.
  UpdateNewSelectionState(selection, selection_model_);
  TabStripModelChange::Insert insert;

  for (int index_of_tab = GetIndexOfTab(*(collection->begin()));
       tabs::TabInterface* tab : *collection) {
    insert.contents.push_back(
        {tab, tab->GetContents(), index_of_tab, tab->GetHandle()});
    index_of_tab++;
  }
  TabStripModelChange change(std::move(insert));
  OnChange(change, selection);

  // observer callback
  std::move(execute_tabs_notify_observer_operation).Run();

  return gfx::Range(
      collection_insertion_index,
      collection_insertion_index + collection->TabCountRecursive());
}

void TabStripModel::InsertDetachedTabGroupImpl(
    std::unique_ptr<tabs::TabGroupTabCollection> group_collection,
    int index) {
  group_model_->AddTabGroup(group_collection->GetTabGroup(),
                            base::PassKey<TabStripModel>());
  contents_data_->InsertTabCollectionAt(std::move(group_collection), index,
                                        false, std::nullopt);
  selection_model_.InvalidateListSelectionModel(base::PassKey<TabStripModel>());
}

std::unique_ptr<DetachedTab> TabStripModel::DetachTabImpl(
    int index_before_any_removals,
    int index_at_time_of_removal,
    bool create_historical_tab,
    TabRemovedReason web_contents_remove_reason,
    tabs::TabInterface::DetachReason tab_detach_reason) {
  if (empty()) {
    return nullptr;
  }
  CHECK(ContainsIndex(index_at_time_of_removal));

  tabs::TabModel* tab = GetTabModelAtIndex(index_at_time_of_removal);

  const bool was_pinned_at_time_of_removal = tab->IsPinned();

  for (auto& observer : observers_) {
    observer.OnTabWillBeRemoved(tab->GetHandle());
  }

  FixOpeners(index_at_time_of_removal);

  // Ask the delegate to save an entry for this tab in the historical tab
  // database.

  std::optional<SessionID> id;
  if (create_historical_tab) {
    id = delegate_->CreateHistoricalTab(tab->GetContents());
  }

  std::unique_ptr<tabs::TabModel> detached_tab = RemoveTabFromIndexImpl(
      index_at_time_of_removal, tab_detach_reason, index_before_any_removals);

  detached_tab->OnRemovedFromModel();
  return std::make_unique<DetachedTab>(
      index_before_any_removals, index_at_time_of_removal,
      was_pinned_at_time_of_removal, std::move(detached_tab),
      web_contents_remove_reason, tab_detach_reason, id);
}

void TabStripModel::SendDetachWebContentsNotifications(
    DetachNotifications* notifications) {
  // Sort the DetachedTab in decreasing order of
  // `index_before_any_removals`. This is because `index_before_any_removals` is
  // used by observers to update their own copy of TabStripModel state, and each
  // removal affects subsequent removals of higher index.
  std::sort(
      notifications->detached_tab.begin(), notifications->detached_tab.end(),
      [](const std::unique_ptr<DetachedTab>& dt1,
         const std::unique_ptr<DetachedTab>& dt2) {
        return dt1->index_before_any_removals > dt2->index_before_any_removals;
      });

  // `change` must be deleted before the unique_ptr<Tab>s in `notifications` are
  // reset, or their raw_ptr<Tab>s will dangle.
  {
    TabStripModelChange::Remove remove;
    for (auto& dt : notifications->detached_tab) {
      remove.contents.emplace_back(dt->tab.get(), dt->index_before_any_removals,
                                   dt->remove_reason, dt->tab_detach_reason,
                                   dt->id);
    }

    TabStripModelChange change(std::move(remove));

    TabStripSelectionChange selection =
        CreateSelectionChange(notifications->old_selection_state);
    UpdateNewSelectionState(selection, selection_model_);
    selection.reason = TabStripModelObserver::CHANGE_REASON_NONE;
    selection.selected_tabs_were_removed = std::ranges::any_of(
        notifications->detached_tab, [&notifications](const auto& dt) {
          return notifications->old_selection_state.IsSelected(
              dt->tab->GetHandle());
        });
    OnChange(change, selection);
  }

  for (auto& dt : notifications->detached_tab) {
    if (TabRemoveReasonUtils::WillDeleteWebContents(dt->remove_reason)) {
      // This destroys the WebContents, which will also send
      // WebContentsDestroyed notifications.
      dt->tab.reset();
    }
  }

  if (empty()) {
    for (auto& observer : observers_) {
      observer.TabStripEmpty();
    }
  }
}

void TabStripModel::ActivateTabAt(int index,
                                  TabStripUserGestureDetails user_gesture) {
  CHECK(ContainsIndex(index));
  ActivateTab(GetTabAtIndex(index), user_gesture);
}

void TabStripModel::ActivateTab(tabs::TabHandle tab,
                                TabStripUserGestureDetails user_gesture) {
  ActivateTab(tab.Get(), user_gesture);
}

void TabStripModel::ActivateTab(tabs::TabInterface* tab,
                                TabStripUserGestureDetails user_gesture) {
  ReentrancyCheck reentrancy_check(&reentrancy_guard_);

  CHECK(tab);
  CHECK(static_cast<tabs::TabModel*>(tab)->owning_model() == this)
      << "Tab does not belong to this TabStripModel.";

  TRACE_EVENT0("ui", "TabStripModel::ActivateTab");

  tabs::TabStripModelSelectionState new_model = selection_model_;
  SetSelectedTab(new_model, tab);
  SetSelection(
      new_model,
      user_gesture.type != TabStripUserGestureDetails::GestureType::kNone
          ? TabStripModelObserver::CHANGE_REASON_USER_GESTURE
          : TabStripModelObserver::CHANGE_REASON_NONE,
      /*triggered_by_other_operation=*/false);
}

int TabStripModel::MoveWebContentsAt(int index,
                                     int to_position,
                                     bool select_after_move) {
  ReentrancyCheck reentrancy_check(&reentrancy_guard_);

  CHECK(ContainsIndex(index));
  const bool pinned = IsTabPinned(index);

  to_position = ConstrainMoveIndex(to_position, pinned);

  if (index == to_position) {
    return to_position;
  }

  std::optional<tab_groups::TabGroupId> group =
      GetGroupToAssign(index, to_position);
  MoveTabToIndexImpl(index, to_position, group, pinned, select_after_move);

  return to_position;
}

int TabStripModel::MoveWebContentsAt(
    int index,
    int to_position,
    bool select_after_move,
    std::optional<tab_groups::TabGroupId> group) {
  ReentrancyCheck reentrancy_check(&reentrancy_guard_);

  CHECK(ContainsIndex(index));

  bool pinned = IsTabPinned(index);
  to_position = ConstrainMoveIndex(to_position, pinned);
  MoveTabToIndexImpl(index, to_position, group, pinned, select_after_move);
  return to_position;
}

void TabStripModel::MoveSelectedTabsTo(
    int index,
    std::optional<tab_groups::TabGroupId> into_group) {
  ReentrancyCheck reentrancy_check(&reentrancy_guard_);

  const int pinned_tab_count = IndexOfFirstNonPinnedTab();
  const std::vector<int> pinned_selected_indices = GetSelectedPinnedTabs();
  const std::vector<int> unpinned_selected_indices = GetSelectedUnpinnedTabs();

  const int last_pinned_index =
      std::clamp(index + static_cast<int>(pinned_selected_indices.size()) - 1,
                 static_cast<int>(pinned_selected_indices.size()) - 1,
                 pinned_tab_count - 1);

  MoveTabsToIndexImpl(
      pinned_selected_indices,
      last_pinned_index - static_cast<int>(pinned_selected_indices.size()) + 1,
      std::nullopt);

  int first_unpinned_index =
      std::clamp(index + static_cast<int>(pinned_selected_indices.size()),
                 pinned_tab_count,
                 count() - static_cast<int>(unpinned_selected_indices.size()));

  // Keep a focused group anchored relative to hidden tabs when a drag targets
  // it alongside pinned tabs (e.g. legacy TabStrip skips focus-range clamping
  // when the first dragged tab is pinned).
  if (!unpinned_selected_indices.empty() && into_group.has_value() &&
      into_group == GetFocusedGroup() && group_model_ &&
      group_model_->ContainsTabGroup(*into_group)) {
    const gfx::Range group_range =
        group_model_->GetTabGroup(*into_group)->ListTabs();
    const int group_start = base::checked_cast<int>(group_range.start());
    const int group_end = base::checked_cast<int>(group_range.end());
    const int moved_before_group = base::checked_cast<int>(
        std::ranges::count_if(unpinned_selected_indices, [group_start](int i) {
          return i < group_start;
        }));
    const int moved_in_group = base::checked_cast<int>(std::ranges::count_if(
        unpinned_selected_indices, [group_start, group_end](int i) {
          return i >= group_start && i < group_end;
        }));
    const int min_index = group_start - moved_before_group;
    const int max_index =
        min_index + (group_end - group_start) - moved_in_group;
    first_unpinned_index =
        std::clamp(first_unpinned_index, min_index, max_index);
  }

  MoveTabsToIndexImpl(unpinned_selected_indices, first_unpinned_index,
                      into_group);
}

void TabStripModel::MoveGroupTo(const tab_groups::TabGroupId& group,
                                int to_index) {
  ReentrancyCheck reentrancy_check(&reentrancy_guard_);

  CHECK_NE(to_index, kNoTab);
  to_index = ConstrainMoveIndex(to_index, false /* pinned tab */);

  if (!group_model_) {
    return;
  }

  const gfx::Range tabs_in_group = group_model_->GetTabGroup(group)->ListTabs();
  if (static_cast<int>(tabs_in_group.start()) == to_index) {
    return;
  }

  MoveGroupToImpl(group, to_index);
}

void TabStripModel::MoveSplitTo(
    const split_tabs::SplitTabId& split_id,
    int to_index,
    bool pinned,
    std::optional<tab_groups::TabGroupId> group_id) {
  ReentrancyCheck reentrancy_check(&reentrancy_guard_);
  static constexpr tabs::TabCollection::TypeEnumSet kRetainCollectionTypes = {
      tabs::TabCollection::Type::SPLIT};

  CHECK_NE(to_index, kNoTab);

  if (!group_model_ && group_id.has_value()) {
    return;
  }

  gfx::Range split_range = GetIndexRangeOfSplit(split_id);
  const bool was_pinned = IsTabPinned(static_cast<int>(split_range.start()));
  const int split_size = static_cast<int>(split_range.length());
  const int remaining_pinned =
      IndexOfFirstNonPinnedTab() - (was_pinned ? split_size : 0);
  const int min_index = pinned ? 0 : remaining_pinned;
  const int max_index = pinned ? remaining_pinned : count() - split_size;
  to_index = std::clamp(to_index, min_index, max_index);

  // Invalid to move to an index that breaks another split.
  std::optional<split_tabs::SplitTabId> destination_split =
      MoveBreaksSplitContiguity(split_range.start(), split_range.length(),
                                to_index);
  CHECK(!destination_split.has_value());

  if (pinned && selection_model_.focused_group().has_value()) {
    had_pinned_tabs_in_focus_session_ = true;
  }

  std::vector<int> tab_indices;
  for (size_t i = split_range.start(); i < split_range.end(); ++i) {
    tab_indices.push_back(i);
  }

  MoveTabsWithNotifications(
      tab_indices, to_index,
      base::BindOnce(&tabs::TabStripCollection::MoveTabsRecursive,
                     base::Unretained(contents_data_.get()), tab_indices,
                     to_index, group_id, pinned, kRetainCollectionTypes));
}

void TabStripModel::MoveGroupToImpl(const tab_groups::TabGroupId& group,
                                    int to_index) {
  // A group kept alive by a removal lock may not be moved; its holder must
  // release it first.
  CHECK(locked_ephemeral_group_ != group);
  const gfx::Range tabs_in_group = group_model_->GetTabGroup(group)->ListTabs();
  CHECK_GT(tabs_in_group.length(), 0u);

  if (std::optional<split_tabs::SplitTabId> destination_split =
          MoveBreaksSplitContiguity(static_cast<int>(tabs_in_group.start()),
                                    tabs_in_group.length(), to_index);
      destination_split.has_value()) {
    RemoveSplitImpl(destination_split.value(),
                    SplitTabChange::SplitTabRemoveReason::kSplitTabRemoved);
  }

  std::vector<int> tab_indices;
  for (size_t i = tabs_in_group.start(); i < tabs_in_group.end(); ++i) {
    tab_indices.push_back(i);
  }

  static constexpr tabs::TabCollection::TypeEnumSet kRetainCollectionTypes = {
      tabs::TabCollection::Type::SPLIT, tabs::TabCollection::Type::GROUP};

  // Remove all the tabs from the model.
  MoveTabsWithNotifications(
      tab_indices, to_index,
      base::BindOnce(&tabs::TabStripCollection::MoveTabsRecursive,
                     base::Unretained(contents_data_.get()), tab_indices,
                     to_index, std::nullopt, false, kRetainCollectionTypes));

  NotifyTabGroupMoved(group);
}

WebContents* TabStripModel::GetActiveWebContents() const {
  tabs::TabInterface* const active_tab = selection_model_.active_tab();
  return active_tab ? active_tab->GetContents() : nullptr;
}

tabs::TabInterface* TabStripModel::GetActiveTab() const {
  return selection_model_.active_tab();
}

std::vector<tabs::TabInterface*> TabStripModel::GetForegroundTabs() const {
  tabs::TabInterface* active_tab = GetActiveTab();
  if (!active_tab) {
    return std::vector<tabs::TabInterface*>();
  }
  if (active_tab->IsSplit()) {
    return GetSplitData(active_tab->GetSplit().value())->ListTabs();
  }
  return std::vector<tabs::TabInterface*>{active_tab};
}

WebContents* TabStripModel::GetWebContentsAt(int index) const {
  if (ContainsIndex(index)) {
    return GetTabAtIndex(index)->GetContents();
  }
  return nullptr;
}

int TabStripModel::GetIndexOfWebContents(const WebContents* contents) const {
  int index = 0;
  for (const tabs::TabInterface* tab : *this) {
    if (tab->GetContents() == contents) {
      return index;
    }
    index++;
  }
  return kNoTab;
}

void TabStripModel::NotifyTabChanged(tabs::TabInterface* tab,
                                     TabChangeType change_type) {
  const tabs::TabHandle handle = tab->GetHandle();
  for (auto& observer : observers_) {
    observer.OnTabChanged(handle, change_type);
  }
}

void TabStripModel::NotifyTabAudioChanged(tabs::TabInterface* tab) {
  for (auto& observer : observers_) {
    observer.OnTabAudioChanged(tab);
  }
}

void TabStripModel::UpdateWebContentsState(content::WebContents* contents,
                                           TabChangeType change_type) {
  tabs::TabInterface* tab = GetTabForWebContents(contents);
  CHECK(tab);

  const tabs::TabHandle handle = tab->GetHandle();
  for (auto& observer : observers_) {
    observer.OnTabChanged(handle, change_type);
  }
}

void TabStripModel::CloseAllTabs() {
  ReentrancyCheck reentrancy_check(&reentrancy_guard_);

  // Set state so that observers can adjust their behavior to suit this
  // specific condition when CloseWebContentsAt causes a flurry of
  // Close/Detach/Select notifications to be sent.
  closing_all_ = true;
  std::vector<content::WebContents*> closing_tabs;
  closing_tabs.reserve(count());
  for (std::vector<tabs::TabInterface*> tabs =
           contents_data_->GetTabsRecursive();
       tabs::TabInterface* tab : std::views::reverse(tabs)) {
    closing_tabs.push_back(tab->GetContents());
  }
  CloseTabs(closing_tabs, TabCloseTypes::CLOSE_CREATE_HISTORICAL_TAB);
}

void TabStripModel::CloseAllTabsInGroup(const tab_groups::TabGroupId& group) {
  if (!group_model_ || !group_model_->ContainsTabGroup(group) ||
      IsEphemeralTabGroup(group)) {
    return;
  }

  if (selection_model_.focused_group() == group) {
    ExitFocusModeImpl(TabGroupFocusExitReason::kGroupClosed);
  }

  const int num_tabs_in_group = group_model_->GetTabGroup(group)->tab_count();
  if (count() == num_tabs_in_group) {
    // If the group about to be closed has all of the tabs in the browser, add a
    // new tab outside the group to prevent the browser from closing.
    delegate_->AddTabAt(GURL(), -1, /*foreground=*/true);
  }

  if (!group_model_ || !group_model_->ContainsTabGroup(group)) {
    return;
  }

  // The ReentrancyCheck must follow AddTabAt because adding a fallback tab
  // re-enters TabStripModel to insert the new WebContents before the group is
  // closed.
  ReentrancyCheck reentrancy_check(&reentrancy_guard_);
  CloseAllTabsInGroupImpl(group);
}

void TabStripModel::CloseAllTabsInGroupImpl(
    const tab_groups::TabGroupId& group) {
  delegate_->WillCloseGroup(group);

  for (TabStripModelObserver& observer : observers_) {
    observer.OnTabGroupWillBeRemoved(group);
  }

  TabGroup* const tab_group = group_model_->GetTabGroup(group);
  tab_group->SetGroupIsClosing(/*is_closing=*/true);

  gfx::Range tabs_in_group = tab_group->ListTabs();
  if (static_cast<int>(tabs_in_group.length()) == count()) {
    closing_all_ = true;
  }

  std::vector<int> reversed_group_indices =
      gfx::Range(tabs_in_group.GetMax(), tabs_in_group.GetMin()).ToIntVector();
  std::vector<content::WebContents*> closing_tabs =
      GetWebContentsesByIndices(reversed_group_indices);
  CloseTabs(closing_tabs, TabCloseTypes::CLOSE_CREATE_HISTORICAL_TAB);
}

void TabStripModel::CloseTab(tabs::TabHandle tab, uint32_t close_types) {
  ReentrancyCheck::ValidateNotReentrant(&reentrancy_guard_);

  tabs::TabInterface* tab_ptr = tab.Get();
  CHECK(ContainsTab(tab_ptr));
  CloseTabs({tab_ptr->GetContents()}, close_types);
}

void TabStripModel::CloseWebContents(content::WebContents* contents,
                                     uint32_t close_types) {
  ReentrancyCheck::ValidateNotReentrant(&reentrancy_guard_);

  CHECK(contents);
  CHECK_NE(GetIndexOfWebContents(contents), kNoTab);
  CloseTabs({contents}, close_types);
}

void TabStripModel::CloseWebContentsAt(int index, uint32_t close_types) {
  CHECK(ContainsIndex(index));
  CloseWebContents(GetWebContentsAt(index), close_types);
}

bool TabStripModel::TabsNeedLoadingUI() const {
  for (const tabs::TabInterface* tab : *this) {
    if (tab->GetContents()->ShouldShowLoadingUI()) {
      return true;
    }
  }

  return false;
}

tabs::TabInterface* TabStripModel::GetOpenerOfTabAt(const int index) const {
  CHECK(ContainsIndex(index));
  return GetOpenerOfTab(GetTabAtIndex(index)->GetHandle());
}

tabs::TabInterface* TabStripModel::GetOpenerOfTab(tabs::TabHandle tab) const {
  const tabs::TabInterface* tab_ptr = tab.Get();
  CHECK(tab_ptr);
  const tabs::TabModel* const tab_model =
      static_cast<const tabs::TabModel*>(tab_ptr);
  CHECK_EQ(tab_model->owning_model(), this);
  return tab_model->opener();
}

void TabStripModel::SetOpenerOfTabAt(int index, tabs::TabInterface* opener) {
  CHECK(ContainsIndex(index));
  SetOpenerOfTab(GetTabAtIndex(index)->GetHandle(), opener);
}

void TabStripModel::SetOpenerOfTab(tabs::TabHandle tab,
                                   tabs::TabInterface* opener) {
  tabs::TabInterface* tab_ptr = tab.Get();
  CHECK(tab_ptr);
  tabs::TabModel* const tab_model = static_cast<tabs::TabModel*>(tab_ptr);
  CHECK_EQ(tab_model->owning_model(), this);
  tab_model->set_opener(opener);
}

int TabStripModel::GetIndexOfLastWebContentsOpenedBy(const WebContents* opener,
                                                     int start_index) const {
  CHECK(opener, base::NotFatalUntil::M162);
  CHECK(ContainsIndex(start_index));

  absl::flat_hash_set<const WebContents*> opener_and_descendants;
  opener_and_descendants.insert(opener);
  int last_index = kNoTab;

  for (int i = start_index + 1; i < count(); ++i) {
    tabs::TabModel* tab = GetTabModelAtIndex(i);
    // Test opened by transitively, i.e. include tabs opened by tabs opened by
    // opener, etc. Stop when we find the first non-descendant.
    if (!opener_and_descendants.count(
            tab->opener() ? tab->opener()->GetContents() : nullptr)) {
      // Skip over pinned tabs as new tabs are added after pinned tabs.
      if (tab->IsPinned()) {
        continue;
      }
      break;
    }
    opener_and_descendants.insert(tab->GetContents());
    last_index = i;
  }
  return last_index;
}

void TabStripModel::TabNavigating(WebContents* contents,
                                  ui::PageTransition transition) {
  if (ShouldForgetOpenersForTransition(transition)) {
    // Don't forget the openers if this tab is a New Tab page opened at the
    // end of the TabStrip (e.g. by pressing Ctrl+T). Give the user one
    // navigation of one of these transition types before resetting the
    // opener relationships (this allows for the use case of opening a new
    // tab to do a quick look-up of something while viewing a tab earlier in
    // the strip). We can make this heuristic more permissive if need be.
    if (!IsNewTabAtEndOfTabStrip(contents)) {
      // If the user navigates the current tab to another page in any way
      // other than by clicking a link, we want to pro-actively forget all
      // TabStrip opener relationships since we assume they're beginning a
      // different task by reusing the current tab.
      ForgetAllOpeners();
    }
  }
}

void TabStripModel::SetTabBlocked(int index, bool blocked) {
  CHECK(ContainsIndex(index));
  SetTabBlocked(GetTabAtIndex(index)->GetHandle(), blocked);
}

void TabStripModel::SetTabBlocked(tabs::TabHandle tab, bool blocked) {
  tabs::TabInterface* tab_ptr = tab.Get();
  CHECK(tab_ptr);
  tabs::TabModel* const tab_model = static_cast<tabs::TabModel*>(tab_ptr);
  CHECK_EQ(tab_model->owning_model(), this);
  if (tab_model->IsBlocked() == blocked) {
    return;
  }
  tab_model->SetBlocked(blocked);
  for (auto& observer : observers_) {
    observer.OnTabBlockedStateChanged(tab);
  }
}

int TabStripModel::SetTabPinned(int index, bool pinned) {
  ReentrancyCheck reentrancy_check(&reentrancy_guard_);
  CHECK(ContainsIndex(index));

  if (IsTabPinned(index) == pinned) {
    return index;
  }

  return SetTabPinnedImpl(index, pinned);
}

int TabStripModel::SetTabPinned(tabs::TabHandle tab, bool pinned) {
  ReentrancyCheck reentrancy_check(&reentrancy_guard_);
  const int index = GetIndexOfTab(tab);
  CHECK_NE(index, kNoTab);

  if (tab.Get()->IsPinned() == pinned) {
    return index;
  }

  return SetTabPinnedImpl(index, pinned);
}

bool TabStripModel::IsTabPinned(int index) const {
  CHECK(ContainsIndex(index)) << index;
  return index < IndexOfFirstNonPinnedTab();
}

bool TabStripModel::IsTabCollapsed(int index) const {
  return ContainsIndex(index) &&
         IsTabCollapsed(GetTabAtIndex(index)->GetHandle());
}

bool TabStripModel::IsTabCollapsed(tabs::TabHandle tab) const {
  const tabs::TabInterface* tab_ptr = tab.Get();
  if (!tab_ptr ||
      static_cast<const tabs::TabModel*>(tab_ptr)->owning_model() != this) {
    return false;
  }
  std::optional<tab_groups::TabGroupId> group = tab_ptr->GetGroup();
  return group.has_value() && IsGroupCollapsed(group.value());
}

bool TabStripModel::IsGroupCollapsed(
    const tab_groups::TabGroupId& group) const {
  CHECK(group_model_, base::NotFatalUntil::M162);

  return group_model()->ContainsTabGroup(group) &&
         group_model()->GetTabGroup(group)->visual_data()->is_collapsed();
}

std::optional<split_tabs::SplitTabId> TabStripModel::GetSplitForTab(
    int index) const {
  CHECK(ContainsIndex(index));
  return GetTabAtIndex(index)->GetSplit();
}

bool TabStripModel::IsTabBlocked(int index) const {
  CHECK(ContainsIndex(index)) << index;
  return GetTabAtIndex(index)->IsBlocked();
}

bool TabStripModel::IsTabInForeground(int index) const {
  return ContainsIndex(index) &&
         IsTabInForeground(GetTabAtIndex(index)->GetHandle());
}

bool TabStripModel::IsTabInForeground(tabs::TabHandle tab) const {
  const tabs::TabInterface* tab_ptr = tab.Get();
  if (!tab_ptr ||
      static_cast<const tabs::TabModel*>(tab_ptr)->owning_model() != this) {
    return false;
  }

  const tabs::TabInterface* active_tab = GetActiveTab();
  if (!active_tab) {
    return false;
  }

  if (active_tab == tab_ptr) {
    return true;
  }

  return active_tab->IsSplit() && active_tab->GetSplit() == tab_ptr->GetSplit();
}

std::optional<tab_groups::TabGroupId> TabStripModel::GetTabGroupForTab(
    int index) const {
  return ContainsIndex(index) ? GetTabAtIndex(index)->GetGroup() : std::nullopt;
}

std::optional<tab_groups::TabGroupId> TabStripModel::GetSurroundingTabGroup(
    int index) const {
  if (!ContainsIndex(index - 1) || !ContainsIndex(index)) {
    return std::nullopt;
  }

  // If the tab before is not in a group, a tab inserted at `index`
  // wouldn't be surrounded by one group.
  std::optional<tab_groups::TabGroupId> group = GetTabGroupForTab(index - 1);
  if (!group) {
    return std::nullopt;
  }

  // If the tab after is in a different (or no) group, a new tab at
  // `index` isn't surrounded.
  if (group != GetTabGroupForTab(index)) {
    return std::nullopt;
  }
  return group;
}

int TabStripModel::IndexOfFirstNonPinnedTab() const {
  return contents_data_->IndexOfFirstNonPinnedTab();
}

void TabStripModel::ExtendSelectionTo(int index) {
  CHECK(ContainsIndex(index));
  ExtendSelectionTo(GetTabAtIndex(index)->GetHandle());
}

void TabStripModel::ExtendSelectionTo(tabs::TabHandle tab) {
  tabs::TabInterface* tab_ptr = tab.Get();
  CHECK(tab_ptr);
  CHECK_EQ(static_cast<tabs::TabModel*>(tab_ptr)->owning_model(), this);

  tabs::TabStripModelSelectionState new_model = selection_model_;
  tabs::TabInterface* anchor = new_model.anchor_tab();

  if (!anchor) {
    SetSelectedTab(new_model, tab_ptr);
  } else {
    std::vector<tabs::TabInterface*> tabs_to_select =
        GetSelectionRangeFromAnchorToTab(tab_ptr);
    new_model.SetSelectedTabs({tabs_to_select.begin(), tabs_to_select.end()},
                              tab_ptr, anchor);
  }

  SetSelection(new_model, TabStripModelObserver::CHANGE_REASON_NONE,
               /*triggered_by_other_operation=*/false);
}

void TabStripModel::SelectTabAt(int index) {
  if (!delegate()->IsTabStripEditable()) {
    return;
  }

  CHECK(ContainsIndex(index));
  SelectTab(GetTabAtIndex(index)->GetHandle());
}

void TabStripModel::SelectTab(tabs::TabHandle tab) {
  if (!delegate()->IsTabStripEditable()) {
    return;
  }

  tabs::TabInterface* tab_to_select = tab.Get();
  CHECK(tab_to_select);
  CHECK_EQ(static_cast<tabs::TabModel*>(tab_to_select)->owning_model(), this);

  tabs::TabStripModelSelectionState new_model = selection_model_;

  if (std::optional<split_tabs::SplitTabId> split_id =
          tab_to_select->GetSplit();
      split_id.has_value()) {
    std::vector<tabs::TabInterface*> tabs =
        GetSplitData(split_id.value())->ListTabs();
    new_model.AppendTabsToSelection({tabs.begin(), tabs.end()});
  } else {
    new_model.AddTabToSelection(tab_to_select);
  }

  new_model.SetAnchorTab(tab_to_select);
  new_model.SetActiveTab(tab_to_select);
  SetSelection(new_model, TabStripModelObserver::CHANGE_REASON_NONE,
               /*triggered_by_other_operation=*/false);
}

void TabStripModel::DeselectTabAt(int index) {
  if (!ContainsIndex(index)) {
    return;
  }
  DeselectTab(GetTabAtIndex(index)->GetHandle());
}

void TabStripModel::DeselectTab(tabs::TabHandle tab) {
  tabs::TabInterface* tab_ptr = tab.Get();
  if (!tab_ptr ||
      static_cast<tabs::TabModel*>(tab_ptr)->owning_model() != this) {
    return;
  }

  if (!delegate()->IsTabStripEditable()) {
    return;
  } else if (!selection_model_.IsSelected(tab_ptr)) {
    // If the tab is already deselected, no need to do anything.
    return;
  } else if (selection_model_.size() == 1 ||
             (selection_model_.size() == 2 &&
              tab_ptr->GetSplit().has_value())) {
    // One tab must be selected and this tab is currently selected so we can't
    // unselect it.
    return;
  }

  tabs::TabStripModelSelectionState new_model = selection_model_;

  if (std::optional<split_tabs::SplitTabId> split_id = tab_ptr->GetSplit();
      split_id.has_value()) {
    for (tabs::TabInterface* t : GetSplitData(split_id.value())->ListTabs()) {
      new_model.RemoveTabFromSelection(t);
    }
  } else {
    new_model.RemoveTabFromSelection(tab_ptr);
  }

  int first_selected_index =
      *new_model.GetListSelectionModel().selected_indices().cbegin();
  tabs::TabInterface* first_selected_tab = GetTabAtIndex(first_selected_index);

  // Active and anchor tabs are set to the first selected tab if
  // they are not valid.
  if (!new_model.active_tab() || new_model.active_tab() == tab_ptr) {
    new_model.SetActiveTab(first_selected_tab);
  }

  if (!new_model.anchor_tab() || new_model.anchor_tab() == tab_ptr) {
    new_model.SetAnchorTab(first_selected_tab);
  }

  SetSelection(new_model, TabStripModelObserver::CHANGE_REASON_NONE,
               /*triggered_by_other_operation=*/false);
}

void TabStripModel::AddSelectionFromAnchorTo(int index) {
  CHECK(ContainsIndex(index));
  AddSelectionFromAnchorTo(GetTabAtIndex(index)->GetHandle());
}

void TabStripModel::AddSelectionFromAnchorTo(tabs::TabHandle tab) {
  tabs::TabInterface* tab_ptr = tab.Get();
  CHECK(tab_ptr);
  CHECK_EQ(static_cast<tabs::TabModel*>(tab_ptr)->owning_model(), this);

  tabs::TabStripModelSelectionState new_model = selection_model_;
  tabs::TabInterface* anchor = new_model.anchor_tab();

  if (!anchor) {
    SetSelectedTab(new_model, tab_ptr);
  } else {
    std::vector<tabs::TabInterface*> tabs_to_select =
        GetSelectionRangeFromAnchorToTab(tab_ptr);
    new_model.AppendTabsToSelection(
        {tabs_to_select.begin(), tabs_to_select.end()});
    new_model.SetActiveTab(tab_ptr);
  }

  SetSelection(new_model, TabStripModelObserver::CHANGE_REASON_NONE,
               /*triggered_by_other_operation=*/false);
}

bool TabStripModel::IsTabSelected(int index) const {
  CHECK(ContainsIndex(index));
  tabs::TabInterface* tab = GetTabAtIndex(index);
  return selection_model_.IsSelected(tab);
}

void TabStripModel::SetSelectionFromModel(ui::ListSelectionModel source) {
  CHECK(source.active().has_value());

  const ui::ListSelectionModel::SelectedIndices sel = source.selected_indices();
  for (auto& source_sel_index : sel) {
    if (std::optional<split_tabs::SplitTabId> split_id =
            GetSplitForTab(source_sel_index);
        split_id.has_value()) {
      gfx::Range index_range = GetIndexRangeOfSplit(split_id.value());
      source.AddIndexRangeToSelection(index_range.start(),
                                      index_range.end() - 1);
    }
  }

  tabs::TabStripModelSelectionState selection_state =
      GetSelectionStateFrom(source);
  SetSelection(selection_state, TabStripModelObserver::CHANGE_REASON_NONE,
               /*triggered_by_other_operation=*/false);
}

void TabStripModel::SetSelectionFromModel(
    tabs::TabStripModelSelectionState source) {
  tabs::TabInterface* active_tab = source.active_tab();
  CHECK(active_tab);
  CHECK(ContainsTab(active_tab));

  const base::flat_set<tabs::TabHandle> sel = source.selected_tabs();
  for (tabs::TabHandle selected_handle : sel) {
    tabs::TabInterface* selected_tab = selected_handle.Get();
    if (!selected_tab || !ContainsTab(selected_tab)) {
      source.RemoveTabFromSelection(selected_handle);
      continue;
    }
    auto split_id = selected_tab->GetSplit();
    if (split_id.has_value()) {
      auto* split_data = GetSplitData(split_id.value());
      CHECK(split_data);
      for (auto* split_tab : split_data->ListTabs()) {
        source.AddTabToSelection(split_tab);
      }
    }
  }
  if (tabs::TabInterface* anchor_tab = source.anchor_tab();
      !anchor_tab || !ContainsTab(anchor_tab)) {
    source.SetAnchorTab(active_tab);
  }

  SetSelection(source, TabStripModelObserver::CHANGE_REASON_NONE,
               /*triggered_by_other_operation=*/false);
}

bool TabStripModel::CanShowModalUI() const {
  return !showing_modal_ui_;
}

std::unique_ptr<ScopedTabStripModalUI> TabStripModel::ShowModalUI() {
  return std::make_unique<ScopedTabStripModalUIImpl>(this);
}

void TabStripModel::AddWebContents(
    std::unique_ptr<WebContents> contents,
    int index,
    ui::PageTransition transition,
    int add_types,
    std::optional<tab_groups::TabGroupId> group) {
  auto tab = std::make_unique<tabs::TabModel>(std::move(contents), this);
  AddTab(std::move(tab), index, transition, add_types, group);
}

void TabStripModel::AddTab(std::unique_ptr<tabs::TabModel> tab,
                           int index,
                           ui::PageTransition transition,
                           int add_types,
                           std::optional<tab_groups::TabGroupId> group) {
  for (auto& observer : observers_) {
    observer.OnTabWillBeAdded();
  }

  ReentrancyCheck reentrancy_check(&reentrancy_guard_);

  // If the newly-opened tab is part of the same task as the parent tab, we want
  // to inherit the parent's opener attribute, so that if this tab is then
  // closed we'll jump back to the parent tab.
  bool inherit_opener = (add_types & ADD_INHERIT_OPENER) == ADD_INHERIT_OPENER;

  if (ui::PageTransitionTypeIncludingQualifiersIs(transition,
                                                  ui::PAGE_TRANSITION_LINK) &&
      (add_types & ADD_FORCE_INDEX) == 0) {
    // We assume tabs opened via link clicks are part of the same task as their
    // parent.  Note that when `force_index` is true (e.g. when the user
    // drag-and-drops a link to the tab strip), callers aren't really handling
    // link clicks, they just want to score the navigation like a link click in
    // the history backend, so we don't inherit the opener in this case.
    index = DetermineInsertionIndex(transition, add_types & ADD_ACTIVE);
    inherit_opener = true;

    // The current active index is our opener. If the tab we are adding is not
    // in a group, set the group of the tab to that of its opener.
    if (!group.has_value()) {
      group = GetTabGroupForTab(active_index());
    }
  } else {
    // For all other types, respect what was passed to us, normalizing -1s and
    // values that are too large.
    if (index < 0 || index > count()) {
      index = count();
    }
  }

  // Prevent the tab from being inserted at an index that would make the group
  // non-contiguous. Most commonly, the new-tab button always attempts to insert
  // at the end of the tab strip. Extensions can insert at an arbitrary index,
  // so we have to handle the general case.
  if (group_model_) {
    if (group.has_value()) {
      gfx::Range grouped_tabs =
          group_model_->GetTabGroup(group.value())->ListTabs();
      if (grouped_tabs.length() > 0) {
        index = std::clamp(index, static_cast<int>(grouped_tabs.start()),
                           static_cast<int>(grouped_tabs.end()));
      }
    } else if (GetTabGroupForTab(index - 1) == GetTabGroupForTab(index)) {
      group = GetTabGroupForTab(index);
    }

    // Pinned tabs cannot be added to a group.
    if (add_types & ADD_PINNED) {
      group = std::nullopt;
    }
  } else {
    group = std::nullopt;
  }

  // Move insertion index after the split group if it breaks contiguity.
  if (std::optional<split_tabs::SplitTabId> split_id =
          InsertionBreaksSplitContiguity(index);
      split_id.has_value()) {
    index = GetIndexRangeOfSplit(split_id.value()).GetMax();
  }

  if (ui::PageTransitionTypeIncludingQualifiersIs(transition,
                                                  ui::PAGE_TRANSITION_TYPED) &&
      index == count()) {
    // Also, any tab opened at the end of the TabStrip with a "TYPED"
    // transition inherit opener as well. This covers the cases where the user
    // creates a New Tab (e.g. Ctrl+T, or clicks the New Tab button), or types
    // in the address bar and presses Alt+Enter. This allows for opening a new
    // Tab to quickly look up something. When this Tab is closed, the old one
    // is re-activated, not the next-adjacent.
    inherit_opener = true;
  }
  tabs::TabModel* tab_ptr = tab.get();
  tab->OnAddedToModel(this);
  InsertTabAtImpl(index, std::move(tab),
                  add_types | (inherit_opener ? ADD_INHERIT_OPENER : 0), group);
  // Reset the index, just in case insert ended up moving it on us.
  index = GetIndexOfTab(tab_ptr);

  // In the "quick look-up" case detailed above, we want to reset the opener
  // relationship on any active tab change, even to another tab in the same tree
  // of openers. A jump would be too confusing at that point.
  if (inherit_opener && ui::PageTransitionTypeIncludingQualifiersIs(
                            transition, ui::PAGE_TRANSITION_TYPED)) {
    tab_ptr->set_reset_opener_on_active_tab_change(true);
  }

  // TODO(sky): figure out why this is here and not in InsertWebContentsAt. When
  // here we seem to get failures in startup perf tests.
  // Ensure that the new WebContentsView begins at the same size as the
  // previous WebContentsView if it existed.  Otherwise, the initial WebKit
  // layout will be performed based on a width of 0 pixels, causing a
  // very long, narrow, inaccurate layout.  Because some scripts on pages (as
  // well as WebKit's anchor link location calculation) are run on the
  // initial layout and not recalculated later, we need to ensure the first
  // layout is performed with sane view dimensions even when we're opening a
  // new background tab.
  if (WebContents* old_contents = GetActiveWebContents()) {
    if ((add_types & ADD_ACTIVE) == 0) {
      tab_ptr->GetContents()->Resize(
          gfx::Rect(old_contents->GetContainerBounds().size()));
    }
  }
}

void TabStripModel::CloseSelectedTabs() {
  auto get_tabs = base::BindRepeating(
      [](const tabs::TabStripModelSelectionState* selection_model) {
        const auto& selected = selection_model->selected_tabs();
        return std::vector<tabs::TabHandle>(selected.begin(), selected.end());
      },
      &selection_model_);

  ExecuteCloseTabsCommand(std::move(get_tabs),
                          /*delete_groups=*/true);
}

void TabStripModel::SelectNextTab(TabStripUserGestureDetails detail) {
  SelectRelativeTab(TabRelativeDirection::kNext, detail);
}

void TabStripModel::SelectPreviousTab(TabStripUserGestureDetails detail) {
  SelectRelativeTab(TabRelativeDirection::kPrevious, detail);
}

void TabStripModel::SelectLastTab(TabStripUserGestureDetails detail) {
  if (!empty()) {
    ActivateTab(*rbegin(), detail);
  }
}

void TabStripModel::MoveTabNext() {
  MoveTabRelative(TabRelativeDirection::kNext);
}

void TabStripModel::MoveTabPrevious() {
  MoveTabRelative(TabRelativeDirection::kPrevious);
}

split_tabs::SplitTabData* TabStripModel::GetSplitData(
    split_tabs::SplitTabId split_id) const {
  const tabs::SplitTabCollection* split =
      contents_data_->GetSplitTabCollection(split_id);
  CHECK(split);
  return split->data();
}

std::set<split_tabs::SplitTabId> TabStripModel::ListSplits() const {
  return contents_data_->ListSplits();
}

bool TabStripModel::ContainsSplit(split_tabs::SplitTabId split_id) const {
  return contents_data_->GetSplitTabCollection(split_id);
}

void TabStripModel::UpdateSplitLayout(
    split_tabs::SplitTabId split_id,
    split_tabs::SplitTabLayout tab_layout,
    std::optional<split_tabs::SplitTabOrientationChangeSource> source) {
  ReentrancyCheck reentrancy_check(&reentrancy_guard_);

  split_tabs::SplitTabData* split_data = GetSplitData(split_id);

  if (split_data->visual_data()->split_layout() == tab_layout) {
    return;
  }

  split_tabs::SplitTabVisualData old_visual_data =
      *GetSplitData(split_id)->visual_data();

  split_data->visual_data()->set_split_layout(tab_layout);

  if (source.has_value()) {
    split_tabs::RecordSplitTabOrientationChanged(source.value());
  }

  if (auto* const user_ed = BrowserUserEducationInterface::From(
          delegate_->GetBrowserWindowInterface());
      user_ed && tab_layout == split_tabs::SplitTabLayout::kStacked) {
    user_ed->NotifyFeaturePromoFeatureUsed(
        feature_engagement::kIPHSplitViewHorizontalIndirectAccessFeature,
        FeaturePromoFeatureUsedAction::kClosePromoIfPresent);
  }

  NotifySplitTabVisualsChanged(
      split_id, old_visual_data, *split_data->visual_data(),
      SplitTabChange::SplitVisualChangeReason::kLayoutUpdated);
}

void TabStripModel::UpdateSplitRatio(split_tabs::SplitTabId split_id,
                                     double split_ratio,
                                     bool is_intermediate) {
  ReentrancyCheck reentrancy_check(&reentrancy_guard_);
  split_tabs::SplitTabData* split_data = GetSplitData(split_id);
  if (split_data->visual_data()->split_ratio() == split_ratio) {
    return;
  }

  split_tabs::SplitTabVisualData old_visual_data = *split_data->visual_data();
  split_data->visual_data()->set_split_ratio(split_ratio);

  NotifySplitTabVisualsChanged(
      split_id, old_visual_data, *split_data->visual_data(),
      SplitTabChange::SplitVisualChangeReason::kRatioUpdated, is_intermediate);
}

void TabStripModel::UpdateTabInSplit(tabs::TabHandle split_tab,
                                     tabs::TabHandle update_tab,
                                     split_tabs::SplitUpdateType update_type) {
  ReentrancyCheck reentrancy_check(&reentrancy_guard_);

  tabs::TabInterface* split_tab_ptr = split_tab.Get();
  tabs::TabInterface* update_tab_ptr = update_tab.Get();
  if (!split_tab_ptr || !update_tab_ptr ||
      static_cast<tabs::TabModel*>(split_tab_ptr)->owning_model() != this ||
      static_cast<tabs::TabModel*>(update_tab_ptr)->owning_model() != this) {
    return;
  }

  // Show the deletion dialog if the group is being deleted. In `kSwap` case the
  // group should be retained for the `update_tab` since the active tab will
  // be swapped with it into the group.
  if (update_type == split_tabs::SplitUpdateType::kReplace &&
      update_tab_ptr->GetGroup().has_value() &&
      group_model_->GetTabGroup(update_tab_ptr->GetGroup().value())
              ->tab_count() == 1) {
    std::vector<tab_groups::TabGroupId> groups_to_delete = {
        update_tab_ptr->GetGroup().value()};
    MarkTabGroupsForClosing(groups_to_delete);

    base::OnceCallback<void()> callback = base::BindOnce(
        &TabStripModel::UpdateTabInSplitImpl, base::Unretained(this), split_tab,
        update_tab, update_type);

    return delegate_->OnRemovingAllTabsFromGroups(groups_to_delete,
                                                  std::move(callback));
  }

  UpdateTabInSplitImpl(split_tab, update_tab, update_type);
}

void TabStripModel::ReverseTabsInSplit(split_tabs::SplitTabId split_id) {
  ReentrancyCheck reentrancy_check(&reentrancy_guard_);

  tabs::TabInterface* first_tab = GetSplitData(split_id)->ListTabs()[0];
  const int index_of_first_tab_in_split = GetIndexOfTab(first_tab);
  MoveTabToIndexImpl(index_of_first_tab_in_split,
                     index_of_first_tab_in_split + 1, first_tab->GetGroup(),
                     first_tab->IsPinned(), false);
}

split_tabs::SplitTabId TabStripModel::AddToNewSplit(
    std::vector<int> indices,
    split_tabs::SplitTabVisualData visual_data,
    split_tabs::SplitTabCreatedSource source) {
  ReentrancyCheck reentrancy_check(&reentrancy_guard_);

  CHECK(indices.size() == 1u || indices.size() == 2u)
      << "Invalid index count: " << indices.size();

  // If there is only one entry in `indices`, use the active index as the pivot
  // index. Otherwise, use the first index.
  if (indices.size() == 1u) {
    indices.insert(indices.begin(), active_index());
  }
  int pivot_index = indices[0];
  CHECK(pivot_index != kNoTab);
  // Check that the indices are unique.
  std::ranges::sort(indices);
  CHECK(std::ranges::adjacent_find(indices) == indices.end());

  split_tabs::RecordSplitTabCreated(source, visual_data.split_layout());

  split_tabs::SplitTabId split_id = split_tabs::SplitTabId::GenerateNew();

  AddToSplitImpl(split_id, indices, pivot_index, visual_data,
                 SplitTabChange::SplitTabAddReason::kNewSplitTabAdded, source);
  split_tabs::LogSplitViewCreatedUKM(this, split_id);

  if (auto* const user_ed = BrowserUserEducationInterface::From(
          delegate_->GetBrowserWindowInterface())) {
    if (visual_data.split_layout() == split_tabs::SplitTabLayout::kStacked) {
      user_ed->NotifyFeaturePromoFeatureUsed(
          feature_engagement::kIPHSplitViewHorizontalIndirectAccessFeature,
          FeaturePromoFeatureUsedAction::kClosePromoIfPresent);
    } else {
      user_ed->MaybeShowFeaturePromo(
          feature_engagement::kIPHSplitViewHorizontalIndirectAccessFeature);
    }
  }

  return split_id;
}

split_tabs::SplitTabId TabStripModel::AddToNewSplit(
    const std::vector<tabs::TabHandle>& tabs,
    split_tabs::SplitTabVisualData visual_data,
    split_tabs::SplitTabCreatedSource source) {
  std::vector<int> indices;
  indices.reserve(tabs.size());
  for (tabs::TabHandle tab : tabs) {
    const int index = GetIndexOfTab(tab);
    CHECK_NE(index, kNoTab);
    indices.push_back(index);
  }
  return AddToNewSplit(std::move(indices), std::move(visual_data), source);
}

void TabStripModel::RestoreSplit(split_tabs::SplitTabId split_id,
                                 const std::vector<int>& indices,
                                 split_tabs::SplitTabVisualData visual_data) {
  ReentrancyCheck reentrancy_check(&reentrancy_guard_);
  CHECK(std::ranges::is_sorted(indices));
  CHECK_EQ(indices.size(), 2u);

  // Ideally these are consecutive indices from the restore flow and the pivot
  // index does not matter. However, given there are numerous steps in restore
  // and split is the last step, the API should be resilient to potential
  // changes.
  AddToSplitImpl(split_id, indices, indices[0], visual_data,
                 SplitTabChange::SplitTabAddReason::kSplitTabRestored);

  CompleteModelUpdateTransaction();
}

tab_groups::TabGroupId TabStripModel::AddToNewGroup(
    const std::vector<int> indices) {
  ReentrancyCheck reentrancy_check(&reentrancy_guard_);
  return AddToNewGroupAndNotifyImpl(indices, /*is_ephemeral=*/false);
}

tab_groups::TabGroupId TabStripModel::AddToNewGroup(
    const std::vector<tabs::TabHandle>& tabs) {
  ReentrancyCheck reentrancy_check(&reentrancy_guard_);
  return AddToNewGroupAndNotifyImpl(GetSortedIndicesForTabs(tabs),
                                    /*is_ephemeral=*/false);
}

tab_groups::TabGroupId TabStripModel::AddToNewGroupAndNotifyImpl(
    const std::vector<int>& indices,
    bool is_ephemeral) {
  CHECK(SupportsTabGroups());

  // Ensure that the indices are nonempty, sorted, and unique.
  CHECK_GT(indices.size(), 0u);
  CHECK(std::ranges::is_sorted(indices));
  CHECK(std::ranges::adjacent_find(indices) == indices.end());

  // Extensions API may call this function on indices that contain only part of
  // a split. In that case, unsplit said split tabs.
  MaybeRemoveSplitsForUpdate(indices);

  // The odds of `new_group` colliding with an existing group are astronomically
  // low. If there is a collision, a DCHECK will fail in `AddToNewGroupImpl()`,
  // in which case there is probably something wrong with
  // `tab_groups::TabGroupId::GenerateNew()`.
  const tab_groups::TabGroupId new_group =
      tab_groups::TabGroupId::GenerateNew();
  AddToNewGroupImpl(indices, new_group, is_ephemeral);
  delegate_->GroupAdded(new_group);

  if (!is_ephemeral) {
    for (TabStripModelObserver& observer : observers_) {
      observer.OnTabGroupAdded(new_group);
    }
  }

  return new_group;
}

void TabStripModel::AddToExistingGroup(const std::vector<int> indices,
                                       const tab_groups::TabGroupId group,
                                       const bool add_to_end) {
  ReentrancyCheck reentrancy_check(&reentrancy_guard_);

  CHECK(SupportsTabGroups());

  // Ensure that the indices are sorted and unique.
  CHECK(std::ranges::is_sorted(indices), base::NotFatalUntil::M162);
  CHECK(std::ranges::adjacent_find(indices) == indices.end(),
        base::NotFatalUntil::M162);
  CHECK(ContainsIndex(*(indices.begin())));
  CHECK(ContainsIndex(*(indices.rbegin())));

  // Extensions API may call this function on indices that contain only part of
  // a split. In that case, unsplit said split tabs.
  MaybeRemoveSplitsForUpdate(indices);

  AddToExistingGroupImpl(indices, group, add_to_end);
}

void TabStripModel::AddToExistingGroup(const std::vector<tabs::TabHandle>& tabs,
                                       const tab_groups::TabGroupId group,
                                       const bool add_to_end) {
  std::vector<int> indices = GetSortedIndicesForTabs(tabs);
  if (indices.empty()) {
    return;
  }
  AddToExistingGroup(std::move(indices), group, add_to_end);
}

void TabStripModel::AddToGroupForRestore(const std::vector<int>& indices,
                                         const tab_groups::TabGroupId& group) {
  ReentrancyCheck reentrancy_check(&reentrancy_guard_);

  CHECK(group_model_, base::NotFatalUntil::M162);
  if (!group_model_) {
    return;
  }

  const bool group_exists = group_model_->ContainsTabGroup(group);
  if (group_exists) {
    AddToExistingGroupImpl(indices, group);
  } else {
    AddToNewGroupImpl(indices, group);
  }
}

void TabStripModel::RemoveFromGroup(const std::vector<int>& indices) {
  ReentrancyCheck reentrancy_check(&reentrancy_guard_);

  RemoveFromGroupImpl(indices);
}

void TabStripModel::RemoveFromGroup(const std::vector<tabs::TabHandle>& tabs) {
  RemoveFromGroup(GetSortedIndicesForTabs(tabs));
}

void TabStripModel::RemoveFromGroupImpl(const std::vector<int>& indices) {
  if (!group_model_) {
    return;
  }

  // Tab groups sync may call this function on indices that contain only part of
  // a split. In that case, unsplit those split tabs.
  MaybeRemoveSplitsForUpdate(indices);
  MaybeExitFocusModeForUpdate(indices);

  std::map<tab_groups::TabGroupId, std::vector<int>> indices_per_tab_group;

  for (int index : indices) {
    std::optional<tab_groups::TabGroupId> old_group = GetTabGroupForTab(index);
    if (old_group.has_value()) {
      indices_per_tab_group[old_group.value()].push_back(index);
    }
  }

  for (const auto& [immutable_group_id, immutable_group_indices] :
       indices_per_tab_group) {
    auto group_indices = immutable_group_indices;
    const TabGroup* group = group_model_->GetTabGroup(immutable_group_id);
    CHECK(group);
    tabs::TabInterface* first_tab_in_group = group->GetFirstTab();
    CHECK(first_tab_in_group);
    int first_tab_index = GetIndexOfTab(first_tab_in_group);

    tabs::TabInterface* last_tab_in_group = group->GetLastTab();
    int last_tab_index = GetIndexOfTab(last_tab_in_group);

    // TabGroupTabCollection::SeparateTabsByVisualPosition uses recursive
    // indices with respect to the group. Transpose the input by subtracting the
    // index of the first tab, and do the reverse on the output.
    std::transform(
        group_indices.begin(), group_indices.end(), group_indices.begin(),
        [first_tab_index](int index) { return index - first_tab_index; });
    auto [left_of_group, right_of_group] =
        contents_data_->GetTabGroupCollection(immutable_group_id)
            ->SeparateTabsByVisualPosition(group_indices);
    for (auto partition : {&left_of_group, &right_of_group}) {
      std::transform(
          partition->begin(), partition->end(), partition->begin(),
          [first_tab_index](int index) { return index + first_tab_index; });
    }

    MoveTabsAndSetPropertiesImpl(left_of_group, first_tab_index, std::nullopt,
                                 false);
    MoveTabsAndSetPropertiesImpl(right_of_group, last_tab_index + 1,
                                 std::nullopt, false);
  }
}

void TabStripModel::RemoveSplit(split_tabs::SplitTabId split_id) {
  ReentrancyCheck reentrancy_check(&reentrancy_guard_);

  NotifyInactiveSplitTabWillBecomeHidden(split_id);
  RemoveSplitImpl(split_id,
                  SplitTabChange::SplitTabRemoveReason::kSplitTabRemoved);

  CompleteModelUpdateTransaction();
}

bool TabStripModel::IsEphemeralTabGroup(
    const tab_groups::TabGroupId& group_id) const {
  return (group_model_ && group_model_->ContainsTabGroup(group_id))
             ? group_model_->GetTabGroup(group_id)->is_ephemeral()
             : false;
}

void TabStripModel::PromoteEphemeralTabGroup(
    const tab_groups::TabGroupId& group_id) {
  ReentrancyCheck reentrancy_check(&reentrancy_guard_);

  if (!group_model_ || !group_model_->ContainsTabGroup(group_id)) {
    return;
  }

  TabGroup* tab_group = group_model_->GetTabGroup(group_id);
  if (!tab_group->is_ephemeral()) {
    return;
  }

  tab_group->SetIsEphemeral(false);
  OnFocusCujGroupPromoted(group_id);

  // Ephemeral groups skip OnTabGroupAdded() at creation, so observers that
  // save or persist groups have never seen this one. Send it now, otherwise
  // the promotion is purely visual and the group is never saved or persisted.
  for (TabStripModelObserver& observer : observers_) {
    observer.OnTabGroupAdded(group_id);
  }
  for (TabStripModelObserver& observer : observers_) {
    observer.OnTabGroupPromoted(group_id);
  }
}

// Returns the ID of the group that is focused. If no group is focused,
// returns nullopt.
std::optional<tab_groups::TabGroupId> TabStripModel::GetFocusedGroup() const {
  if (!base::FeatureList::IsEnabled(features::kTabGroupsFocusing)) {
    return std::nullopt;
  }
  return selection_model_.focused_group();
}

void TabStripModel::EnterFocusMode(
    const tab_groups::TabGroupId& group,
    std::optional<TabGroupFocusEntryPoint> entry_point) {
  ReentrancyCheck reentrancy_check(&reentrancy_guard_);
  EnterFocusModeImpl(group, entry_point);
}

void TabStripModel::EnterFocusModeImpl(
    const tab_groups::TabGroupId& group,
    std::optional<TabGroupFocusEntryPoint> entry_point) {
  CHECK(base::FeatureList::IsEnabled(features::kTabGroupsFocusing));

  CHECK(group_model_);
  CHECK(group_model_->ContainsTabGroup(group));
  // An ephemeral group that is being kept alive for its exit may not be
  // re-focused; it only exists to be removed.
  CHECK(locked_ephemeral_group_ != group);

  if (selection_model_.focused_group() == group) {
    return;
  }

  TabGroup* const tab_group = group_model_->GetTabGroup(group);
  CHECK(tab_group->tab_count() > 0);
  if (entry_point.has_value()) {
    CHECK_EQ(IsGroupFocusEntryPoint(*entry_point), !tab_group->is_ephemeral());
    base::UmaHistogramEnumeration("TabGroups.Focus.EntryPoint", *entry_point);
  }

  std::optional<tab_groups::TabGroupId> old_focused_group =
      selection_model_.focused_group();

  {
    tabs::TabStripModelSelectionState new_selection_model = selection_model_;
    new_selection_model.set_focused_group(group);

    // Copy the previous selection model, but remove tabs not part of the
    // tab_group in the list of selected tabs.
    for (tabs::TabHandle handle : selection_model_.selected_tabs()) {
      tabs::TabInterface* tab = handle.Get();
      if (!tab || tab->GetGroup() != group) {
        new_selection_model.RemoveTabFromSelection(handle);
      }
    }

    // Update the anchor if its not within the tabgroup.
    if (new_selection_model.anchor_tab() &&
        new_selection_model.anchor_tab()->GetGroup() != group) {
      new_selection_model.SetAnchorTab(nullptr);
    }

    if (!new_selection_model.active_tab() ||
        (new_selection_model.active_tab() &&
         new_selection_model.active_tab()->GetGroup() != group)) {
      tabs::TabInterface* first_in_group = tab_group->GetFirstTab();
      if (first_in_group->IsSplit()) {
        for (tabs::TabInterface* split_tab :
             GetSplitData(first_in_group->GetSplit().value())->ListTabs()) {
          new_selection_model.AddTabToSelection(split_tab);
        }
      } else {
        new_selection_model.AddTabToSelection(first_in_group);
      }
      new_selection_model.SetActiveTab(first_in_group);
    }

    if (!new_selection_model.anchor_tab()) {
      new_selection_model.SetAnchorTab(new_selection_model.active_tab());
    }

    CHECK(!new_selection_model.empty(), base::NotFatalUntil::M162);

    SetSelection(new_selection_model, TabStripModelObserver::CHANGE_REASON_NONE,
                 /*triggered_by_other_operation=*/false);
    NotifyTabGroupFocusChanged(old_focused_group);

    if (auto* const announcer = TabStripFocusAnnouncer::From(
            delegate_->GetBrowserWindowInterface())) {
      announcer->AnnounceFocusEntered(*tab_group);
    }

    // Ephemeral tab groups do not trigger a browser theme change upon entering
    // focus mode, so we manually update the visual data here to ensure
    // correctness.
    if (tab_group->is_ephemeral()) {
      tab_group->SetVisualData(*tab_group->visual_data(),
                               tab_group->IsCustomized());
    }

    MaybeRemoveEphemeralGroup(old_focused_group);
    StartOrContinueFocusCujSession(entry_point);
  }
}

tab_groups::TabGroupId TabStripModel::EnterFocusMode(
    const std::vector<int>& indices,
    std::optional<TabGroupFocusEntryPoint> entry_point) {
  CHECK(base::FeatureList::IsEnabled(features::kTabGroupsFocusing));
  ReentrancyCheck reentrancy_check(&reentrancy_guard_);
  const tab_groups::TabGroupId group =
      AddToNewGroupAndNotifyImpl(indices, /*is_ephemeral=*/true);
  EnterFocusModeImpl(group, entry_point);
  return group;
}

tab_groups::TabGroupId TabStripModel::EnterFocusMode(
    const std::vector<tabs::TabHandle>& tabs,
    std::optional<TabGroupFocusEntryPoint> entry_point) {
  return EnterFocusMode(GetSortedIndicesForTabs(tabs), entry_point);
}

void TabStripModel::ExitFocusMode(
    std::optional<TabGroupFocusExitReason> reason) {
  ReentrancyCheck reentrancy_check(&reentrancy_guard_);
  ExitFocusModeImpl(reason);
}

void TabStripModel::ExitFocusModeImpl(
    std::optional<TabGroupFocusExitReason> reason) {
  std::optional<tab_groups::TabGroupId> old_focused_group = GetFocusedGroup();
  if (!old_focused_group.has_value()) {
    return;
  }

  if (reason.has_value()) {
    base::UmaHistogramEnumeration("TabGroups.Focus.ExitReason", *reason);
  }

  const bool is_ephemeral = IsEphemeralTabGroup(old_focused_group.value());
  {
    // Observers may take the ephemeral group's removal lock during this
    // notification, except when the exit is part of a structural mutation
    // whose caller needs the group removed before it continues.
    base::AutoReset<std::optional<tab_groups::TabGroupId>> lockable(
        &lockable_ephemeral_group_,
        is_ephemeral && !closing_all_ && CanLockEphemeralGroupOnExit(reason)
            ? old_focused_group
            : std::nullopt);
    selection_model_.set_focused_group(std::nullopt);
    NotifyTabGroupFocusChanged(old_focused_group);
  }

  BrowserWindowInterface* const browser =
      delegate_->GetBrowserWindowInterface();
  const TabGroup* const old_group =
      group_model_->GetTabGroup(old_focused_group.value());
  bool toast_shown = false;
  if (ShouldShowFocusExitToast(reason)) {
    if (ToastController* const toast_controller =
            ToastController::From(browser)) {
      ToastParams params(ToastId::kTabGroupFocusExited);
      if (is_ephemeral) {
        params.body_string_override = l10n_util::GetPluralStringFUTF16(
            IDS_NON_GROUP_FOCUS_EXITED_TOAST_BODY, old_group->tab_count());
      }
      toast_shown = toast_controller->MaybeShowToast(std::move(params));
    }
  }

  if (auto* const announcer = TabStripFocusAnnouncer::From(browser)) {
    // Skip when the exit toast already alerts screen readers or on teardown.
    if (toast_shown || closing_all_) {
      announcer->CancelPendingAnnouncement();
    } else {
      announcer->AnnounceFocusExited(*old_group);
    }
  }

  MaybeRemoveEphemeralGroup(old_focused_group);
  FinishFocusCujSession(reason);
}

base::ScopedClosureRunner TabStripModel::TakeEphemeralGroupRemovalLock(
    const tab_groups::TabGroupId& group_id) {
  CHECK(!locked_ephemeral_group_.has_value());
  if (lockable_ephemeral_group_ != group_id) {
    return base::ScopedClosureRunner();
  }
  locked_ephemeral_group_ = group_id;
  return base::ScopedClosureRunner(
      base::BindOnce(&TabStripModel::ReleaseEphemeralGroupRemovalLock,
                     weak_factory_.GetWeakPtr(), group_id));
}

bool TabStripModel::IsEphemeralGroupRemovalLocked(
    const tab_groups::TabGroupId& group_id) const {
  return locked_ephemeral_group_ == group_id;
}

void TabStripModel::ReleaseEphemeralGroupRemovalLock(
    const tab_groups::TabGroupId& group_id) {
  CHECK(locked_ephemeral_group_ == group_id);
  locked_ephemeral_group_.reset();
  // Released during the `OnTabGroupFocusChanged()` notification; let
  // `ExitFocusMode()` remove the group once the notification returns.
  if (lockable_ephemeral_group_ == group_id) {
    return;
  }
  MaybeRemoveEphemeralGroup(group_id);
}

void TabStripModel::MaybeRemoveEphemeralGroup(
    std::optional<tab_groups::TabGroupId> group_id) {
  if (closing_all_ || !group_id.has_value() ||
      locked_ephemeral_group_ == *group_id || GetFocusedGroup() == *group_id ||
      !IsEphemeralTabGroup(*group_id)) {
    return;
  }
  if (const gfx::Range tabs = group_model_->GetTabGroup(*group_id)->ListTabs();
      !tabs.is_empty()) {
    RemoveFromGroupImpl(tabs.ToIntVector());
  }
}

void TabStripModel::RotateFocusedGroup(bool forward) {
  CHECK(base::FeatureList::IsEnabled(features::kTabGroupsFocusing));
  ReentrancyCheck reentrancy_check(&reentrancy_guard_);
  if (!group_model_) {
    return;
  }

  std::optional<tab_groups::TabGroupId> current_focused_group =
      GetFocusedGroup();
  if (!current_focused_group.has_value() ||
      IsEphemeralTabGroup(current_focused_group.value())) {
    return;
  }

  std::vector<tab_groups::TabGroupId> groups_in_order =
      group_model_->ListTabGroups();
  if (groups_in_order.size() <= 1) {
    return;
  }

  std::ranges::sort(groups_in_order, {}, [&](const tab_groups::TabGroupId& id) {
    return group_model_->GetTabGroup(id)->ListTabs().start();
  });

  auto it = std::ranges::find(groups_in_order, *current_focused_group);
  if (it == groups_in_order.end()) {
    return;
  }

  if (forward) {
    auto next_it = std::next(it);
    EnterFocusModeImpl(
        next_it != groups_in_order.end() ? *next_it : groups_in_order.front());
  } else {
    EnterFocusModeImpl(it != groups_in_order.begin() ? *std::prev(it)
                                                     : groups_in_order.back());
  }
}

bool TabStripModel::IsReadLaterSupportedForAny(
    const std::vector<tabs::TabHandle>& tabs) const {
  if (!delegate_->SupportsReadLater()) {
    return false;
  }

  ReadingListModel* model =
      ReadingListModelFactory::GetForBrowserContext(profile_);
  if (!model || !model->loaded()) {
    return false;
  }
  for (tabs::TabHandle tab_handle : tabs) {
    tabs::TabInterface* tab = tab_handle.Get();
    if (tab && static_cast<tabs::TabModel*>(tab)->owning_model() == this &&
        tab->GetContents() &&
        model->IsUrlSupported(chrome::GetURLToBookmark(tab->GetContents()))) {
      return true;
    }
  }
  return false;
}

void TabStripModel::AddToReadLater(const std::vector<tabs::TabHandle>& tabs) {
  ReentrancyCheck reentrancy_check(&reentrancy_guard_);

  AddToReadLaterImpl(tabs);
}

void TabStripModel::OpenTabGroupEditor(const tab_groups::TabGroupId& group) {
  TabGroupChange change(this, group, TabGroupChange::kEditorOpened);
  for (auto& observer : observers_) {
    observer.OnTabGroupChanged(change);
  }
}

void TabStripModel::ChangeTabGroupVisuals(
    const tab_groups::TabGroupId& group_id,
    tab_groups::TabGroupVisualData visual_data,
    bool is_customized) {
  TabGroup* tab_group = group_model_->GetTabGroup(group_id);

  // Copy the current visuals before they are overwritten below.
  TabGroupChange::VisualsChange visuals;
  visuals.old_visuals = *tab_group->visual_data();
  visuals.new_visuals = visual_data;

  tab_group->SetVisualData(visual_data, is_customized);
  NotifyTabGroupVisualsChanged(group_id, visuals);
}

void TabStripModel::NotifyTabGroupFocusChanged(
    const std::optional<tab_groups::TabGroupId>& old_focused_group) {
  const std::optional<tab_groups::TabGroupId> new_focused_group =
      selection_model_.focused_group();
  if (old_focused_group != new_focused_group) {
    LogTabGroupFocusMetrics(old_focused_group, new_focused_group);

    for (auto& observer : observers_) {
      observer.OnTabGroupFocusChanged(new_focused_group, old_focused_group);
    }
  }
}

void TabStripModel::LogTabGroupFocusMetrics(
    const std::optional<tab_groups::TabGroupId>& old_focused_group,
    const std::optional<tab_groups::TabGroupId>& new_focused_group) {
  if (old_focused_group.has_value()) {
    if (focus_mode_session_start_time_.has_value()) {
      base::UmaHistogramLongTimes(
          "TabGroups.Focus.SessionDuration",
          base::TimeTicks::Now() - *focus_mode_session_start_time_);
      focus_mode_session_start_time_.reset();
    }

    base::UmaHistogramBoolean(
        "TabGroups.Focus.PinnedTabExistedInSession",
        had_pinned_tabs_in_focus_session_ || IndexOfFirstNonPinnedTab() > 0);
    base::UmaHistogramCounts100(
        "TabGroups.Focus.PinnedTabActivationsPerSession",
        focus_mode_pinned_tab_activations_);
    base::UmaHistogramBoolean("TabGroups.Focus.PinnedTabActivatedInSession",
                              focus_mode_pinned_tab_activations_ > 0);

    focus_mode_pinned_tab_activations_ = 0;
    had_pinned_tabs_in_focus_session_ = false;
  }

  if (new_focused_group.has_value()) {
    focus_mode_session_start_time_ = base::TimeTicks::Now();
    focus_mode_pinned_tab_activations_ = 0;
    const int pinned_tabs_count = IndexOfFirstNonPinnedTab();
    had_pinned_tabs_in_focus_session_ = (pinned_tabs_count > 0);
    base::UmaHistogramCounts100("TabGroups.Focus.PinnedTabCountOnEntry",
                                pinned_tabs_count);
  }
}

void TabStripModel::StartOrContinueFocusCujSession(
    std::optional<TabGroupFocusEntryPoint> entry_point) {
  if (!profile_ || !profile_->IsRegularProfile() || closing_all_ || empty()) {
    AbortFocusCujSession();
    return;
  }

  if (focus_cuj_session_.has_value()) {
    if (!focus_cuj_session_->is_persistent_group_session()) {
      // Switching directly from an unpromoted ephemeral selection into a
      // persistent group destroys the ephemeral selection; finalize the
      // Non-Group session before starting a new session for `entry_point`.
      FinishFocusCujSession(TabGroupFocusExitReason::kActiveTabGroupOperation);
    } else if (entry_point.has_value() &&
               !IsGroupFocusEntryPoint(*entry_point)) {
      // Never absorb an ephemeral entry into an active persistent-group
      // session; finalize the persistent session first.
      FinishFocusCujSession(TabGroupFocusExitReason::kActiveTabGroupOperation);
    } else {
      ++focus_cuj_session_->group_switches;
      return;
    }
  }

  if (!entry_point.has_value()) {
    return;
  }

  focus_cuj_session_ = FocusCujSession{
      .is_group_session = IsGroupFocusEntryPoint(*entry_point),
      .start_time = base::TimeTicks::Now(),
  };
  NotifyFocusCujEvent(delegate_->GetBrowserWindowInterface(),
                      GetFocusCujEntryEvent(*entry_point));
}

void TabStripModel::FinishFocusCujSession(
    std::optional<TabGroupFocusExitReason> reason) {
  if (!focus_cuj_session_.has_value()) {
    return;
  }

  const FocusCujSession session =
      *std::exchange(focus_cuj_session_, std::nullopt);
  if (session.is_persistent_group_session()) {
    base::UmaHistogramCounts100(
        "TabGroups.Focus.GroupSwitchesPerContinuousSession",
        session.group_switches);
  }
  if (!session.is_group_session) {
    base::UmaHistogramBoolean("TabGroups.Focus.NonGroupPromotedInSession",
                              session.promoted);
  }
  if (!closing_all_ && !empty()) {
    NotifyFocusCujEvent(delegate_->GetBrowserWindowInterface(),
                        GetFocusCujExitEvent(reason, base::TimeTicks::Now() -
                                                         session.start_time));
  }
}

void TabStripModel::AbortFocusCujSession() {
  focus_cuj_session_.reset();
}

void TabStripModel::OnFocusCujGroupPromoted(
    const tab_groups::TabGroupId& group_id) {
  if (focus_cuj_session_.has_value() && !focus_cuj_session_->is_group_session &&
      GetFocusedGroup() == group_id) {
    focus_cuj_session_->promoted = true;
  }
}

void TabStripModel::NotifyTabGroupVisualsChanged(
    const tab_groups::TabGroupId& group_id,
    TabGroupChange::VisualsChange visuals) {
  // Notify the controller of the visual change
  TabGroupChange change(this, group_id, visuals);
  for (auto& observer : observers_) {
    observer.OnTabGroupChanged(change);
  }
}

void TabStripModel::NotifyTabGroupMoved(const tab_groups::TabGroupId& group) {
  TabGroupChange change(this, group, TabGroupChange::kMoved);
  for (auto& observer : observers_) {
    observer.OnTabGroupChanged(change);
  }
}

void TabStripModel::NotifyTabGroupCreated(const tab_groups::TabGroupId& group) {
  TabGroupChange change(
      this, group,
      TabGroupChange::CreateChange(
          TabGroupChange::TabGroupCreationReason::kNewGroupCreated, nullptr));
  for (auto& observer : observers_) {
    observer.OnTabGroupChanged(change);
  }
}

void TabStripModel::NotifyTabGroupClosed(const tab_groups::TabGroupId& group) {
  TabGroupChange change(
      this, group,
      TabGroupChange::CloseChange(
          TabGroupChange::TabGroupClosureReason::kGroupClosed));
  for (auto& observer : observers_) {
    observer.OnTabGroupChanged(change);
  }
}

void TabStripModel::NotifyTabGroupDetached(
    tabs::TabGroupTabCollection* group_collection,
    std::map<split_tabs::SplitTabId, std::vector<tabs::TabHandle>>
        splits_in_group) {
  TabGroupChange change(
      this, group_collection->GetTabGroupId(),
      TabGroupChange::CloseChange(
          TabGroupChange::TabGroupClosureReason::kDetachedToAnotherTabstrip));
  for (auto& observer : observers_) {
    observer.OnTabGroupChanged(change);
  }

  group_model_->RemoveTabGroup(group_collection->GetTabGroupId(),
                               base::PassKey<TabStripModel>());

  for (auto const& [split_id, tab_handles] : splits_in_group) {
    NotifySplitTabRemoved(
        split_id, tab_handles,
        SplitTabChange::SplitTabRemoveReason::kDetachedToAnotherTabstrip);
  }
}

void TabStripModel::NotifyTabGroupAttached(
    tabs::TabGroupTabCollection* group_collection) {
  TabGroupChange change(
      this, group_collection->GetTabGroupId(),
      TabGroupChange::CreateChange(
          TabGroupChange::TabGroupCreationReason::kInsertedFromAnotherTabstrip,
          group_collection));
  for (auto& observer : observers_) {
    observer.OnTabGroupChanged(change);
  }

  std::set<split_tabs::SplitTabId> splits_in_group;
  for (tabs::TabInterface* tab : *group_collection) {
    if (tab->IsSplit()) {
      splits_in_group.insert(tab->GetSplit().value());
    }
  }

  for (const split_tabs::SplitTabId& split_id : splits_in_group) {
    NotifySplitTabCreated(
        split_id, GetTabHandlesInSplit(split_id),
        SplitTabChange::SplitTabAddReason::kInsertedFromAnotherTabstrip,
        *GetSplitData(split_id)->visual_data());
  }
}

void TabStripModel::NotifyTabGroupedStateChanged(
    std::optional<tab_groups::TabGroupId> old_group,
    std::optional<tab_groups::TabGroupId> new_group,
    tabs::TabHandle tab) {
  for (auto& observer : observers_) {
    observer.TabGroupedStateChanged(this, old_group, new_group, tab);
  }
}

void TabStripModel::NotifySplitTabCreated(
    split_tabs::SplitTabId split_id,
    const std::vector<tabs::TabHandle>& tab_handles,
    SplitTabChange::SplitTabAddReason reason,
    const split_tabs::SplitTabVisualData& visual_data,
    std::optional<split_tabs::SplitTabCreatedSource> source) {
  SplitTabChange change(
      this, split_id,
      SplitTabChange::AddedChange(tab_handles, reason, visual_data, source));

  for (auto& observer : observers_) {
    observer.OnSplitTabChanged(change);
  }
}

void TabStripModel::NotifySplitTabVisualsChanged(
    split_tabs::SplitTabId split_id,
    const split_tabs::SplitTabVisualData& old_visual_data,
    const split_tabs::SplitTabVisualData& new_visual_data,
    const SplitTabChange::SplitVisualChangeReason reason,
    bool is_intermediate) {
  SplitTabChange change(
      this, split_id,
      SplitTabChange::VisualsChange(old_visual_data, new_visual_data, reason,
                                    is_intermediate));

  for (auto& observer : observers_) {
    observer.OnSplitTabChanged(change);
  }
}

void TabStripModel::NotifySplitTabContentsUpdated(
    split_tabs::SplitTabId split_id,
    const std::vector<tabs::TabHandle>& prev_tabs,
    const std::vector<tabs::TabHandle>& new_tabs) {
  SplitTabChange change(this, split_id,
                        SplitTabChange::ContentsChange(prev_tabs, new_tabs));

  for (auto& observer : observers_) {
    observer.OnSplitTabChanged(change);
  }
}

void TabStripModel::NotifySplitTabRemoved(
    split_tabs::SplitTabId split_id,
    const std::vector<tabs::TabHandle>& tab_handles,
    SplitTabChange::SplitTabRemoveReason reason) {
  SplitTabChange change(this, split_id,
                        SplitTabChange::RemovedChange(tab_handles, reason));

  for (auto& observer : observers_) {
    observer.OnSplitTabChanged(change);
  }
}

void TabStripModel::NotifySplitTabDetached(
    tabs::SplitTabCollection* split_collection,
    std::vector<tabs::TabHandle> tabs_in_split,
    std::optional<tab_groups::TabGroupId> previous_group_state) {
  // Send possible group notification of removal of grouped tabs.
  if (group_model_ && previous_group_state) {
    for (tabs::TabHandle tab_handle : tabs_in_split) {
      if (tabs::TabInterface* tab = tab_handle.Get()) {
        TabGroupStateChanged(tab, previous_group_state, std::nullopt);
      }
    }
  }

  // Send split tab notification of removal.
  NotifySplitTabRemoved(
      split_collection->GetSplitTabId(), tabs_in_split,
      SplitTabChange::SplitTabRemoveReason::kDetachedToAnotherTabstrip);
}

void TabStripModel::NotifySplitTabAttached(
    tabs::SplitTabCollection* split_collection) {
  std::optional<tab_groups::TabGroupId> group_id =
      split_collection->GetTabAtIndexRecursive(0)->GetGroup();
  const split_tabs::SplitTabId& split_id = split_collection->GetSplitTabId();
  std::vector<tabs::TabHandle> tabs_in_split = GetTabHandlesInSplit(split_id);

  if (group_model_ && group_id.has_value()) {
    for (tabs::TabHandle tab_handle : tabs_in_split) {
      if (tabs::TabInterface* tab = tab_handle.Get()) {
        TabGroupStateChanged(tab, std::nullopt, group_id);
      }
    }
  }

  // Send split attach notification
  NotifySplitTabCreated(
      split_id, tabs_in_split,
      SplitTabChange::SplitTabAddReason::kInsertedFromAnotherTabstrip,
      *GetSplitData(split_id)->visual_data());
}

TabStripModel::TabIterator TabStripModel::begin() const {
  return contents_data_->begin();
}

TabStripModel::TabIterator TabStripModel::end() const {
  return contents_data_->end();
}

TabStripModel::reverse_iterator TabStripModel::rbegin() const {
  return contents_data_->rbegin();
}

TabStripModel::reverse_iterator TabStripModel::rend() const {
  return contents_data_->rend();
}

TabStripModel::TabIterator TabStripModel::at(tabs::TabInterface* tab) const {
  CHECK(tab);
  CHECK_NE(GetIndexOfTab(tab), kNoTab);
  return TabIterator(tab);
}

const tabs::TabCollection* TabStripModel::Root() const {
  return contents_data_.get();
}

std::optional<const tab_groups::TabGroupId> TabStripModel::FindGroupIdFor(
    const tabs::TabCollection::Handle& collection_handle,
    base::PassKey<tabs_api::TabStripModelAdapterImpl>) const {
  return FindGroupIdFor(collection_handle);
}

tabs::TabCollectionHandle TabStripModel::GetPinnedTabsCollectionHandle(
    base::PassKey<tabs_api::TabStripModelAdapterImpl>) const {
  return contents_data_->pinned_collection()->GetHandle();
}

tabs::TabCollectionHandle TabStripModel::GetUnpinnedTabsCollectionHandle(
    base::PassKey<tabs_api::TabStripModelAdapterImpl>) const {
  return contents_data_->unpinned_collection()->GetHandle();
}

std::optional<split_tabs::SplitTabId> TabStripModel::MoveBreaksSplitContiguity(
    int start_index,
    int length,
    int final_index,
    base::PassKey<tabs_api::TabStripModelAdapterImpl>) const {
  return MoveBreaksSplitContiguity(start_index, length, final_index);
}

int TabStripModel::MoveTabWithProperties(
    int index,
    int to_position,
    bool select_after_move,
    std::optional<tab_groups::TabGroupId> group,
    bool pinned,
    base::PassKey<tabs_api::TabStripModelAdapterImpl>) {
  ReentrancyCheck reentrancy_check(&reentrancy_guard_);
  CHECK(ContainsIndex(index));

  const bool was_pinned = IsTabPinned(index);
  const int remaining_pinned =
      IndexOfFirstNonPinnedTab() - (was_pinned ? 1 : 0);
  const int min_index = pinned ? 0 : remaining_pinned;
  const int max_index = pinned ? remaining_pinned : count() - 1;
  to_position = std::clamp(to_position, min_index, max_index);

  if (pinned && selection_model_.focused_group().has_value()) {
    had_pinned_tabs_in_focus_session_ = true;
  }

  MoveTabToIndexImpl(index, to_position, group, pinned, select_after_move);
  return to_position;
}

// Context menu functions.
bool TabStripModel::IsContextMenuCommandEnabled(
    tabs::TabHandle context_tab,
    ContextMenuCommand command_id) const {
  tabs::TabInterface* context_tab_ptr = context_tab.Get();
  if (!context_tab_ptr ||
      static_cast<tabs::TabModel*>(context_tab_ptr)->owning_model() != this) {
    return false;
  }

  switch (command_id) {
    case CommandNewTabToRight:
    case CommandCloseTab:
      return true;

    case CommandReload:
      return delegate_->CanReload();

    case CommandCloseOtherTabs:
    case CommandCloseTabsToRight: {
      return HasTabsClosedByCommand(context_tab, command_id);
    }
    case CommandDuplicate: {
      std::vector<tabs::TabHandle> tabs = GetTabsForCommand(context_tab);
      for (tabs::TabHandle tab : tabs) {
        const int index = GetIndexOfTab(tab.Get());
        if (index != kNoTab && delegate()->CanDuplicateContentsAt(index)) {
          return true;
        }
      }
      return false;
    }

    case CommandToggleSiteMuted: {
      std::vector<tabs::TabHandle> tabs = GetTabsForCommand(context_tab);
      for (tabs::TabHandle tab : tabs) {
        tabs::TabInterface* tab_ptr = tab.Get();
        if (tab_ptr && tab_ptr->GetContents() &&
            !tab_ptr->GetContents()->GetLastCommittedURL().is_empty()) {
          return true;
        }
      }
      return false;
    }

    case CommandTogglePinned:
      return true;

    case CommandToggleGrouped:
      return SupportsTabGroups();

    case CommandSendTabToSelf:
      return true;

    case CommandAddToReadLater:
      return true;

    case CommandAddToNewGroup:
    case CommandAddToNewGroupFromMenuItem:
    case CommandAddToExistingGroup:
      return SupportsTabGroups();

    case CommandAddToSplit:
    case CommandSwapWithActiveSplit:
    case CommandArrangeSplit:
      return true;

    case CommandRemoveFromGroup:
      return SupportsTabGroups();

    case CommandToggleFocusGroup: {
      if (!SupportsTabGroups() ||
          !base::FeatureList::IsEnabled(features::kTabGroupsFocusing)) {
        return false;
      }

      std::vector<tabs::TabHandle> tabs = GetTabsForCommand(context_tab);
      if (tabs.empty()) {
        return false;
      }

      for (tabs::TabHandle tab : tabs) {
        tabs::TabInterface* tab_ptr = tab.Get();
        if (!tab_ptr ||
            static_cast<tabs::TabModel*>(tab_ptr)->owning_model() != this ||
            tab_ptr->IsPinned()) {
          return false;
        }
      }

      if (GetCommonGroupForTabs(tabs).has_value()) {
        return true;
      }

      return base::FeatureList::IsEnabled(features::kNonGroupFocus) &&
             AreAllUngrouped(tabs);
    }

    case CommandMoveToExistingWindow:
      return true;

    case CommandMoveTabsToNewWindow: {
      std::vector<tabs::TabHandle> tabs = GetTabsForCommand(context_tab);
      const bool would_leave_strip_empty =
          static_cast<int>(tabs.size()) == count();
      return !would_leave_strip_empty &&
             delegate()->CanMoveTabsToWindow(GetSortedIndicesForTabs(tabs));
    }

    case CommandGlicShare:
      return true;
    case CommandGlicCreateNewChat:
    case CommandGlicSwitchToRecentConversation:
      return true;
    case CommandGlicUnshare:
      return true;

    case CommandAiModeShare:
    case CommandAiModeCreateNewThread: {
      if (!contextual_tasks::
              IsContextualTasksSidePanelRearchitectureEnabled() ||
          !contextual_tasks::CanShareTabContext(profile())) {
        return false;
      }
      const std::vector<tabs::TabHandle> tabs = GetTabsForCommand(context_tab);
      return std::ranges::any_of(tabs, [](tabs::TabHandle tab) {
        tabs::TabInterface* tab_ptr = tab.Get();
        content::WebContents* contents =
            tab_ptr ? tab_ptr->GetContents() : nullptr;
        return contents && contextual_tasks::IsUrlValidForContextSharing(
                               contents->GetLastCommittedURL());
      });
    }

    case CommandAiModeUnshare: {
      if (!contextual_tasks::
              IsContextualTasksSidePanelRearchitectureEnabled() ||
          !contextual_tasks::CanShareTabContext(profile())) {
        return false;
      }
      const std::vector<tabs::TabHandle> tabs = GetTabsForCommand(context_tab);
      return std::ranges::any_of(tabs, [](tabs::TabHandle tab) {
        tabs::TabInterface* tab_ptr = tab.Get();
        const auto* alert_controller =
            tab_ptr ? tabs::TabAlertController::From(tab_ptr) : nullptr;
        return alert_controller &&
               alert_controller->IsAlertActive(tabs::TabAlert::kAiModeSharing);
      });
    }

    case CommandCopyLinks: {
      if (!base::FeatureList::IsEnabled(features::kTabCopyLinks)) {
        return false;
      }
      std::vector<tabs::TabHandle> tabs = GetTabsForCommand(context_tab);
      for (tabs::TabHandle tab : tabs) {
        tabs::TabInterface* tab_ptr = tab.Get();
        if (tab_ptr && tab_ptr->GetContents() &&
            !tabs::GetURLForTabCopy(tab_ptr->GetContents()).is_empty()) {
          return true;
        }
      }
      return false;
    }

    case CommandCopyURL:
      CHECK(delegate()->IsForWebApp(), base::NotFatalUntil::M162);
      return true;

    case CommandGoBack:
      CHECK(delegate()->IsForWebApp(), base::NotFatalUntil::M162);
      return delegate()->CanGoBack(context_tab_ptr->GetContents());

    case CommandCloseAllTabs:
      CHECK(delegate()->IsForWebApp(), base::NotFatalUntil::M162);
      CHECK(web_app::HasPinnedHomeTab(this), base::NotFatalUntil::M162);
      return true;

    case CommandToggleVertical:
      return true;
  }
  SCOPED_CRASH_KEY_NUMBER("TabStripModel", "command_id", command_id);
  NOTREACHED() << "Unsupported command: " << command_id;
}

bool TabStripModel::IsContextMenuCommandEnabled(
    tabs::TabInterface* context_tab,
    ContextMenuCommand command_id) const {
  return IsContextMenuCommandEnabled(
      context_tab ? context_tab->GetHandle() : tabs::TabHandle::Null(),
      command_id);
}

void TabStripModel::ExecuteContextMenuCommand(tabs::TabInterface* context_tab,
                                              ContextMenuCommand command_id) {
  ExecuteContextMenuCommand(
      context_tab ? context_tab->GetHandle() : tabs::TabHandle::Null(),
      command_id);
}

void TabStripModel::ExecuteContextMenuCommand(tabs::TabHandle context_tab,
                                              ContextMenuCommand command_id) {
  // The tab strip may have been modified while the context menu was open,
  // including closing `context_tab`.
  tabs::TabInterface* context_tab_ptr = context_tab.Get();
  if (!context_tab_ptr ||
      static_cast<tabs::TabModel*>(context_tab_ptr)->owning_model() != this) {
    return;
  }
  if (ShouldActivateWindowForContextMenuCommand(command_id)) {
    MaybeActivateBrowserWindow(delegate());
  }
  switch (command_id) {
    case CommandNewTabToRight: {
      base::UmaHistogramCounts1000(
          "Tab.ContextMenu.NewTabToRight.SelectedTabsCount",
          selection_model_.size());
      base::RecordAction(UserMetricsAction("TabContextMenu_NewTab"));
      UMA_HISTOGRAM_ENUMERATION("Tab.NewTab", NewTabTypes::kNewTabContextMenu,
                                NewTabTypes::kNewTabEnumCount);
      delegate()->AddTabAt(GURL(), GetIndexOfTab(context_tab_ptr) + 1, true,
                           context_tab_ptr->GetGroup());
      break;
    }

    case CommandReload: {
      base::UmaHistogramCounts1000("Tab.ContextMenu.Reload.SelectedTabsCount",
                                   selection_model_.size());
      base::RecordAction(UserMetricsAction("TabContextMenu_Reload"));
      if (!delegate()->CanReload()) {
        break;
      }
      const std::vector<tabs::TabHandle> tabs = GetTabsForCommand(context_tab);
      base::UmaHistogramCounts100("TabStrip.Tab.ContextMenuReloadCount",
                                  tabs.size());
      for (tabs::TabHandle tab : tabs) {
        tabs::TabInterface* tab_ptr = tab.Get();
        if (tab_ptr) {
          WebContents* contents = tab_ptr->GetContents();
          if (contents) {
            contents->GetController().Reload(content::ReloadType::NORMAL, true);
          }
        }
      }
      break;
    }

    case CommandDuplicate: {
      base::UmaHistogramCounts1000(
          "Tab.ContextMenu.Duplicate.SelectedTabsCount",
          selection_model_.size());
      base::RecordAction(UserMetricsAction("TabContextMenu_Duplicate"));
      std::vector<tabs::TabHandle> tabs = GetTabsForCommand(context_tab);

      for (size_t i = 0; i < tabs.size();) {
        tabs::TabInterface* tab = tabs[i].Get();
        if (!tab) {
          i++;
          continue;
        }
        if (tab->IsSplit()) {
          split_tabs::SplitTabId split_id = tab->GetSplit().value();
          delegate()->DuplicateSplit(split_id);
          i += contents_data_->GetSplitTabCollection(split_id)
                   ->TabCountRecursive();
        } else {
          // Need to reacquire the index of the tab as that could have changed
          // since we got the tab from the index due to a previous tab being
          // duplicated.
          const int index = GetIndexOfTab(tab);
          if (index != kNoTab) {
            delegate()->DuplicateContentsAt(index);
          }
          i++;
        }
      }
      break;
    }

    case CommandCloseTab: {
      base::UmaHistogramCounts1000("Tab.ContextMenu.CloseTab.SelectedTabsCount",
                                   selection_model_.size());
      base::RecordAction(UserMetricsAction("TabContextMenu_CloseTab"));

      ExecuteCloseTabsCommand(
          base::BindRepeating(&TabStripModel::GetTabsForCommand,
                              base::Unretained(this), context_tab),
          /*delete_groups=*/true);
      break;
    }

    case CommandCloseOtherTabs: {
      base::UmaHistogramCounts1000(
          "Tab.ContextMenu.CloseOtherTabs.SelectedTabsCount",
          selection_model_.size());
      base::RecordAction(UserMetricsAction("TabContextMenu_CloseOtherTabs"));
      ExecuteCloseTabsCommand(
          base::BindRepeating(&TabStripModel::GetTabsClosedByCommand,
                              base::Unretained(this), context_tab, command_id),
          /*delete_groups=*/false);
      break;
    }

    case CommandCloseTabsToRight: {
      base::UmaHistogramCounts1000(
          "Tab.ContextMenu.CloseTabsToRight.SelectedTabsCount",
          selection_model_.size());
      base::RecordAction(UserMetricsAction("TabContextMenu_CloseTabsToRight"));
      ExecuteCloseTabsCommand(
          base::BindRepeating(&TabStripModel::GetTabsClosedByCommand,
                              base::Unretained(this), context_tab, command_id),
          /*delete_groups=*/false);
      break;
    }

    case CommandSendTabToSelf: {
      base::UmaHistogramCounts1000(
          "Tab.ContextMenu.SendTabToSelf.SelectedTabsCount",
          selection_model_.size());
      send_tab_to_self::ShowBubble(context_tab_ptr->GetContents(),
                                   send_tab_to_self::ShareEntryPoint::kTabMenu);
      break;
    }

    case CommandTogglePinned: {
      base::UmaHistogramCounts1000(
          "Tab.ContextMenu.TogglePinned.SelectedTabsCount",
          selection_model_.size());
      ReentrancyCheck reentrancy_check(&reentrancy_guard_);

      base::RecordAction(UserMetricsAction("TabContextMenu_TogglePinned"));

      std::vector<tabs::TabHandle> tabs = GetTabsForCommand(context_tab);
      std::vector<tabs::TabInterface*> tab_ptrs;
      tab_ptrs.reserve(tabs.size());
      for (const auto& tab : tabs) {
        if (tab.Get()) {
          tab_ptrs.push_back(tab.Get());
        }
      }
      std::vector<tab_groups::TabGroupId> groups_to_delete =
          GetGroupsDestroyedFromRemovingTabs(tab_ptrs);
      MarkTabGroupsForClosing(groups_to_delete);

      bool pin = WillContextMenuPin(context_tab);

      // If there are groups that will be deleted by closing tabs from the
      // context menu, confirm the group deletion first, and then perform the
      // close, either through the callback provided to confirm, or directly if
      // the Confirm is allowing a synchronous delete.
      std::vector<int> indices = GetSortedIndicesForTabs(tabs);
      base::OnceCallback<void()> callback = base::BindOnce(
          [](TabStripModel* model, std::vector<int> indices, bool pin_indices) {
            model->SetTabsPinned(indices, pin_indices);
          },
          base::Unretained(this), indices, pin);

      if (pin && !groups_to_delete.empty()) {
        // If the delegate returns false for confirming the destroy of groups
        // that means that the user needs to make a decision about the
        // destruction first. prevent CloseTabs from being called.
        return delegate_->OnRemovingAllTabsFromGroups(groups_to_delete,
                                                      std::move(callback));
      } else {
        std::move(callback).Run();
      }

      break;
    }

    case CommandToggleGrouped: {
      base::UmaHistogramCounts1000(
          "Tab.ContextMenu.ToggleGrouped.SelectedTabsCount",
          selection_model_.size());
      if (!group_model_) {
        break;
      }

      std::vector<tabs::TabHandle> tabs = GetTabsForCommand(context_tab);
      if (WillContextMenuGroup(context_tab)) {
        std::optional<tab_groups::TabGroupId> new_group_id =
            AddToNewGroup(tabs);
        if (new_group_id.has_value()) {
          OpenTabGroupEditor(new_group_id.value());
        }
      } else {
        std::vector<tabs::TabInterface*> tab_ptrs;
        tab_ptrs.reserve(tabs.size());
        for (const auto& tab : tabs) {
          if (tab.Get()) {
            tab_ptrs.push_back(tab.Get());
          }
        }
        std::vector<tab_groups::TabGroupId> groups_to_delete =
            GetGroupsDestroyedFromRemovingTabs(tab_ptrs);
        MarkTabGroupsForClosing(groups_to_delete);

        base::OnceCallback<void()> callback = base::BindOnce(
            [](TabStripModel* model, std::vector<tabs::TabHandle> tabs) {
              model->RemoveFromGroup(tabs);
            },
            base::Unretained(this), std::move(tabs));
        if (!groups_to_delete.empty()) {
          delegate_->OnRemovingAllTabsFromGroups(groups_to_delete,
                                                 std::move(callback));
        } else {
          std::move(callback).Run();
        }
      }
      break;
    }

    case CommandToggleSiteMuted: {
      base::UmaHistogramCounts1000(
          "Tab.ContextMenu.ToggleSiteMuted.SelectedTabsCount",
          selection_model_.size());
      const bool mute = WillContextMenuMuteSites(context_tab);
      if (mute) {
        base::RecordAction(
            UserMetricsAction("SoundContentSetting.MuteBy.TabStrip"));
      } else {
        base::RecordAction(
            UserMetricsAction("SoundContentSetting.UnmuteBy.TabStrip"));
      }
      SetSitesMuted(GetTabsForCommand(context_tab), mute);
      break;
    }

    case CommandAddToReadLater: {
      base::UmaHistogramCounts1000(
          "Tab.ContextMenu.AddToReadLater.SelectedTabsCount",
          selection_model_.size());
      base::RecordAction(
          UserMetricsAction("DesktopReadingList.AddItem.FromTabContextMenu"));
      AddToReadLater(GetTabsForCommand(context_tab));
      break;
    }

    case CommandAddToNewGroup: {
      base::UmaHistogramCounts1000(
          "Tab.ContextMenu.AddToNewGroup.SelectedTabsCount",
          selection_model_.size());
      if (!group_model_) {
        break;
      }

      base::RecordAction(UserMetricsAction("TabContextMenu_AddToNewGroup"));
      AddToNewGroupFromTab(context_tab);
      break;
    }

    case CommandAddToExistingGroup: {
      base::UmaHistogramCounts1000(
          "Tab.ContextMenu.AddToExistingGroup.SelectedTabsCount",
          selection_model_.size());
      // Do nothing. The submenu's delegate will invoke
      // ExecuteAddToExistingGroupCommand with the correct group later.
      break;
    }

    case CommandAddToSplit: {
      ExecuteAddToNewSplitCommand(context_tab,
                                  split_tabs::SplitTabLayout::kSideBySide);
      break;
    }

    case CommandSwapWithActiveSplit: {
      base::UmaHistogramCounts1000(
          "Tab.ContextMenu.SwapWithActiveSplit.SelectedTabsCount",
          selection_model_.size());
      // Do nothing. The submenu's delegate will invoke the correct subcommand
      // later.
      break;
    }

    case CommandArrangeSplit: {
      base::UmaHistogramCounts1000(
          "Tab.ContextMenu.ArrangeSplit.SelectedTabsCount",
          selection_model_.size());
      // Do nothing. The submenu's delegate will invoke the correct subcommand
      // later.
      break;
    }

    case CommandRemoveFromGroup: {
      base::UmaHistogramCounts1000(
          "Tab.ContextMenu.RemoveFromGroup.SelectedTabsCount",
          selection_model_.size());
      if (!group_model_) {
        break;
      }

      base::RecordAction(UserMetricsAction("TabContextMenu_RemoveFromGroup"));

      std::vector<tabs::TabHandle> tabs = GetTabsForCommand(context_tab);
      std::vector<tabs::TabInterface*> tab_ptrs;
      tab_ptrs.reserve(tabs.size());
      for (const auto& tab : tabs) {
        if (tab.Get()) {
          tab_ptrs.push_back(tab.Get());
        }
      }
      std::vector<tab_groups::TabGroupId> groups_to_delete =
          GetGroupsDestroyedFromRemovingTabs(tab_ptrs);
      MarkTabGroupsForClosing(groups_to_delete);

      base::OnceCallback<void()> callback = base::BindOnce(
          [](TabStripModel* model, std::vector<tabs::TabHandle> tabs) {
            model->RemoveFromGroup(tabs);
          },
          base::Unretained(this), std::move(tabs));
      if (!groups_to_delete.empty()) {
        return delegate_->OnRemovingAllTabsFromGroups(groups_to_delete,
                                                      std::move(callback));
      } else {
        std::move(callback).Run();
      }
      break;
    }

    case CommandToggleFocusGroup: {
      base::UmaHistogramCounts1000(
          "Tab.ContextMenu.ToggleFocusGroup.SelectedTabsCount",
          selection_model_.size());
      if (!group_model_) {
        break;
      }
      if (!IsContextMenuCommandEnabled(context_tab, CommandToggleFocusGroup)) {
        break;
      }
      std::optional<tab_groups::TabGroupId> group_id =
          context_tab_ptr->GetGroup();
      if (!group_id.has_value()) {
        // For non-group tab focus, we create a new tab group
        // for the selected tabs and immediately focus it. This allows it to
        // leverage the existing tab group infrastructure.
        std::vector<tabs::TabHandle> tabs = GetTabsForCommand(context_tab);
        RecordToggleFocusGroupMetrics(/*is_unfocus=*/false,
                                      /*is_non_group=*/true, tabs.size());
        EnterFocusMode(tabs,
                       tabs.size() == 1
                           ? TabGroupFocusEntryPoint::kTabContextMenuSingleTab
                           : TabGroupFocusEntryPoint::kTabContextMenuMultiTab);
        break;
      }
      if (GetFocusedGroup() == group_id) {
        RecordToggleFocusGroupMetrics(/*is_unfocus=*/true,
                                      /*is_non_group=*/false);
        ExitFocusMode(TabGroupFocusExitReason::kTabContextMenu);
      } else {
        RecordToggleFocusGroupMetrics(/*is_unfocus=*/false,
                                      /*is_non_group=*/false);
        EnterFocusMode(group_id.value(),
                       TabGroupFocusEntryPoint::kTabContextMenu);
      }
      break;
    }

    case CommandMoveToExistingWindow: {
      base::UmaHistogramCounts1000(
          "Tab.ContextMenu.MoveToExistingWindow.SelectedTabsCount",
          selection_model_.size());
      // Do nothing. The submenu's delegate will invoke
      // ExecuteAddToExistingWindowCommand with the correct window later.
      break;
    }

    case CommandMoveTabsToNewWindow: {
      base::UmaHistogramCounts1000(
          "Tab.ContextMenu.MoveTabsToNewWindow.SelectedTabsCount",
          selection_model_.size());
      base::RecordAction(
          UserMetricsAction("TabContextMenu_MoveTabToNewWindow"));

      delegate()->MoveTabsToNewWindow(
          GetSortedIndicesForTabs(GetTabsForCommand(context_tab)));
      break;
    }

    case CommandGlicShare:
      // Do nothing. The submenu's delegate will invoke the correct subcommand
      // later.
      break;
    case CommandGlicCreateNewChat:
    case CommandGlicSwitchToRecentConversation:
      // These are handled by GlicTabSubMenuModel.
      break;
    case CommandAiModeShare:
    case CommandAiModeCreateNewThread:
      // Handled by ContextualTasksTabSubMenuModel.
      break;
    case CommandAiModeUnshare: {
      base::UmaHistogramCounts1000(
          "Tab.ContextMenu.AiModeUnshare.SelectedTabsCount",
          selection_model_.size());
      BrowserWindowInterface* browser = delegate()->GetBrowserWindowInterface();
      auto* controller =
          browser
              ? contextual_tasks::ContextualTasksPanelController::From(browser)
              : nullptr;
      if (!controller) {
        break;
      }
      controller->UnshareTabs(GetTabsForCommand(context_tab));
      break;
    }
    case CommandGlicUnshare: {
      std::vector<tabs::TabHandle> tabs = GetTabsForCommand(context_tab);
      base::UmaHistogramCounts100("Glic.TabContextMenu.UnpinnedTabs",
                                  tabs.size());
      delegate_->GlicUnpinTabsFromAllConversations(tabs);
      break;
    }

    case CommandCopyLinks: {
      if (!IsContextMenuCommandEnabled(context_tab, CommandCopyLinks)) {
        return;
      }
      base::UmaHistogramCounts1000(
          "Tab.ContextMenu.CopyLinks.SelectedTabsCount",
          selection_model_.size());
      base::RecordAction(UserMetricsAction("TabContextMenu_CopyLinks"));

      std::vector<tabs::TabHandle> tabs = GetTabsForCommand(context_tab);
      std::vector<content::WebContents*> web_contents;
      for (tabs::TabHandle tab : tabs) {
        tabs::TabInterface* tab_ptr = tab.Get();
        if (tab_ptr && tab_ptr->GetContents()) {
          web_contents.push_back(tab_ptr->GetContents());
        }
      }

      tabs::CopyLinks(delegate()->GetBrowserWindowInterface(), web_contents);
      break;
    }

    case CommandCopyURL: {
      base::UmaHistogramCounts1000("Tab.ContextMenu.CopyURL.SelectedTabsCount",
                                   selection_model_.size());
      base::RecordAction(UserMetricsAction("TabContextMenu_CopyURL"));
      delegate()->CopyURL(context_tab_ptr->GetContents());
      break;
    }

    case CommandGoBack: {
      base::UmaHistogramCounts1000("Tab.ContextMenu.GoBack.SelectedTabsCount",
                                   selection_model_.size());
      base::RecordAction(UserMetricsAction("TabContextMenu_Back"));
      delegate()->GoBack(context_tab_ptr->GetContents());
      break;
    }

    case CommandCloseAllTabs: {
      base::UmaHistogramCounts1000(
          "Tab.ContextMenu.CloseAllTabs.SelectedTabsCount",
          selection_model_.size());
      // Closes all tabs except the pinned home tab.
      base::RecordAction(UserMetricsAction("TabContextMenu_CloseAllTabs"));

      base::RepeatingCallback<std::vector<tabs::TabHandle>()>
          get_all_except_pinned_home_tab = base::BindRepeating(
              [](base::RepeatingCallback<tabs::TabCollection::TabIterator()>
                     begin,
                 base::RepeatingCallback<tabs::TabCollection::TabIterator()>
                     end) {
                std::vector<tabs::TabHandle> tab_handles;
                for (auto it = ++begin.Run(); it != end.Run(); ++it) {
                  tab_handles.push_back((*it)->GetHandle());
                }
                return tab_handles;
              },
              base::BindRepeating(&TabStripModel::begin,
                                  base::Unretained(this)),
              base::BindRepeating(&TabStripModel::end, base::Unretained(this)));

      // Because no tabs will remain in the tab strip after this command ensure
      // the groups are also deleted.
      ExecuteCloseTabsCommand(get_all_except_pinned_home_tab,
                              /*delete_groups=*/true);
      break;
    }
    case CommandToggleVertical: {
      base::UmaHistogramCounts1000(
          "Tab.ContextMenu.ToggleVertical.SelectedTabsCount",
          selection_model_.size());
      BrowserWindowInterface* const browser =
          GlobalBrowserCollection::GetInstance()->FindBrowserWithTab(
              context_tab_ptr->GetContents());
      if (auto* controller =
              tabs::VerticalTabStripStateController::From(browser)) {
        const bool is_vertical = !controller->ShouldDisplayVerticalTabs();
        tabs::RecordVerticalTabStripModeChanged(
            is_vertical, tabs::VerticalTabStripEntryPoint::kTabContextMenu);
      }
      chrome::BrowserCommandController::From(browser)->ExecuteCommand(
          IDC_TOGGLE_VERTICAL_TABS);
      break;
    }
    case CommandAddToNewGroupFromMenuItem: {
      base::UmaHistogramCounts1000(
          "Tab.ContextMenu.AddToNewGroupFromMenuItem.SelectedTabsCount",
          selection_model_.size());
      if (!group_model_) {
        break;
      }

      AddToNewGroupFromTab(context_tab);
      break;
    }
  }
}

void TabStripModel::AddToNewGroupFromTab(tabs::TabHandle context_tab) {
  tabs::TabInterface* context_tab_ptr = context_tab.Get();
  if (!context_tab_ptr ||
      static_cast<tabs::TabModel*>(context_tab_ptr)->owning_model() != this) {
    return;
  }

  std::vector<tabs::TabHandle> tabs_to_add = GetTabsForCommand(context_tab);
  if (tabs_to_add.empty()) {
    return;
  }

  std::vector<tabs::TabInterface*> tabs_to_add_ptrs;
  for (tabs::TabHandle handle : tabs_to_add) {
    if (tabs::TabInterface* t = handle.Get()) {
      tabs_to_add_ptrs.push_back(t);
    }
  }

  std::vector<tab_groups::TabGroupId> groups_to_delete =
      GetGroupsDestroyedFromRemovingTabs(tabs_to_add_ptrs);
  MarkTabGroupsForClosing(groups_to_delete);

  base::OnceCallback<void()> callback = base::BindOnce(
      [](TabStripModel* model, std::vector<tabs::TabHandle> tabs) {
        std::erase_if(tabs, [model](tabs::TabHandle tab) {
          return !model->ContainsTab(tab);
        });
        if (tabs.empty()) {
          return;
        }

        std::optional<tab_groups::TabGroupId> new_group_id =
            model->AddToNewGroup(tabs);
        model->OpenTabGroupEditor(new_group_id.value());
      },
      base::Unretained(this), tabs_to_add);

  if (groups_to_delete.empty()) {
    std::move(callback).Run();
  } else {
    delegate_->OnRemovingAllTabsFromGroups(groups_to_delete,
                                           std::move(callback));
  }
}

void TabStripModel::ExecuteAddToExistingGroupCommand(
    tabs::TabHandle context_tab,
    const tab_groups::TabGroupId& group) {
  if (!group_model_ || !group_model_->ContainsTabGroup(group)) {
    return;
  }

  base::RecordAction(UserMetricsAction("TabContextMenu_AddToExistingGroup"));

  tabs::TabInterface* context_tab_ptr = context_tab.Get();
  if (!context_tab_ptr ||
      static_cast<tabs::TabModel*>(context_tab_ptr)->owning_model() != this) {
    return;
  }
  MaybeActivateBrowserWindow(delegate());

  std::vector<tabs::TabHandle> tabs = GetTabsForCommand(context_tab);
  if (tabs.empty()) {
    return;
  }

  std::vector<tabs::TabInterface*> tab_ptrs;
  for (tabs::TabHandle handle : tabs) {
    if (tabs::TabInterface* t = handle.Get()) {
      tab_ptrs.push_back(t);
    }
  }

  std::vector<tab_groups::TabGroupId> groups_to_delete =
      GetGroupsDestroyedFromRemovingTabs(tab_ptrs);
  MarkTabGroupsForClosing(groups_to_delete);

  // If there are no groups to delete OR there is only one group that was found
  // to be deleted, but it is the group that is being added to then the there
  // are no actual deletions occurring. Otherwise the group deletion must be
  // confirmed.
  base::OnceCallback<void()> callback = base::BindOnce(
      [](TabStripModel* model, std::vector<tabs::TabHandle> tabs,
         const tab_groups::TabGroupId& group) {
        if (!model->group_model()->ContainsTabGroup(group)) {
          return;
        }
        model->AddToExistingGroup(tabs, group, false);
      },
      base::Unretained(this), tabs, group);

  if (!groups_to_delete.empty() &&
      !(groups_to_delete.size() == 1 && groups_to_delete[0] == group)) {
    delegate_->OnRemovingAllTabsFromGroups(groups_to_delete,
                                           std::move(callback));
  } else {
    std::move(callback).Run();
  }
}

void TabStripModel::ExecuteAddToExistingWindowCommand(
    tabs::TabHandle context_tab,
    int browser_index) {
  base::RecordAction(UserMetricsAction("TabContextMenu_AddToExistingWindow"));

  tabs::TabInterface* context_tab_ptr = context_tab.Get();
  if (!context_tab_ptr ||
      static_cast<tabs::TabModel*>(context_tab_ptr)->owning_model() != this) {
    return;
  }
  delegate()->MoveToExistingWindow(
      GetSortedIndicesForTabs(GetTabsForCommand(context_tab)), browser_index,
      /*group=*/std::nullopt);
}

void TabStripModel::ExecuteAddToNewSplitCommand(
    tabs::TabHandle context_tab,
    split_tabs::SplitTabLayout layout) {
  base::UmaHistogramCounts1000("Tab.ContextMenu.AddToSplit.SelectedTabsCount",
                               selection_model_.size());

  tabs::TabInterface* context_tab_ptr = context_tab.Get();
  if (!context_tab_ptr ||
      static_cast<tabs::TabModel*>(context_tab_ptr)->owning_model() != this) {
    return;
  }

  std::vector<tabs::TabHandle> tabs = GetTabsForCommand(context_tab);
  // There are three cases for adding to a split.
  // 1. Selecting an inactive tab and making it a split with the active.
  // 2. Selecting active and inactive tab and creating a split
  // 3. Splitting the active tab with itself.
  // Remove the active tab from the tabs first since splitting is done
  // with the active tab. Case 3 is a special zero split case that creates a
  // new split tab and is inferred by the delegate.
  std::erase_if(tabs, [](tabs::TabHandle tab) {
    tabs::TabInterface* tab_ptr = tab.Get();
    return tab_ptr && tab_ptr->IsActivated();
  });

  std::vector<int> indices = GetSortedIndicesForTabs(tabs);

  // This callback results in creating a split. It is either sent to the
  // deletion dialog that owns it and is responsible for calling it or if no
  // group is deleted it is simply called here.
  base::OnceCallback<void()> callback = base::BindOnce(
      &TabStripModelDelegate::NewSplitTab, base::Unretained(delegate_), indices,
      layout, split_tabs::SplitTabCreatedSource::kTabContextMenu);

  // If we are splitting the active tab no group can be deleted.
  if (!tabs.empty()) {
    std::vector<tabs::TabInterface*> tab_ptrs;
    for (tabs::TabHandle handle : tabs) {
      if (tabs::TabInterface* t = handle.Get()) {
        tab_ptrs.push_back(t);
      }
    }
    std::vector<tab_groups::TabGroupId> groups_to_delete =
        GetGroupsDestroyedFromRemovingTabs(tab_ptrs);
    if (!groups_to_delete.empty()) {
      MarkTabGroupsForClosing(groups_to_delete);
      return delegate_->OnRemovingAllTabsFromGroups(groups_to_delete,
                                                    std::move(callback));
    }
  }

  std::move(callback).Run();
}

std::vector<tab_groups::TabGroupId>
TabStripModel::GetGroupsDestroyedFromRemovingIndices(
    const std::vector<int>& indices) const {
  std::vector<tabs::TabInterface*> tabs = GetTabsAtIndices(indices);
  return GetGroupsDestroyedFromRemovingTabs(tabs);
}

std::vector<tab_groups::TabGroupId>
TabStripModel::GetGroupsDestroyedFromRemovingTabs(
    const std::vector<tabs::TabInterface*>& tabs_to_remove) const {
  if (!SupportsTabGroups()) {
    return {};
  }

  std::vector<tab_groups::TabGroupId> destroyed_groups;
  std::map<tab_groups::TabGroupId, size_t> group_tab_count;

  for (tab_groups::TabGroupId group_id : group_model_->ListTabGroups()) {
    TabGroup* group = group_model_->GetTabGroup(group_id);
    CHECK(group);
    group_tab_count[group_id] = static_cast<size_t>(group->tab_count());
  }

  for (tabs::TabInterface* closing_tab : tabs_to_remove) {
    std::optional<tab_groups::TabGroupId> group_id = closing_tab->GetGroup();
    if (!group_id) {
      continue;
    }
    TabGroup* group = group_model_->GetTabGroup(group_id.value());
    CHECK(group);
    CHECK(group_tab_count[group_id.value()] > 0);
    --group_tab_count[group_id.value()];
  }

  for (auto [group_id, group_size] : group_tab_count) {
    if (group_size == 0) {
      destroyed_groups.push_back(group_id);
    }
  }
  return destroyed_groups;
}

void TabStripModel::ExecuteCloseTabs(
    base::RepeatingCallback<std::vector<tabs::TabHandle>()> get_tabs_to_close,
    uint32_t close_types) {
  ReentrancyCheck reentrancy_check(&reentrancy_guard_);
  const std::vector<tabs::TabHandle> tab_handles_to_close =
      std::move(get_tabs_to_close).Run();

  std::vector<tabs::TabInterface*> tabs_to_close;
  std::vector<content::WebContents*> web_contents_to_close;
  for (tabs::TabHandle handle : tab_handles_to_close) {
    if (tabs::TabInterface* t = handle.Get()) {
      tabs_to_close.push_back(t);
      web_contents_to_close.push_back(t->GetContents());
    }
  }

  CreateHistoricalSplitIfClosing(tabs_to_close, close_types);
  CloseTabs(web_contents_to_close, close_types);
}

void TabStripModel::MarkTabGroupsForClosing(
    const std::vector<tab_groups::TabGroupId> group_ids) {
  for (const tab_groups::TabGroupId& group_id : group_ids) {
    TabGroup* const tab_group = group_model()->GetTabGroup(group_id);
    CHECK(tab_group);
    tab_group->SetGroupIsClosing(true);
  }
}

void TabStripModel::ExecuteCloseTabsCommand(
    base::RepeatingCallback<std::vector<tabs::TabHandle>()> get_tabs_to_close,
    bool delete_groups) {
  std::vector<tabs::TabHandle> tab_handles_to_close = get_tabs_to_close.Run();
  std::vector<tabs::TabInterface*> tabs_to_close;
  for (tabs::TabHandle handle : tab_handles_to_close) {
    if (tabs::TabInterface* t = handle.Get()) {
      tabs_to_close.push_back(t);
    }
  }
  std::vector<tab_groups::TabGroupId> groups_to_delete =
      GetGroupsDestroyedFromRemovingTabs(tabs_to_close);

  MarkTabGroupsForClosing(groups_to_delete);
  // If there are groups that will be deleted by closing tabs from the context
  // menu, confirm the group deletion first, and then perform the close, either
  // through the callback provided to confirm, or directly if the Confirm is
  // allowing a synchronous delete. The delegate gets to decide if the
  // groups will be deleted or closed based on where this is a bulk
  // operation.
  base::OnceCallback<void()> close_callback =
      base::BindOnce(&TabStripModel::ExecuteCloseTabs, base::Unretained(this),
                     get_tabs_to_close,
                     TabCloseTypes::CLOSE_CREATE_HISTORICAL_TAB |
                         TabCloseTypes::CLOSE_USER_GESTURE);

  if (!groups_to_delete.empty()) {
    // The delegate decides whether to close or delete the groups,
    // potentially prompting the user to decide what action to take.
    // ExecuteCloseTabs may or may not be called as a result.
    delegate_->OnGroupsDestruction(groups_to_delete, std::move(close_callback),
                                   delete_groups);
  } else {
    std::move(close_callback).Run();
  }
}

bool TabStripModel::WillContextMenuMuteSites(tabs::TabHandle context_tab) {
  return !AreAllTabsEffectivelyMuted(GetTabsForCommand(context_tab));
}

bool TabStripModel::WillContextMenuPin(tabs::TabHandle context_tab) {
  std::vector<tabs::TabHandle> tabs = GetTabsForCommand(context_tab);
  if (tabs.empty()) {
    return false;
  }
  // If all tabs are pinned, then we unpin, otherwise we pin.
  for (tabs::TabHandle tab : tabs) {
    tabs::TabInterface* tab_ptr = tab.Get();
    if (tab_ptr && !tab_ptr->IsPinned()) {
      return true;
    }
  }
  return false;
}

bool TabStripModel::WillContextMenuGroup(tabs::TabHandle context_tab) {
  if (!group_model_) {
    return false;
  }

  std::vector<tabs::TabHandle> tabs = GetTabsForCommand(context_tab);
  if (tabs.empty()) {
    return false;
  }

  // If all tabs are in the same non-ephemeral group, then we ungroup,
  // otherwise we group.
  std::optional<tab_groups::TabGroupId> group = GetCommonGroupForTabs(tabs);
  return !group.has_value() || IsEphemeralTabGroup(group.value());
}

std::optional<tab_groups::TabGroupId> TabStripModel::GetCommonGroupForTabs(
    const std::vector<tabs::TabHandle>& tabs) const {
  if (tabs.empty() || !tabs.front().Get()) {
    return std::nullopt;
  }
  tabs::TabInterface* first_tab = tabs.front().Get();
  if (static_cast<tabs::TabModel*>(first_tab)->owning_model() != this) {
    return std::nullopt;
  }
  const std::optional<tab_groups::TabGroupId> first_group =
      first_tab->GetGroup();
  if (!first_group.has_value()) {
    return std::nullopt;
  }
  return std::ranges::all_of(
             tabs,
             [&](tabs::TabHandle tab) {
               tabs::TabInterface* tab_ptr = tab.Get();
               return tab_ptr &&
                      static_cast<tabs::TabModel*>(tab_ptr)->owning_model() ==
                          this &&
                      tab_ptr->GetGroup() == first_group;
             })
             ? first_group
             : std::nullopt;
}

bool TabStripModel::AreAllUngrouped(
    const std::vector<tabs::TabHandle>& tabs) const {
  if (tabs.empty()) {
    return false;
  }
  for (tabs::TabHandle tab : tabs) {
    tabs::TabInterface* tab_ptr = tab.Get();
    if (!tab_ptr ||
        static_cast<tabs::TabModel*>(tab_ptr)->owning_model() != this ||
        tab_ptr->GetGroup().has_value()) {
      return false;
    }
  }
  return true;
}

// static
bool TabStripModel::ContextMenuCommandToBrowserCommand(int cmd_id,
                                                       int* browser_cmd) {
  switch (cmd_id) {
    case CommandReload:
      *browser_cmd = IDC_RELOAD;
      break;
    case CommandDuplicate:
      *browser_cmd = IDC_DUPLICATE_TAB;
      break;
    case CommandSendTabToSelf:
      *browser_cmd = IDC_SEND_TAB_TO_SELF;
      break;
    case CommandCloseTab:
      *browser_cmd = IDC_CLOSE_TAB;
      break;
    default:
      *browser_cmd = 0;
      return false;
  }

  return true;
}

int TabStripModel::GetIndexOfNextWebContentsOpenedBy(
    const gfx::Range& block_tab_range,
    base::FunctionRef<bool(int)> is_eligible) const {
  CHECK(ContainsIndex(block_tab_range.start()));
  CHECK(ContainsIndex(block_tab_range.end() - 1));

  const auto start_it = at(GetTabAtIndex(block_tab_range.start()));
  const auto end_it = std::next(start_it, block_tab_range.length());
  const absl::flat_hash_set<tabs::TabInterface*> block_tabs(start_it, end_it);

  if (block_tab_range.end() < static_cast<size_t>(count())) {
    int current_index = block_tab_range.end();
    for (auto it = at(GetTabAtIndex(current_index)); it != end();
         ++it, ++current_index) {
      if (block_tabs.contains(static_cast<tabs::TabModel*>(*it)->opener()) &&
          is_eligible(current_index)) {
        return current_index;
      }
    }
  }

  if (block_tab_range.start() > 0) {
    int current_index = block_tab_range.start() - 1;
    auto reverse_start_it = at(GetTabAtIndex(current_index));
    for (auto it = std::make_reverse_iterator(++reverse_start_it); it != rend();
         ++it, --current_index) {
      if (block_tabs.contains(static_cast<tabs::TabModel*>(*it)->opener()) &&
          is_eligible(current_index)) {
        return current_index;
      }
    }
  }

  return kNoTab;
}

int TabStripModel::GetIndexOfNextWebContentsOpenedByOpenerOf(
    const gfx::Range& block_tab_range,
    base::FunctionRef<bool(int)> is_eligible) const {
  CHECK(ContainsIndex(block_tab_range.start()));
  CHECK(ContainsIndex(block_tab_range.end() - 1));

  absl::flat_hash_set<tabs::TabInterface*> block_openers;
  const auto start_it = at(GetTabAtIndex(block_tab_range.start()));
  const auto end_it = std::next(start_it, block_tab_range.length());
  for (auto it = start_it; it != end_it; ++it) {
    tabs::TabModel* tab = static_cast<tabs::TabModel*>(*it);
    if (tab->opener()) {
      block_openers.insert(tab->opener());
    }
  }

  if (block_openers.empty()) {
    return kNoTab;
  }

  if (block_tab_range.end() < static_cast<size_t>(count())) {
    int current_index = block_tab_range.end();
    for (auto it = at(GetTabAtIndex(current_index)); it != end();
         ++it, ++current_index) {
      if (block_openers.contains(static_cast<tabs::TabModel*>(*it)->opener()) &&
          is_eligible(current_index)) {
        return current_index;
      }
    }
  }

  if (block_tab_range.start() > 0) {
    int current_index = block_tab_range.start() - 1;
    auto reverse_start_it = at(GetTabAtIndex(current_index));
    for (auto it = std::make_reverse_iterator(++reverse_start_it); it != rend();
         ++it, --current_index) {
      if (block_openers.contains(static_cast<tabs::TabModel*>(*it)->opener()) &&
          is_eligible(current_index)) {
        return current_index;
      }
    }
  }

  return kNoTab;
}

std::optional<int> TabStripModel::GetNextExpandedActiveTab(
    const gfx::Range& block_tab_range,
    base::FunctionRef<bool(int)> is_eligible) const {
  // Check tabs from the end of the block.
  if (block_tab_range.end() < static_cast<size_t>(count())) {
    int current_index = block_tab_range.end();
    for (auto it = at(GetTabAtIndex(current_index)); it != end();
         ++it, ++current_index) {
      tabs::TabInterface* tab = *it;
      std::optional<tab_groups::TabGroupId> current_group = tab->GetGroup();
      if ((!current_group.has_value() ||
           (!IsGroupCollapsed(current_group.value()))) &&
          is_eligible(current_index)) {
        return current_index;
      }
    }
  }
  // Then check tabs before start_index, iterating backwards.
  if (block_tab_range.start() > 0) {
    int current_index = block_tab_range.start() - 1;
    auto start_it = at(GetTabAtIndex(current_index));
    for (auto it = std::make_reverse_iterator(++start_it); it != rend();
         ++it, --current_index) {
      tabs::TabInterface* tab = *it;
      std::optional<tab_groups::TabGroupId> current_group = tab->GetGroup();
      if ((!current_group.has_value() ||
           (!IsGroupCollapsed(current_group.value()))) &&
          is_eligible(current_index)) {
        return current_index;
      }
    }
  }

  return std::nullopt;
}

std::optional<int> TabStripModel::GetNextExpandedActiveTab(
    tab_groups::TabGroupId collapsing_group) const {
  CHECK(group_model()->ContainsTabGroup(collapsing_group));
  gfx::Range group_tab_indices =
      group_model()->GetTabGroup(collapsing_group)->ListTabs();
  return GetNextExpandedActiveTab(group_tab_indices, [](int) { return true; });
}

void TabStripModel::ForgetAllOpeners() {
  for (tabs::TabInterface* tab : *this) {
    static_cast<tabs::TabModel*>(tab)->set_opener(nullptr);
  }
}

void TabStripModel::ForgetOpener(WebContents* contents) {
  const int index = GetIndexOfWebContents(contents);
  CHECK(ContainsIndex(index));
  GetTabModelAtIndex(index)->set_opener(nullptr);
}

void TabStripModel::WriteIntoTrace(perfetto::TracedValue context) const {
  auto dict = std::move(context).WriteDictionary();
  dict.Add("active_index", active_index());
  dict.Add("tab_count", count());
}

///////////////////////////////////////////////////////////////////////////////
// TabStripModel, private:

bool TabStripModel::RunUnloadListenerBeforeClosing(
    content::WebContents* contents) {
  return delegate_->RunUnloadListenerBeforeClosing(contents);
}

bool TabStripModel::ShouldRunUnloadListenerBeforeClosing(
    content::WebContents* contents) {
  return contents->NeedToFireBeforeUnloadOrUnloadEvents() ||
         delegate_->ShouldRunUnloadListenerBeforeClosing(contents);
}

int TabStripModel::ConstrainInsertionIndex(int index, bool pinned_tab) const {
  return pinned_tab ? std::clamp(index, 0, IndexOfFirstNonPinnedTab())
                    : std::clamp(index, IndexOfFirstNonPinnedTab(), count());
}

int TabStripModel::ConstrainMoveIndex(int index, bool pinned_tab) const {
  return pinned_tab
             ? std::clamp(index, 0, IndexOfFirstNonPinnedTab() - 1)
             : std::clamp(index, IndexOfFirstNonPinnedTab(), count() - 1);
}

std::vector<int> TabStripModel::GetIndicesForCommand(int index) const {
  if (!IsTabSelected(index)) {
    // When the context menu is triggered on an unselected tab that is part of
    // the split, return all the tabs in that split so that context menu
    // actions can operate on the entire split.
    std::optional<split_tabs::SplitTabId> split = GetSplitForTab(index);
    if (split.has_value()) {
      gfx::Range index_range = GetIndexRangeOfSplit(split.value());
      std::vector<int> split_indices(index_range.length());
      std::iota(split_indices.begin(), split_indices.end(),
                static_cast<int>(index_range.start()));
      return split_indices;
    }
    return {index};
  }
  const ui::ListSelectionModel::SelectedIndices sel =
      selection_model_.GetListSelectionModel().selected_indices();
  return std::vector<int>(sel.begin(), sel.end());
}

std::vector<tabs::TabHandle> TabStripModel::GetTabsForCommand(
    tabs::TabHandle context_tab) const {
  tabs::TabInterface* tab = context_tab.Get();
  if (!tab || static_cast<tabs::TabModel*>(tab)->owning_model() != this) {
    return {};
  }

  if (!selection_model_.IsSelected(tab)) {
    std::optional<split_tabs::SplitTabId> split = tab->GetSplit();
    if (split.has_value()) {
      std::vector<tabs::TabInterface*> split_tabs =
          GetSplitData(split.value())->ListTabs();
      std::vector<tabs::TabHandle> handles;
      handles.reserve(split_tabs.size());
      for (tabs::TabInterface* split_tab : split_tabs) {
        handles.push_back(split_tab->GetHandle());
      }
      return handles;
    }
    return {context_tab};
  }

  std::vector<tabs::TabHandle> handles;
  handles.reserve(selection_model_.selected_tabs().size());
  // Iterate `*this` rather than `selection_model_.selected_tabs()` (which is
  // ordered by `TabHandle` ID rather than tabstrip order) so handles are
  // returned in front-to-back tabstrip order.
  // Callers such as `CommandDuplicate` rely on contiguous split tabs and
  // ascending tabstrip order.
  for (tabs::TabInterface* selected_tab : *this) {
    if (selection_model_.IsSelected(selected_tab)) {
      handles.push_back(selected_tab->GetHandle());
    }
  }
  DCHECK(std::ranges::all_of(
      handles, [](tabs::TabHandle handle) { return handle.Get() != nullptr; }));
  return handles;
}

bool TabStripModel::HasTabsClosedByCommand(tabs::TabHandle context_tab,
                                           ContextMenuCommand id) const {
  return !GetTabsClosedByCommand(context_tab, id).empty();
}

std::vector<tabs::TabHandle> TabStripModel::GetTabsClosedByCommand(
    tabs::TabHandle context_tab,
    ContextMenuCommand id) const {
  tabs::TabInterface* invoked_tab = context_tab.Get();
  if (!invoked_tab ||
      static_cast<tabs::TabModel*>(invoked_tab)->owning_model() != this) {
    return {};
  }

  CHECK(id == CommandCloseTabsToRight || id == CommandCloseOtherTabs,
        base::NotFatalUntil::M162);

  std::vector<tabs::TabHandle> tabs_to_close;

  auto start_it = begin();

  if (id == CommandCloseTabsToRight) {
    start_it = tabs::TabCollection::TabIterator(invoked_tab);
  }

  std::optional<tab_groups::TabGroupId> focused_group = GetFocusedGroup();

  for (auto it = start_it; it != end(); ++it) {
    tabs::TabInterface* tab = *it;

    // Skip tabs unless they are part of the focused group.
    if (focused_group.has_value() && tab->GetGroup() != focused_group) {
      continue;
    }

    if (tab == invoked_tab || tab->IsPinned()) {
      continue;
    }

    // If the tab that the context menu command is invoked on is not selected
    // and also in a split, also exclude tabs from that split from being closed.
    // We don't have to worry about the case when a split is selected, because
    // all indices in that split are guaranteed to be part of the selection
    // model.
    if (!selection_model_.IsSelected(invoked_tab)) {
      std::optional<split_tabs::SplitTabId> split = tab->GetSplit();
      if (split.has_value() && split == invoked_tab->GetSplit()) {
        continue;
      }
    }

    if (selection_model_.IsSelected(tab) &&
        selection_model_.IsSelected(invoked_tab)) {
      continue;
    }

    tabs_to_close.push_back(tab->GetHandle());
  }

  return tabs_to_close;
}

std::vector<int> TabStripModel::GetSortedIndicesForTabs(
    const std::vector<tabs::TabHandle>& tabs) const {
  std::vector<int> indices;
  indices.reserve(tabs.size());
  for (tabs::TabHandle handle : tabs) {
    tabs::TabInterface* tab = handle.Get();
    if (!tab || static_cast<tabs::TabModel*>(tab)->owning_model() != this) {
      continue;
    }
    const int index = GetIndexOfTab(tab);
    if (index != kNoTab) {
      indices.push_back(index);
    }
  }
  std::sort(indices.begin(), indices.end());
  return indices;
}

bool TabStripModel::IsNewTabAtEndOfTabStrip(WebContents* contents) const {
  const GURL& url = contents->GetLastCommittedURL();
  return search::IsNewTabOrigin(url) &&
         contents == GetTabAtIndex(count() - 1)->GetContents() &&
         contents->GetController().GetEntryCount() == 1;
}

std::vector<content::WebContents*> TabStripModel::GetWebContentsesByIndices(
    std::vector<int> indices) const {
  bool reversed = false;
  if (std::is_sorted(indices.begin(), indices.end(),
                     [](int a, int b) { return a > b; })) {
    std::reverse(indices.begin(), indices.end());
    reversed = true;
  } else {
    CHECK(std::is_sorted(indices.begin(), indices.end()));
  }

  std::vector<tabs::TabInterface*> tabs = GetTabsAtIndices(indices);
  if (reversed) {
    std::reverse(tabs.begin(), tabs.end());
  }

  std::vector<content::WebContents*> result;
  result.reserve(tabs.size());
  for (tabs::TabInterface* tab : tabs) {
    result.push_back(tab->GetContents());
  }
  return result;
}

int TabStripModel::InsertTabAtImpl(
    int index,
    std::unique_ptr<tabs::TabModel> tab,
    int add_types,
    std::optional<tab_groups::TabGroupId> group) {
  if (group_model_ && group.has_value()) {
    CHECK(group_model_->ContainsTabGroup(group.value()));
  }

  // A privileged WebContents (see //chrome's PrivilegedWebContents) is hosted
  // natively by its owning feature (e.g. in a side panel), never as a browser
  // tab. Guard every tab insertion against one ending up in the tab strip. The
  // only exception is agent panes, which must go through
  // PrivilegedWebContents::ReleaseToTab().
  CHECK(!tab->GetContents()->IsPrivileged() ||
        pwc::PrivilegedWebContents::IsReleasedToTab(tab->GetContents()));

  delegate()->WillAddWebContents(tab->GetContents());

  const bool active = (add_types & ADD_ACTIVE) != 0 || empty();
  const bool pin = (add_types & ADD_PINNED) != 0;
  if (pin && selection_model_.focused_group().has_value()) {
    had_pinned_tabs_in_focus_session_ = true;
  }
  index = ConstrainInsertionIndex(index, pin);

  tabs::TabModel* const active_tab_model = GetActiveTabModel();

  // If there's already an active tab, and the new tab will become active, send
  // a notification.
  if (active_tab_model && active && !closing_all_) {
    NotifyForegroundTabsWillEnterBackground();
  }

  // Have to get the active contents before we monkey with the contents
  // otherwise we run into problems when we try to change the active contents
  // since the old contents and the new contents will be the same...
  CHECK_EQ(this, tab->owning_model());
  if ((add_types & ADD_INHERIT_OPENER) && active_tab_model) {
    if (active) {
      // Forget any existing relationships, we don't want to make things too
      // confusing by having multiple openers active at the same time.
      ForgetAllOpeners();
    }
    tab->set_opener(active_tab_model);
  }

  // TODO(gbillock): Ask the modal dialog manager whether the WebContents should
  // be blocked, or just let the modal dialog manager make the blocking call
  // directly and not use this at all.
  const web_modal::WebContentsModalDialogManager* manager =
      web_modal::WebContentsModalDialogManager::FromWebContents(
          tab->GetContents());
  if (manager) {
    tab->SetBlocked(manager->IsDialogActive());
  }

  InsertTabAtIndexImpl(std::move(tab), index, group, pin, active);

  return index;
}

int TabStripModel::GetIndexOfTab(const tabs::TabInterface* tab) const {
  if (tab == nullptr) {
    return kNoTab;
  }

  std::optional<size_t> index_of_tab =
      contents_data_->GetIndexOfTabRecursive(tab);
  return index_of_tab.value_or(kNoTab);
}

int TabStripModel::GetIndexOfTab(tabs::TabHandle tab) const {
  return GetIndexOfTab(tab.Get());
}

tabs::TabInterface* TabStripModel::GetTabAtIndex(int index) const {
  return contents_data_->GetTabAtIndexRecursive(index);
}

std::vector<tabs::TabInterface*> TabStripModel::GetTabsAtIndices(
    const std::vector<int>& indices) const {
  std::vector<tabs::TabInterface*> result;
  result.reserve(indices.size());

  size_t indices_index = 0;
  int tab_index = 0;
  for (tabs::TabInterface* tab : *this) {
    if (indices_index == indices.size()) {
      break;
    }
    if (tab_index == indices[indices_index]) {
      result.push_back(tab);
      ++indices_index;
    }
    ++tab_index;
  }

  CHECK(indices_index == indices.size());
  return result;
}

tabs::TabInterface* TabStripModel::GetTabForWebContents(
    const content::WebContents* contents) const {
  return GetTabAtIndex(GetIndexOfWebContents(contents));
}

void TabStripModel::NotifyTabCloseCancelled(
    tabs::TabHandle tab,
    TabStripModelObserver::TabCloseCancelReason reason) {
  for (auto& observer : observers_) {
    observer.OnTabCloseCancelled(tab, reason);
  }
}

void TabStripModel::CloseTabs(base::span<content::WebContents* const> items,
                              uint32_t close_types) {
  std::vector<content::WebContents*> filtered_items;
  for (content::WebContents* contents : items) {
    tabs::TabInterface* tab = GetTabForWebContents(contents);
    if (IsTabClosable(tab)) {
      filtered_items.push_back(contents);
    } else {
      NotifyTabCloseCancelled(
          tab->GetHandle(),
          TabStripModelObserver::TabCloseCancelReason::kDeniedByPolicy);
    }
  }

  if (filtered_items.empty()) {
    return;
  }

  const bool closing_all = static_cast<int>(filtered_items.size()) == count();
  base::WeakPtr<TabStripModel> ref = weak_factory_.GetWeakPtr();
  if (closing_all) {
    for (auto& observer : observers_) {
      observer.WillCloseAllTabs(this);
    }
  }

  DetachNotifications notifications(selection_model_);
  const bool closed_all =
      CloseWebContentses(filtered_items, close_types, &notifications);

  // When unload handler is triggered for all items, we should wait for the
  // result.
  if (!notifications.detached_tab.empty()) {
    SendDetachWebContentsNotifications(&notifications);
  }

  if (!ref) {
    return;
  }

  if (closing_all) {
    // CloseAllTabsStopped is sent with reason kCloseAllCompleted if
    // closed_all; otherwise kCloseAllCanceled is sent.
    for (auto& observer : observers_) {
      observer.CloseAllTabsStopped(
          this, closed_all ? TabStripModelObserver::kCloseAllCompleted
                           : TabStripModelObserver::kCloseAllCanceled);
    }
  }
}

std::vector<tabs::TabInterface*> TabStripModel::GetTabRange(
    tabs::TabInterface* left,
    tabs::TabInterface* right) {
  CHECK(left);
  CHECK(right);

  // Make sure left and right are part of the same collection hierarchy.
  const tabs::TabCollection* left_parent = left->GetParentCollection();
  const tabs::TabCollection* right_parent = right->GetParentCollection();

  while (left_parent->GetParentCollection()) {
    left_parent = left_parent->GetParentCollection();
  }
  while (right_parent->GetParentCollection()) {
    right_parent = right_parent->GetParentCollection();
  }
  CHECK(left_parent == right_parent);

  auto start = tabs::TabCollection::TabIterator(left);
  auto end = ++tabs::TabCollection::TabIterator(right);

  return {start, end};
}

tabs::TabInterface* TabStripModel::GetFirstSelectedTab() const {
  ui::ListSelectionModel::SelectedIndices selected_indices =
      selection_model_.GetListSelectionModel().selected_indices();
  CHECK(selected_indices.size() > 0);
  return GetTabAtIndex(static_cast<int>(*selected_indices.begin()));
}

tabs::TabStripModelSelectionState TabStripModel::GetSelectionStateFrom(
    const ui::ListSelectionModel& source) {
  const ui::ListSelectionModel::SelectedIndices& sel =
      source.selected_indices();
  std::vector<tabs::TabInterface*> selected_tabs =
      GetTabsAtIndices(std::vector<int>(sel.begin(), sel.end()));

  tabs::TabInterface* active = source.active().has_value()
                                   ? GetTabAtIndex(source.active().value())
                                   : nullptr;
  tabs::TabInterface* anchor = source.anchor().has_value()
                                   ? GetTabAtIndex(source.anchor().value())
                                   : nullptr;

  tabs::TabStripModelSelectionState selection_state(this);
  selection_state.SetSelectedTabs({selected_tabs.begin(), selected_tabs.end()},
                                  active, anchor);
  selection_state.set_focused_group(selection_model_.focused_group());
  return selection_state;
}

TabStripSelectionChange TabStripModel::CreateSelectionChange(
    const tabs::TabStripModelSelectionState& old_selection_state) const {
  return TabStripSelectionChange(old_selection_state);
}

void TabStripModel::UpdateNewSelectionState(
    TabStripSelectionChange& selection,
    const tabs::TabStripModelSelectionState& new_selection_state) const {
  selection.new_state = new_selection_state.AsDetached();
}

bool TabStripModel::CloseWebContentses(
    base::span<content::WebContents* const> items,
    uint32_t close_types,
    DetachNotifications* notifications) {
  if (items.empty()) {
    return true;
  }

  for (WebContents* contents : items) {
    const int index = GetIndexOfWebContents(contents);
    tabs::TabModel* tab_model = GetTabModelAtIndex(index);
    if (index == active_index() && !closing_all_) {
      tab_model->WillDeactivate(base::PassKey<TabStripModel>());
    }
    if (tab_model->IsVisible() && !closing_all_) {
      tab_model->WillBecomeHidden(base::PassKey<TabStripModel>());
    }
    // TODO(crbug.com/558720516): Remove this and always call WillDetach after
    // unload handlers below.
    if (!ShouldRunUnloadListenerBeforeClosing(contents)) {
      tab_model->WillDetach(base::PassKey<TabStripModel>(),
                            tabs::TabInterface::DetachReason::kDelete);
    }
  }

  if (browser_shutdown::ShouldFastShutdownRenderers()) {
    // Fast-kill any renderer process that was still launching when
    // browser_shutdown::OnShutdownStarting ran.
    for (content::WebContents* contents : items) {
      content::RenderProcessHost* process =
          contents->GetPrimaryMainFrame()->GetProcess();
      if (!process->FastShutdownStarted()) {
        process->FastShutdownIfPossible(/*page_count=*/0,
                                        /*skip_unload_handlers=*/true,
                                        /*ignore_workers=*/true,
                                        /*ignore_keep_alive=*/true,
                                        /*ignore_pending_reuse=*/true);
      }
    }
  } else if (!browser_shutdown::HasShutdownStarted()) {
    // We only try the fast shutdown path if the whole browser process is *not*
    // shutting down. Fast shutdown during browser termination is handled in
    // browser_shutdown::OnShutdownStarting.
    //
    // Construct a map of processes to the number of associated tabs that are
    // closing.
    base::flat_map<content::RenderProcessHost*, size_t> processes;
    for (content::WebContents* contents : items) {
      if (ShouldRunUnloadListenerBeforeClosing(contents)) {
        continue;
      }
      content::RenderProcessHost* process =
          contents->GetPrimaryMainFrame()->GetProcess();
      ++processes[process];
    }

    // Try to fast shutdown the tabs that can close.
    for (const auto& pair : processes) {
      pair.first->FastShutdownIfPossible(pair.second, false);
    }
  }

  // We now return to our regularly scheduled shutdown procedure.
  bool closed_all = true;

  // The indices of WebContents prior to any modification of the internal state.
  std::vector<int> original_indices;
  original_indices.resize(items.size());
  for (size_t i = 0; i < items.size(); ++i) {
    original_indices[i] = GetIndexOfWebContents(items[i]);
  }

  std::vector<std::unique_ptr<DetachedTab>> detached_tab;
  for (size_t i = 0; i < items.size(); ++i) {
    WebContents* closing_contents = items[i];

    // The index into contents_data_.
    int current_index = GetIndexOfWebContents(closing_contents);
    CHECK_NE(current_index, kNoTab);

    // Update the explicitly closed state. If the unload handlers cancel the
    // close the state is reset in Browser. We don't update the explicitly
    // closed state if already marked as explicitly closed as unload handlers
    // call back to this if the close is allowed.
    if (!closing_contents->GetClosedByUserGesture()) {
      closing_contents->SetClosedByUserGesture(
          close_types & TabCloseTypes::CLOSE_USER_GESTURE);
    }

    if (RunUnloadListenerBeforeClosing(closing_contents)) {
      TabCloseTypesData::CreateForWebContents(closing_contents, close_types);
      closed_all = false;
      continue;
    }

    tabs::TabModel* tab_model = GetTabModelAtIndex(current_index);
    if (ShouldRunUnloadListenerBeforeClosing(closing_contents)) {
      tab_model->WillDetach(base::PassKey<TabStripModel>(),
                            tabs::TabInterface::DetachReason::kDelete);
    }

    bool create_historical_tab =
        close_types & TabCloseTypes::CLOSE_CREATE_HISTORICAL_TAB;

    auto dt = DetachTabImpl(original_indices[i], current_index,
                            create_historical_tab, TabRemovedReason::kDeleted,
                            tabs::TabInterface::DetachReason::kDelete);
    detached_tab.push_back(std::move(dt));
  }

  for (auto& dt : detached_tab) {
    notifications->detached_tab.push_back(std::move(dt));
  }

  return closed_all;
}

TabStripSelectionChange TabStripModel::SetSelection(
    const tabs::TabStripModelSelectionState& new_model,
    TabStripModelObserver::ChangeReason reason,
    bool triggered_by_other_operation) {
  bool exited_focus = false;
  if (std::optional<tab_groups::TabGroupId> focused_group = GetFocusedGroup();
      focused_group.has_value()) {
    if (!new_model.focused_group().has_value() ||
        new_model.focused_group() == focused_group) {
      exited_focus =
          !new_model.focused_group().has_value() ||
          !tabs::TabStripModelSelectionState::IsTabValidInFocusedGroup(
              new_model.active_tab(), focused_group);
      if (exited_focus) {
        ExitFocusModeImpl(TabGroupFocusExitReason::kTabOutsideGroupActivated);
      }
    }
  }

  TabStripSelectionChange selection = CreateSelectionChange(selection_model_);
  selection.reason = reason;

  if (selection_model_.active_tab() && new_model.active_tab() &&
      selection_model_.active_tab() != new_model.active_tab()) {
    if (GetActiveTab()->IsSplit() &&
        GetActiveTab()->GetSplit() == new_model.active_tab()->GetSplit()) {
      // When switching between two tabs in a split, neither enters the
      // background but one becomes deactivated.
      static_cast<tabs::TabModel*>(GetActiveTab())
          ->WillDeactivate(base::PassKey<TabStripModel>());
    } else {
      NotifyForegroundTabsWillEnterBackground();
    }
  }

  // This is done after notifying TabDeactivated() because caller can assume
  // that TabStripModel::active_index() would return the index for
  // `selection.old_state.active_tab()`.
  selection_model_ = new_model;
  selection_model_.SetModel(base::PassKey<TabStripModel>(), this);
  if (exited_focus) {
    selection_model_.set_focused_group(std::nullopt);
  }
  CHECK(selection_model_.Valid());
  UpdateNewSelectionState(selection, selection_model_);

  if (!triggered_by_other_operation &&
      (selection.active_tab_changed() || selection.selection_changed())) {
    if (selection.active_tab_changed()) {
      tabs::TabInterface* const old_tab = selection.old_state.active_tab();
      tabs::TabInterface* const new_tab = selection.new_state.active_tab();
      WebContents* const old_contents =
          old_tab ? old_tab->GetContents() : nullptr;
      WebContents* const new_contents =
          new_tab ? new_tab->GetContents() : nullptr;
      if (selection_model_.focused_group().has_value()) {
        if (IndexOfFirstNonPinnedTab() > 0) {
          had_pinned_tabs_in_focus_session_ = true;
        }
        if (new_tab && new_tab->IsPinned()) {
          focus_mode_pinned_tab_activations_++;
        }
      }

      // Start measuring the tab switch compositing time. This must be the first
      // thing in this block so that the start time is saved before any changes
      // that might affect compositing.
      if (new_contents) {
        // Don't record the time if the old and new tabs are in the same split.
        CHECK(new_tab);
        const auto new_split_id = new_tab->GetSplit();
        const auto old_split_id = old_tab ? old_tab->GetSplit() : std::nullopt;
        if (!new_split_id || !old_split_id || new_split_id != old_split_id) {
          const content::RenderWidgetHostView* view =
              new_contents->GetRenderWidgetHostView();
          new_contents->SetTabSwitchStartTime(
              base::TimeTicks::Now(),
              resource_coordinator::ResourceCoordinatorTabHelper::IsLoaded(
                  new_contents),
              view && view->HasSavedCompositorFrame(),
              resource_coordinator::ResourceCoordinatorTabHelper::IsFrozen(
                  new_contents));
        }
      }

      if (base::FeatureList::IsEnabled(media::kEnableTabMuting)) {
        // Show the in-product help dialog pointing users to the tab mute button
        // if the user backgrounds an audible tab.
        if (old_contents && old_contents->IsCurrentlyAudible()) {
          if (auto* const user_ed =
                  BrowserUserEducationInterface::MaybeGetForWebContentsInTab(
                      old_contents)) {
            user_ed->MaybeShowFeaturePromo(
                feature_engagement::kIPHTabAudioMutingFeature);
          }
        }
      }
    }

    OnChange(TabStripModelChange(TabStripModelChange::SelectionOnly()),
             selection);
  }

  return selection;
}

void TabStripModel::SelectRelativeTab(TabRelativeDirection direction,
                                      TabStripUserGestureDetails detail) {
  // This may happen during automated testing or if a user somehow buffers
  // many key accelerators.
  if (empty()) {
    return;
  }

  const int start_index = active_index();

  std::optional<tab_groups::TabGroupId> focused_group = GetFocusedGroup();
  const int delta = direction == TabRelativeDirection::kNext ? 1 : -1;
  int index = (start_index + count() + delta) % count();

  auto is_tab_invalid = [this, &focused_group](int i) {
    // Do not select the tab if it is in a collapsed group.
    if (IsTabCollapsed(i)) {
      return true;
    }

    // Do not select the tab if it is not part of the focused state.
    return focused_group.has_value() &&
           !tabs::TabStripModelSelectionState::IsTabValidInFocusedGroup(
               GetTabAtIndex(i), focused_group);
  };

  while (index != start_index && is_tab_invalid(index)) {
    index = (index + count() + delta) % count();
  }

  if (!is_tab_invalid(index)) {
    ActivateTabAt(index, detail);
  }
}

void TabStripModel::MoveTabRelative(TabRelativeDirection direction) {
  ReentrancyCheck reentrancy_check(&reentrancy_guard_);

  CHECK(active_index() != kNoTab);
  const size_t active_tab_index = static_cast<size_t>(active_index());
  tabs::TabInterface* active_tab = GetTabAtIndex(active_tab_index);

  // The range of indices being moved. This will either be the active tab, or
  // all the tabs in the same split as the active tab. These are guaranteed to
  // be all have the same pinned state and group membership.
  // TODO: this needs to be updated for multi-selection.
  const gfx::Range moving_index_range =
      active_tab->IsSplit()
          ? GetIndexRangeOfSplit(active_tab->GetSplit().value())
          : gfx::Range{active_tab_index, active_tab_index + 1};

  // Calculate the target index the tabs needs to moved to. This will be the
  // destination index of the current tab at moving_index_range.start().
  int target_index = moving_index_range.start();
  int neighbor_index = direction == TabRelativeDirection::kNext
                           ? moving_index_range.end()
                           : moving_index_range.start() - 1;
  if (ContainsIndex(neighbor_index) &&
      IsTabPinned(moving_index_range.start()) == IsTabPinned(neighbor_index)) {
    int offset = 1;
    if (tabs::TabInterface* neighbor = GetTabAtIndex(neighbor_index);
        neighbor->IsSplit()) {
      offset = GetIndexRangeOfSplit(neighbor->GetSplit().value()).length();
    }
    target_index +=
        (direction == TabRelativeDirection::kNext ? 1 : -1) * offset;
  }

  std::optional<tab_groups::TabGroupId> current_group =
      GetTabGroupForTab(moving_index_range.start());
  // If the target index is the same as the current index, then the tab is at a
  // min/max boundary and being moved further in that direction. In that case,
  // the tab could still be ungrouped to move one more slot.
  std::optional<tab_groups::TabGroupId> target_group =
      (target_index == static_cast<int>(moving_index_range.start()))
          ? std::nullopt
          : GetTabGroupForTab(neighbor_index);

  // Do not allow tabs to enter or exit the focused tab group.
  std::optional<tab_groups::TabGroupId> focused_group = GetFocusedGroup();
  if (focused_group.has_value() && current_group != target_group) {
    if (current_group == focused_group || target_group == focused_group) {
      return;
    }
  }

  // If the tab is at a group boundary and the group is expanded, instead of
  // actually moving the tab just change its group membership.
  if (group_model_ && current_group != target_group) {
    if (current_group.has_value()) {
      target_index = moving_index_range.start();
      target_group = std::nullopt;
    } else if (target_group.has_value()) {
      // If the tab is at a group boundary and the group is collapsed, treat the
      // collapsed group as a tab and find the next available slot for the tab
      // to move to.
      const TabGroup* group = group_model_->GetTabGroup(target_group.value());
      if (group->visual_data()->is_collapsed()) {
        const gfx::Range tabs_in_group = group->ListTabs();
        target_index = direction == TabRelativeDirection::kNext
                           ? tabs_in_group.end() - moving_index_range.length()
                           : tabs_in_group.start();
        target_group = std::nullopt;
      } else {
        target_index = moving_index_range.start();
      }
    }
  }
  MoveTabsToIndexImpl(moving_index_range.ToIntVector(), target_index,
                      target_group);
}

std::pair<std::optional<int>, std::optional<int>>
TabStripModel::GetAdjacentTabsAfterSelectedMove(
    base::PassKey<DraggingTabsSession>,
    int destination_index) {
  const int pinned_tab_count = IndexOfFirstNonPinnedTab();
  const std::vector<int> pinned_selected_indices = GetSelectedPinnedTabs();
  const std::vector<int> unpinned_selected_indices = GetSelectedUnpinnedTabs();
  std::pair<std::optional<int>, std::optional<int>> adjacent_tabs(std::nullopt,
                                                                  std::nullopt);

  // If `unpinned_selected_indices` is empty there are no adjacent tabs.
  if (unpinned_selected_indices.empty()) {
    return adjacent_tabs;
  }

  // The index should be clamped between the first possible unpinned tab
  // position and the end of the tabstrip.
  const int first_unpinned_selected_dst_index = std::clamp(
      destination_index + static_cast<int>(pinned_selected_indices.size()),
      pinned_tab_count,
      count() - static_cast<int>(unpinned_selected_indices.size()));

  // Get the left adjacent if the first unpinned selected is not in the start of
  // the unpinned container.
  if (first_unpinned_selected_dst_index > pinned_tab_count) {
    int non_selected_index = pinned_tab_count;
    for (int i = pinned_tab_count; i < count(); ++i) {
      if (!IsTabSelected(i)) {
        if (non_selected_index == first_unpinned_selected_dst_index - 1) {
          adjacent_tabs.first = i;
          break;
        }
        ++non_selected_index;
      }
    }
  } else {
    // Maybe the left adjacent is the last pinned tab.
    const int is_last_pinned_tab_selected =
        !pinned_selected_indices.empty() &&
        (destination_index + static_cast<int>(pinned_selected_indices.size()) -
             1 >=
         pinned_tab_count - 1);
    for (int i = pinned_tab_count - 1; i >= 0; i--) {
      if (IsTabSelected(i) == is_last_pinned_tab_selected) {
        adjacent_tabs.first = i;
        break;
      }
    }
  }

  const int last_unpinned_selected_dst_index =
      first_unpinned_selected_dst_index + unpinned_selected_indices.size() - 1;

  // Get the right adjacent if the last unpinned selected is not in the end of
  // the tabstrip.
  if (last_unpinned_selected_dst_index < count() - 1) {
    int non_selected_index = count() - 1;
    for (int i = count() - 1; i >= pinned_tab_count; i--) {
      if (!IsTabSelected(i)) {
        if (non_selected_index == last_unpinned_selected_dst_index + 1) {
          adjacent_tabs.second = i;
          break;
        }
        --non_selected_index;
      }
    }
  }

  return adjacent_tabs;
}

std::vector<int> TabStripModel::GetSelectedPinnedTabs() {
  const int pinned_tab_count = IndexOfFirstNonPinnedTab();
  const ui::ListSelectionModel::SelectedIndices selected_indices =
      selection_model_.GetListSelectionModel().selected_indices();

  std::vector<int> indices;

  for (int selected_index : selected_indices) {
    if (selected_index < pinned_tab_count) {
      indices.push_back(selected_index);
    } else {
      // Since selected_indices are sorted, no more pinned tabs will be found
      break;
    }
  }

  return indices;
}

std::vector<int> TabStripModel::GetSelectedUnpinnedTabs() {
  const int pinned_tab_count = IndexOfFirstNonPinnedTab();
  const ui::ListSelectionModel::SelectedIndices selected_indices =
      selection_model_.GetListSelectionModel().selected_indices();

  std::vector<int> indices;

  for (int selected_index : std::views::reverse(selected_indices)) {
    if (selected_index >= pinned_tab_count) {
      // Insert to the start so it is in ascending order.
      indices.insert(indices.begin(), selected_index);
    } else {
      // Since selected_indices are sorted, no more unpinned tabs will be found
      break;
    }
  }

  return indices;
}

split_tabs::SplitTabId TabStripModel::AddToSplitImpl(
    split_tabs::SplitTabId split_id,
    const std::vector<int>& indices,
    int pivot_index,
    split_tabs::SplitTabVisualData visual_data,
    SplitTabChange::SplitTabAddReason reason,
    std::optional<split_tabs::SplitTabCreatedSource> source) {
  std::vector<tabs::TabInterface*> tabs = {};
  for (int i : indices) {
    tabs::TabInterface* tab = GetTabAtIndex(i);
    CHECK(!tab->IsSplit());
    tabs.push_back(tab);
  }

  // Add the tabs to a split with the active index.
  MoveTabsAndSetPropertiesImpl(indices, pivot_index,
                               GetTabGroupForTab(pivot_index),
                               IsTabPinned(pivot_index));

  ScopedSplitUpdate split_update(base::PassKey<TabStripModel>(), tabs);
  contents_data_->CreateSplit(split_id, tabs, visual_data);
  selection_model_.InvalidateListSelectionModel(base::PassKey<TabStripModel>());

  std::vector<tabs::TabHandle> tab_handles =
      base::ToVector(tabs, &tabs::TabInterface::GetHandle);

  bool add_to_selection = std::any_of(
      contents_data_->GetSplitTabCollection(split_id)->begin(),
      contents_data_->GetSplitTabCollection(split_id)->end(),
      [this](tabs::TabInterface* tab) {
        return IsTabSelected(GetIndexOfTab(tab)) || tab->IsActivated();
      });

  tabs::TabStripModelSelectionState old_selection_model = selection_model_;

  if (add_to_selection) {
    for (tabs::TabInterface* split_tab : tabs) {
      selection_model_.AddTabToSelection(split_tab);
    }
  }

  CompleteModelUpdateTransaction();

  tabs::TabStripModelSelectionState new_selection_model = selection_model_;
  if (old_selection_model != new_selection_model) {
    TabStripSelectionChange selection =
        CreateSelectionChange(old_selection_model);
    UpdateNewSelectionState(selection, selection_model_);
    OnChange(TabStripModelChange(TabStripModelChange::SelectionOnly()),
             selection);
  }

  NotifySplitTabCreated(split_id, tab_handles, reason, visual_data, source);
  return split_id;
}

void TabStripModel::RemoveSplitImpl(
    split_tabs::SplitTabId split_id,
    SplitTabChange::SplitTabRemoveReason reason) {
  std::vector<tabs::TabInterface*> split_tabs =
      GetSplitData(split_id)->ListTabs();
  std::vector<tabs::TabHandle> tab_handles =
      base::ToVector(split_tabs, &tabs::TabInterface::GetHandle);
  ScopedSplitUpdate split_update(base::PassKey<TabStripModel>(), split_tabs);

  contents_data_->Unsplit(split_id);
  selection_model_.InvalidateListSelectionModel(base::PassKey<TabStripModel>());

  tabs::TabStripModelSelectionState old_selection_model = selection_model_;

  for (tabs::TabInterface* tab : split_tabs) {
    if (selection_model_.IsSelected(tab) && tab != GetActiveTab()) {
      selection_model_.RemoveTabFromSelection(tab);
    }
  }

  CompleteModelUpdateTransaction();

  // If there was an update to the selection model, notify observers.
  if (old_selection_model != selection_model_) {
    TabStripSelectionChange selection =
        CreateSelectionChange(old_selection_model);
    UpdateNewSelectionState(selection, selection_model_);
    selection.reason = TabStripModelObserver::CHANGE_REASON_NONE;

    OnChange(TabStripModelChange(TabStripModelChange::SelectionOnly()),
             selection);
  }

  NotifySplitTabRemoved(split_id, tab_handles, reason);
}

void TabStripModel::UpdateTabInSplitImpl(
    tabs::TabHandle split_tab,
    tabs::TabHandle update_tab,
    split_tabs::SplitUpdateType update_type) {
  tabs::TabInterface* split_tab_ptr = split_tab.Get();
  tabs::TabInterface* update_tab_ptr = update_tab.Get();
  CHECK(split_tab_ptr);
  CHECK(update_tab_ptr);
  CHECK(split_tab_ptr->IsSplit());
  const split_tabs::SplitTabId split_id = split_tab_ptr->GetSplit().value();

  std::vector<tabs::TabInterface*> tabs_to_split =
      GetSplitData(split_id)->ListTabs();
  std::vector<tabs::TabInterface*> split_update_tabs = tabs_to_split;
  split_update_tabs.push_back(update_tab_ptr);
  ScopedSplitUpdate split_update(base::PassKey<TabStripModel>(),
                                 split_update_tabs);
  split_tabs::SplitTabVisualData split_visual_data =
      *GetSplitData(split_id)->visual_data();
  const bool initial_split_active = split_tab_ptr->IsActivated();

  // Require that one of the tabs in the split must be active.
  CHECK(std::any_of(tabs_to_split.begin(), tabs_to_split.end(),
                    [](tabs::TabInterface* t) { return t->IsActivated(); }));

  // Remove `split_tab` from `tabs_to_split` as it will be replaced or swapped
  // out of the split and remove the active tab.
  std::erase_if(tabs_to_split, [split_tab_ptr](tabs::TabInterface* tab) {
    return tab == split_tab_ptr || tab->IsActivated();
  });

  // `active_index()` is always re-inserted into `split_indices` below. If
  // `split_tab` was active (`initial_split_active`), `MoveTabToIndexImpl` will
  // activate `update_tab` so it is added via `active_index()`; otherwise, the
  // other tab in the split remains active, so add `update_tab` here.
  if (!initial_split_active) {
    tabs_to_split.push_back(update_tab_ptr);
  }

  // This operation is a bulk operation and is done in multiple steps.
  // 1. Unsplit the collection so we can perform close and move to correct
  // index.
  // 2. Move `update_tab` to the correct index (and make it active via
  // `select_after_move` if `split_tab` was active).
  // 3. Close `split_tab` (if we are replacing the tab).
  // 4. Re-split `tabs_to_split` with the active tab (`update_tab` if
  // `split_tab` was active, or the split's existing active tab otherwise).
  RemoveSplitImpl(split_id,
                  SplitTabChange::SplitTabRemoveReason::kSplitTabUpdated);

  const int update_index = GetIndexOfTab(update_tab_ptr);
  if (update_type == split_tabs::SplitUpdateType::kReplace) {
    const int split_index = GetIndexOfTab(split_tab_ptr);
    MoveTabToIndexImpl(update_index, split_index, split_tab_ptr->GetGroup(),
                       split_tab_ptr->IsPinned(),
                       /*select_after_move=*/initial_split_active);
    CloseTabs({split_tab_ptr->GetContents()},
              TabCloseTypes::CLOSE_USER_GESTURE);
  } else {
    std::optional<tab_groups::TabGroupId> initial_split_group =
        split_tab_ptr->GetGroup();
    const bool initial_split_pinned = split_tab_ptr->IsPinned();
    const int split_index = GetIndexOfTab(split_tab_ptr);

    // The `split_tab` will be replaced in the split so notify observers that it
    // will be moving to the background.
    if (split_tab_ptr->IsActivated()) {
      static_cast<tabs::TabModel*>(split_tab_ptr)
          ->WillDeactivate(base::PassKey<TabStripModel>());
    }
    static_cast<tabs::TabModel*>(split_tab_ptr)
        ->WillBecomeHidden(base::PassKey<TabStripModel>());

    // Move the split index first so the group is not possibly destroyed at the
    // update index. This can happen when the update index is the only member of
    // a group. Note that the split tab cannot be the only member of a group
    // since it is a split tab.
    //
    // Adjust the `final_index` location by shifting it one towards the
    // `update_index`. When `split_index` and `update_index` are adjacent, the
    // second `MoveTabToIndexImpl` can be a no-op if the tab at `update_index`
    // isn't grouped or pinned. This results in the active state not being
    // updated properly. Instead make the first move be to the same location by
    // shifting the indices so the tab at `update_index` can pick up any
    // pin/group state changes so the second move is guaranteed to apply the
    // selection update.
    MoveTabToIndexImpl(
        split_index,
        update_index > split_index ? update_index - 1 : update_index + 1,
        update_tab_ptr->GetGroup(), update_tab_ptr->IsPinned(), false);

    MoveTabToIndexImpl(GetIndexOfTab(update_tab_ptr), split_index,
                       initial_split_group, initial_split_pinned,
                       /*select_after_move=*/initial_split_active);
  }

  std::vector<int> split_indices;
  for (tabs::TabInterface* tab : tabs_to_split) {
    split_indices.emplace_back(GetIndexOfTab(tab));
  }

  // Insert the active index into the sorted `indices`.
  auto position =
      lower_bound(split_indices.begin(), split_indices.end(), active_index());
  split_indices.insert(position, active_index());

  AddToSplitImpl(split_id, split_indices, active_index(), split_visual_data,
                 SplitTabChange::SplitTabAddReason::kSplitTabUpdated);

  split_tabs::LogSplitViewUpdatedUKM(this, split_id);
}

void TabStripModel::AddToNewGroupImpl(const std::vector<int>& indices,
                                      const tab_groups::TabGroupId& new_group,
                                      bool is_ephemeral) {
  if (!group_model_) {
    return;
  }

  // Verify that the group id is not being used by any existing group. Group ids
  // are generated randomly but a conflict should be almost impossible in
  // practice.
  CHECK(
      [&]() {
        for (const tabs::TabInterface* tab : *this) {
          if (tab->GetGroup() == new_group) {
            return false;
          }
        }
        return true;
      }(),
      base::NotFatalUntil::M162);

  ExitFocusModeImpl(TabGroupFocusExitReason::kGroupCreated);

  TabGroupDesktop::Factory factory(profile());
  std::unique_ptr<tabs::TabGroupTabCollection> group_collection =
      std::make_unique<tabs::TabGroupTabCollection>(
          factory, new_group,
          tab_groups::TabGroupVisualData(
              std::u16string(),
              group_model_->GetNextColor(base::PassKey<TabStripModel>())));
  group_collection->GetTabGroup()->SetIsEphemeral(is_ephemeral);
  group_model_->AddTabGroup(group_collection->GetTabGroup(),
                            base::PassKey<TabStripModel>());
  contents_data_->CreateTabGroup(std::move(group_collection));
  selection_model_.InvalidateListSelectionModel(base::PassKey<TabStripModel>());

  // Find a destination for the first tab that's not pinned or inside another
  // group. We will stack the rest of the tabs up to its right.
  int destination_index = -1;
  for (int i = indices[0]; i <= count(); i++) {
    // Grouping at the end of the tabstrip is always valid.
    if (!ContainsIndex(i)) {
      destination_index = i;
      break;
    }

    // Grouping in the middle of pinned tabs is never valid.
    if (IsTabPinned(i)) {
      continue;
    }

    // Otherwise, grouping is valid if the destination is not in the middle of a
    // different group.
    std::optional<tab_groups::TabGroupId> destination_group =
        GetTabGroupForTab(i);
    if (!destination_group.has_value() ||
        destination_group != GetTabGroupForTab(indices[0])) {
      destination_index = i;
      break;
    }
  }

  MoveTabsAndSetPropertiesImpl(indices, destination_index, new_group, false);

  // Excluding the active tab, deselect all tabs being added to the group.
  // See crbug.com/40824982 for more info.
  const gfx::Range tab_indices =
      group_model()->GetTabGroup(new_group)->ListTabs();
  for (auto index = tab_indices.start(); index < tab_indices.end(); ++index) {
    if (active_index() != static_cast<int>(index) && IsTabSelected(index)) {
      DeselectTabAt(index);
    }
  }
}

void TabStripModel::AddToExistingGroupImpl(const std::vector<int>& indices,
                                           const tab_groups::TabGroupId& group,
                                           const bool add_to_end) {
  if (!group_model_) {
    return;
  }

  // Do nothing if the "existing" group can't be found. This would only happen
  // if the existing group is closed programmatically while the user is
  // interacting with the UI - e.g. if a group close operation is started by an
  // extension while the user clicks "Add to existing group" in the context
  // menu.
  // If this happens, the browser should not crash. So here we just make it a
  // no-op, since we don't want to create unintended side effects in this rare
  // corner case.
  if (!group_model_->ContainsTabGroup(group)) {
    return;
  }

  const TabGroup* group_object = group_model_->GetTabGroup(group);

  tabs::TabInterface* first_tab_in_group = group_object->GetFirstTab();
  CHECK(first_tab_in_group);
  int first_tab_index = GetIndexOfTab(first_tab_in_group);

  tabs::TabInterface* last_tab_in_group = group_object->GetLastTab();
  int last_tab_index = GetIndexOfTab(last_tab_in_group);

  // Split `new_indices` into `tabs_left_of_group` and `tabs_right_of_group` to
  // be moved to proper destination index. Directly set the group for indices
  // that are inside the group.
  std::vector<int> tabs_left_of_group;
  std::vector<int> tabs_right_of_group;
  for (int index : indices) {
    if (index < first_tab_index) {
      tabs_left_of_group.push_back(index);
    } else if (index > last_tab_index) {
      tabs_right_of_group.push_back(index);
    }
  }

  if (add_to_end) {
    std::vector<int> all_tabs = tabs_left_of_group;
    all_tabs.insert(all_tabs.end(), tabs_right_of_group.begin(),
                    tabs_right_of_group.end());
    MoveTabsAndSetPropertiesImpl(all_tabs, last_tab_index + 1, group, false);
  } else {
    MoveTabsAndSetPropertiesImpl(tabs_left_of_group, first_tab_index, group,
                                 false);
    MoveTabsAndSetPropertiesImpl(tabs_right_of_group, last_tab_index + 1, group,
                                 false);
  }
}

void TabStripModel::MoveTabsAndSetPropertiesImpl(
    const std::vector<int>& indices,
    int destination_index,
    std::optional<tab_groups::TabGroupId> group,
    bool pinned) {
  if (!group_model_) {
    return;
  }

  static constexpr tabs::TabCollection::TypeEnumSet kRetainCollectionTypes = {
      tabs::TabCollection::Type::SPLIT};
  // TabStripCollection::MoveTabsRecursive moves tabs to the destination index
  // after the tabs are removed, so adjust `destination_index` by subtracting
  // the number of tabs to the left of it.
  size_t num_tabs_to_left_of_destination = 0;
  for (auto i : indices) {
    if (i >= destination_index) {
      break;
    }
    num_tabs_to_left_of_destination++;
  }
  destination_index -= num_tabs_to_left_of_destination;

  MoveTabsWithNotifications(
      indices, destination_index,
      base::BindOnce(&tabs::TabStripCollection::MoveTabsRecursive,
                     base::Unretained(contents_data_.get()), indices,
                     destination_index, group, pinned, kRetainCollectionTypes));
}

void TabStripModel::AddToReadLaterImpl(
    const std::vector<tabs::TabHandle>& tabs) {
  std::vector<WebContents*> web_contentses;
  web_contentses.reserve(tabs.size());
  for (tabs::TabHandle tab_handle : tabs) {
    tabs::TabInterface* tab = tab_handle.Get();
    if (tab && static_cast<tabs::TabModel*>(tab)->owning_model() == this &&
        tab->GetContents()) {
      web_contentses.push_back(tab->GetContents());
    }
  }
  delegate_->AddToReadLater(web_contentses);
}

void TabStripModel::InsertTabAtIndexImpl(
    std::unique_ptr<tabs::TabModel> tab_model,
    int index,
    std::optional<tab_groups::TabGroupId> group,
    bool pin,
    bool active) {
  tabs::TabModel* const tab_ptr = tab_model.get();

  if (std::optional<split_tabs::SplitTabId> split_id =
          InsertionBreaksSplitContiguity(index);
      split_id.has_value()) {
    RemoveSplitImpl(split_id.value(),
                    SplitTabChange::SplitTabRemoveReason::kSplitTabRemoved);
  }

  // If an active tab is added that does not belong to the focused group (and
  // is not a pinned tab allowed in focus mode), drop focus mode so the tab is
  // visible.
  const std::optional<tab_groups::TabGroupId> focused_group = GetFocusedGroup();
  if (active && focused_group.has_value() && group != focused_group && !pin) {
    ExitFocusModeImpl(TabGroupFocusExitReason::kTabOutsideGroupActivated);
  }

  contents_data_->AddTabRecursive(tabs::ScopedTab(tab_model.release()), index,
                                  group, pin);
  selection_model_.InvalidateListSelectionModel(base::PassKey<TabStripModel>());

  // Start computing selection change after updating the indices in
  // `selection_model_`.
  TabStripSelectionChange selection = CreateSelectionChange(selection_model_);
  if (active) {
    tabs::TabStripModelSelectionState new_model = selection_model_;
    tabs::TabInterface* new_tab = GetTabAtIndex(index);
    CHECK(new_tab);
    SetSelectedTab(new_model, new_tab);
    SetSelection(new_model, TabStripModelObserver::CHANGE_REASON_NONE,
                 /*triggered_by_other_operation=*/true);
  }

  tab_ptr->DidInsert(base::PassKey<TabStripModel>());

  UpdateNewSelectionState(selection, selection_model_);
  TabStripModelChange::Insert insert;
  insert.contents.push_back(
      {tab_ptr, tab_ptr->GetContents(), index, tab_ptr->GetHandle()});
  TabStripModelChange change(std::move(insert));
  OnChange(change, selection);

  if (group_model_ && group.has_value()) {
    TabGroupStateChanged(tab_ptr, std::nullopt, group);
  }
}

std::unique_ptr<tabs::TabModel> TabStripModel::RemoveTabFromIndexImpl(
    int index,
    tabs::TabInterface::DetachReason tab_detach_reason,
    int index_before_any_removals) {
  tabs::TabModel* const tab_to_remove = GetTabModelAtIndex(index);
  const std::optional<tab_groups::TabGroupId> old_group =
      tab_to_remove->GetGroup();
  std::optional<int> next_selected_index =
      DetermineNewSelectedIndex(tab_to_remove);
  const bool removed_tab_is_split = tab_to_remove->IsSplit();
  if (removed_tab_is_split) {
    next_selected_index = GetIndexOfTab(
        GetSplitData(tab_to_remove->GetSplit().value())->ListTabs()[0]);
    RemoveSplitImpl(tab_to_remove->GetSplit().value(),
                    SplitTabChange::SplitTabRemoveReason::kSplitTabRemoved);
  }

  if (tab_detach_reason == tabs::TabInterface::DetachReason::kDelete) {
    tab_to_remove->DestroyTabFeatures();
  }

  tabs::TabInterface* old_active_tab = GetActiveTab();
  // Remove the tab.
  const bool remove_for_detach =
      tab_detach_reason ==
      tabs::TabInterface::DetachReason::kInsertIntoOtherWindow;
  std::unique_ptr<tabs::TabModel> old_data =
      base::WrapUnique(static_cast<tabs::TabModel*>(
          contents_data_->RemoveTab(tab_to_remove, remove_for_detach)
              .release()));
  selection_model_.RemoveTabFromSelection(tab_to_remove);
  selection_model_.InvalidateListSelectionModel(base::PassKey<TabStripModel>());

  if (empty()) {
    selection_model_.Clear();
  } else {
    if (tab_to_remove == old_active_tab) {
      if (removed_tab_is_split) {
        // If the removed tab was part of a split, we should go to the first tab
        // in the split.
        tabs::TabInterface* next_selected_tab =
            next_selected_index.has_value()
                ? GetTabAtIndex(next_selected_index.value())
                : nullptr;
        if (next_selected_tab) {
          selection_model_.AddTabToSelection(next_selected_tab);
          selection_model_.SetActiveTab(next_selected_tab);
          selection_model_.SetAnchorTab(next_selected_tab);
        }
      } else if (!selection_model_.empty()) {
        // The active tab was removed, but there is still something selected.
        // Move the active and anchor to the first selected index.
        tabs::TabInterface* first_selected_tab = GetFirstSelectedTab();
        selection_model_.SetActiveTab(first_selected_tab);
        selection_model_.SetAnchorTab(first_selected_tab);
      } else {
        // The active tab was removed and nothing is selected. Reset the
        // selection and send out notification.
        CHECK(next_selected_index.has_value());
        SetSelectedIndex(selection_model_, next_selected_index.value());
      }
    }
  }

  if (group_model_ && old_group) {
    TabGroupStateChanged(tab_to_remove, old_group, std::nullopt);
  }

  return old_data;
}

void TabStripModel::MoveTabToIndexImpl(
    int initial_index,
    int final_index,
    const std::optional<tab_groups::TabGroupId> group,
    bool pin,
    bool select_after_move) {
  CHECK(ContainsIndex(initial_index));
  CHECK_LT(initial_index, count());
  CHECK_LT(final_index, count());

  const std::optional<tab_groups::TabGroupId> initial_focused_group =
      GetFocusedGroup();
  tabs::TabInterface* const tab = GetTabAtIndex(initial_index);
  const bool initial_pinned_state = tab->IsPinned();
  const std::optional<tab_groups::TabGroupId> initial_group = tab->GetGroup();

  // If nothing has changed, noop.
  if (initial_index == final_index && group == initial_group &&
      initial_pinned_state == pin) {
    return;
  }

  MaybeRemoveSplitsForMove(initial_index, final_index, group, pin);

  // If the tab still has a split id after MaybeRemoveSplitsForMove, then it
  // must be a move within a split.
  bool move_within_split =
      initial_index != final_index && tab->GetSplit().has_value();
  std::vector<tabs::TabHandle> initial_split_tabs;
  if (move_within_split) {
    initial_split_tabs = GetTabHandlesInSplit(tab->GetSplit().value());
  }

  if (initial_index != final_index) {
    FixOpeners(initial_index);
  }

  // TODO(crbug.com/469501104): Make MoveTabRecursive support splits, then
  // replace ReverseSplit with it.
  TabStripSelectionChange selection = CreateSelectionChange(selection_model_);
  if (move_within_split) {
    contents_data_->ReverseSplit(tab->GetSplit().value());
  } else {
    contents_data_->MoveTabRecursive(initial_index, final_index, group, pin);
  }

  UpdateSelectionModelForMove(initial_index, final_index, select_after_move);

  CompleteModelUpdateTransaction();

  UpdateNewSelectionState(selection, selection_model_);

  // Send all the notifications.
  if (initial_index != final_index) {
    SendMoveNotificationForTab(initial_index, final_index, tab, selection);
  }

  if (move_within_split) {
    NotifySplitTabContentsUpdated(
        tab->GetSplit().value(), initial_split_tabs,
        GetTabHandlesInSplit(tab->GetSplit().value()));
  }

  if (initial_pinned_state != tab->IsPinned()) {
    for (auto& observer : observers_) {
      observer.OnTabPinnedStateChanged(tab->GetHandle());
    }
  }

  if (group_model_) {
    if (initial_group != tab->GetGroup()) {
      TabGroupStateChanged(tab, initial_group, tab->GetGroup());
    } else if (initial_group.has_value()) {
      TabGroup* const tab_group =
          group_model_->GetTabGroup(initial_group.value());
      tab_group->MoveTab();
    }
  }

  MaybeUpdateFocusModeForMovedTab(tab, initial_pinned_state,
                                  initial_focused_group);
}

void TabStripModel::MoveTabsToIndexImpl(
    const std::vector<int>& tab_indices,
    int destination_index,
    const std::optional<tab_groups::TabGroupId> group) {
  if (tab_indices.empty()) {
    return;
  }

  tabs::TabCollection::TypeEnumSet retain_collection_types = {
      tabs::TabCollection::Type::SPLIT, tabs::TabCollection::Type::GROUP};

  const int pinned_tab_count = IndexOfFirstNonPinnedTab();
  const bool pin = IsTabPinned(tab_indices[0]);
  const bool all_tabs_pinned = std::all_of(
      tab_indices.begin(), tab_indices.end(),
      [pinned_tab_count](int index) { return index < pinned_tab_count; });
  const bool all_tabs_unpinned = std::all_of(
      tab_indices.begin(), tab_indices.end(),
      [pinned_tab_count](int index) { return index >= pinned_tab_count; });

  CHECK(all_tabs_pinned || all_tabs_unpinned);
  CHECK(std::ranges::is_sorted(tab_indices));

  // Moving all tabs of `group` into `group` is a no-op at its current start
  // index; otherwise delegate to `MoveGroupToImpl()`. Moving a strict superset
  // of `group` into `group` drops `GROUP` retention so `MoveTabsRecursive()`
  // does not skip `group` while searching for the destination collection.
  if (group.has_value() && group_model_ &&
      group_model_->ContainsTabGroup(*group)) {
    const gfx::Range group_range =
        group_model_->GetTabGroup(*group)->ListTabs();
    const int group_start = base::checked_cast<int>(group_range.start());
    const int group_end = base::checked_cast<int>(group_range.end());
    const auto group_indices = std::views::iota(group_start, group_end);
    if (std::ranges::equal(tab_indices, group_indices)) {
      if (destination_index != group_start) {
        MoveGroupToImpl(*group, destination_index);
      }
      return;
    }
    if (std::ranges::includes(tab_indices, group_indices)) {
      retain_collection_types = {tabs::TabCollection::Type::SPLIT};
    }
  }

  // Update `contents_data`.
  MoveTabsWithNotifications(
      tab_indices, destination_index,
      base::BindOnce(&tabs::TabStripCollection::MoveTabsRecursive,
                     base::Unretained(contents_data_.get()), tab_indices,
                     destination_index, group, pin, retain_collection_types));
}

void TabStripModel::TabGroupStateChanged(
    tabs::TabInterface* tab,
    const std::optional<tab_groups::TabGroupId> initial_group,
    const std::optional<tab_groups::TabGroupId> new_group) {
  if (!group_model_) {
    return;
  }

  if (initial_group == new_group) {
    return;
  }

  const tabs::TabHandle tab_handle = tab->GetHandle();

  if (initial_group.has_value()) {
    TabGroup* tab_group = group_model_->GetTabGroup(initial_group.value());
    tab_group->RemoveTab();

    // Send the observation
    NotifyTabGroupedStateChanged(initial_group, std::nullopt, tab_handle);

    // If the group model must be deleted, then do that at this point.
    if (tab_group->IsEmpty()) {
      if (selection_model_.focused_group() == initial_group) {
        ExitFocusModeImpl(
            GetIndexOfTab(tab) == kNoTab
                ? TabGroupFocusExitReason::kLastTabClosed
                : TabGroupFocusExitReason::kLastTabRemovedFromGroup);
      }
      NotifyTabGroupClosed(initial_group.value());
      group_model_->RemoveTabGroup(initial_group.value(),
                                   base::PassKey<TabStripModel>());
      CompleteModelUpdateTransaction();
      contents_data_->CloseDetachedTabGroup(initial_group.value());
      selection_model_.InvalidateListSelectionModel(
          base::PassKey<TabStripModel>());
    }
  }

  if (!new_group.has_value()) {
    return;
  }

  TabGroup* tab_group = group_model_->GetTabGroup(new_group.value());

  // Use IsEmpty() method as it relies on the tab_count_ maintained by  the
  // TabGroup object. Any method that relies on the model for this would be
  // wrong since the model is already updated.
  const bool is_group_empty = tab_group->IsEmpty();

  // Update the group model.
  tab_group->AddTab();

  // Send the observations.
  if (is_group_empty) {
    NotifyTabGroupCreated(new_group.value());
  }

  NotifyTabGroupedStateChanged(std::nullopt, new_group, tab_handle);

  // TODO(398256328): Look into replacing the empty visual change with
  // providing the right initial value or migrating clients to working with
  // TabGroupChange::kCreated.
  if (is_group_empty) {
    TabGroupChange::VisualsChange visuals;
    NotifyTabGroupVisualsChanged(new_group.value(), visuals);
  }
}

void TabStripModel::MaybeUpdateFocusModeForMovedTab(
    tabs::TabInterface* tab,
    bool initial_pinned_state,
    const std::optional<tab_groups::TabGroupId>& initial_focused_group) {
  if (tab != selection_model_.active_tab()) {
    return;
  }

  if (!initial_focused_group.has_value()) {
    return;
  }

  // If the active tab is still valid in the focused group (in the group or
  // pinned), do not exit focus mode.
  if (tabs::TabStripModelSelectionState::IsTabValidInFocusedGroup(
          tab, initial_focused_group)) {
    return;
  }

  ExitFocusModeImpl(initial_pinned_state
                        ? TabGroupFocusExitReason::kUnpinActiveTab
                        : TabGroupFocusExitReason::kActiveTabGroupOperation);
}

void TabStripModel::CompleteModelUpdateTransaction() {
  contents_data_->ValidateData();

  // Send the notifications for the root collection.
  contents_data_->DispatchPendingNotifications();

  if (empty()) {
    return;
  }

  tabs::TabInterface* active_tab = selection_model_.active_tab();
  CHECK(active_tab);

  // Check if the selected tab indices are valid.
  selection_model_.InvalidateListSelectionModel(base::PassKey<TabStripModel>());
  const ui::ListSelectionModel::SelectedIndices selected_indices =
      selection_model_.GetListSelectionModel().selected_indices();

  std::set<split_tabs::SplitTabId> selected_splits;
  for (auto selection : selected_indices) {
    // Check if the selected tab indices are valid.
    const tabs::TabInterface* tab = GetTabAtIndex(selection);
    CHECK(tab);

    if (tab->IsSplit()) {
      selected_splits.insert(tab->GetSplit().value());
    }
  }

  // For all splits that have at least one tab selected, check that all tabs are
  // selected.
  for (split_tabs::SplitTabId split_id : selected_splits) {
    std::vector<tabs::TabInterface*> tabs_in_split =
        GetSplitData(split_id)->ListTabs();
    CHECK(std::ranges::all_of(tabs_in_split, [this](tabs::TabInterface* tab) {
      return selection_model_.IsSelected(tab);
    }));
  }
}

void TabStripModel::SendMoveNotificationForTab(
    int index,
    int to_position,
    tabs::TabInterface* tab,
    const TabStripSelectionChange& selection_change) {
  TabStripModelChange::Move move;
  move.tab = tab;
  move.handle = tab->GetHandle();
  move.contents = tab->GetContents();
  move.from_index = index;
  move.to_index = to_position;
  TabStripModelChange change(move);
  OnChange(change, selection_change);
}

void TabStripModel::UpdateSelectionModelForMove(int initial_index,
                                                int final_index,
                                                bool select_after_move) {
  if (initial_index == final_index) {
    return;
  }

  tabs::TabInterface* tab_final = GetTabAtIndex(final_index);
  if (!selection_model_.IsSelected(tab_final) && select_after_move) {
    SetSelectedTab(selection_model_, tab_final);
  }
  selection_model_.InvalidateListSelectionModel(base::PassKey<TabStripModel>());
}

void TabStripModel::UpdateSelectionModelForMoves(
    const std::vector<int>& tab_indices,
    int destination_index) {
  selection_model_.InvalidateListSelectionModel(base::PassKey<TabStripModel>());
}

void TabStripModel::SetSelectedIndex(
    tabs::TabStripModelSelectionState& selection_state,
    int index) {
  tabs::TabInterface* tab = GetTabAtIndex(index);
  SetSelectedTab(selection_state, tab);
}

void TabStripModel::SetSelectedTab(
    tabs::TabStripModelSelectionState& selection_state,
    tabs::TabInterface* tab) {
  selection_state.SetSelectedTabs({tab}, tab, tab);

  if (std::optional<split_tabs::SplitTabId> split_id = tab->GetSplit();
      split_id.has_value()) {
    std::vector<tabs::TabInterface*> tabs =
        GetSplitData(split_id.value())->ListTabs();
    selection_state.AppendTabsToSelection({tabs.begin(), tabs.end()});
  }
}

std::vector<tabs::TabInterface*>
TabStripModel::GetSelectionRangeFromAnchorToTab(tabs::TabInterface* tab) {
  CHECK(tab);
  if (!selection_model_.anchor_tab()) {
    if (std::optional<split_tabs::SplitTabId> split_id = tab->GetSplit();
        split_id.has_value()) {
      return GetSplitData(split_id.value())->ListTabs();
    } else {
      return {tab};
    }
  }

  tabs::TabInterface* start_tab = selection_model_.anchor_tab();
  tabs::TabInterface* end_tab = tab;

  if (GetIndexOfTab(start_tab) > GetIndexOfTab(end_tab)) {
    std::swap(start_tab, end_tab);
  }

  // If the starting tab is part of a split, get the first tab in the split.
  if (std::optional<split_tabs::SplitTabId> split_id = start_tab->GetSplit();
      split_id.has_value()) {
    start_tab = GetSplitData(split_id.value())->ListTabs().front();
  }

  // If the ending tab is part of a split, get the last tab in the split.
  if (std::optional<split_tabs::SplitTabId> split_id = end_tab->GetSplit();
      split_id.has_value()) {
    end_tab = GetSplitData(split_id.value())->ListTabs().back();
  }

  std::vector<tabs::TabInterface*> tabs = GetTabRange(start_tab, end_tab);
  // Skip hidden tabs outside the focused group when range-selecting between two
  // tabs that keep focus mode active (e.g. a pinned tab and a focused tab).
  if (const std::optional<tab_groups::TabGroupId> focused_group =
          GetFocusedGroup();
      focused_group.has_value() &&
      tabs::TabStripModelSelectionState::IsTabValidInFocusedGroup(
          tab, focused_group) &&
      tabs::TabStripModelSelectionState::IsTabValidInFocusedGroup(
          selection_model_.anchor_tab(), focused_group)) {
    std::erase_if(tabs, [focused_group](const tabs::TabInterface* candidate) {
      return !tabs::TabStripModelSelectionState::IsTabValidInFocusedGroup(
          candidate, focused_group);
    });
  }
  return tabs;
}

std::vector<std::pair<int, int>> TabStripModel::CalculateIncrementalTabMoves(
    const std::vector<int>& tab_indices,
    int destination_index) const {
  std::vector<std::pair<int, int>> source_and_target_indices_to_move_left;
  std::vector<std::pair<int, int>> source_and_target_indices_to_move_right;

  // We want a sequence of moves that moves each tab directly from its
  // initial index to its final index. This is possible if and only if
  // every move maintains the same relative order of the moving tabs.
  // We do this by splitting the tabs based on which direction they're
  // moving, then moving them in the correct order within each group.
  int tab_destination_index = destination_index;
  for (int source_index : tab_indices) {
    if (source_index < tab_destination_index) {
      source_and_target_indices_to_move_right.emplace_back(
          source_index, tab_destination_index++);
    } else {
      source_and_target_indices_to_move_left.emplace_back(
          source_index, tab_destination_index++);
    }
  }

  std::vector<std::pair<int, int>> moved_indices;
  std::copy(source_and_target_indices_to_move_right.rbegin(),
            source_and_target_indices_to_move_right.rend(),
            std::back_inserter(moved_indices));

  std::copy(source_and_target_indices_to_move_left.begin(),
            source_and_target_indices_to_move_left.end(),
            std::back_inserter(moved_indices));

  return moved_indices;
}

std::vector<TabStripModel::MoveNotification>
TabStripModel::PrepareTabsToMoveToIndex(const std::vector<int>& tab_indices,
                                        int destination_index) {
  const std::vector<std::pair<int, int>> moved_indices =
      CalculateIncrementalTabMoves(tab_indices, destination_index);
  std::vector<MoveNotification> notifications;

  UpdateSelectionModelForMoves(tab_indices, destination_index);
  const TabStripSelectionChange unchanged_selection =
      CreateSelectionChange(selection_model_);
  for (std::pair<int, int> move : moved_indices) {
    if (move.first != move.second) {
      FixOpeners(move.first);
    }

    TabStripSelectionChange selection = (move.first == move.second)
                                            ? TabStripSelectionChange()
                                            : unchanged_selection;

    const tabs::TabInterface* const tab = GetTabAtIndex(move.first);
    const MoveNotification notification = {move.first, tab->GetGroup(),
                                           tab->IsPinned(), tab, selection};
    notifications.push_back(notification);
  }

  return notifications;
}

void TabStripModel::SetTabsPinned(std::vector<int> indices, bool pinned) {
  // `indices` are given in ascending order. If pinning, process the indices as
  // is, since when moving the tab at `index` to the left, this will not change
  // the tabs that are pointed to by indices larger than `index`. Similarly, if
  // unpinning, process the indices in descending order.
  if (!pinned) {
    std::ranges::reverse(indices);
  }

  // When we see a tab that is part of a split, do not move it until we look
  // forward and see if all the tabs in the split are in indices. If so, move
  // the whole split, otherwise move the tabs individually. Splits are
  // contiguous, so once we stop seeing a split, we will not see it again,
  // therefore we dont have to worry about processing the same split twice.
  size_t next_i;
  for (size_t i = 0; i < indices.size(); i = next_i) {
    next_i = i + 1;

    int index = indices[i];
    if (IsTabPinned(index) == pinned) {
      continue;
    }

    tabs::TabInterface* tab = GetTabAtIndex(index);

    if (tab->IsSplit()) {
      tabs::SplitTabCollection* split =
          contents_data_->GetSplitTabCollection(tab->GetSplit().value());

      // Fast forward until we are no longer in the split.
      while (next_i < indices.size() &&
             next_i < i + split->TabCountRecursive() &&
             GetTabAtIndex(indices[next_i])->GetSplit() == tab->GetSplit()) {
        next_i++;
      }

      if (next_i == i + split->TabCountRecursive()) {
        SetSplitPinnedImpl(split, pinned);
      } else {
        for (size_t j = i; j < next_i; j++) {
          SetTabPinnedImpl(indices[j], pinned);
        }
      }
    } else {
      SetTabPinnedImpl(index, pinned);
    }
  }
}

int TabStripModel::SetTabPinnedImpl(int index, bool pinned) {
  if (pinned && selection_model_.focused_group().has_value()) {
    had_pinned_tabs_in_focus_session_ = true;
  }

  const int final_index =
      pinned ? IndexOfFirstNonPinnedTab() : IndexOfFirstNonPinnedTab() - 1;

  MoveTabToIndexImpl(index, final_index, std::nullopt, pinned, false);
  return final_index;
}

void TabStripModel::SetSplitPinnedImpl(tabs::SplitTabCollection* split,
                                       bool pinned) {
  if (pinned && selection_model_.focused_group().has_value()) {
    had_pinned_tabs_in_focus_session_ = true;
  }
  static constexpr tabs::TabCollection::TypeEnumSet kRetainCollectionTypes = {
      tabs::TabCollection::Type::SPLIT};
  std::vector<tabs::TabInterface*> tabs = split->GetTabsRecursive();
  std::vector<int> tab_indices = {};
  for (size_t index = GetIndexOfTab(tabs[0]); tabs::TabInterface* _ : tabs) {
    tab_indices.push_back(index++);
  }
  const int destination_index = pinned
                                    ? IndexOfFirstNonPinnedTab()
                                    : IndexOfFirstNonPinnedTab() - tabs.size();

  MoveTabsWithNotifications(
      tab_indices, destination_index,
      base::BindOnce(&tabs::TabStripCollection::MoveTabsRecursive,
                     base::Unretained(contents_data_.get()), tab_indices,
                     destination_index, std::nullopt, pinned,
                     kRetainCollectionTypes));
}

void TabStripModel::MoveTabsWithNotifications(
    std::vector<int> tab_indices,
    int destination_index,
    base::OnceClosure execute_tabs_move_operation) {
  const std::optional<tab_groups::TabGroupId> initial_focused_group =
      GetFocusedGroup();
  const std::vector<MoveNotification> notifications =
      PrepareTabsToMoveToIndex(tab_indices, destination_index);

  std::move(execute_tabs_move_operation).Run();

  UpdateSelectionModelForMoves(tab_indices, destination_index);

  CompleteModelUpdateTransaction();

  tabs::TabInterface* moved_active_tab = nullptr;
  bool active_tab_initial_pinned = false;
  for (const auto& notification : notifications) {
    const int final_index = GetIndexOfTab(notification.tab);
    tabs::TabInterface* tab = GetTabAtIndex(final_index);
    if (notification.initial_index != final_index) {
      SendMoveNotificationForTab(notification.initial_index, final_index, tab,
                                 notification.selection_change);
    }

    if (group_model_) {
      if (notification.intial_group != tab->GetGroup()) {
        TabGroupStateChanged(tab, notification.intial_group, tab->GetGroup());
      } else if (notification.intial_group.has_value()) {
        TabGroup* const tab_group =
            group_model_->GetTabGroup(notification.intial_group.value());
        tab_group->MoveTab();
      }
    }

    if (notification.initial_pinned != tab->IsPinned()) {
      for (auto& observer : observers_) {
        observer.OnTabPinnedStateChanged(tab->GetHandle());
      }
    }

    if (tab == selection_model_.active_tab()) {
      moved_active_tab = tab;
      active_tab_initial_pinned = notification.initial_pinned;
    }
  }

  if (moved_active_tab) {
    MaybeUpdateFocusModeForMovedTab(moved_active_tab, active_tab_initial_pinned,
                                    initial_focused_group);
  }
}

// Sets the sound content setting for each site for `tabs` and reconciles any
// per-tab mute overrides (such as those set by extensions via `chrome.tabs`,
// AppleScript, or the tab-strip audio indicator).
//
// Chrome's default desktop UI only exposes site-level "Mute site" / "Unmute
// site" actions, while per-tab mute states override site rules in
// `SoundContentSettingObserver`. `WillContextMenuMuteSites()` therefore
// reflects a tab's per-tab state when one is set, flipping the menu action so
// users can always recover from a per-tab mute or unmute:
//
//   * If the site already matches `mute` (for example, a tab was muted by an
//     extension or AppleScript while its site is unmuted and the user picks
//     "Unmute site", or a tab was unmuted while its site is muted and the user
//     picks "Mute site"), leave `HostContentSettingsMap` untouched and only
//     clear that tab's per-tab override so it follows the site rule again.
//   * If the site does not match `mute` (normal site muting/unmuting, or when
//     a tab has a per-tab override that already agrees with the site setting),
//     update `HostContentSettingsMap` first and then clear any remaining
//     per-tab override on that tab so `SoundContentSettingObserver` cannot
//     ignore the user's action (as it otherwise would for extension,
//     AppleScript, or audio-indicator mutes).
void TabStripModel::SetSitesMuted(const std::vector<tabs::TabHandle>& tabs,
                                  bool mute) const {
  for (tabs::TabHandle handle : tabs) {
    tabs::TabInterface* tab = handle.Get();
    if (!tab || static_cast<tabs::TabModel*>(tab)->owning_model() != this) {
      continue;
    }
    content::WebContents* web_contents = tab->GetContents();
    CHECK(web_contents);
    GURL url = web_contents->GetLastCommittedURL();

    // `GetLastCommittedURL` could return an empty URL if no navigation has
    // occurred yet.
    if (url.is_empty()) {
      continue;
    }

    if (url.SchemeIs(content::kChromeUIScheme)) {
      // chrome:// URLs don't have content settings but can be muted, so just
      // mute the WebContents. This also clears any per-tab override (e.g.
      // from an extension or AppleScript).
      SetTabAudioMuted(web_contents, mute,
                       TabMutedReason::kContentSettingChrome, std::string());
      continue;
    }

    if (IsSiteMuted(handle) != mute) {
      Profile* profile =
          Profile::FromBrowserContext(web_contents->GetBrowserContext());
      HostContentSettingsMap* map =
          HostContentSettingsMapFactory::GetForProfile(profile);
      ContentSetting setting =
          mute ? CONTENT_SETTING_BLOCK : CONTENT_SETTING_ALLOW;

      // The goal is to only add the site URL to the exception list if
      // the request behavior differs from the default value or if there is an
      // existing less specific rule (i.e. wildcards) in the exception list.
      bool needs_explicit_setting = true;
      if (!profile->IsPrimaryOTRProfileWithRegularParent()) {
        // Using default setting value below clears the setting from the
        // exception list for the site URL if it exists.
        map->SetContentSettingDefaultScope(url, url, ContentSettingsType::SOUND,
                                           CONTENT_SETTING_DEFAULT);

        // If the current setting matches the desired setting after clearing the
        // site URL from the exception list we can simply skip; otherwise we
        // will add the site URL to the exception list.
        if (setting ==
            map->GetContentSetting(url, url, ContentSettingsType::SOUND)) {
          needs_explicit_setting = false;
        }
      }
      if (needs_explicit_setting) {
        // Adds the site URL to the exception list for the setting.
        map->SetContentSettingDefaultScope(url, url, ContentSettingsType::SOUND,
                                           setting);
      }
    }

    // Clear any per-tab mute override on this tab, resetting it to follow site
    // rules via `TabMutedReason::kContentSetting`. Done after updating
    // `HostContentSettingsMap` so clearing an exception to
    // `CONTENT_SETTING_DEFAULT` above cannot transiently flip the tab's mute
    // state before the final setting is written, and so we skip a redundant
    // call when `SoundContentSettingObserver` already updated the tab.
    //
    // Pass `IsSiteMuted(handle)` rather than `mute` so the tab's audio state
    // always matches the effective site content setting even when
    // `HostContentSettingsMap::SetContentSettingDefaultScope()` could not apply
    // `mute` (for example, on `about:blank` or `data:` URLs without valid
    // content-setting patterns, or when a higher-precedence provider such as
    // `chrome.contentSettings.sound` shadows user prefs).
    tab = handle.Get();
    if (tab && static_cast<tabs::TabModel*>(tab)->owning_model() == this &&
        HasTabMuteOverride(handle)) {
      SetTabAudioMuted(tab->GetContents(), IsSiteMuted(handle),
                       TabMutedReason::kContentSetting, std::string());
    }
  }
}

void TabStripModel::FixOpeners(int index) {
  tabs::TabModel* old_tab = GetTabModelAtIndex(index);
  tabs::TabInterface* new_opener = old_tab ? old_tab->opener() : nullptr;

  for (tabs::TabInterface* tab : *this) {
    auto* tab_model = static_cast<tabs::TabModel*>(tab);
    if (tab_model->opener() != old_tab) {
      continue;
    }

    // Ensure a tab isn't its own opener.
    tab_model->set_opener(new_opener == tab_model ? nullptr : new_opener);
  }

  // Sanity check that none of the tabs' openers refer `old_tab` or
  // themselves.
  CHECK(
      [&]() {
        return std::none_of(begin(), end(), [&](tabs::TabInterface* tab) {
          tabs::TabInterface* opener =
              static_cast<tabs::TabModel*>(tab)->opener();
          return opener == old_tab || opener == tab;
        });
      }(),
      base::NotFatalUntil::M162);
}

std::optional<tab_groups::TabGroupId> TabStripModel::GetGroupToAssign(
    int index,
    int to_position) {
  CHECK(ContainsIndex(index));
  CHECK(ContainsIndex(to_position));

  tabs::TabInterface* tab_to_move = GetTabAtIndex(index);

  if (!group_model_) {
    return std::nullopt;
  }

  std::optional<tab_groups::TabGroupId> new_left_group;
  std::optional<tab_groups::TabGroupId> new_right_group;

  if (to_position > index) {
    new_left_group = GetTabGroupForTab(to_position);
    new_right_group = GetTabGroupForTab(to_position + 1);
  } else if (to_position < index) {
    new_left_group = GetTabGroupForTab(to_position - 1);
    new_right_group = GetTabGroupForTab(to_position);
  }

  if (tab_to_move->GetGroup() != new_left_group &&
      tab_to_move->GetGroup() != new_right_group) {
    if (new_left_group == new_right_group && new_left_group.has_value()) {
      // The tab is in the middle of an existing group, so add it to that group.
      return new_left_group;
    } else if (tab_to_move->GetGroup().has_value() &&
               group_model_->GetTabGroup(tab_to_move->GetGroup().value())
                       ->tab_count() > 1) {
      // The tab is between groups and its group is non-contiguous, so clear
      // this tab's group.
      return std::nullopt;
    }
  }

  return tab_to_move->GetGroup();
}

std::optional<const tab_groups::TabGroupId> TabStripModel::FindGroupIdFor(
    const tabs::TabCollection::Handle& collection_handle) const {
  return contents_data_->FindGroupIdFor(collection_handle,
                                        base::PassKey<TabStripModel>());
}

int TabStripModel::GetTabIndexAfterClosing(int index,
                                           const gfx::Range& block_tabs) const {
  CHECK(!block_tabs.Contains(gfx::Range(index)));

  const int last_tab_in_block = static_cast<int>(block_tabs.end() - 1);

  if (index > last_tab_in_block) {
    index = index - static_cast<int>(block_tabs.length());
    CHECK(index >= 0);
  }

  return index;
}

void TabStripModel::OnActiveTabChanged(
    const TabStripSelectionChange& selection) {
  if (!selection.active_tab_changed() || empty()) {
    return;
  }

  const tabs::TabInterface* const old_tab = selection.old_state.active_tab();
  const tabs::TabInterface* const new_tab = selection.new_state.active_tab();
  const tabs::TabInterface* old_opener = nullptr;
  int reason = selection.reason;

  if (new_tab->GetGroup()) {
    group_model_->OnTabGroupActivated(*(new_tab->GetGroup()),
                                      base::PassKey<TabStripModel>());
  }

  if (old_tab) {
    const int index = GetIndexOfTab(old_tab);
    if (index != TabStripModel::kNoTab) {
      // When switching away from a tab, the tab preview system may want to
      // capture an updated preview image. This must be done before any changes
      // are made to the old contents, and while the contents are still visible.
      //
      // It's possible this could be done with a separate TabStripModelObserver,
      // but then it would be possible for a different observer to jump in front
      // and modify the WebContents, so for now, do it here.
      auto* const thumbnail_helper =
          ThumbnailTabHelper::From(GetTabModelAtIndex(index));
      if (thumbnail_helper) {
        thumbnail_helper->CaptureThumbnailOnTabBackgrounded();
      }

      old_opener = GetOpenerOfTabAt(index);

      // Forget the opener relationship if it needs to be reset whenever the
      // active tab changes (see comment in TabStripModel::AddWebContents, where
      // the flag is set).
      if (GetTabModelAtIndex(index)->reset_opener_on_active_tab_change()) {
        ForgetOpener(old_tab->GetContents());
      }
    }
  }
  CHECK(selection.new_state.active_tab(), base::NotFatalUntil::M162);
  const tabs::TabInterface* const new_opener =
      GetOpenerOfTab(selection.new_state.active_tab_handle());

  if ((reason & TabStripModelObserver::CHANGE_REASON_USER_GESTURE) &&
      new_opener != old_opener &&
      ((old_tab == nullptr && new_opener == nullptr) ||
       new_opener != old_tab) &&
      ((new_tab == nullptr && old_opener == nullptr) ||
       old_opener != new_tab)) {
    ForgetAllOpeners();
  }
}

bool TabStripModel::IsTabClosable(const tabs::TabInterface* tab) const {
  return !tab || delegate_->IsTabClosable(tab);
}

int TabStripModel::DetermineInsertionIndex(ui::PageTransition transition,
                                           bool foreground) {
  int tab_count = count();
  if (!tab_count) {
    return 0;
  }

  if (ui::PageTransitionCoreTypeIs(transition, ui::PAGE_TRANSITION_LINK) &&
      active_index() != -1) {
    if (foreground) {
      // If the page was opened in the foreground by a link click in another
      // tab, insert it adjacent to the tab that opened that link.
      return active_index() + 1;
    }
    content::WebContents* const opener = GetActiveWebContents();
    // Figure out the last tab opened by the current tab.
    const int index = GetIndexOfLastWebContentsOpenedBy(opener, active_index());
    // If no such tab exists, simply place next to the current tab.
    if (index == TabStripModel::kNoTab) {
      return active_index() + 1;
    }

    // Normally we'd add the tab immediately after the most recent tab
    // associated with `opener`. However, if there is a group discontinuity
    // between the active tab and where we'd like to place the tab, we'll place
    // it just before the discontinuity instead (see crbug.com/40789226).
    const auto opener_group = GetTabGroupForTab(active_index());
    for (int i = active_index() + 1; i <= index; ++i) {
      // Insert before the first tab that differs in group.
      if (GetTabGroupForTab(i) != opener_group) {
        return i;
      }
    }
    // If there is no discontinuity, add after the last tab already associated
    // with the opener.
    return index + 1;
  }
  // In other cases, such as Ctrl+T, open at the end of the strip.
  return count();
}

void TabStripModel::GroupCloseStopped(const tab_groups::TabGroupId& group) {
  delegate_->GroupCloseStopped(group);

  gfx::Range tabs_in_group = group_model_->GetTabGroup(group)->ListTabs();
  RemoveFromGroup(tabs_in_group.ToIntVector());
}

std::optional<int> TabStripModel::DetermineNewSelectedIndex(
    tabs::ChildPtr tab_or_collection) const {
  int start_index;
  int block_size;

  if (std::holds_alternative<tabs::TabInterface*>(tab_or_collection)) {
    if (count() == 1) {
      return std::nullopt;
    }

    tabs::TabInterface* tab = std::get<tabs::TabInterface*>(tab_or_collection);
    start_index = GetIndexOfTab(tab);
    block_size = 1;
  } else {
    tabs::TabCollection* collection =
        std::get<tabs::TabCollection*>(tab_or_collection);

    if (count() == static_cast<int>(collection->TabCountRecursive())) {
      return std::nullopt;
    }

    CHECK(collection && collection->TabCountRecursive() > 0);
    start_index = GetIndexOfTab(collection->GetTabAtIndexRecursive(0));
    block_size = collection->TabCountRecursive();
  }

  const gfx::Range block_tabs =
      gfx::Range(start_index, start_index + block_size);

  // Applies the ranked preferences in order, considering only the tabs that the
  // caller deems selectable. `focused_group` restricts the candidates to the
  // tabs the user is allowed to activate while that group is focused; when it
  // is nullopt every tab outside the block is a candidate.
  auto find_candidate =
      [this, &block_tabs, start_index, block_size,
       &tab_or_collection](std::optional<tab_groups::TabGroupId> focused_group)
      -> std::optional<int> {
    // Focus mode is the only restriction that applies to a tab which is
    // otherwise a legitimate selection, so it is kept separate from the
    // visibility check below.
    auto is_valid_for_focus = [this, &focused_group](int index) {
      if (!ContainsIndex(index)) {
        return false;
      }
      return !focused_group.has_value() ||
             tabs::TabStripModelSelectionState::IsTabValidInFocusedGroup(
                 GetTabAtIndex(index), focused_group);
    };

    auto is_eligible = [this, &is_valid_for_focus](int index) {
      return !IsTabCollapsed(index) && is_valid_for_focus(index);
    };

    // First preference is a tab the block opened.
    int new_selected_index =
        GetIndexOfNextWebContentsOpenedBy(block_tabs, is_eligible);
    if (new_selected_index != kNoTab) {
      return GetTabIndexAfterClosing(new_selected_index, block_tabs);
    }

    // Second preference is a tab the block's opener opened.
    new_selected_index =
        GetIndexOfNextWebContentsOpenedByOpenerOf(block_tabs, is_eligible);
    if (new_selected_index != kNoTab) {
      return GetTabIndexAfterClosing(new_selected_index, block_tabs);
    }

    // Third preference is the block's opener.
    for (size_t i = block_tabs.start(); i < block_tabs.end(); ++i) {
      tabs::TabInterface* opener = GetTabModelAtIndex(i)->opener();
      int opener_index = opener ? GetIndexOfTab(opener) : kNoTab;
      if (opener_index != kNoTab &&
          !block_tabs.Contains(gfx::Range(opener_index)) &&
          is_eligible(opener_index)) {
        return GetTabIndexAfterClosing(opener_index, block_tabs);
      }
    }

    // Fourth preference is a tab that belongs in the same parent collection as
    // `tab_or_collection`. A sibling is used even when it is collapsed, because
    // the block itself was collapsed in that case, so only the focus
    // restriction applies here.
    const tabs::TabCollection* parent_collection_detached_object = nullptr;
    if (std::holds_alternative<tabs::TabInterface*>(tab_or_collection)) {
      tabs::TabInterface* tab =
          std::get<tabs::TabInterface*>(tab_or_collection);
      parent_collection_detached_object = tab->GetParentCollection();
    } else {
      tabs::TabCollection* collection =
          std::get<tabs::TabCollection*>(tab_or_collection);
      parent_collection_detached_object = collection->GetParentCollection();
    }

    // Check if either the right of the block is present in
    // `parent_collection_range` or the left of the block.
    if (parent_collection_detached_object->type() ==
            tabs::TabCollection::Type::GROUP ||
        parent_collection_detached_object->type() ==
            tabs::TabCollection::Type::SPLIT) {
      const int first_tab_index = GetIndexOfTab(
          parent_collection_detached_object->GetTabAtIndexRecursive(0));
      const gfx::Range parent_collection_range = gfx::Range(
          first_tab_index,
          first_tab_index +
              parent_collection_detached_object->TabCountRecursive());

      if (parent_collection_range.end() != block_tabs.end() &&
          is_valid_for_focus(start_index + block_size)) {
        return GetTabIndexAfterClosing(start_index + block_size, block_tabs);
      }

      if (parent_collection_range.start() != block_tabs.start() &&
          is_valid_for_focus(start_index - 1)) {
        return GetTabIndexAfterClosing(start_index - 1, block_tabs);
      }
    }

    // Try to pick an uncollapsed index.
    std::optional<int> next_available =
        GetNextExpandedActiveTab(block_tabs, is_eligible);
    if (next_available.has_value()) {
      return GetTabIndexAfterClosing(next_available.value(), block_tabs);
    }

    return std::nullopt;
  };

  // First search for a candidate valid under the current focus state
  // (restricted to the focused group's tabs and pinned tabs when a group is
  // focused). If a group is focused and no valid candidate remains (e.g. the
  // focused group is closing and there are no pinned tabs), focus mode is
  // ending so retry across all tabs.
  const std::optional<tab_groups::TabGroupId> focused_group = GetFocusedGroup();
  std::optional<int> new_selected_index = find_candidate(focused_group);
  if (!new_selected_index.has_value() && focused_group.has_value()) {
    new_selected_index = find_candidate(std::nullopt);
  }
  if (new_selected_index.has_value()) {
    return new_selected_index;
  }

  // Otherwise, prefer picking the tab after the last tab in the block.
  const int first_tab_in_block = static_cast<int>(block_tabs.start());
  const int last_tab_in_block = static_cast<int>(block_tabs.end() - 1);

  if (last_tab_in_block >= (count() - 1)) {
    return first_tab_in_block - 1;
  }

  return last_tab_in_block + 1 - block_tabs.length();
}

std::vector<tabs::TabHandle> TabStripModel::GetTabHandlesInSplit(
    split_tabs::SplitTabId split_id) const {
  std::vector<tabs::TabHandle> tab_handles;
  split_tabs::SplitTabData* split_data = GetSplitData(split_id);
  std::vector<tabs::TabInterface*> split_tabs = split_data->ListTabs();
  tab_handles.reserve(split_tabs.size());
  for (tabs::TabInterface* split_tab : split_tabs) {
    tab_handles.push_back(split_tab->GetHandle());
  }
  return tab_handles;
}

gfx::Range TabStripModel::GetIndexRangeOfSplit(
    split_tabs::SplitTabId split_id) const {
  split_tabs::SplitTabData* split_data = GetSplitData(split_id);
  return split_data->GetIndexRange();
}

std::optional<split_tabs::SplitTabId>
TabStripModel::InsertionBreaksSplitContiguity(int index) {
  CHECK(index >= 0 && index <= count());
  if (!ContainsIndex(index)) {
    return std::nullopt;
  }
  tabs::TabInterface* tab = GetTabAtIndex(index);
  if (tab->IsSplit() &&
      contents_data_->GetSplitTabCollection(tab->GetSplit().value())
              ->GetIndexOfTab(tab) > 0) {
    return tab->GetSplit();
  }
  return std::nullopt;
}

std::optional<split_tabs::SplitTabId> TabStripModel::MoveBreaksSplitContiguity(
    int start_index,
    int length,
    int final_index) const {
  // The logic for finding the previous and next tabs depends on
  //  the relative position of the start_index and final_index as the indices of
  //  the previous tab and next tab get updated if start_index < final_index but
  //  otherwise the ordering is the same.
  const int previous_tab_index =
      start_index < final_index ? final_index - 1 + length : final_index - 1;

  const int next_tab_index = previous_tab_index + 1;

  if (!ContainsIndex(previous_tab_index) || !ContainsIndex(next_tab_index)) {
    return std::nullopt;
  }

  std::optional<split_tabs::SplitTabId> previous_split =
      GetSplitForTab(previous_tab_index);
  std::optional<split_tabs::SplitTabId> next_split =
      GetSplitForTab(next_tab_index);

  // If both previous and next splits are nullopt this will return nullopt.
  return (previous_split == next_split) ? previous_split : std::nullopt;
}

void TabStripModel::MaybeRemoveSplitsForMove(
    int initial_index,
    int final_index,
    const std::optional<tab_groups::TabGroupId> group,
    bool pin) {
  tabs::TabInterface* const tab = GetTabAtIndex(initial_index);
  const bool pinned_state_changed = tab->IsPinned() != pin;
  const bool group_state_changed = tab->GetGroup() != group;

  // This expects the tab should move in the collection hierarchy tree.
  CHECK((initial_index != final_index) || pinned_state_changed ||
        group_state_changed);

  // If the move is within a split collection there is no need to remove any
  // split.
  if (tab->IsSplit() &&
      tab->GetSplit() == GetTabAtIndex(final_index)->GetSplit() &&
      !pinned_state_changed && !group_state_changed) {
    return;
  }

  // Remove the split of the origin tab if it is not moving within the
  // split collection.
  if (tab->IsSplit()) {
    RemoveSplitImpl(tab->GetSplit().value(),
                    SplitTabChange::SplitTabRemoveReason::kSplitTabRemoved);
  }

  // Maybe remove the split tab of the destination if it results in
  // discontiguity.
  std::optional<split_tabs::SplitTabId> destination_split =
      MoveBreaksSplitContiguity(initial_index, 1, final_index);

  if (destination_split.has_value()) {
    RemoveSplitImpl(destination_split.value(),
                    SplitTabChange::SplitTabRemoveReason::kSplitTabRemoved);
  }
}

void TabStripModel::MaybeRemoveSplitsForUpdate(
    const std::vector<int>& indices) {
  std::map<split_tabs::SplitTabId, size_t> num_tabs_per_split;

  for (int index : indices) {
    std::optional<split_tabs::SplitTabId> split = GetSplitForTab(index);
    if (!split.has_value()) {
      continue;
    }
    num_tabs_per_split[*split]++;
  }

  for (const auto& [split, count] : num_tabs_per_split) {
    if (count <
        contents_data_->GetSplitTabCollection(split)->TabCountRecursive()) {
      NotifyInactiveSplitTabWillBecomeHidden(split);
      RemoveSplitImpl(split,
                      SplitTabChange::SplitTabRemoveReason::kSplitTabRemoved);
    }
  }
}

void TabStripModel::MaybeExitFocusModeForUpdate(
    const std::vector<int>& indices) {
  std::optional<tab_groups::TabGroupId> focused_group = GetFocusedGroup();
  if (!focused_group.has_value()) {
    return;
  }

  int focused_tabs_in_update = 0;
  bool active_tab_in_update = false;
  for (int index : indices) {
    if (GetTabGroupForTab(index) != focused_group) {
      continue;
    }
    focused_tabs_in_update++;
    if (GetTabAtIndex(index) == selection_model_.active_tab()) {
      active_tab_in_update = true;
    }
  }

  const TabGroup* group = group_model_->GetTabGroup(*focused_group);
  if (focused_tabs_in_update == group->tab_count()) {
    ExitFocusModeImpl(TabGroupFocusExitReason::kGroupUngrouped);
  } else if (active_tab_in_update) {
    ExitFocusModeImpl(TabGroupFocusExitReason::kActiveTabGroupOperation);
  }
}

void TabStripModel::CreateHistoricalSplitIfClosing(
    const std::vector<tabs::TabInterface*>& tabs,
    uint32_t close_types) {
  if (close_types & TabCloseTypes::CLOSE_CREATE_HISTORICAL_TAB) {
    std::map<split_tabs::SplitTabId, int> split_closing_counts;
    for (tabs::TabInterface* t : tabs) {
      std::optional<split_tabs::SplitTabId> split_id = t->GetSplit();
      if (split_id.has_value()) {
        split_closing_counts[split_id.value()]++;
      }
    }
    for (const auto& [split_id, count] : split_closing_counts) {
      if (count == 2) {
        delegate_->CreateHistoricalSplit(split_id);
      }
    }
  }
}

void TabStripModel::NotifyForegroundTabsWillEnterBackground() {
  for (tabs::TabInterface* tab : GetForegroundTabs()) {
    if (tab->IsActivated()) {
      static_cast<tabs::TabModel*>(GetActiveTab())
          ->WillDeactivate(base::PassKey<TabStripModel>());
    }
    static_cast<tabs::TabModel*>(tab)->WillBecomeHidden(
        base::PassKey<TabStripModel>());
  }
}

void TabStripModel::NotifyInactiveSplitTabWillBecomeHidden(
    split_tabs::SplitTabId split_id) {
  if (GetActiveTab()->GetSplit() != split_id) {
    return;
  }

  for (tabs::TabInterface* foreground_tab : GetForegroundTabs()) {
    if (!foreground_tab->IsActivated()) {
      static_cast<tabs::TabModel*>(foreground_tab)
          ->WillBecomeHidden(base::PassKey<TabStripModel>());
    }
  }
}

TabStripModel::ScopedTabStripModalUIImpl::ScopedTabStripModalUIImpl(
    TabStripModel* model)
    : model_(model) {
  CHECK(!model_->showing_modal_ui_);
  model_->showing_modal_ui_ = true;
}

TabStripModel::ScopedTabStripModalUIImpl::~ScopedTabStripModalUIImpl() {
  model_->showing_modal_ui_ = false;
}
