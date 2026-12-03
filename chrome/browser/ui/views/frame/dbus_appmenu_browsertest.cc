// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/frame/dbus_appmenu.h"

#include <memory>
#include <optional>
#include <string>

#include "base/functional/callback_helpers.h"
#include "base/test/run_until.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/favicon/favicon_service_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/profiles/profile_attributes_entry.h"
#include "chrome/browser/profiles/profile_attributes_storage.h"
#include "chrome/browser/profiles/profile_manager.h"
#include "chrome/browser/sessions/tab_restore_service_factory.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "components/dbus/menu/menu_property_list.h"
#include "components/favicon/core/favicon_service.h"
#include "components/history/core/browser/history_types.h"
#include "components/keyed_service/core/service_access_type.h"
#include "components/sessions/core/tab_restore_service.h"
#include "components/sessions/core/tab_restore_types.h"
#include "content/public/test/browser_test.h"
#include "ui/base/page_transition_types.h"
#include "ui/gfx/image/image_unittest_util.h"
#include "url/gurl.h"

class DbusAppmenuBrowserTest : public InProcessBrowserTest {
 protected:
  void SetUpOnMainThread() override {
    InProcessBrowserTest::SetUpOnMainThread();
    appmenu_ = std::make_unique<DbusAppmenu>(
        BrowserView::GetBrowserViewForBrowser(browser()),
        /*platform_window=*/nullptr, /*browser_frame_id=*/0x1234);
    appmenu_->Initialize(base::DoNothing());
  }

  void TearDownOnMainThread() override {
    appmenu_.reset();
    InProcessBrowserTest::TearDownOnMainThread();
  }

  ui::SimpleMenuModel* history_menu() { return appmenu_->history_menu_; }
  ui::SimpleMenuModel* profiles_menu() { return appmenu_->profiles_menu_; }

  size_t history_item_count() const { return appmenu_->history_items_.size(); }

  // Populates the Recently Closed section as when the History menu is first
  // shown.
  void ShowHistoryMenu() { appmenu_->OnMenuWillShow(history_menu()); }

  void NotifyTabRestoreServiceChanged(sessions::TabRestoreService* service) {
    appmenu_->TabRestoreServiceChanged(service);
  }

  void SetMostVisited(const GURL& url, const std::u16string& title) {
    appmenu_->OnTopSitesReceived({history::MostVisitedURL(url, title)});
  }

  // Returns the properties that are exported over D-Bus for the item of
  // |menu| whose exported label is |label|, or nullopt if there is none.
  std::optional<MenuItemProperties> FindExportedItem(ui::SimpleMenuModel* menu,
                                                     const std::string& label) {
    for (size_t i = 0; i < menu->GetItemCount(); ++i) {
      MenuItemProperties properties = ComputeMenuPropertiesForMenuItem(menu, i);
      auto it = properties.find("label");
      if (it != properties.end() &&
          it->second == dbus_utils::Variant::Wrap<"s">(label)) {
        return properties;
      }
    }
    return std::nullopt;
  }

 private:
  std::unique_ptr<DbusAppmenu> appmenu_;
};

// Ampersands in page titles and profile names must be exported as literal
// ampersands rather than as mnemonics.
IN_PROC_BROWSER_TEST_F(DbusAppmenuBrowserTest, AmpersandsAreNotMnemonics) {
  SetMostVisited(GURL("https://example.com/"), u"Tom & Jerry");
  EXPECT_TRUE(FindExportedItem(history_menu(), "Tom & Jerry").has_value());

  ProfileAttributesEntry* entry =
      g_browser_process->profile_manager()
          ->GetProfileAttributesStorage()
          .GetProfileAttributesWithPath(browser()->GetProfile()->GetPath());
  ASSERT_TRUE(entry);
  entry->SetLocalProfileName(u"Alice & Bob", /*is_default_name=*/false);
  EXPECT_TRUE(base::test::RunUntil([&] {
    return FindExportedItem(profiles_menu(), "Alice & Bob").has_value();
  }));
}

// History items are exported with the favicons of their pages.
IN_PROC_BROWSER_TEST_F(DbusAppmenuBrowserTest, HistoryItemsHaveFavicons) {
  const GURL page_url("https://example.com/page");
  FaviconServiceFactory::GetForProfile(browser()->GetProfile(),
                                       ServiceAccessType::EXPLICIT_ACCESS)
      ->SetFavicons({page_url}, GURL("https://example.com/favicon.ico"),
                    favicon_base::IconType::kFavicon,
                    gfx::test::CreateImage(16, 16));

  SetMostVisited(page_url, u"Page");
  EXPECT_TRUE(base::test::RunUntil([&] {
    std::optional<MenuItemProperties> properties =
        FindExportedItem(history_menu(), "Page");
    return properties && properties->contains("icon-data");
  }));
}

// Rebuilding the Recently Closed section releases the items of the tabs in
// the submenus of closed windows, so that they don't accumulate.
IN_PROC_BROWSER_TEST_F(DbusAppmenuBrowserTest,
                       ClosedWindowTabItemsAreReleasedOnRebuild) {
  sessions::TabRestoreService* service =
      TabRestoreServiceFactory::GetForProfile(browser()->GetProfile());
  ASSERT_TRUE(service);

  BrowserWindowInterface* closed_browser =
      CreateBrowser(browser()->GetProfile());
  ASSERT_TRUE(AddTabAtIndexToBrowser(closed_browser, 1, GURL("about:blank"),
                                     ui::PAGE_TRANSITION_TYPED));
  CloseBrowserSynchronously(closed_browser);
  ASSERT_TRUE(base::test::RunUntil([&] {
    return !service->entries().empty() &&
           service->entries().front()->type ==
               sessions::tab_restore::Type::WINDOW;
  }));

  ShowHistoryMenu();
  const size_t count = history_item_count();
  // The window's submenu item and an item for each of its two tabs.
  EXPECT_GE(count, 3u);

  for (int i = 0; i < 3; ++i) {
    NotifyTabRestoreServiceChanged(service);
    EXPECT_EQ(history_item_count(), count);
  }
}
