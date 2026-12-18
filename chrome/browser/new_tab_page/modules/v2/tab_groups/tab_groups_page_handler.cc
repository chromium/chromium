// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/new_tab_page/modules/v2/tab_groups/tab_groups_page_handler.h"

#include <algorithm>
#include <optional>
#include <string>
#include <utility>

#include "base/check.h"
#include "base/feature_list.h"
#include "base/i18n/message_formatter.h"
#include "base/numerics/safe_conversions.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "base/uuid.h"
#include "chrome/app/chrome_command_ids.h"
#include "chrome/browser/collaboration/collaboration_service_factory.h"
#include "chrome/browser/new_tab_page/new_tab_page_util.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/sync/device_info_sync_service_factory.h"
#include "chrome/browser/tab_group_sync/tab_group_sync_service_factory.h"
#include "chrome/browser/ui/browser_command_controller.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/tabs/saved_tab_groups/saved_tab_group_utils.h"
#include "chrome/browser/ui/tabs/tab_group_deletion_dialog_controller.h"
#include "chrome/browser/ui/tabs/tab_group_model.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/tabs/tab_strip_model_delegate.h"
#include "chrome/browser/ui/views/data_sharing/data_sharing_bubble_controller.h"
#include "chrome/browser/ui/webui/webui_embedding_context.h"
#include "chrome/grit/generated_resources.h"
#include "components/collaboration/public/collaboration_service.h"
#include "components/data_sharing/public/group_data.h"
#include "components/prefs/pref_registry_simple.h"
#include "components/prefs/pref_service.h"
#include "components/saved_tab_groups/public/saved_tab_group.h"
#include "components/saved_tab_groups/public/saved_tab_group_tab.h"
#include "components/saved_tab_groups/public/tab_group_sync_service.h"
#include "components/saved_tab_groups/public/types.h"
#include "components/search/ntp_features.h"
#include "components/sync_device_info/device_info.h"
#include "components/sync_device_info/device_info_sync_service.h"
#include "components/sync_device_info/device_info_tracker.h"
#include "components/sync_device_info/local_device_info_provider.h"
#include "components/tab_groups/tab_group_color.h"
#include "components/tab_groups/tab_group_id.h"
#include "components/tab_groups/tab_group_visual_data.h"
#include "components/tabs/public/tab_group.h"
#include "content/public/browser/web_contents.h"
#include "ui/base/l10n/l10n_util.h"

