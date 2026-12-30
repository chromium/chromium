// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/tabs/recent_tabs_builder.h"

#include <algorithm>
#include <functional>
#include <iterator>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/check.h"
#include "base/containers/span.h"
#include "base/feature_list.h"
#include "base/notreached.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "chrome/app/chrome_command_ids.h"
#include "chrome/app/vector_icons/vector_icons.h"
#include "chrome/browser/favicon/favicon_utils.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/sessions/tab_restore_service_factory.h"
#include "chrome/browser/sync/device_info_sync_service_factory.h"
#include "chrome/browser/sync/session_sync_service_factory.h"
#include "chrome/browser/ui/accelerator_table.h"
#include "chrome/browser/ui/actions/chrome_action_id.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/side_panel/side_panel_ui.h"
#include "chrome/browser/ui/tabs/recent_tabs_sub_menu_model.h"
#include "chrome/browser/ui/tabs/remote_tabs_menu_util.h"
#include "chrome/browser/ui/tabs/tab_group_theme.h"
#include "chrome/browser/ui/toolbar/app_menu_model.h"
#include "chrome/browser/ui/ui_features.h"
#include "chrome/browser/ui/views/side_panel/history_clusters/history_clusters_side_panel_coordinator.h"
#include "chrome/browser/ui/views/side_panel/tabs_from_other_devices/tabs_from_other_devices_side_panel_coordinator.h"
#include "chrome/grit/generated_resources.h"
#include "components/history/core/common/pref_names.h"
#include "components/prefs/pref_service.h"
#include "components/sessions/core/session_types.h"
#include "components/sessions/core/tab_restore_service.h"
#include "components/signin/public/base/signin_switches.h"
#include "components/split_tabs/split_tab_id.h"
#include "components/split_tabs/split_tab_visual_data.h"
#include "components/strings/grit/components_strings.h"
#include "components/sync/base/features.h"
#include "components/sync_device_info/device_info.h"
#include "components/sync_device_info/device_info_sync_service.h"
#include "components/sync_device_info/device_info_tracker.h"
#include "components/sync_device_info/device_name_util.h"
#include "components/sync_device_info/local_device_info_provider.h"
#include "components/sync_sessions/open_tabs_ui_delegate.h"
#include "components/sync_sessions/session_sync_prefs.h"
#include "components/sync_sessions/session_sync_service.h"
#include "components/sync_sessions/synced_session.h"
#include "components/tab_groups/tab_group_id.h"
#include "components/vector_icons/vector_icons.h"
#include "content/public/browser/navigation_entry.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/models/image_model.h"
#include "ui/base/ui_base_features.h"
#include "ui/gfx/favicon_size.h"

