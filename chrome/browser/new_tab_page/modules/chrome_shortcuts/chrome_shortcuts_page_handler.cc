// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/new_tab_page/modules/chrome_shortcuts/chrome_shortcuts_page_handler.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/functional/bind.h"
#include "base/notreached.h"
#include "base/numerics/safe_conversions.h"
#include "chrome/browser/bookmarks/bookmark_model_factory.h"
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
#include "components/reading_list/core/reading_list_model.h"
#include "components/sessions/core/tab_restore_service.h"
#include "components/sessions/core/tab_restore_types.h"
#include "content/public/browser/web_contents.h"
#include "ui/base/l10n/l10n_util.h"

namespace {

using ntp::chrome_shortcuts::mojom::ChromeShortcut;
using ntp::chrome_shortcuts::mojom::ChromeShortcutPtr;
using ntp::chrome_shortcuts::mojom::ChromeShortcutType;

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
  const std::vector<ChromeShortcutType> enabled_types =
      GetEnabledShortcutTypes();
  std::vector<ChromeShortcutPtr> shortcuts;
  shortcuts.reserve(enabled_types.size());
  for (ChromeShortcutType type : enabled_types) {
    shortcuts.push_back(ChromeShortcut::New(type, GetShortcutTitle(type),
                                            GetItemCountForShortcut(type)));
  }
  std::move(callback).Run(std::move(shortcuts));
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

std::vector<ChromeShortcutType>
ChromeShortcutsPageHandler::GetEnabledShortcutTypes() const {
  // Default ordered set of shortcuts. Will be backed by a user pref once
  // shortcut customization is supported.
  return {
      ChromeShortcutType::kBookmarks,
      ChromeShortcutType::kReadingList,
      ChromeShortcutType::kRecentTabs,
      ChromeShortcutType::kHistory,
  };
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
    case ChromeShortcutType::kHistory:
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