namespace {

constexpr size_t kMaxFavicons = 4;

enum class TimeDimension {
  kDay = 0,
  kDays = 1,
  kWeek = 2,
  kWeeks = 3,
  kMaxValue = kWeeks,
};

bool IsGroupOpenInCurrentWindow(const tab_groups::SavedTabGroup& group,
                                BrowserWindowInterface* current_browser) {
  if (!current_browser || !group.local_group_id().has_value()) {
    return false;
  }
  const TabStripModel* tab_strip_model = current_browser->GetTabStripModel();
  return tab_strip_model && tab_strip_model->SupportsTabGroups() &&
         tab_strip_model->group_model()->ContainsTabGroup(
             *group.local_group_id());
}

// Returns the browser window whose tab strip contains the open `group`, or
// null if there is none. `current_browser` is checked first so that the common
// case does not need to walk every browser window.
BrowserWindowInterface* GetBrowserForTabGroup(
    const tab_groups::SavedTabGroup& group,
    BrowserWindowInterface* current_browser) {
  if (IsGroupOpenInCurrentWindow(group, current_browser)) {
    return current_browser;
  }
  return tab_groups::SavedTabGroupUtils::GetBrowserWithTabGroupId(
      *group.local_group_id());
}

// Returns the tab strip of `browser` if its tab groups can currently be
// modified, or null otherwise, e.g. while a tab is being dragged.
TabStripModel* GetEditableTabStripModel(BrowserWindowInterface* browser) {
  TabStripModel* tab_strip_model = browser->GetTabStripModel();
  if (!tab_strip_model || !tab_strip_model->SupportsTabGroups() ||
      !tab_strip_model->delegate() ||
      !tab_strip_model->delegate()->IsTabStripEditable()) {
    return nullptr;
  }
  return tab_strip_model;
}

// Returns the saved tab group with the given `id` if the widget may act on it.
std::optional<tab_groups::SavedTabGroup> GetGroupForWidgetAction(
    Profile* profile,
    tab_groups::TabGroupSyncService* service,
    const base::Uuid& id) {
  CHECK(id.is_valid());
  if (!ntp::IsWidgetPlatformEnabled(profile->GetPrefs()) || !service) {
    return std::nullopt;
  }
  // Unlike `GetGroup()`, `ReadAllGroups()` only returns the groups which are
  // surfaced to the user, so that the renderer cannot act on a group which
  // `GetSavedTabGroups()` would never send it, e.g. a hidden group.
  for (const tab_groups::SavedTabGroup* group : service->ReadAllGroups()) {
    if (group->saved_guid() != id) {
      continue;
    }
    if (group->saved_tabs().empty() || group->is_hidden()) {
      return std::nullopt;
    }
    return *group;
  }
  return std::nullopt;
}

// Returns false if the current user is a member of the shared `group` without
// being its owner, and true otherwise.
bool IsOwnerOfGroup(Profile* profile, const tab_groups::SavedTabGroup& group) {
  if (!tab_groups::SavedTabGroupUtils::SupportsSharedTabGroups() ||
      !group.is_shared_tab_group() || !group.collaboration_id().has_value()) {
    return true;
  }
  collaboration::CollaborationService* collaboration_service =
      collaboration::CollaborationServiceFactory::GetForProfile(profile);
  return !collaboration_service ||
         collaboration_service->GetCurrentUserRoleForGroup(
             data_sharing::GroupId(group.collaboration_id()->value())) !=
             data_sharing::MemberRole::kMember;
}

ntp::tab_groups::mojom::TabGroupPtr MakeTabGroup(
    const std::string& id,
    const std::string& title,
    const std::string& update_time,
    const std::optional<std::string>& device_name,
    const std::vector<GURL>& urls,
    int total_tabs,
    tab_groups::TabGroupColorId color_id,
    bool is_shared_tab_group,
    bool is_open,
    bool is_open_in_current_window,
    bool is_owner,
    std::vector<std::string> tab_titles) {
  auto group = ntp::tab_groups::mojom::TabGroup::New();
  group->id = id;
  group->title = title;
  group->update_time = update_time;
  group->device_name = device_name;
  group->color = color_id;
  group->favicon_urls.reserve(urls.size());
  for (const GURL& url : urls) {
    group->favicon_urls.emplace_back(url);
  }
  group->total_tab_count = total_tabs;
  group->is_shared_tab_group = is_shared_tab_group;
  group->is_open = is_open;
  group->is_open_in_current_window = is_open && is_open_in_current_window;
  group->is_owner = is_owner;
  group->tab_titles = std::move(tab_titles);
  return group;
}

std::u16string GetElapsedTimeText(base::Time update_time) {
  base::TimeDelta time_delta = base::Time::Now() - update_time;
  TimeDimension dimension;
  int num;
  if (time_delta < base::Days(1)) {
    return l10n_util::GetStringUTF16(IDS_NTP_MODULES_TAB_GROUPS_RECENTLY_USED);
  } else if (time_delta < base::Days(7)) {
    num = time_delta.InDays();
    dimension = (num == 1) ? TimeDimension::kDay : TimeDimension::kDays;
  } else {
    num = time_delta.InDays() / 7;
    dimension = (num == 1) ? TimeDimension::kWeek : TimeDimension::kWeeks;
  }

  return base::i18n::MessageFormatter::FormatWithNumberedArgs(
      l10n_util::GetStringFUTF16(IDS_NTP_MODULES_TAB_GROUPS_TIME_DELTA,
                                 base::UTF8ToUTF16(base::NumberToString(num))),
      static_cast<int>(dimension));
}

}  // namespace