namespace {

constexpr int kMaxLocalEntries = 8;
constexpr size_t kMaxSessionsToShow = 8;
// Tab caps per device in the "Other device tabs" menu depending on the number
// of remote devices.
constexpr size_t kMaxInlineTabsSingleDevice = 10;
constexpr size_t kMaxInlineTabsFewDevices = 5;
constexpr size_t kMaxInlineTabsManyDevices = 3;

using TabIterator =
    std::vector<std::unique_ptr<sessions::tab_restore::Tab>>::const_iterator;

bool SortSessionsByRecency(const sync_sessions::SyncedSession* s1,
                           const sync_sessions::SyncedSession* s2) {
  return s1->GetModifiedTime() > s2->GetModifiedTime();
}

ui::ImageModel CreateFavicon(const gfx::VectorIcon& icon) {
  return ui::ImageModel::FromVectorIcon(icon, ui::kColorMenuIcon,
                                        gfx::kFaviconSize);
}

std::u16string GetGroupItemLabel(const std::u16string& title, size_t num_tabs) {
  if (title.empty()) {
    return l10n_util::GetPluralStringFUTF16(IDS_RECENTLY_CLOSED_GROUP_UNNAMED,
                                            static_cast<int>(num_tabs));
  }
  std::u16string item_label = l10n_util::GetPluralStringFUTF16(
      IDS_RECENTLY_CLOSED_GROUP, static_cast<int>(num_tabs));
  return base::ReplaceStringPlaceholders(item_label, title, nullptr);
}

// Returns the title to show for a tab, falling back to the URL.
std::u16string GetTabTitle(
    const sessions::SerializedNavigationEntry& current_navigation) {
  return current_navigation.title().empty()
             ? base::UTF8ToUTF16(current_navigation.virtual_url().spec())
             : current_navigation.title();
}

RecentTabItem BuildTabItem(const sessions::tab_restore::Tab& tab,
                           bool show_group_minor_icon = false) {
  const sessions::SerializedNavigationEntry& current_navigation =
      tab.navigations.at(tab.normalized_navigation_index());

  RecentTabItem item(RecentTabItem::Type::kTab,
                     GetTabTitle(current_navigation));
  item.set_session_id(tab.id);
  item.set_url(current_navigation.virtual_url());
  item.set_icon(favicon::GetDefaultFaviconModel());
  item.set_is_local(true);

  if (show_group_minor_icon && tab.group_visual_data.has_value()) {
    const ui::ColorId color_id =
        GetTabGroupContextMenuColorId(tab.group_visual_data.value().color());
    constexpr int kIconSize = 12;
    item.set_minor_icon(ui::ImageModel::FromVectorIcon(
        features::IsRoundedIconsEnabled() ? kCircleFilledIcon
                                          : kTabGroupOldIcon,
        color_id, kIconSize));
  }

  return item;
}

RecentTabItem BuildForeignTabItem(const std::string& session_tag,
                                  const sessions::SessionTab& tab) {
  const sessions::SerializedNavigationEntry& current_navigation =
      tab.navigations.at(tab.normalized_navigation_index());

  RecentTabItem item(RecentTabItem::Type::kTab,
                     GetTabTitle(current_navigation));
  item.set_session_tag(session_tag);
  item.set_session_id(tab.tab_id);
  item.set_url(current_navigation.virtual_url());
  item.set_icon(favicon::GetDefaultFaviconModel());
  item.set_is_local(false);
  return item;
}

RecentTabItem BuildDeviceItem(const sync_sessions::SyncedSession& session) {
  RecentTabItem device_item(RecentTabItem::Type::kDevice,
                            base::UTF8ToUTF16(session.GetSessionName()));
  device_item.set_session_tag(session.GetSessionTag());
  device_item.set_device_form_factor(session.GetDeviceFormFactor());
  device_item.set_icon(remote_tabs_menu_util::GetDeviceFormFactorIcon(
      session.GetDeviceFormFactor()));
  return device_item;
}

RecentTabItem BuildManageVisibilityItem() {
  RecentTabItem item(
      RecentTabItem::Type::kCommand,
      l10n_util::GetStringUTF16(IDS_OTHER_DEVICE_TABS_MANAGE_VISIBILITY));
  item.set_action_id(kActionOtherDeviceTabsManageVisibility);
  item.set_icon(CreateFavicon(features::IsRoundedIconsEnabled()
                                  ? kSettingsIcon
                                  : kSettingsMenuOldIcon));
  return item;
}

RecentTabItem BuildShowTabsFromOtherDevicesSidePanelItem() {
  RecentTabItem item(
      RecentTabItem::Type::kCommand,
      l10n_util::GetStringUTF16(IDS_SIDE_PANEL_SHOW_TABS_FROM_OTHER_DEVICES));
  item.set_action_id(kActionSidePanelShowTabsFromOtherDevices);
  item.set_icon(CreateFavicon(features::IsRoundedIconsEnabled()
                                  ? kDevicesIcon
                                  : kDevicesChromeRefreshOldIcon));
  return item;
}

RecentTabItem BuildSplitItem(const sessions::tab_restore::Split& split) {
  std::u16string item_label =
      l10n_util::GetStringUTF16(IDS_RECENTLY_CLOSED_SPLIT);

  const gfx::VectorIcon* icon = nullptr;
  if (split.visual_data.split_layout() ==
      split_tabs::SplitTabLayout::kStacked) {
    icon = &kSplitScene2Icon;
  } else {
    icon = &(features::IsRoundedIconsEnabled() ? kSplitSceneIcon
                                               : kSplitSceneOldIcon);
  }

  RecentTabItem split_item(RecentTabItem::Type::kSplit, item_label);
  split_item.set_session_id(split.id);
  split_item.set_icon(CreateFavicon(*icon));

  RecentTabItem restore_cmd(RecentTabItem::Type::kSplit,
                            l10n_util::GetStringUTF16(IDS_RESTORE_SPLIT));
  restore_cmd.set_session_id(split.id);
  restore_cmd.set_icon(ui::ImageModel::FromVectorIcon(
      features::IsRoundedIconsEnabled() ? vector_icons::kOpenInNewFlippableIcon
                                        : vector_icons::kLaunchOldIcon,
      ui::kColorMenuIcon, gfx::kFaviconSize));
  split_item.add_child(std::move(restore_cmd));
  split_item.add_child(RecentTabItem(RecentTabItem::Type::kDivider, u""));

  for (const auto& tab : split.tabs) {
    split_item.add_child(BuildTabItem(*tab));
  }

  return split_item;
}

void BuildAndAddSplit(
    RecentTabItem& parent,
    TabIterator& it,
    TabIterator end,
    const std::map<split_tabs::SplitTabId,
                   std::unique_ptr<sessions::tab_restore::Split>>& split_tabs) {
  const split_tabs::SplitTabId split_id = (*it)->split_id.value();
  auto split_run_end = std::find_if(it, end, [&](const auto& t) {
    return !t->split_id.has_value() || t->split_id.value() != split_id;
  });
  CHECK(split_tabs.contains(split_id));
  const sessions::tab_restore::Split& split = *split_tabs.at(split_id);
  RecentTabItem split_item = BuildSplitItem(split);
  while (it != split_run_end) {
    split_item.add_child(BuildTabItem(**it));
    ++it;
  }
  parent.add_child(std::move(split_item));
}

RecentTabItem BuildStandaloneGroupItem(
    const sessions::tab_restore::Group& group,
    std::optional<size_t> tab_count_override = std::nullopt) {
  const size_t num_tabs = tab_count_override.value_or(group.tabs.size());
  std::u16string item_label =
      GetGroupItemLabel(group.visual_data.title(), num_tabs);
  const ui::ColorId color_id =
      GetTabGroupContextMenuColorId(group.visual_data.color());
  ui::ImageModel group_icon = ui::ImageModel::FromVectorIcon(
      features::IsRoundedIconsEnabled() ? kCircleFilledIcon : kTabGroupOldIcon,
      color_id, gfx::kFaviconSize);

  RecentTabItem group_item(RecentTabItem::Type::kGroup, item_label);
  group_item.set_session_id(group.id);
  group_item.set_icon(group_icon);

  RecentTabItem restore_cmd(RecentTabItem::Type::kCommand,
                            l10n_util::GetStringUTF16(IDS_RESTORE_GROUP));
  restore_cmd.set_session_id(group.id);
  restore_cmd.set_icon(ui::ImageModel::FromVectorIcon(
      features::IsRoundedIconsEnabled() ? vector_icons::kOpenInNewFlippableIcon
                                        : vector_icons::kLaunchOldIcon,
      ui::kColorMenuIcon, gfx::kFaviconSize));
  group_item.add_child(std::move(restore_cmd));
  group_item.add_child(RecentTabItem(RecentTabItem::Type::kDivider, u""));

  auto it = group.tabs.begin();
  const auto end = group.tabs.end();
  while (it != end) {
    if ((*it)->split_id.has_value()) {
      BuildAndAddSplit(group_item, it, end, group.split_tabs);
    } else {
      group_item.add_child(BuildTabItem(**it));
      ++it;
    }
  }

  return group_item;
}

void BuildAndAddWindowGroup(
    RecentTabItem& parent,
    TabIterator& it,
    TabIterator end,
    const std::map<tab_groups::TabGroupId,
                   std::unique_ptr<sessions::tab_restore::Group>>& tab_groups,
    const std::map<split_tabs::SplitTabId,
                   std::unique_ptr<sessions::tab_restore::Split>>& split_tabs) {
  const tab_groups::TabGroupId group_id = (*it)->group.value();
  auto group_run_end = std::find_if(it, end, [&](const auto& t) {
    return !t->group.has_value() || t->group.value() != group_id;
  });
  CHECK(tab_groups.contains(group_id));
  const sessions::tab_restore::Group& group = *tab_groups.at(group_id);
  const size_t num_tabs = static_cast<size_t>(std::distance(it, group_run_end));
  RecentTabItem group_item = BuildStandaloneGroupItem(group, num_tabs);
  while (it != group_run_end) {
    if ((*it)->split_id.has_value()) {
      BuildAndAddSplit(group_item, it, group_run_end, split_tabs);
    } else {
      group_item.add_child(BuildTabItem(**it));
      ++it;
    }
  }
  parent.add_child(std::move(group_item));
}

RecentTabItem BuildWindowItem(const sessions::tab_restore::Window& window) {
  std::u16string label = l10n_util::GetPluralStringFUTF16(
      IDS_RECENTLY_CLOSED_WINDOW, static_cast<int>(window.tabs.size()));

  RecentTabItem window_item(RecentTabItem::Type::kWindow, label);
  window_item.set_session_id(window.id);
  window_item.set_icon(CreateFavicon(
      features::IsRoundedIconsEnabled() ? kTabIcon : kTabOldIcon));

  RecentTabItem restore_cmd(RecentTabItem::Type::kCommand,
                            l10n_util::GetStringUTF16(IDS_RESTORE_WINDOW));
  restore_cmd.set_session_id(window.id);
  restore_cmd.set_icon(ui::ImageModel::FromVectorIcon(
      features::IsRoundedIconsEnabled() ? vector_icons::kOpenInNewFlippableIcon
                                        : vector_icons::kLaunchOldIcon,
      ui::kColorMenuIcon, gfx::kFaviconSize));
  window_item.add_child(std::move(restore_cmd));
  window_item.add_child(RecentTabItem(RecentTabItem::Type::kDivider, u""));

  auto it = window.tabs.begin();
  const auto end = window.tabs.end();
  while (it != end) {
    if ((*it)->group.has_value()) {
      BuildAndAddWindowGroup(window_item, it, end, window.tab_groups,
                             window.split_tabs);
    } else if ((*it)->split_id.has_value()) {
      BuildAndAddSplit(window_item, it, end, window.split_tabs);
    } else {
      window_item.add_child(BuildTabItem(**it));
      ++it;
    }
  }

  return window_item;
}

RecentTabItem BuildEntryItem(const sessions::tab_restore::Entry& entry) {
  switch (entry.type) {
    case sessions::tab_restore::Type::TAB:
      return BuildTabItem(static_cast<const sessions::tab_restore::Tab&>(entry),
                          /*show_group_minor_icon=*/true);
    case sessions::tab_restore::Type::WINDOW:
      return BuildWindowItem(
          static_cast<const sessions::tab_restore::Window&>(entry));
    case sessions::tab_restore::Type::GROUP:
      return BuildStandaloneGroupItem(
          static_cast<const sessions::tab_restore::Group&>(entry));
    case sessions::tab_restore::Type::SPLIT:
      return BuildSplitItem(
          static_cast<const sessions::tab_restore::Split&>(entry));
  }
  NOTREACHED();
}

// Appends header rows (and leading dividers when `items` is non-empty) for
// non-stale remote Chrome devices with history sync off that are not already
// represented in `sessions`, ordered most-recently-updated first. When
// `kDeviceTabVisibilitySettings` is enabled, hidden devices are skipped and
// `sessions` must contain only visible active sessions so hidden devices do
// not trigger channel suffixes during duplicate-name disambiguation.
void AppendHistorySyncOffDevices(
    Profile* profile,
    base::span<const sync_sessions::SyncedSession* const> sessions,
    std::vector<RecentTabItem>& items) {
  std::vector<const syncer::DeviceInfo*> history_sync_off_devices =
      remote_tabs_menu_util::GetVisibleHistorySyncOffDevices(profile, sessions);
  if (history_sync_off_devices.empty()) {
    return;
  }

  std::ranges::sort(history_sync_off_devices, std::greater(),
                    &syncer::DeviceInfo::last_updated_timestamp);

  syncer::DeviceInfoSyncService* device_info_sync_service =
      DeviceInfoSyncServiceFactory::GetForProfile(profile);
  CHECK(device_info_sync_service);
  syncer::DeviceInfoTracker* device_info_tracker =
      device_info_sync_service->GetDeviceInfoTracker();
  CHECK(device_info_tracker);
  // Include active synced devices in disambiguation so channel suffixes appear
  // when a history-sync-off device shares a base name with an active device.
  const size_t num_history_sync_off = history_sync_off_devices.size();
  for (const sync_sessions::SyncedSession* session : sessions) {
    if (const syncer::DeviceInfo* device =
            device_info_tracker->GetChromeDeviceInfo(
                session->GetSessionTag())) {
      history_sync_off_devices.push_back(device);
    }
  }

  const syncer::LocalDeviceInfoProvider* local_provider =
      device_info_sync_service->GetLocalDeviceInfoProvider();
  const syncer::DeviceInfo* local_device =
      local_provider ? local_provider->GetLocalDeviceInfo() : nullptr;
  const std::vector<std::string> display_names =
      syncer::GetDeviceDisplayNames(history_sync_off_devices, local_device);
  for (size_t i = 0; i < num_history_sync_off; ++i) {
    if (!items.empty()) {
      items.emplace_back(RecentTabItem::Type::kDivider, u"");
    }
    items.emplace_back(
        RecentTabItem::Type::kHeader,
        l10n_util::GetStringFUTF16(IDS_OTHER_DEVICE_TABS_HISTORY_SYNC_OFF,
                                   base::UTF8ToUTF16(display_names[i])));
  }
}

}  // namespace

