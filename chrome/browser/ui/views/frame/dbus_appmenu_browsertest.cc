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
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "components/dbus/menu/menu_property_list.h"
#include "components/favicon/core/favicon_service.h"
#include "components/history/core/browser/history_types.h"
#include "components/keyed_service/core/service_access_type.h"
#include "content/public/test/browser_test.h"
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
