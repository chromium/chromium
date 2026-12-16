// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/new_tab_page/modules/chrome_shortcuts/chrome_shortcuts_page_handler.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/containers/flat_set.h"
#include "base/files/file_path.h"
#include "base/functional/bind.h"
#include "base/notreached.h"
#include "base/numerics/safe_conversions.h"
#include "base/values.h"
#include "chrome/browser/bookmarks/bookmark_model_factory.h"
#include "chrome/browser/new_tab_page/prefs/ntp_pref_names.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/reading_list/reading_list_model_factory.h"
#include "chrome/browser/sessions/tab_restore_service_factory.h"
#include "chrome/browser/ui/chrome_pages.h"
#include "chrome/browser/ui/side_panel/side_panel_entry_id.h"
#include "chrome/browser/ui/side_panel/side_panel_enums.h"
#include "chrome/browser/ui/side_panel/side_panel_ui.h"
#include "chrome/browser/ui/webui/webui_embedding_context.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/grit/generated_resources.h"
#include "components/bookmarks/browser/bookmark_model.h"
#include "components/bookmarks/browser/bookmark_node.h"
#include "components/bookmarks/browser/bookmark_node_iterator.h"
#include "components/download/public/common/download_item.h"
#include "components/prefs/pref_service.h"
#include "components/reading_list/core/reading_list_model.h"
#include "components/sessions/core/tab_restore_service.h"
#include "components/sessions/core/tab_restore_types.h"
#include "content/public/browser/download_manager.h"
#include "content/public/browser/web_contents.h"
#include "ui/base/l10n/l10n_util.h"
#include "url/gurl.h"

namespace {

using ntp::chrome_shortcuts::mojom::ChromeShortcut;
using ntp::chrome_shortcuts::mojom::ChromeShortcutPtr;
using ntp::chrome_shortcuts::mojom::ChromeShortcutType;

constexpr std::array<ChromeShortcutType, 6> kAllShortcutTypes = {
    ChromeShortcutType::kBookmarks,  ChromeShortcutType::kReadingList,
    ChromeShortcutType::kRecentTabs, ChromeShortcutType::kHistory,
    ChromeShortcutType::kDownloads,  ChromeShortcutType::kPasswords,
};

constexpr std::array<ChromeShortcutType, 4> kDefaultShortcutTypes = {
    ChromeShortcutType::kBookmarks,
    ChromeShortcutType::kReadingList,
    ChromeShortcutType::kRecentTabs,
    ChromeShortcutType::kHistory,
};

std::string_view ShortcutTypeToPrefKey(ChromeShortcutType type) {
  switch (type) {
    case ChromeShortcutType::kBookmarks:
      return "bookmarks";
    case ChromeShortcutType::kReadingList:
      return "reading_list";
    case ChromeShortcutType::kRecentTabs:
      return "recent_tabs";
    case ChromeShortcutType::kHistory:
      return "history";
    case ChromeShortcutType::kDownloads:
      return "downloads";
    case ChromeShortcutType::kPasswords:
      return "passwords";
  }
}

std::optional<ChromeShortcutType> PrefKeyToShortcutType(std::string_view key) {
  if (key == "bookmarks") {
    return ChromeShortcutType::kBookmarks;
  }
  if (key == "reading_list") {
    return ChromeShortcutType::kReadingList;
  }
  if (key == "recent_tabs") {
    return ChromeShortcutType::kRecentTabs;
  }
  if (key == "history") {
    return ChromeShortcutType::kHistory;
  }
  if (key == "downloads") {
    return ChromeShortcutType::kDownloads;
  }
  if (key == "passwords") {
    return ChromeShortcutType::kPasswords;
  }
  return std::nullopt;
}

std::string GetShortcutTitle(ChromeShortcutType type) {
  switch (type) {
    case ChromeShortcutType::kBookmarks:
      return l10n_util::GetStringUTF8(
          IDS_NTP_MODULES_CHROME_SHORTCUTS_BOOKMARKS);
    case ChromeShortcutType::kReadingList:
      return l10n_util::GetStringUTF8(
          IDS_NTP_MODULES_CHROME_SHORTCUTS_READING_LIST);
    case ChromeShortcutType::kRecentTabs:
      return l10n_util::GetStringUTF8(
          IDS_NTP_MODULES_CHROME_SHORTCUTS_RECENT_TABS);
    case ChromeShortcutType::kHistory:
      return l10n_util::GetStringUTF8(IDS_NTP_MODULES_CHROME_SHORTCUTS_HISTORY);
    case ChromeShortcutType::kDownloads:
      return l10n_util::GetStringUTF8(
          IDS_NTP_MODULES_CHROME_SHORTCUTS_DOWNLOADS);
    case ChromeShortcutType::kPasswords:
      return l10n_util::GetStringUTF8(
          IDS_NTP_MODULES_CHROME_SHORTCUTS_PASSWORDS);
  }
}

void DefaultOpenChromePage(BrowserWindowInterface* browser_window_interface,
                           ChromeShortcutType type) {
  switch (type) {
    case ChromeShortcutType::kBookmarks:
      chrome::ShowBookmarkManager(browser_window_interface);
      break;
    case ChromeShortcutType::kRecentTabs:
      chrome::ShowHistorySubPage(browser_window_interface,
                                 chrome::kChromeUIHistorySyncedTabs);
      break;
    case ChromeShortcutType::kHistory:
      chrome::ShowHistory(browser_window_interface);
      break;
    case ChromeShortcutType::kDownloads:
      chrome::ShowDownloads(browser_window_interface);
      break;
    case ChromeShortcutType::kPasswords:
      chrome::ShowPasswordManager(browser_window_interface);
      break;
    case ChromeShortcutType::kReadingList:
      NOTREACHED();
  }
}

}  // namespace