RecentTabItem::RecentTabItem(Type type, std::u16string title)
    : type_(type), title_(std::move(title)) {}
RecentTabItem::RecentTabItem(const RecentTabItem&) = default;
RecentTabItem::RecentTabItem(RecentTabItem&&) = default;
RecentTabItem& RecentTabItem::operator=(const RecentTabItem&) = default;
RecentTabItem& RecentTabItem::operator=(RecentTabItem&&) = default;
RecentTabItem::~RecentTabItem() = default;

std::vector<RecentTabItem> RecentTabsBuilder::BuildRecentTabs(
    Profile* profile,
    BrowserWindowInterface* browser) {
  std::vector<RecentTabItem> items;
  if (!profile || !browser) {
    return items;
  }

  auto history_items = BuildHistoryEntries(profile, browser);
  items.insert(items.end(), std::make_move_iterator(history_items.begin()),
               std::make_move_iterator(history_items.end()));

  // When history saving is disabled by policy, don't populate local recently
  // closed tabs or synced tabs from other devices.
  if (profile->GetPrefs()->GetBoolean(prefs::kSavingBrowserHistoryDisabled)) {
    return items;
  }

  auto local_items = BuildLocalEntries(profile);
  if (!local_items.empty()) {
    items.emplace_back(RecentTabItem::Type::kDivider, u"");
    items.insert(items.end(), std::make_move_iterator(local_items.begin()),
                 std::make_move_iterator(local_items.end()));
  }

  auto remote_items = BuildRemoteEntries(profile);
  if (!remote_items.empty()) {
    items.emplace_back(RecentTabItem::Type::kDivider, u"");
    items.insert(items.end(), std::make_move_iterator(remote_items.begin()),
                 std::make_move_iterator(remote_items.end()));
  }

  return items;
}

