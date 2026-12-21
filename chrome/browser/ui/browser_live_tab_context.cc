// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/browser_live_tab_context.h"

#include <algorithm>
#include <memory>
#include <numeric>
#include <optional>
#include <utility>

#include "base/check_deref.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/to_string.h"
#include "base/token.h"
#include "base/uuid.h"
#include "base/values.h"
#include "chrome/browser/apps/app_service/web_contents_app_id_utils.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_panel_controller.h"
#include "chrome/browser/glic/glic_tab_restore_helper.h"
#include "chrome/browser/performance_manager/public/background_tab_loading_policy.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/sessions/session_service_utils.h"
#include "chrome/browser/sessions/tab_restore_service_factory.h"
#include "chrome/browser/tab_group_sync/tab_group_sync_service_factory.h"
#include "chrome/browser/ui/browser_commands.h"
#include "chrome/browser/ui/browser_init_state.h"
#include "chrome/browser/ui/browser_tab_strip_model_delegate.h"
#include "chrome/browser/ui/browser_tabrestore.h"
#include "chrome/browser/ui/browser_window.h"
#include "chrome/browser/ui/browser_window/public/browser_window_features.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/create_browser_window.h"
#include "chrome/browser/ui/browser_window/public/global_browser_collection.h"
#include "chrome/browser/ui/browser_window/public/profile_browser_collection.h"
#include "chrome/browser/ui/initial_webui/window_creation.h"
#include "chrome/browser/ui/sessions/session_tab_group_utils.h"
#include "chrome/browser/ui/tabs/saved_tab_groups/saved_tab_group_utils.h"
#include "chrome/browser/ui/tabs/tab_group_model.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/tabs/tab_strip_model_selection_state.h"
#include "chrome/browser/ui/tabs/vertical_tab_strip_state_controller.h"
#include "chrome/browser/ui/ui_features.h"
#include "chrome/browser/ui/window_metadata/window_metadata_controller.h"
#include "chrome/browser/web_applications/web_app_helpers.h"
#include "components/saved_tab_groups/public/features.h"
#include "components/saved_tab_groups/public/saved_tab_group.h"
#include "components/saved_tab_groups/public/tab_group_sync_service.h"
#include "components/saved_tab_groups/public/types.h"
#include "components/sessions/content/content_live_tab.h"
#include "components/sessions/content/content_platform_specific_tab_data.h"
#include "components/sessions/core/live_tab_context.h"
#include "components/sessions/core/session_id.h"
#include "components/sessions/core/session_types.h"
#include "components/sessions/core/tab_restore_service.h"
#include "components/split_tabs/split_tab_visual_data.h"
#include "components/tab_groups/tab_group_id.h"
#include "components/tab_groups/tab_group_visual_data.h"
#include "components/tabs/public/split_tab_data.h"
#include "components/tabs/public/tab_group.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/session_storage_namespace_handle.h"
#include "content/public/browser/web_contents.h"
#include "ui/base/mojom/window_show_state.mojom.h"

using content::NavigationController;
using content::SessionStorageNamespaceHandle;
using content::WebContents;

namespace {

// |app_name| can could be for an app that has been uninstalled. In that
// case we don't want to open an app window. Note that |app_name| is also used
// for other types of windows like dev tools and we always want to open an
// app window in those cases.
bool ShouldCreateAppWindowForAppName(Profile* profile,
                                     const std::string& app_name) {
  if (app_name.empty()) {
    return false;
  }

  // Only need to check that the app is installed if |app_name| is for a
  // platform app or web app. (|app_name| could also be for a devtools window.)
  const std::string app_id = web_app::GetAppIdFromApplicationName(app_name);
  if (app_id.empty()) {
    return true;
  }

  return apps::IsInstalledApp(profile, app_id);
}

sessions::LiveTabContext* GetLiveTabContext(BrowserWindowInterface* browser) {
  return browser && !browser->IsDeleteScheduled()
             ? BrowserLiveTabContext::From(browser)
             : nullptr;
}

// Returns the tab strip index at which to restore a tab closed from
// `index_in_group` of `group`. Resolving against the group's current range,
// rather than the tab strip, survives the group being reopened or moved to
// another window. An unknown or unreachable index lands at the end.
int GetInsertionIndexInGroup(const TabStripModel& tab_strip_model,
                             std::optional<tab_groups::TabGroupId> group,
                             int index_in_group) {
  const TabGroupModel* const group_model = tab_strip_model.group_model();
  if (!group.has_value() || !group_model ||
      !group_model->ContainsTabGroup(group.value())) {
    return tab_strip_model.count();
  }

  // An empty range means the group has no tabs or is detached; resolving
  // against it would put the tab at index 0, outside the group.
  const gfx::Range group_range =
      group_model->GetTabGroup(group.value())->ListTabs();
  if (group_range.is_empty()) {
    return tab_strip_model.count();
  }
  if (index_in_group < 0) {
    return static_cast<int>(group_range.end());
  }
  return std::min(static_cast<int>(group_range.start()) + index_in_group,
                  static_cast<int>(group_range.end()));
}

}  // namespace