TabGroupsPageHandler::TabGroupsPageHandler(
    mojo::PendingReceiver<ntp::tab_groups::mojom::PageHandler>
        pending_page_handler,
    content::WebContents* web_contents)
    : web_contents_(web_contents),
      profile_(Profile::FromBrowserContext(web_contents->GetBrowserContext())),
      page_handler_(this, std::move(pending_page_handler)) {
  CHECK(web_contents_, base::NotFatalUntil::M161);
  CHECK(profile_, base::NotFatalUntil::M161);
  tab_group_service_ =
      tab_groups::TabGroupSyncServiceFactory::GetForProfile(profile_);
  CHECK(tab_group_service_);
}

TabGroupsPageHandler::~TabGroupsPageHandler() = default;

void TabGroupsPageHandler::CreateNewTabGroup() {
  auto* browser_window = webui::GetBrowserWindowInterface(web_contents_);
  if (browser_window) {
    chrome::BrowserCommandController::From(browser_window)
        ->ExecuteCommand(IDC_CREATE_NEW_TAB_GROUP);
  }
}

std::vector<const tab_groups::SavedTabGroup*>
TabGroupsPageHandler::FilterActiveGroup(
    std::vector<const tab_groups::SavedTabGroup*> groups) {
  auto* bwi = webui::GetBrowserWindowInterface(web_contents_);
  if (!bwi) {
    return groups;
  }

  TabStripModel* tab_strip_model = bwi->GetTabStripModel();
  if (!tab_strip_model) {
    // No tab strip in this window type.
    return groups;
  }

  // Get the group ID of the currently active tab. This can be nullopt if the
  // active tab is not in any group.
  std::optional<tab_groups::TabGroupId> active_group_id =
      tab_strip_model->GetTabGroupForTab(tab_strip_model->active_index());

  // Filter the group that the active tab is in.
  if (active_group_id.has_value()) {
    groups.erase(
        std::remove_if(
            groups.begin(), groups.end(),
            [&active_group_id](const tab_groups::SavedTabGroup* group) {
              return group->local_group_id().has_value() &&
                     group->local_group_id().value() == active_group_id.value();
            }),
        groups.end());
  }

  return groups;
}

std::vector<const tab_groups::SavedTabGroup*>
TabGroupsPageHandler::GetMostRecentTabGroups(
    std::vector<const tab_groups::SavedTabGroup*> groups,
    size_t count) {
  if (groups.empty() || count == 0) {
    return {};
  }

  groups = FilterActiveGroup(groups);

  if (ntp::IsWidgetPlatformEnabled(profile_->GetPrefs())) {
    // Open groups first (current window, then other windows), then closed
    // groups; most recently updated first within each tier. Ties are broken by
    // GUID so that the order is deterministic.
    auto* current_browser = webui::GetBrowserWindowInterface(web_contents_);
    // Pair each group with whether it is open in the current window, so that
    // the window is only queried once per group rather than once per
    // comparison.
    std::vector<std::pair<const tab_groups::SavedTabGroup*, bool>> entries;
    entries.reserve(groups.size());
    for (const tab_groups::SavedTabGroup* group : groups) {
      entries.emplace_back(group,
                           IsGroupOpenInCurrentWindow(*group, current_browser));
    }
    std::sort(entries.begin(), entries.end(), [](const auto& a, const auto& b) {
      const bool a_open = a.first->local_group_id().has_value();
      const bool b_open = b.first->local_group_id().has_value();
      if (a_open != b_open) {
        return a_open;
      }
      if (a.second != b.second) {
        return a.second;
      }
      if (a.first->update_time() != b.first->update_time()) {
        return a.first->update_time() > b.first->update_time();
      }
      return a.first->saved_guid() < b.first->saved_guid();
    });
    std::transform(entries.begin(), entries.end(), groups.begin(),
                   [](const auto& entry) { return entry.first; });
  } else {
    // Sort the remaining groups by update time (most recent first).
    std::sort(groups.begin(), groups.end(),
              [](const tab_groups::SavedTabGroup* a,
                 const tab_groups::SavedTabGroup* b) {
                return a->update_time() > b->update_time();
              });
  }

  // Truncate the list to at most |count| groups.
  size_t size = std::min(count, groups.size());
  return std::vector<const tab_groups::SavedTabGroup*>(groups.begin(),
                                                       groups.begin() + size);
}