ChromeShortcutsPageHandler::ChromeShortcutsPageHandler(
    mojo::PendingReceiver<ntp::chrome_shortcuts::mojom::PageHandler>
        pending_page_handler,
    content::WebContents* web_contents,
    OpenChromePageCallback open_chrome_page_callback)
    : web_contents_(web_contents),
      profile_(Profile::FromBrowserContext(web_contents->GetBrowserContext())),
      open_chrome_page_callback_(
          open_chrome_page_callback
              ? std::move(open_chrome_page_callback)
              : base::BindRepeating(&DefaultOpenChromePage)),
      page_handler_(this, std::move(pending_page_handler)) {}

ChromeShortcutsPageHandler::~ChromeShortcutsPageHandler() = default;

void ChromeShortcutsPageHandler::GetShortcuts(GetShortcutsCallback callback) {
  std::move(callback).Run(BuildShortcuts());
}

void ChromeShortcutsPageHandler::SetEnabledShortcuts(
    const std::vector<ChromeShortcutType>& types,
    SetEnabledShortcutsCallback callback) {
  const base::flat_set<ChromeShortcutType> requested(types.begin(),
                                                     types.end());
  if (!requested.empty()) {
    base::ListValue pref_list;
    for (ChromeShortcutType type : kAllShortcutTypes) {
      if (requested.contains(type)) {
        pref_list.Append(ShortcutTypeToPrefKey(type));
      }
    }
    if (!pref_list.empty()) {
      if (PrefService* prefs = profile_->GetPrefs()) {
        prefs->SetList(ntp_prefs::kNtpChromeShortcutsEnabledTypes,
                       std::move(pref_list));
      }
    }
  }
  std::move(callback).Run(BuildShortcuts());
}

void ChromeShortcutsPageHandler::ResetShortcuts(
    ResetShortcutsCallback callback) {
  if (PrefService* prefs = profile_->GetPrefs()) {
    prefs->ClearPref(ntp_prefs::kNtpChromeShortcutsEnabledTypes);
  }
  std::move(callback).Run(BuildShortcuts());
}

void ChromeShortcutsPageHandler::OpenShortcut(ChromeShortcutType type) {
  BrowserWindowInterface* browser_window_interface =
      webui::GetBrowserWindowInterface(web_contents_);
  if (!browser_window_interface) {
    return;
  }

  switch (type) {
    case ChromeShortcutType::kBookmarks:
    case ChromeShortcutType::kRecentTabs:
    case ChromeShortcutType::kHistory:
    case ChromeShortcutType::kDownloads:
    case ChromeShortcutType::kPasswords:
      open_chrome_page_callback_.Run(browser_window_interface, type);
      break;
    case ChromeShortcutType::kReadingList:
      if (auto* side_panel_ui = SidePanelUI::From(browser_window_interface)) {
        side_panel_ui->Show(SidePanelEntryId::kReadingList,
                            SidePanelOpenTrigger::kNewTabPage);
      }
      break;
  }
}

std::vector<ChromeShortcutPtr> ChromeShortcutsPageHandler::BuildShortcuts()
    const {
  const base::flat_set<ChromeShortcutType> enabled_types =
      GetEnabledShortcutTypes();
  std::vector<ChromeShortcutPtr> shortcuts;
  shortcuts.reserve(kAllShortcutTypes.size());
  for (ChromeShortcutType type : kAllShortcutTypes) {
    const bool enabled = enabled_types.contains(type);
    shortcuts.push_back(ChromeShortcut::New(
        type, GetShortcutTitle(type),
        enabled ? GetItemCountForShortcut(type) : std::nullopt, enabled));
  }
  return shortcuts;
}