DEFINE_USER_DATA(BrowserLiveTabContext);

// static
BrowserLiveTabContext* BrowserLiveTabContext::From(
    BrowserWindowInterface* browser) {
  return Get(browser->GetUnownedUserDataHost());
}

BrowserLiveTabContext::BrowserLiveTabContext(BrowserWindowInterface* browser,
                                             TabStripModel* tab_strip_model,
                                             Profile* profile,
                                             ui::BaseWindow* base_window,
                                             BrowserWindowInterface::Type type,
                                             const std::string& app_name,
                                             SessionID session_id)
    : scoped_unowned_user_data_(browser->GetUnownedUserDataHost(), *this),
      browser_(CHECK_DEREF(browser)),
      tab_strip_model_(CHECK_DEREF(tab_strip_model)),
      profile_(CHECK_DEREF(profile)),
      base_window_(CHECK_DEREF(base_window)),
      window_type_(WindowTypeForBrowserType(type)),
      app_name_(app_name),
      session_id_(session_id) {}

BrowserLiveTabContext::~BrowserLiveTabContext() {
  sessions::TabRestoreService* tab_restore_service =
      TabRestoreServiceFactory::GetForProfile(&profile_.get());
  if (tab_restore_service) {
    tab_restore_service->BrowserClosed(this);
  }
}

void BrowserLiveTabContext::ShowBrowserWindow() {
  base_window_->Show();
}

SessionID BrowserLiveTabContext::GetSessionID() const {
  return session_id_;
}

sessions::SessionWindow::WindowType BrowserLiveTabContext::GetWindowType()
    const {
  return window_type_;
}

int BrowserLiveTabContext::GetTabCount() const {
  return tab_strip_model_->count();
}

int BrowserLiveTabContext::GetSelectedIndex() const {
  return tab_strip_model_->active_index();
}

std::string BrowserLiveTabContext::GetAppName() const {
  return app_name_;
}

std::string BrowserLiveTabContext::GetUserTitle() const {
  return WindowMetadataController::From(&*browser_)->user_title();
}

sessions::LiveTab* BrowserLiveTabContext::GetLiveTabAt(int index) const {
  return sessions::ContentLiveTab::GetOrCreateForWebContents(
      tab_strip_model_->GetWebContentsAt(index));
}

sessions::LiveTab* BrowserLiveTabContext::GetActiveLiveTab() const {
  return sessions::ContentLiveTab::GetOrCreateForWebContents(
      tab_strip_model_->GetActiveWebContents());
}

std::map<std::string, std::string> BrowserLiveTabContext::GetExtraDataForTab(
    int index) const {
  std::map<std::string, std::string> extra_data;
  tabs::TabInterface* const tab = tab_strip_model_->GetTabAtIndex(index);

  glic::PopulateGlicExtraData(tab, &extra_data);
  if (auto* contextual_tasks_controller =
          contextual_tasks::ContextualTasksPanelController::From(
              &browser_.get())) {
    extra_data.merge(contextual_tasks_controller->GetTabRestoreData(tab));
  }

  return extra_data;
}

std::map<std::string, std::string>
BrowserLiveTabContext::GetExtraDataForWindow() const {
  std::map<std::string, std::string> data;

  auto* controller =
      tabs::VerticalTabStripStateController::From(&browser_.get());
  if (controller) {
    data[tabs::VerticalTabStripStateController::kCollapsedKey] =
        base::ToString(controller->IsCollapsed());
    data[tabs::VerticalTabStripStateController::kUncollapsedWidthKey] =
        base::NumberToString(controller->GetUncollapsedWidth());
  }

  if (base::FeatureList::IsEnabled(features::kTabGroupsFocusing)) {
    if (std::optional<tab_groups::TabGroupId> focused_group =
            session_tab_group_utils::GetPersistableFocusedGroup(
                *tab_strip_model_)) {
      data[tabs::TabStripModelSelectionState::kFocusedTabGroupIdKey] =
          focused_group->ToString();
    }
  }

  return data;
}