std::vector<RecentTabItem> RecentTabsBuilder::BuildHistoryEntries(
    Profile* profile,
    BrowserWindowInterface* browser) {
  std::vector<RecentTabItem> items;
  if (!profile || !browser) {
    return items;
  }

  RecentTabItem history(RecentTabItem::Type::kCommand,
                        l10n_util::GetStringUTF16(IDS_HISTORY_SHOW_HISTORY));
  history.set_action_id(kActionShowHistory);
  history.set_icon(ui::ImageModel::FromVectorIcon(
      features::IsRoundedIconsEnabled()
          ? vector_icons::kHistoryIcon
          : vector_icons::kHistoryChromeRefreshOldIcon,
      ui::kColorMenuIcon, gfx::kFaviconSize));
  items.push_back(std::move(history));

  if (SidePanelUI::From(browser)) {
    if (HistoryClustersSidePanelCoordinator::IsSupported(profile)) {
      RecentTabItem clusters(
          RecentTabItem::Type::kCommand,
          l10n_util::GetStringUTF16(IDS_HISTORY_CLUSTERS_SHOW_SIDE_PANEL));
      clusters.set_action_id(kActionSidePanelShowHistoryCluster);
      clusters.set_icon(ui::ImageModel::FromVectorIcon(
          features::IsRoundedIconsEnabled()
              ? vector_icons::kHistoryIcon
              : vector_icons::kHistoryChromeRefreshOldIcon,
          ui::kColorMenuIcon, gfx::kFaviconSize));
      items.push_back(std::move(clusters));
    }

    // Omitted with kCrossDeviceTabsInAppMenu; "Tabs by device" owns it.
    if (TabsFromOtherDevicesSidePanelCoordinator::IsSupported(profile) &&
        !base::FeatureList::IsEnabled(syncer::kCrossDeviceTabsInAppMenu)) {
      items.push_back(BuildShowTabsFromOtherDevicesSidePanelItem());
    }
  }

  return items;
}