std::optional<std::string> TabGroupsPageHandler::GetDeviceName(
    const std::optional<std::string>& cache_guid) {
  if (!cache_guid.has_value()) {
    return std::nullopt;
  }

  syncer::DeviceInfoSyncService* device_info_sync_service =
      DeviceInfoSyncServiceFactory::GetForProfile(profile_);
  if (!device_info_sync_service) {
    return std::nullopt;
  }

  syncer::DeviceInfoTracker* device_info_tracker =
      device_info_sync_service->GetDeviceInfoTracker();
  // Return nothing if the tab group was last updated by the current device.
  if (!device_info_tracker ||
      device_info_tracker->IsRecentLocalCacheGuid(cache_guid.value())) {
    return std::nullopt;
  }

  const syncer::DeviceInfo* device_info =
      device_info_tracker->GetChromeDeviceInfo(cache_guid.value());
  if (!device_info) {
    return std::nullopt;
  }

  return device_info->client_name();
}

bool TabGroupsPageHandler::ShouldShowZeroState() {
  std::vector<const tab_groups::SavedTabGroup*> groups =
      tab_group_service_->ReadAllGroups();
  return base::FeatureList::IsEnabled(
             ntp_features::kNtpTabGroupsModuleZeroState) &&
         groups.empty();
}

std::vector<ntp::tab_groups::mojom::TabGroupPtr>
TabGroupsPageHandler::GetSavedTabGroups() {
  std::vector<const tab_groups::SavedTabGroup*> groups =
      tab_group_service_->ReadAllGroups();
  const bool widget_platform_enabled =
      ntp::IsWidgetPlatformEnabled(profile_->GetPrefs());
  // The legacy NTP module is capped by `kNtpTabGroupsModuleMaxGroupCountParam`.
  // The widget platform instead uses `kWidgetPlatformMaxGroupCount`, which
  // supports up to a 4-column, 3-row tab groups widget without truncating
  // early.
  static constexpr size_t kWidgetPlatformMaxGroupCount = 19;
  const size_t max_count =
      widget_platform_enabled
          ? kWidgetPlatformMaxGroupCount
          : base::saturated_cast<size_t>(
                ntp_features::kNtpTabGroupsModuleMaxGroupCountParam.Get());
  std::vector<const tab_groups::SavedTabGroup*> most_recent_groups =
      GetMostRecentTabGroups(groups, max_count);
  std::vector<ntp::tab_groups::mojom::TabGroupPtr> tab_groups_mojom;
  BrowserWindowInterface* const current_browser =
      widget_platform_enabled ? webui::GetBrowserWindowInterface(web_contents_)
                              : nullptr;

  for (const auto group : most_recent_groups) {
    // Compose a list of up to |kMaxFavicons| URLs.
    const std::vector<tab_groups::SavedTabGroupTab>& tabs = group->saved_tabs();
    const size_t list_size = std::min(kMaxFavicons, tabs.size());
    std::vector<GURL> favicon_urls;
    std::transform(
        tabs.begin(), tabs.begin() + list_size,
        std::back_inserter(favicon_urls),
        [](const tab_groups::SavedTabGroupTab& tab) { return tab.url(); });

    // Tab titles are only consumed by the widget platform.
    std::vector<std::string> tab_titles;
    if (widget_platform_enabled) {
      static constexpr size_t kMaxTabTitles = 3;
      tab_titles.reserve(std::min(kMaxTabTitles, tabs.size()));
      for (const tab_groups::SavedTabGroupTab& tab : tabs) {
        if (tab_titles.size() >= kMaxTabTitles) {
          break;
        }
        if (!tab.title().empty()) {
          tab_titles.push_back(base::UTF16ToUTF8(tab.title()));
        }
      }
    }

    // Set default name for unnamed groups, e.g., "1 tab", "3 tabs".
    std::string title =
        group->title().empty()
            ? l10n_util::GetPluralStringFUTF8(IDS_SAVED_TAB_GROUP_TABS_COUNT,
                                              group->saved_tabs().size())
            : base::UTF16ToUTF8(group->title());

    std::string update_time =
        base::UTF16ToUTF8(GetElapsedTimeText(group->update_time()));
    std::optional<std::string> device_name =
        GetDeviceName(group->last_updater_cache_guid());
    const bool is_open =
        widget_platform_enabled && group->local_group_id().has_value();
    const bool is_open_in_current_window =
        is_open && IsGroupOpenInCurrentWindow(*group, current_browser);
    // Ownership is only consumed by the widget platform.
    const bool is_owner =
        !widget_platform_enabled || IsOwnerOfGroup(profile_, *group);

    tab_groups_mojom.push_back(MakeTabGroup(
        group->saved_guid().AsLowercaseString(), title, update_time,
        device_name, favicon_urls, tabs.size(), group->color(),
        group->is_shared_tab_group(), is_open, is_open_in_current_window,
        is_owner, std::move(tab_titles)));
  }

  return tab_groups_mojom;
}