std::optional<tab_groups::TabGroupId> BrowserLiveTabContext::GetTabGroupForTab(
    int index) const {
  return tab_strip_model_->GetTabGroupForTab(index);
}

std::optional<split_tabs::SplitTabId> BrowserLiveTabContext::GetSplitForTab(
    int index) const {
  return tab_strip_model_->GetSplitForTab(index);
}

const tab_groups::TabGroupVisualData*
BrowserLiveTabContext::GetVisualDataForGroup(
    const tab_groups::TabGroupId& group) const {
  TabGroupModel* group_model = tab_strip_model_->group_model();
  CHECK(group_model);
  TabGroup* tab_group = group_model->GetTabGroup(group);
  CHECK(tab_group);
  return tab_group->visual_data();
}

const split_tabs::SplitTabVisualData*
BrowserLiveTabContext::GetVisualDataForSplit(
    const split_tabs::SplitTabId& split_id) const {
  if (!tab_strip_model_->ContainsSplit(split_id)) {
    return nullptr;
  }
  auto* split_data = tab_strip_model_->GetSplitData(split_id);
  return split_data ? split_data->visual_data() : nullptr;
}

const std::optional<base::Uuid>
BrowserLiveTabContext::GetSavedTabGroupIdForGroup(
    const tab_groups::TabGroupId& group) const {
  tab_groups::TabGroupSyncService* tab_group_service =
      tab_groups::TabGroupSyncServiceFactory::GetForProfile(&profile_.get());
  CHECK(tab_group_service);

  const std::optional<tab_groups::SavedTabGroup> saved_group =
      tab_group_service->GetGroup(group);

  return saved_group ? std::make_optional(saved_group->saved_guid())
                     : std::nullopt;
}

const std::optional<tab_groups::TabGroupId>
BrowserLiveTabContext::GetGroupIdForSavedGroup(const base::Uuid& saved) const {
  tab_groups::TabGroupSyncService* tab_group_service =
      tab_groups::TabGroupSyncServiceFactory::GetForProfile(&profile_.get());
  CHECK(tab_group_service);

  const std::optional<tab_groups::SavedTabGroup> saved_group =
      tab_group_service->GetGroup(saved);
  if (!saved_group || !saved_group->local_group_id().has_value()) {
    return std::nullopt;
  }

  const tab_groups::TabGroupId& local_group_id =
      saved_group->local_group_id().value();
  TabGroupModel* group_model = tab_strip_model_->group_model();
  // Check that the group is in the current tab strip model.
  if (group_model && group_model->ContainsTabGroup(local_group_id)) {
    return local_group_id;
  }

  return std::nullopt;
}

bool BrowserLiveTabContext::IsEphemeralTabGroup(
    const tab_groups::TabGroupId& group) const {
  return tab_strip_model_->IsEphemeralTabGroup(group);
}

bool BrowserLiveTabContext::IsTabPinned(int index) const {
  return tab_strip_model_->IsTabPinned(index);
}

void BrowserLiveTabContext::SetVisualDataForGroup(
    const tab_groups::TabGroupId& group,
    const tab_groups::TabGroupVisualData& visual_data) {
  TabGroupModel* group_model = tab_strip_model_->group_model();
  CHECK(group_model);
  CHECK(group_model->ContainsTabGroup(group));
  tab_strip_model_->ChangeTabGroupVisuals(group, std::move(visual_data));
}

const std::optional<tab_groups::TabGroupId>
BrowserLiveTabContext::GetInitialFocusedTabGroup() const {
  if (!base::FeatureList::IsEnabled(features::kTabGroupsFocusing) ||
      !tab_strip_model_->SupportsTabGroups()) {
    return std::nullopt;
  }
  BrowserInitState* browser_init_state = BrowserInitState::From(&*browser_);
  CHECK(browser_init_state);
  return browser_init_state->initial_focused_tab_group_id();
}