std::vector<RecentTabItem> RecentTabsBuilder::BuildLocalEntries(
    Profile* profile) {
  std::vector<RecentTabItem> items;
  if (!profile) {
    return items;
  }

  sessions::TabRestoreService* service =
      TabRestoreServiceFactory::GetForProfile(profile);

  ui::Accelerator accelerator;
  const bool has_accelerator =
      GetAcceleratorForCommandId(IDC_RESTORE_TAB, &accelerator);

  const bool is_empty = !service || service->entries().empty();

  RecentTabItem header_item(
      is_empty ? RecentTabItem::Type::kCommand : RecentTabItem::Type::kHeader,
      l10n_util::GetStringUTF16(IDS_RECENT_TABS));

  if (is_empty) {
    header_item.set_enabled(false);
    if (has_accelerator) {
      header_item.set_accelerator(accelerator);
    }
  }

  items.push_back(std::move(header_item));

  if (!service) {
    return items;
  }

  int added_count = 0;
  for (const auto& entry : service->entries()) {
    if (added_count == kMaxLocalEntries) {
      break;
    }

    RecentTabItem item = BuildEntryItem(*entry);

    if (added_count == 0 && has_accelerator) {
      if (!item.children().empty()) {
        item.children().front().set_accelerator(accelerator);
      } else {
        item.set_accelerator(accelerator);
        item.set_minor_icon(ui::ImageModel());
      }
    }

    items.push_back(std::move(item));
    ++added_count;
  }

  return items;
}