void TabGroupsPageHandler::GetTabGroups(GetTabGroupsCallback callback) {
  const std::string data_type_param = base::GetFieldTrialParamValueByFeature(
      ntp_features::kNtpTabGroupsModule,
      ntp_features::kNtpTabGroupsModuleDataParam);
  std::vector<ntp::tab_groups::mojom::TabGroupPtr> tab_groups_mojom;
  bool should_show_zero_state =
      data_type_param.empty()
          ? ShouldShowZeroState()
          : (data_type_param.find("Fake Zero State") != std::string::npos);

  if (data_type_param.empty()) {
    // Fetch real Tab Groups data.
    tab_groups_mojom = GetSavedTabGroups();
    // On the widget platform, also show the zero state when the only saved
    // group is the active tab's group, which is filtered out.
    if (tab_groups_mojom.empty() &&
        ntp::IsWidgetPlatformEnabled(profile_->GetPrefs())) {
      should_show_zero_state = true;
    }
  } else {
    // Generate fake data.
    if (data_type_param.find("Fake Data") != std::string::npos) {
      const bool widget_platform_enabled =
          ntp::IsWidgetPlatformEnabled(profile_->GetPrefs());
      tab_groups_mojom.push_back(MakeTabGroup(
          "0", "Tab Group 1 (3 tabs total)", "Recently used", "Test Device",
          std::vector<GURL>{GURL("https://www.google.com"),
                            GURL("https://www.google.com"),
                            GURL("https://www.google.com")},
          3, tab_groups::TabGroupColorId::kBlue, false,
          /*is_open=*/widget_platform_enabled,
          /*is_open_in_current_window=*/widget_platform_enabled,
          /*is_owner=*/true,
          widget_platform_enabled
              ? std::vector<std::string>{"Google", "Docs", "Calendar"}
              : std::vector<std::string>{}));

      tab_groups_mojom.push_back(MakeTabGroup(
          widget_platform_enabled ? "1" : "0", "Tab Group 2 (4 tabs total)",
          "Used 1 day ago", "Test Device",
          std::vector<GURL>{
              GURL("https://www.google.com"), GURL("https://www.google.com"),
              GURL("https://www.google.com"), GURL("https://www.google.com")},
          4, tab_groups::TabGroupColorId::kPurple, true,
          /*is_open=*/widget_platform_enabled,
          /*is_open_in_current_window=*/false, /*is_owner=*/true,
          widget_platform_enabled
              ? std::vector<std::string>{"Mail", "Chat", "Drive"}
              : std::vector<std::string>{}));

      tab_groups_mojom.push_back(MakeTabGroup(
          widget_platform_enabled ? "2" : "0", "Tab Group 3 (8 tabs total)",
          "Used 1 week ago", "Test Device",
          std::vector<GURL>{
              GURL("https://www.google.com"), GURL("https://www.google.com"),
              GURL("https://www.google.com"), GURL("https://www.google.com")},
          8, tab_groups::TabGroupColorId::kYellow, false, /*is_open=*/false,
          /*is_open_in_current_window=*/false, /*is_owner=*/true,
          widget_platform_enabled
              ? std::vector<std::string>{"Travel", "Flights", "Hotels"}
              : std::vector<std::string>{}));

      tab_groups_mojom.push_back(MakeTabGroup(
          widget_platform_enabled ? "3" : "0", "Tab Group 4 (199 tabs total)",
          "Used 2 weeks ago", std::nullopt,
          std::vector<GURL>{
              GURL("https://www.google.com"), GURL("https://www.google.com"),
              GURL("https://www.google.com"), GURL("https://www.google.com")},
          199, tab_groups::TabGroupColorId::kGreen, true, /*is_open=*/false,
          /*is_open_in_current_window=*/false, /*is_owner=*/true,
          widget_platform_enabled
              ? std::vector<std::string>{"Specs", "Design", "Notes"}
              : std::vector<std::string>{}));
    } else if (data_type_param.find("Fake Zero State") != std::string::npos) {
      // No-op: return empty vector to invoke the zero state card.
    }
  }

  std::move(callback).Run(std::move(tab_groups_mojom), should_show_zero_state);
}