void BrowserLiveTabContext::SetFocusedTabGroup(
    const tab_groups::TabGroupId& group) {
  if (!base::FeatureList::IsEnabled(features::kTabGroupsFocusing) ||
      !tab_strip_model_->SupportsTabGroups()) {
    return;
  }
  if (tab_strip_model_->group_model()->ContainsTabGroup(group)) {
    tab_strip_model_->EnterFocusMode(group);
  }
}

const gfx::Rect BrowserLiveTabContext::GetRestoredBounds() const {
  return base_window_->GetRestoredBounds();
}

ui::mojom::WindowShowState BrowserLiveTabContext::GetRestoredState() const {
  return base_window_->GetRestoredState();
}

std::string BrowserLiveTabContext::GetWorkspace() const {
  return BrowserWindow::FromBrowser(&browser_.get())->GetWorkspace();
}

sessions::LiveTab* BrowserLiveTabContext::AddRestoredTab(
    const sessions::tab_restore::Tab& tab,
    int tab_index,
    bool select,
    bool is_restoring_group_or_window,
    sessions::tab_restore::Type original_session_type) {
  tab_groups::TabGroupSyncService* tab_group_service =
      tab_groups::TabGroupSyncServiceFactory::GetForProfile(&profile_.get());
  CHECK(tab_group_service);

  SessionStorageNamespaceHandle* storage_namespace =
      tab.platform_data
          ? static_cast<const sessions::ContentPlatformSpecificTabData*>(
                tab.platform_data.get())
                ->session_storage_namespace()
          : nullptr;

  // If the browser does not support tabs groups, restore the grouped tab as a
  // normal tab instead. See crbug.com/368139715.
  std::optional<tab_groups::TabGroupId> group_id =
      tab_strip_model_->SupportsTabGroups() ? tab.group : std::nullopt;
  if (!group_id.has_value() && tab.ephemeral_group.has_value() &&
      tab_strip_model_->SupportsTabGroups() &&
      tab_strip_model_->group_model() &&
      tab_strip_model_->group_model()->ContainsTabGroup(*tab.ephemeral_group)) {
    group_id = tab.ephemeral_group;
  }
  std::optional<base::Uuid> saved_group_id = tab.saved_group_id;
  content::WebContents* web_contents = nullptr;

  BrowserWindowInterface* const browser = &*browser_;
  const bool is_normal_tab = !group_id.has_value();
  const bool is_grouped_tab_unsaved =
      group_id.has_value() && !saved_group_id.has_value();
  const bool group_deleted_from_model =
      group_id.has_value() && saved_group_id.has_value() &&
      !tab_group_service->GetGroup(saved_group_id.value()).has_value();
  if (is_normal_tab || is_grouped_tab_unsaved || group_deleted_from_model) {
    // Add the tab to the browser.
    web_contents = chrome::AddRestoredTab(
        browser, tab.navigations, tab_index, tab.normalized_navigation_index(),
        tab.extension_app_id, group_id, select, tab.pinned, base::TimeTicks(),
        base::Time(), storage_namespace, tab.user_agent_override,
        tab.extra_data,
        /*from_session_restore=*/false, /*is_active_browser=*/std::nullopt);

    if (tab.group.has_value() && group_id.has_value() &&
        !tab_group_service->GetGroup(group_id.value()).has_value()) {
      // It's possible a tab's group was deleted or was unsaved before this tab
      // was restored. In that case, if the local group didn't become saved add
      // the visual metadata and save it manually.
      BrowserLiveTabContext::From(browser)->SetVisualDataForGroup(
          group_id.value(), tab.group_visual_data.value());
      tab_group_service->SaveGroup(
          tab_groups::SavedTabGroupUtils::CreateSavedTabGroupFromLocalId(
              tab.group.value()));
    }
  } else {
    std::optional<tab_groups::SavedTabGroup> saved_group =
        tab_group_service->GetGroup(saved_group_id.value());
    CHECK(saved_group);
    group_id = saved_group->local_group_id();

    if (group_id) {
      BrowserWindowInterface* const source_browser =
          tab_groups::SavedTabGroupUtils::GetBrowserWithTabGroupId(
              group_id.value());
      if (original_session_type == sessions::tab_restore::Type::GROUP) {
        tab_groups::SavedTabGroupUtils::FocusFirstTabOrWindowInOpenGroup(
            group_id.value());
      }

      // Move the group into `browser` if it is open in a different browser.
      if (source_browser != browser) {
        chrome::MoveGroupToExistingWindow(source_browser, browser,
                                          group_id.value());
      }
    } else {
      // Open the group in this browser if it is closed.
      group_id = tab_groups::SavedTabGroupUtils::OpenSavedTabGroup(
          browser, saved_group_id.value(),
          tab_groups::OpeningSource::kOpenedFromTabRestore);
      if (group_id.has_value() && select &&
          original_session_type == sessions::tab_restore::Type::GROUP) {
        tab_groups::SavedTabGroupUtils::FocusFirstTabOrWindowInOpenGroup(
            group_id.value());
      }
    }

    if (is_restoring_group_or_window) {
      // Open the saved tab group as-is if the tab is being restored from a
      // group or window context. This is to enforce that SavedTabGroups are
      // the source or truth.
      return nullptr;
    }

    // Mapped here rather than in the sessions layer because the group's range
    // is only known after it was opened or moved into `browser` above.
    // `tab_index` is unused: it indexes the tab strip, not the group.
    // TODO(crbug.com/486858673): `index_in_group` is not persisted, so a tab
    // restored after a restart still lands at the end of its group.
    const int insertion_index = GetInsertionIndexInGroup(
        *tab_strip_model_, group_id, tab.index_in_group);
    web_contents = chrome::AddRestoredTab(
        browser, tab.navigations, insertion_index,
        tab.normalized_navigation_index(), tab.extension_app_id, group_id,
        select, tab.pinned, base::TimeTicks(), base::Time(), storage_namespace,
        tab.user_agent_override, tab.extra_data,
        /*from_session_restore=*/false, /*is_active_browser=*/std::nullopt);
  }

  CHECK(web_contents);

  if (performance_manager::policies::CanScheduleLoadForRestoredTabs()) {
    performance_manager::policies::ScheduleLoadForRestoredTabs({web_contents});
  } else {
    // Load the tab manually if there's no BackgroundTabLoadingPolicy.
    web_contents->GetController().LoadIfNecessary();
  }
  return sessions::ContentLiveTab::GetOrCreateForWebContents(web_contents);
}