std::vector<RecentTabItem> RecentTabsBuilder::BuildRemoteEntries(
    Profile* profile) {
  std::vector<RecentTabItem> items;
  // With kCrossDeviceTabsInAppMenu, tabs from other devices are listed in a
  // dedicated app menu entry instead of the History submenu.
  if (base::FeatureList::IsEnabled(syncer::kCrossDeviceTabsInAppMenu) ||
      !profile ||
      !remote_tabs_menu_util::ShouldShowTabsFromOtherDevices(profile)) {
    return items;
  }

  items.emplace_back(RecentTabItem::Type::kHeader,
                     l10n_util::GetStringUTF16(IDS_YOUR_DEVICES));

  sync_sessions::SessionSyncService* session_sync_service =
      SessionSyncServiceFactory::GetInstance()->GetForProfile(profile);
  sync_sessions::OpenTabsUIDelegate* open_tabs =
      session_sync_service ? session_sync_service->GetOpenTabsUIDelegate()
                           : nullptr;

  std::vector<const sync_sessions::SyncedSession*> sessions =
      open_tabs ? open_tabs->GetAllForeignSessions(
                      sync_sessions::OpenTabsUIDelegate::ForeignSessionFilter::
                          kPresentable)
                : std::vector<const sync_sessions::SyncedSession*>();
  if (sessions.empty()) {
    if (open_tabs) {
      RecentTabItem no_tabs(
          RecentTabItem::Type::kCommand,
          l10n_util::GetStringUTF16(IDS_RECENT_TABS_NO_DEVICE_TABS));
      no_tabs.set_enabled(false);
      items.push_back(std::move(no_tabs));
    } else {
      RecentTabItem see_tabs(
          RecentTabItem::Type::kCommand,
          l10n_util::GetStringUTF16(IDS_RECENT_TABS_SEE_DEVICE_TABS));
      see_tabs.set_action_id(kActionRecentTabsSeeDeviceTabs);
      see_tabs.set_icon(ui::ImageModel::FromVectorIcon(
          features::IsRoundedIconsEnabled() ? vector_icons::kSyncIcon
                                            : kSyncRefreshOldIcon,
          ui::kColorMenuIcon, gfx::kFaviconSize));
      items.push_back(std::move(see_tabs));
    }
    return items;
  }

  std::sort(sessions.begin(), sessions.end(), SortSessionsByRecency);

  size_t num_sessions_added = 0;
  for (size_t i = 0;
       i < sessions.size() && num_sessions_added < kMaxSessionsToShow; ++i) {
    const sync_sessions::SyncedSession* session = sessions[i];
    const std::string& session_tag = session->GetSessionTag();

    std::vector<const sessions::SessionTab*> tabs_in_session =
        open_tabs->GetForeignSessionTabs(session_tag);
    if (tabs_in_session.empty()) {
      continue;
    }

    RecentTabItem device_item = BuildDeviceItem(*session);
    for (const auto* tab : tabs_in_session) {
      device_item.add_child(BuildForeignTabItem(session_tag, *tab));
    }

    items.push_back(std::move(device_item));
    ++num_sessions_added;
  }

  return items;
}