base::flat_set<ChromeShortcutType>
ChromeShortcutsPageHandler::GetEnabledShortcutTypes() const {
  if (PrefService* prefs = profile_->GetPrefs()) {
    const base::ListValue& stored =
        prefs->GetList(ntp_prefs::kNtpChromeShortcutsEnabledTypes);
    base::flat_set<ChromeShortcutType> enabled_types;
    for (const base::Value& value : stored) {
      if (!value.is_string()) {
        continue;
      }
      if (std::optional<ChromeShortcutType> type =
              PrefKeyToShortcutType(value.GetString())) {
        enabled_types.insert(*type);
      }
    }
    if (!enabled_types.empty()) {
      return enabled_types;
    }
  }
  return base::flat_set<ChromeShortcutType>(kDefaultShortcutTypes.begin(),
                                            kDefaultShortcutTypes.end());
}

std::optional<uint32_t> ChromeShortcutsPageHandler::GetItemCountForShortcut(
    ChromeShortcutType type) const {
  switch (type) {
    case ChromeShortcutType::kBookmarks:
      return GetBookmarkCount();
    case ChromeShortcutType::kReadingList:
      return GetReadingListUnreadCount();
    case ChromeShortcutType::kRecentTabs:
      return GetRecentTabsCount();
    case ChromeShortcutType::kDownloads:
      return GetDownloadsCount();
    case ChromeShortcutType::kHistory:
    case ChromeShortcutType::kPasswords:
      return std::nullopt;
  }
}

std::optional<uint32_t> ChromeShortcutsPageHandler::GetBookmarkCount() const {
  auto* bookmark_model = BookmarkModelFactory::GetForBrowserContext(profile_);
  if (!bookmark_model || !bookmark_model->loaded()) {
    return std::nullopt;
  }

  size_t count = 0;
  bookmarks::BookmarkNodeIterator iterator(bookmark_model->root_node());
  while (iterator.has_next()) {
    if (iterator.Next()->is_url()) {
      ++count;
    }
  }
  return base::saturated_cast<uint32_t>(count);
}

std::optional<uint32_t> ChromeShortcutsPageHandler::GetReadingListUnreadCount()
    const {
  auto* reading_list_model =
      ReadingListModelFactory::GetForBrowserContext(profile_);
  if (!reading_list_model || !reading_list_model->loaded()) {
    return std::nullopt;
  }
  return base::saturated_cast<uint32_t>(reading_list_model->unread_size());
}

std::optional<uint32_t> ChromeShortcutsPageHandler::GetRecentTabsCount() const {
  auto* tab_restore_service = TabRestoreServiceFactory::GetForProfile(profile_);
  if (!tab_restore_service) {
    return std::nullopt;
  }
  if (!tab_restore_service->IsLoaded()) {
    tab_restore_service->LoadTabsFromLastSession();
    return std::nullopt;
  }

  size_t count = 0;
  for (const auto& entry : tab_restore_service->entries()) {
    switch (entry->type) {
      case sessions::tab_restore::TAB:
        ++count;
        break;
      case sessions::tab_restore::SPLIT:
        count += static_cast<const sessions::tab_restore::Split&>(*entry)
                     .tabs.size();
        break;
      case sessions::tab_restore::GROUP:
        count += static_cast<const sessions::tab_restore::Group&>(*entry)
                     .tabs.size();
        break;
      case sessions::tab_restore::WINDOW:
        count += static_cast<const sessions::tab_restore::Window&>(*entry)
                     .tabs.size();
        break;
    }
  }
  return base::saturated_cast<uint32_t>(count);
}

std::optional<uint32_t> ChromeShortcutsPageHandler::GetDownloadsCount() const {
  content::DownloadManager* download_manager = profile_->GetDownloadManager();
  // Intentionally avoid triggering DownloadCoreService::InitializeHistory()
  // from the NTP. With kDeferredDownloadHistoryLoading enabled, the count stays
  // omitted until another downloads surface (such as chrome://downloads or the
  // download bubble) initializes download history.
  if (!download_manager || !download_manager->IsManagerInitialized()) {
    return std::nullopt;
  }

  content::DownloadManager::DownloadVector downloads;
  download_manager->GetAllDownloads(&downloads);

  size_t count = 0;
  for (const download::DownloadItem* item : downloads) {
    if (!item || item->IsTemporary() || item->IsTransient() ||
        item->GetFileNameToReportUser().empty() ||
        item->GetTargetFilePath().empty() || item->GetURL().is_empty()) {
      continue;
    }
    ++count;
  }
  return base::saturated_cast<uint32_t>(count);
}