sessions::LiveTab* BrowserLiveTabContext::ReplaceRestoredTab(
    const sessions::tab_restore::Tab& tab) {
  const sessions::tab_restore::PlatformSpecificTabData* tab_platform_data =
      tab.platform_data.get();
  SessionStorageNamespaceHandle* storage_namespace =
      tab_platform_data
          ? static_cast<const sessions::ContentPlatformSpecificTabData*>(
                tab_platform_data)
                ->session_storage_namespace()
          : nullptr;

  WebContents* web_contents = chrome::ReplaceRestoredTab(
      &*browser_, tab.navigations, tab.normalized_navigation_index(),
      tab.extension_app_id, storage_namespace, tab.user_agent_override,
      tab.extra_data, false /* from_session_restore */);
  return sessions::ContentLiveTab::GetOrCreateForWebContents(web_contents);
}

void BrowserLiveTabContext::ReconstructSplit(
    sessions::LiveTab* leading_tab,
    sessions::LiveTab* trailing_tab,
    split_tabs::SplitTabId split_id,
    const split_tabs::SplitTabVisualData& visual_data) {
  auto* leading_content_tab =
      static_cast<sessions::ContentLiveTab*>(leading_tab);
  auto* trailing_content_tab =
      static_cast<sessions::ContentLiveTab*>(trailing_tab);

  const int leading_index = tab_strip_model_->GetIndexOfWebContents(
      &leading_content_tab->GetWebContents());
  const int trailing_index = tab_strip_model_->GetIndexOfWebContents(
      &trailing_content_tab->GetWebContents());

  // When restoring a window or group whose Saved Tab Group is already open,
  // `AddRestoredTab()` moves the live group (and any active split within it)
  // as-is. Do not attempt to recreate a split if either tab is already split.
  if (leading_index != TabStripModel::kNoTab &&
      trailing_index != TabStripModel::kNoTab &&
      !tab_strip_model_->GetTabAtIndex(leading_index)->IsSplit() &&
      !tab_strip_model_->GetTabAtIndex(trailing_index)->IsSplit()) {
    tab_strip_model_->RestoreSplit(split_id, {leading_index, trailing_index},
                                   visual_data);
  }
}