// static
std::vector<RecentTabItem> RecentTabsBuilder::BuildOtherDeviceTabs(
    BrowserWindowInterface* browser) {
  CHECK(browser);
  Profile* profile = browser->GetProfile();
  std::vector<RecentTabItem> items;
  switch (remote_tabs_menu_util::GetOtherDeviceTabsMenuState(profile)) {
    case remote_tabs_menu_util::OtherDeviceTabsMenuState::kHidden:
      return items;
    case remote_tabs_menu_util::OtherDeviceTabsMenuState::kHistorySyncOff: {
      items.emplace_back(RecentTabItem::Type::kHeader,
                         l10n_util::GetStringUTF16(
                             IDS_SEND_TAB_TO_SELF_NO_OTHER_DEVICE_FOUND_TITLE));
      RecentTabItem sync_history(
          RecentTabItem::Type::kCommand,
          l10n_util::GetStringUTF16(IDS_OTHER_DEVICE_TABS_SYNC_HISTORY));
      sync_history.set_action_id(kActionOtherDeviceTabsSyncHistory);
      sync_history.set_icon(CreateFavicon(features::IsRoundedIconsEnabled()
                                              ? vector_icons::kSyncIcon
                                              : kSyncRefreshOldIcon));
      items.push_back(std::move(sync_history));
      return items;
    }
    case remote_tabs_menu_util::OtherDeviceTabsMenuState::kAllDevicesHidden:
      items.emplace_back(
          RecentTabItem::Type::kHeader,
          l10n_util::GetStringUTF16(IDS_OTHER_DEVICE_TABS_NO_DEVICES_LISTED));
      items.push_back(BuildManageVisibilityItem());
      return items;
    case remote_tabs_menu_util::OtherDeviceTabsMenuState::kShowingTabs:
      break;
  }

  sync_sessions::SessionSyncService* session_sync_service =
      SessionSyncServiceFactory::GetForProfile(profile);
  sync_sessions::OpenTabsUIDelegate* open_tabs =
      session_sync_service ? session_sync_service->GetOpenTabsUIDelegate()
                           : nullptr;
  if (!open_tabs) {
    items.emplace_back(RecentTabItem::Type::kHeader,
                       l10n_util::GetStringUTF16(IDS_HISTORY_LOADING));
    return items;
  }
  const std::vector<const sync_sessions::SyncedSession*> sessions =
      remote_tabs_menu_util::GetVisibleForeignSessions(profile, *open_tabs);

  // `sessions` is already ordered by recency.
  // The more devices are listed, the fewer tabs each shows inline.
  const size_t max_inline_tabs =
      sessions.size() == 1 ? kMaxInlineTabsSingleDevice
                           : (sessions.size() <= 3 ? kMaxInlineTabsFewDevices
                                                   : kMaxInlineTabsManyDevices);
  for (const sync_sessions::SyncedSession* session : sessions) {
    const std::string& session_tag = session->GetSessionTag();
    if (!items.empty()) {
      items.emplace_back(RecentTabItem::Type::kDivider, u"");
    }
    std::vector<const sessions::SessionTab*> tabs =
        open_tabs->GetForeignSessionTabs(session_tag);
    if (tabs.empty()) {
      items.emplace_back(RecentTabItem::Type::kHeader,
                         l10n_util::GetStringFUTF16(
                             IDS_OTHER_DEVICE_TABS_NO_OPEN_TABS,
                             base::UTF8ToUTF16(session->GetSessionName())));
      continue;
    }
    items.emplace_back(RecentTabItem::Type::kHeader,
                       base::UTF8ToUTF16(session->GetSessionName()));
    const auto [inline_tabs, more_tabs] =
        base::span(tabs).split_at(std::min(tabs.size(), max_inline_tabs));
    for (const sessions::SessionTab* tab : inline_tabs) {
      items.push_back(BuildForeignTabItem(session_tag, *tab));
    }
    if (more_tabs.empty()) {
      continue;
    }
    RecentTabItem more_tabs_item(
        RecentTabItem::Type::kMoreTabs,
        l10n_util::GetPluralStringFUTF16(IDS_OTHER_DEVICE_TABS_SEE_MORE_TABS,
                                         static_cast<int>(more_tabs.size())));
    more_tabs_item.set_icon(remote_tabs_menu_util::GetDeviceFormFactorIcon(
        session->GetDeviceFormFactor()));
    for (const sessions::SessionTab* tab : more_tabs) {
      more_tabs_item.add_child(BuildForeignTabItem(session_tag, *tab));
    }
    items.push_back(std::move(more_tabs_item));
  }

  AppendHistorySyncOffDevices(profile, sessions, items);

  if (items.empty()) {
    items.emplace_back(RecentTabItem::Type::kHeader,
                       l10n_util::GetStringUTF16(
                           IDS_SEND_TAB_TO_SELF_NO_OTHER_DEVICE_FOUND_TITLE));
    if (switches::IsCrossDeviceSigninFromDesktopEnabled()) {
      RecentTabItem sign_in_on_phone(
          RecentTabItem::Type::kCommand,
          l10n_util::GetStringUTF16(IDS_SEND_TAB_TO_SELF_SIGN_IN_ON_PHONE));
      sign_in_on_phone.set_action_id(kActionOtherDeviceTabsSignInOnPhone);
      sign_in_on_phone.set_icon(CreateFavicon(
          features::IsRoundedIconsEnabled() ? kMobileIcon
                                            : kHardwareSmartphoneOldIcon));
      items.push_back(std::move(sign_in_on_phone));
    }
    return items;
  }

  if (!sessions.empty() && SidePanelUI::From(browser) &&
      TabsFromOtherDevicesSidePanelCoordinator::IsSupported(profile)) {
    items.emplace(items.begin(), RecentTabItem::Type::kDivider, u"");
    items.insert(items.begin(), BuildShowTabsFromOtherDevicesSidePanelItem());
  }

  if (sync_sessions::SessionSyncPrefs::IsDeviceTabVisibilityEnabled()) {
    items.emplace_back(RecentTabItem::Type::kDivider, u"");
    items.push_back(BuildManageVisibilityItem());
  }

  return items;
}