void TabGroupsPageHandler::OpenTabGroup(const std::string& id) {
  const base::Uuid group_id = base::Uuid::ParseLowercase(id);
  const std::optional<tab_groups::SavedTabGroup> group =
      tab_group_service_->GetGroup(group_id);

  if (!group.has_value() || group->saved_tabs().empty()) {
    return;
  }

  auto* browser =
      webui::GetTabInterface(web_contents_)->GetBrowserWindowInterface();
  tab_groups::SavedTabGroupUtils::OpenSavedTabGroup(
      browser, group->saved_guid(),
      tab_groups::OpeningSource::kOpenedFromRevisitUi, tab_group_service_);
}

void TabGroupsPageHandler::CloseTabGroup(const base::Uuid& id) {
  const std::optional<tab_groups::SavedTabGroup> group =
      GetGroupForWidgetAction(profile_, tab_group_service_, id);
  if (!group.has_value() || !group->local_group_id().has_value()) {
    return;
  }

  BrowserWindowInterface* browser = GetBrowserForTabGroup(
      *group, webui::GetBrowserWindowInterface(web_contents_));
  if (!browser || !GetEditableTabStripModel(browser)) {
    return;
  }

  tab_groups::SavedTabGroupUtils::RemoveGroupFromTabstrip(
      browser, *group->local_group_id());
}