void BrowserLiveTabContext::CloseTab() {
  chrome::CloseTab(&*browser_);
}

// static
sessions::LiveTabContext* BrowserLiveTabContext::Create(
    Profile* profile,
    sessions::SessionWindow::WindowType type,
    const std::string& app_name,
    const gfx::Rect& bounds,
    ui::mojom::WindowShowState show_state,
    const std::string& workspace,
    const std::string& user_title,
    const std::map<std::string, std::string>& extra_data) {
  std::unique_ptr<BrowserWindowCreateParams> create_params;
  if (ShouldCreateAppWindowForAppName(profile, app_name)) {
    // Only trusted app popup windows should ever be restored.
    if (type == sessions::SessionWindow::TYPE_APP_POPUP) {
      create_params = std::make_unique<BrowserWindowCreateParams>(
          BrowserWindowCreateParams::CreateForAppPopup(
              app_name, /*trusted_source=*/true, bounds, profile,
              /*user_gesture=*/true));
    } else {
      create_params = std::make_unique<BrowserWindowCreateParams>(
          BrowserWindowCreateParams::CreateForApp(
              app_name, /*trusted_source=*/true, bounds, profile,
              /*user_gesture=*/true));
    }
  } else {
    create_params = std::make_unique<BrowserWindowCreateParams>(
        BrowserWindowCreateParams(profile, true));
    create_params->initial_bounds = bounds;
  }

  create_params->initial_show_state = show_state;
  create_params->initial_workspace = workspace;
  create_params->user_title = user_title;

  if (extra_data.contains(
          tabs::VerticalTabStripStateController::kCollapsedKey)) {
    create_params->vertical_tab_strip_collapsed =
        extra_data.at(tabs::VerticalTabStripStateController::kCollapsedKey) ==
        "true";
  }

  if (extra_data.contains(
          tabs::VerticalTabStripStateController::kUncollapsedWidthKey)) {
    int uncollapsed_width = 0;
    if (base::StringToInt(
            extra_data.at(
                tabs::VerticalTabStripStateController::kUncollapsedWidthKey),
            &uncollapsed_width)) {
      create_params->vertical_tab_strip_uncollapsed_width = uncollapsed_width;
    }
  }

  if (base::FeatureList::IsEnabled(features::kTabGroupsFocusing)) {
    auto it = extra_data.find(
        tabs::TabStripModelSelectionState::kFocusedTabGroupIdKey);
    if (it != extra_data.end()) {
      std::optional<base::Token> token = base::Token::FromString(it->second);
      if (token.has_value()) {
        create_params->focused_tab_group_id =
            tab_groups::TabGroupId::FromRawToken(*token);
      }
    }
  }

  BrowserWindowInterface* browser =
      initial_webui::CreateBrowserWindowAndRecordCreationSource(
          std::move(*create_params),
          initial_webui::NewWindowCreationSource::kSessionRestore);

  return GetLiveTabContext(browser);
}

// static
sessions::LiveTabContext* BrowserLiveTabContext::FindContextForWebContents(
    const WebContents* contents) {
  BrowserWindowInterface* const browser =
      GlobalBrowserCollection::GetInstance()->FindBrowserWithTab(contents);
  return GetLiveTabContext(browser);
}

// static
sessions::LiveTabContext* BrowserLiveTabContext::FindContextWithID(
    SessionID desired_id) {
  BrowserWindowInterface* const browser =
      GlobalBrowserCollection::GetInstance()->FindBrowserWithID(desired_id);
  return GetLiveTabContext(browser);
}

// static
sessions::LiveTabContext* BrowserLiveTabContext::FindContextWithGroup(
    tab_groups::TabGroupId group,
    Profile* profile) {
  CHECK(profile);
  BrowserWindowInterface* target_browser = nullptr;
  ProfileBrowserCollection::GetForProfile(profile)->ForEach(
      [&](BrowserWindowInterface* browser) {
        TabStripModel* const tab_strip_model = browser->GetTabStripModel();
        if (tab_strip_model->group_model() &&
            tab_strip_model->group_model()->ContainsTabGroup(group)) {
          target_browser = browser;
        }
        return !target_browser;
      });
  return GetLiveTabContext(target_browser);
}