void TabGroupsPageHandler::RenameTabGroup(const base::Uuid& id,
                                          const std::string& title) {
  // The maximum length, in UTF-16 code units, of an accepted title.
  static constexpr size_t kMaxTabGroupTitleLength = 256;
  // The maximum size, in bytes, of `title` as sent by the renderer. This bounds
  // the work done on an untrusted string, and is large enough for any title of
  // `kMaxTabGroupTitleLength` code units along with surrounding whitespace.
  static constexpr size_t kMaxRawTitleBytes = 4096;
  if (title.size() > kMaxRawTitleBytes) {
    return;
  }

  std::u16string utf16_title;
  if (!base::UTF8ToUTF16(title, &utf16_title)) {
    return;
  }

  // Whitespace control characters (e.g. tabs and line breaks) are collapsed to
  // spaces; any control character left after that is rejected.
  const std::u16string trimmed_title = base::CollapseWhitespace(
      utf16_title, /*trim_sequences_with_line_breaks=*/false);
  if (trimmed_title.empty() || trimmed_title.size() > kMaxTabGroupTitleLength ||
      std::ranges::any_of(trimmed_title, [](char16_t ch) {
        return ch < 0x20 || (ch >= 0x7F && ch <= 0x9F);
      })) {
    return;
  }

  const std::optional<tab_groups::SavedTabGroup> group =
      GetGroupForWidgetAction(profile_, tab_group_service_, id);
  if (!group.has_value() || !group->local_group_id().has_value()) {
    return;
  }

  BrowserWindowInterface* browser = GetBrowserForTabGroup(
      *group, webui::GetBrowserWindowInterface(web_contents_));
  if (!browser) {
    return;
  }

  const tab_groups::LocalTabGroupID local_id = *group->local_group_id();
  TabStripModel* tab_strip_model = GetEditableTabStripModel(browser);
  if (!tab_strip_model) {
    return;
  }

  const TabGroup* tab_group =
      tab_strip_model->group_model()->GetTabGroup(local_id);
  if (!tab_group) {
    return;
  }
  tab_groups::TabGroupVisualData new_data(
      trimmed_title, tab_group->visual_data()->color(),
      tab_group->visual_data()->is_collapsed());
  tab_strip_model->ChangeTabGroupVisuals(local_id, new_data,
                                         /*is_customized=*/true);
}

void TabGroupsPageHandler::DeleteTabGroup(const base::Uuid& id) {
  const std::optional<tab_groups::SavedTabGroup> group =
      GetGroupForWidgetAction(profile_, tab_group_service_, id);
  if (!group.has_value()) {
    return;
  }

  auto* browser = webui::GetBrowserWindowInterface(web_contents_);
  if (!browser) {
    return;
  }

  // If the group is open in a window whose tab strip cannot currently be
  // edited (e.g. during a tab drag), avoid triggering a synchronous removal
  // when deletion confirmation is skipped.
  if (group->local_group_id().has_value()) {
    BrowserWindowInterface* group_browser =
        GetBrowserForTabGroup(*group, browser);
    if (!group_browser || !GetEditableTabStripModel(group_browser)) {
      return;
    }
  }

  if (tab_groups::SavedTabGroupUtils::SupportsSharedTabGroups() &&
      group->is_shared_tab_group()) {
    // Shared groups are deleted or left through the `CollaborationService`,
    // whose flow shows its UI through the `DataSharingBubbleController`.
    collaboration::CollaborationService* collaboration_service =
        collaboration::CollaborationServiceFactory::GetForProfile(profile_);
    if (!collaboration_service || !DataSharingBubbleController::From(browser) ||
        !group->collaboration_id().has_value()) {
      return;
    }
    // Only the owner can delete a shared group; other members leave it. The
    // role is unknown until the group data has loaded, in which case nothing
    // is done rather than starting a flow which may not match the user's role.
    switch (collaboration_service->GetCurrentUserRoleForGroup(
        data_sharing::GroupId(group->collaboration_id()->value()))) {
      case data_sharing::MemberRole::kOwner:
        tab_groups::SavedTabGroupUtils::DeleteSavedGroup(browser,
                                                         group->saved_guid());
        break;
      case data_sharing::MemberRole::kMember:
        tab_groups::SavedTabGroupUtils::LeaveSharedGroup(browser,
                                                         group->saved_guid());
        break;
      case data_sharing::MemberRole::kUnknown:
      case data_sharing::MemberRole::kInvitee:
      case data_sharing::MemberRole::kFormerMember:
        break;
    }
    return;
  }

  if (!tab_groups::DeletionDialogController::From(browser)) {
    return;
  }

  tab_groups::SavedTabGroupUtils::DeleteSavedGroup(browser,
                                                   group->saved_guid());
}
