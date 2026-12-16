// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/new_tab_page/modules/chrome_shortcuts/chrome_shortcuts_page_handler.h"

#include <memory>
#include <optional>
#include <utility>
#include <vector>

#include "base/files/file_path.h"
#include "base/functional/bind.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/test/mock_callback.h"
#include "base/test/simple_test_clock.h"
#include "base/test/test_future.h"
#include "base/values.h"
#include "chrome/browser/bookmarks/bookmark_model_factory.h"
#include "chrome/browser/new_tab_page/modules/chrome_shortcuts/chrome_shortcuts.mojom.h"
#include "chrome/browser/new_tab_page/prefs/ntp_pref_names.h"
#include "chrome/browser/reading_list/reading_list_model_factory.h"
#include "chrome/browser/sessions/tab_restore_service_factory.h"
#include "chrome/browser/ui/browser_window/test/mock_browser_window_interface.h"
#include "chrome/browser/ui/side_panel/mock_side_panel_ui.h"
#include "chrome/browser/ui/side_panel/side_panel_entry_id.h"
#include "chrome/browser/ui/side_panel/side_panel_enums.h"
#include "chrome/browser/ui/webui/webui_embedding_context.h"
#include "chrome/grit/generated_resources.h"
#include "chrome/test/base/chrome_render_view_host_test_harness.h"
#include "components/bookmarks/browser/bookmark_model.h"
#include "components/bookmarks/test/test_bookmark_client.h"
#include "components/download/public/common/mock_download_item.h"
#include "components/prefs/pref_service.h"
#include "components/reading_list/core/fake_reading_list_model_storage.h"
#include "components/reading_list/core/reading_list_entry.h"
#include "components/reading_list/core/reading_list_model_impl.h"
#include "components/sessions/core/mock_tab_restore_service.h"
#include "components/sessions/core/tab_restore_types.h"
#include "components/sync/base/storage_type.h"
#include "content/public/test/mock_download_manager.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/unowned_user_data/unowned_user_data_host.h"
#include "url/gurl.h"

namespace {

using ntp::chrome_shortcuts::mojom::ChromeShortcutPtr;
using ntp::chrome_shortcuts::mojom::ChromeShortcutType;
using testing::_;
using testing::ElementsAre;
using testing::NiceMock;
using testing::Return;
using testing::ReturnRef;
using testing::SetArgPointee;

class ChromeShortcutsPageHandlerTest : public ChromeRenderViewHostTestHarness {
 public:
  ChromeShortcutsPageHandlerTest() = default;

  void SetUp() override {
    ChromeRenderViewHostTestHarness::SetUp();

    ON_CALL(mock_browser_window_interface_, GetUnownedUserDataHost())
        .WillByDefault(ReturnRef(unowned_user_data_host_));
    mock_side_panel_ui_ =
        std::make_unique<NiceMock<MockSidePanelUI>>(unowned_user_data_host_);
    webui::SetBrowserWindowInterface(web_contents(),
                                     &mock_browser_window_interface_);

    handler_ = std::make_unique<ChromeShortcutsPageHandler>(
        mojo::PendingReceiver<ntp::chrome_shortcuts::mojom::PageHandler>(),
        web_contents(), open_chrome_page_callback_.Get());
  }

  void TearDown() override {
    handler_.reset();
    mock_side_panel_ui_.reset();
    ChromeRenderViewHostTestHarness::TearDown();
  }

  bookmarks::BookmarkModel* InstallBookmarkModel() {
    BookmarkModelFactory::GetInstance()->SetTestingFactory(
        profile(), base::BindRepeating([](content::BrowserContext* context)
                                           -> std::unique_ptr<KeyedService> {
          return bookmarks::TestBookmarkClient::CreateModel();
        }));
    return BookmarkModelFactory::GetForBrowserContext(profile());
  }

  ReadingListModel* InstallReadingListModel(
      base::WeakPtr<FakeReadingListModelStorage>* storage_out) {
    ReadingListModelFactory::GetInstance()->SetTestingFactory(
        profile(),
        base::BindRepeating(
            [](base::SimpleTestClock* clock,
               base::WeakPtr<FakeReadingListModelStorage>* storage_out,
               content::BrowserContext* context)
                -> std::unique_ptr<KeyedService> {
              auto storage = std::make_unique<FakeReadingListModelStorage>();
              *storage_out = storage->AsWeakPtr();
              return std::make_unique<ReadingListModelImpl>(
                  std::move(storage), syncer::StorageType::kUnspecified,
                  syncer::WipeModelUponSyncDisabledBehavior::kNever, clock);
            },
            &clock_, storage_out));
    return ReadingListModelFactory::GetForBrowserContext(profile());
  }

  NiceMock<MockTabRestoreService>* InstallTabRestoreService() {
    TabRestoreServiceFactory::GetInstance()->SetTestingFactory(
        profile(), base::BindRepeating([](content::BrowserContext* context)
                                           -> std::unique_ptr<KeyedService> {
          return std::make_unique<NiceMock<MockTabRestoreService>>();
        }));
    return static_cast<NiceMock<MockTabRestoreService>*>(
        TabRestoreServiceFactory::GetForProfile(profile()));
  }

  NiceMock<content::MockDownloadManager>* InstallDownloadManager() {
    auto manager = std::make_unique<NiceMock<content::MockDownloadManager>>();
    auto* raw_manager = manager.get();
    profile()->SetDownloadManagerForTesting(std::move(manager));
    return raw_manager;
  }

  std::unique_ptr<NiceMock<download::MockDownloadItem>> CreateDownloadItem(
      const base::FilePath& file_name,
      const base::FilePath& target_path,
      const GURL& url,
      bool is_temporary = false,
      bool is_transient = false) {
    auto item = std::make_unique<NiceMock<download::MockDownloadItem>>();
    ON_CALL(*item, IsTemporary()).WillByDefault(Return(is_temporary));
    ON_CALL(*item, IsTransient()).WillByDefault(Return(is_transient));
    ON_CALL(*item, GetFileNameToReportUser()).WillByDefault(Return(file_name));
    ON_CALL(*item, GetTargetFilePath())
        .WillByDefault(ReturnRef(target_paths_.emplace_back(target_path)));
    ON_CALL(*item, GetURL()).WillByDefault(ReturnRef(urls_.emplace_back(url)));
    return item;
  }

  std::vector<ChromeShortcutPtr> GetShortcuts() {
    base::test::TestFuture<std::vector<ChromeShortcutPtr>> future;
    handler_->GetShortcuts(future.GetCallback());
    return future.Take();
  }

  std::vector<ChromeShortcutPtr> SetEnabledShortcuts(
      const std::vector<ChromeShortcutType>& types) {
    base::test::TestFuture<std::vector<ChromeShortcutPtr>> future;
    handler_->SetEnabledShortcuts(types, future.GetCallback());
    return future.Take();
  }

  std::vector<ChromeShortcutPtr> ResetShortcuts() {
    base::test::TestFuture<std::vector<ChromeShortcutPtr>> future;
    handler_->ResetShortcuts(future.GetCallback());
    return future.Take();
  }

 protected:
  base::SimpleTestClock clock_;
  ui::UnownedUserDataHost unowned_user_data_host_;
  NiceMock<MockBrowserWindowInterface> mock_browser_window_interface_;
  std::unique_ptr<NiceMock<MockSidePanelUI>> mock_side_panel_ui_;
  base::MockCallback<ChromeShortcutsPageHandler::OpenChromePageCallback>
      open_chrome_page_callback_;
  std::unique_ptr<ChromeShortcutsPageHandler> handler_;
  std::vector<base::FilePath> target_paths_;
  std::vector<GURL> urls_;
};

TEST_F(ChromeShortcutsPageHandlerTest,
       GetShortcuts_ReturnsTitlesAndCountsForLoadedServices) {
  auto* bookmark_model = InstallBookmarkModel();
  bookmark_model->AddURL(bookmark_model->bookmark_bar_node(), 0, u"Example 1",
                         GURL("https://example.com/1"));
  const auto* folder = bookmark_model->AddFolder(bookmark_model->other_node(),
                                                 0, u"Nested Folder");
  bookmark_model->AddURL(folder, 0, u"Example 2",
                         GURL("https://example.com/2"));
  bookmark_model->AddURL(folder, 1, u"Example 3",
                         GURL("https://example.com/3"));

  base::WeakPtr<FakeReadingListModelStorage> reading_list_storage;
  auto* reading_list_model = InstallReadingListModel(&reading_list_storage);
  ASSERT_TRUE(reading_list_storage);
  ASSERT_TRUE(reading_list_storage->TriggerLoadCompletion());
  reading_list_model->AddOrReplaceEntry(
      GURL("https://unread1.example.com"), "Unread 1",
      reading_list::ADDED_VIA_CURRENT_APP, std::nullopt, std::nullopt);
  reading_list_model->AddOrReplaceEntry(
      GURL("https://unread2.example.com"), "Unread 2",
      reading_list::ADDED_VIA_CURRENT_APP, std::nullopt, std::nullopt);
  reading_list_model->AddOrReplaceEntry(
      GURL("https://read.example.com"), "Read",
      reading_list::ADDED_VIA_CURRENT_APP, std::nullopt, std::nullopt);
  reading_list_model->SetReadStatusIfExists(GURL("https://read.example.com"),
                                            true);

  auto* tab_restore_service = InstallTabRestoreService();
  sessions::TabRestoreService::Entries entries;
  entries.push_back(std::make_unique<sessions::tab_restore::Tab>());
  auto group = std::make_unique<sessions::tab_restore::Group>();
  group->tabs.push_back(std::make_unique<sessions::tab_restore::Tab>());
  group->tabs.push_back(std::make_unique<sessions::tab_restore::Tab>());
  entries.push_back(std::move(group));
  auto window = std::make_unique<sessions::tab_restore::Window>();
  window->tabs.push_back(std::make_unique<sessions::tab_restore::Tab>());
  window->tabs.push_back(std::make_unique<sessions::tab_restore::Tab>());
  window->tabs.push_back(std::make_unique<sessions::tab_restore::Tab>());
  entries.push_back(std::move(window));
  auto split = std::make_unique<sessions::tab_restore::Split>();
  split->tabs.push_back(std::make_unique<sessions::tab_restore::Tab>());
  split->tabs.push_back(std::make_unique<sessions::tab_restore::Tab>());
  entries.push_back(std::move(split));

  ON_CALL(*tab_restore_service, IsLoaded()).WillByDefault(Return(true));
  ON_CALL(*tab_restore_service, entries()).WillByDefault(ReturnRef(entries));

  const auto shortcuts = GetShortcuts();

  ASSERT_EQ(6u, shortcuts.size());
  EXPECT_EQ(ChromeShortcutType::kBookmarks, shortcuts[0]->type);
  EXPECT_EQ(
      l10n_util::GetStringUTF8(IDS_NTP_MODULES_CHROME_SHORTCUTS_BOOKMARKS),
      shortcuts[0]->title);
  EXPECT_EQ(3u, shortcuts[0]->item_count);
  EXPECT_TRUE(shortcuts[0]->enabled);

  EXPECT_EQ(ChromeShortcutType::kReadingList, shortcuts[1]->type);
  EXPECT_EQ(
      l10n_util::GetStringUTF8(IDS_NTP_MODULES_CHROME_SHORTCUTS_READING_LIST),
      shortcuts[1]->title);
  EXPECT_EQ(2u, shortcuts[1]->item_count);
  EXPECT_TRUE(shortcuts[1]->enabled);

  EXPECT_EQ(ChromeShortcutType::kRecentTabs, shortcuts[2]->type);
  EXPECT_EQ(
      l10n_util::GetStringUTF8(IDS_NTP_MODULES_CHROME_SHORTCUTS_RECENT_TABS),
      shortcuts[2]->title);
  EXPECT_EQ(8u, shortcuts[2]->item_count);
  EXPECT_TRUE(shortcuts[2]->enabled);

  EXPECT_EQ(ChromeShortcutType::kHistory, shortcuts[3]->type);
  EXPECT_EQ(l10n_util::GetStringUTF8(IDS_NTP_MODULES_CHROME_SHORTCUTS_HISTORY),
            shortcuts[3]->title);
  EXPECT_EQ(std::nullopt, shortcuts[3]->item_count);
  EXPECT_TRUE(shortcuts[3]->enabled);

  EXPECT_EQ(ChromeShortcutType::kDownloads, shortcuts[4]->type);
  EXPECT_EQ(
      l10n_util::GetStringUTF8(IDS_NTP_MODULES_CHROME_SHORTCUTS_DOWNLOADS),
      shortcuts[4]->title);
  EXPECT_EQ(std::nullopt, shortcuts[4]->item_count);
  EXPECT_FALSE(shortcuts[4]->enabled);

  EXPECT_EQ(ChromeShortcutType::kPasswords, shortcuts[5]->type);
  EXPECT_EQ(
      l10n_util::GetStringUTF8(IDS_NTP_MODULES_CHROME_SHORTCUTS_PASSWORDS),
      shortcuts[5]->title);
  EXPECT_EQ(std::nullopt, shortcuts[5]->item_count);
  EXPECT_FALSE(shortcuts[5]->enabled);
}

TEST_F(ChromeShortcutsPageHandlerTest,
       GetShortcuts_HandlesMissingAndUnloadedServices) {
  // BookmarkModel is null by default in TestingProfile.
  // ReadingListModel is installed but not yet loaded.
  base::WeakPtr<FakeReadingListModelStorage> reading_list_storage;
  InstallReadingListModel(&reading_list_storage);

  // TabRestoreService is installed but unloaded; GetShortcuts should trigger
  // LoadTabsFromLastSession() and return std::nullopt.
  auto* tab_restore_service = InstallTabRestoreService();
  ON_CALL(*tab_restore_service, IsLoaded()).WillByDefault(Return(false));
  EXPECT_CALL(*tab_restore_service, LoadTabsFromLastSession()).Times(1);

  auto* download_manager = InstallDownloadManager();
  ON_CALL(*download_manager, IsManagerInitialized())
      .WillByDefault(Return(false));

  const auto shortcuts = SetEnabledShortcuts({
      ChromeShortcutType::kBookmarks,
      ChromeShortcutType::kReadingList,
      ChromeShortcutType::kRecentTabs,
      ChromeShortcutType::kHistory,
      ChromeShortcutType::kDownloads,
      ChromeShortcutType::kPasswords,
  });

  ASSERT_EQ(6u, shortcuts.size());
  for (const auto& shortcut : shortcuts) {
    EXPECT_TRUE(shortcut->enabled);
    EXPECT_EQ(std::nullopt, shortcut->item_count);
  }
}

TEST_F(ChromeShortcutsPageHandlerTest,
       GetShortcuts_CountsOnlyVisibleDownloadsWhenEnabled) {
  // Reserve storage up front so references returned by ReturnRef stay valid.
  target_paths_.reserve(8);
  urls_.reserve(8);

  auto* download_manager = InstallDownloadManager();
  ON_CALL(*download_manager, IsManagerInitialized())
      .WillByDefault(Return(true));

  auto visible_1 =
      CreateDownloadItem(base::FilePath(FILE_PATH_LITERAL("report.pdf")),
                         base::FilePath(FILE_PATH_LITERAL("/tmp/report.pdf")),
                         GURL("https://example.com/report.pdf"));
  auto visible_2 =
      CreateDownloadItem(base::FilePath(FILE_PATH_LITERAL("photo.png")),
                         base::FilePath(FILE_PATH_LITERAL("/tmp/photo.png")),
                         GURL("https://example.com/photo.png"));
  auto temporary = CreateDownloadItem(
      base::FilePath(FILE_PATH_LITERAL("temp.bin")),
      base::FilePath(FILE_PATH_LITERAL("/tmp/temp.bin")),
      GURL("https://example.com/temp.bin"), /*is_temporary=*/true);
  auto transient = CreateDownloadItem(
      base::FilePath(FILE_PATH_LITERAL("transient.bin")),
      base::FilePath(FILE_PATH_LITERAL("/tmp/transient.bin")),
      GURL("https://example.com/transient.bin"), /*is_temporary=*/false,
      /*is_transient=*/true);
  auto no_filename = CreateDownloadItem(
      base::FilePath(), base::FilePath(FILE_PATH_LITERAL("/tmp/unnamed")),
      GURL("https://example.com/unnamed"));
  auto no_target_path = CreateDownloadItem(
      base::FilePath(FILE_PATH_LITERAL("missing.txt")), base::FilePath(),
      GURL("https://example.com/missing.txt"));
  auto no_url = CreateDownloadItem(
      base::FilePath(FILE_PATH_LITERAL("nourl.txt")),
      base::FilePath(FILE_PATH_LITERAL("/tmp/nourl.txt")), GURL());

  content::DownloadManager::DownloadVector downloads = {
      visible_1.get(),   visible_2.get(),      temporary.get(), transient.get(),
      no_filename.get(), no_target_path.get(), no_url.get(),
  };
  ON_CALL(*download_manager, GetAllDownloads(_))
      .WillByDefault(SetArgPointee<0>(downloads));

  const auto shortcuts = SetEnabledShortcuts(
      {ChromeShortcutType::kDownloads, ChromeShortcutType::kPasswords});

  ASSERT_EQ(6u, shortcuts.size());
  EXPECT_FALSE(shortcuts[0]->enabled);
  EXPECT_FALSE(shortcuts[1]->enabled);
  EXPECT_FALSE(shortcuts[2]->enabled);
  EXPECT_FALSE(shortcuts[3]->enabled);

  EXPECT_EQ(ChromeShortcutType::kDownloads, shortcuts[4]->type);
  EXPECT_TRUE(shortcuts[4]->enabled);
  EXPECT_EQ(2u, shortcuts[4]->item_count);

  EXPECT_EQ(ChromeShortcutType::kPasswords, shortcuts[5]->type);
  EXPECT_TRUE(shortcuts[5]->enabled);
  EXPECT_EQ(std::nullopt, shortcuts[5]->item_count);
}

TEST_F(ChromeShortcutsPageHandlerTest,
       SetEnabledShortcuts_PersistsCanonicalDeduplicatedSelection) {
  const auto updated = SetEnabledShortcuts({
      ChromeShortcutType::kPasswords,
      ChromeShortcutType::kDownloads,
      ChromeShortcutType::kPasswords,
      ChromeShortcutType::kBookmarks,
  });

  ASSERT_EQ(6u, updated.size());
  EXPECT_TRUE(updated[0]->enabled);   // kBookmarks
  EXPECT_FALSE(updated[1]->enabled);  // kReadingList
  EXPECT_FALSE(updated[2]->enabled);  // kRecentTabs
  EXPECT_FALSE(updated[3]->enabled);  // kHistory
  EXPECT_TRUE(updated[4]->enabled);   // kDownloads
  EXPECT_TRUE(updated[5]->enabled);   // kPasswords

  const base::ListValue& stored = profile()->GetPrefs()->GetList(
      ntp_prefs::kNtpChromeShortcutsEnabledTypes);
  std::vector<std::string> stored_keys;
  for (const base::Value& value : stored) {
    stored_keys.push_back(value.GetString());
  }
  EXPECT_THAT(stored_keys, ElementsAre("bookmarks", "downloads", "passwords"));

  // Recreate handler to confirm selection persists via profile prefs.
  handler_ = std::make_unique<ChromeShortcutsPageHandler>(
      mojo::PendingReceiver<ntp::chrome_shortcuts::mojom::PageHandler>(),
      web_contents(), open_chrome_page_callback_.Get());
  const auto reloaded = GetShortcuts();
  ASSERT_EQ(6u, reloaded.size());
  EXPECT_TRUE(reloaded[0]->enabled);
  EXPECT_FALSE(reloaded[1]->enabled);
  EXPECT_FALSE(reloaded[2]->enabled);
  EXPECT_FALSE(reloaded[3]->enabled);
  EXPECT_TRUE(reloaded[4]->enabled);
  EXPECT_TRUE(reloaded[5]->enabled);
}

TEST_F(ChromeShortcutsPageHandlerTest,
       SetEnabledShortcuts_IgnoresEmptySelection) {
  SetEnabledShortcuts({ChromeShortcutType::kDownloads});

  const auto shortcuts = SetEnabledShortcuts({});
  ASSERT_EQ(6u, shortcuts.size());
  EXPECT_FALSE(shortcuts[0]->enabled);
  EXPECT_FALSE(shortcuts[1]->enabled);
  EXPECT_FALSE(shortcuts[2]->enabled);
  EXPECT_FALSE(shortcuts[3]->enabled);
  EXPECT_TRUE(shortcuts[4]->enabled);
  EXPECT_FALSE(shortcuts[5]->enabled);
}

TEST_F(ChromeShortcutsPageHandlerTest, ResetShortcuts_RestoresDefaults) {
  SetEnabledShortcuts(
      {ChromeShortcutType::kDownloads, ChromeShortcutType::kPasswords});

  const auto shortcuts = ResetShortcuts();
  ASSERT_EQ(6u, shortcuts.size());
  EXPECT_TRUE(shortcuts[0]->enabled);
  EXPECT_TRUE(shortcuts[1]->enabled);
  EXPECT_TRUE(shortcuts[2]->enabled);
  EXPECT_TRUE(shortcuts[3]->enabled);
  EXPECT_FALSE(shortcuts[4]->enabled);
  EXPECT_FALSE(shortcuts[5]->enabled);
  EXPECT_TRUE(profile()
                  ->GetPrefs()
                  ->GetList(ntp_prefs::kNtpChromeShortcutsEnabledTypes)
                  .empty());
}

TEST_F(ChromeShortcutsPageHandlerTest,
       GetShortcuts_FallsBackToDefaultsWhenPrefHasOnlyInvalidValues) {
  base::ListValue invalid_pref;
  invalid_pref.Append("extensions");
  invalid_pref.Append(42);
  invalid_pref.Append("unknown");
  profile()->GetPrefs()->SetList(ntp_prefs::kNtpChromeShortcutsEnabledTypes,
                                 std::move(invalid_pref));

  const auto shortcuts = GetShortcuts();
  ASSERT_EQ(6u, shortcuts.size());
  EXPECT_TRUE(shortcuts[0]->enabled);
  EXPECT_TRUE(shortcuts[1]->enabled);
  EXPECT_TRUE(shortcuts[2]->enabled);
  EXPECT_TRUE(shortcuts[3]->enabled);
  EXPECT_FALSE(shortcuts[4]->enabled);
  EXPECT_FALSE(shortcuts[5]->enabled);
}

TEST_F(ChromeShortcutsPageHandlerTest,
       OpenShortcut_OpensBookmarksRecentTabsHistoryDownloadsAndPasswords) {
  EXPECT_CALL(open_chrome_page_callback_, Run(&mock_browser_window_interface_,
                                              ChromeShortcutType::kBookmarks))
      .Times(1);
  EXPECT_CALL(open_chrome_page_callback_, Run(&mock_browser_window_interface_,
                                              ChromeShortcutType::kRecentTabs))
      .Times(1);
  EXPECT_CALL(open_chrome_page_callback_, Run(&mock_browser_window_interface_,
                                              ChromeShortcutType::kHistory))
      .Times(1);
  EXPECT_CALL(open_chrome_page_callback_, Run(&mock_browser_window_interface_,
                                              ChromeShortcutType::kDownloads))
      .Times(1);
  EXPECT_CALL(open_chrome_page_callback_, Run(&mock_browser_window_interface_,
                                              ChromeShortcutType::kPasswords))
      .Times(1);

  handler_->OpenShortcut(ChromeShortcutType::kBookmarks);
  handler_->OpenShortcut(ChromeShortcutType::kRecentTabs);
  handler_->OpenShortcut(ChromeShortcutType::kHistory);
  handler_->OpenShortcut(ChromeShortcutType::kDownloads);
  handler_->OpenShortcut(ChromeShortcutType::kPasswords);
}

TEST_F(ChromeShortcutsPageHandlerTest, OpenShortcut_OpensReadingListSidePanel) {
  EXPECT_CALL(*mock_side_panel_ui_, Show(SidePanelEntryId::kReadingList,
                                         std::optional<SidePanelOpenTrigger>(
                                             SidePanelOpenTrigger::kNewTabPage),
                                         false))
      .Times(1);

  handler_->OpenShortcut(ChromeShortcutType::kReadingList);
}

TEST_F(ChromeShortcutsPageHandlerTest, OpenShortcut_NoBrowserWindowIsNoOp) {
  webui::SetBrowserWindowInterface(web_contents(), nullptr);

  EXPECT_CALL(open_chrome_page_callback_, Run(_, _)).Times(0);
  EXPECT_CALL(*mock_side_panel_ui_, Show(testing::A<SidePanelEntryId>(), _, _))
      .Times(0);

  handler_->OpenShortcut(ChromeShortcutType::kBookmarks);
  handler_->OpenShortcut(ChromeShortcutType::kReadingList);
  handler_->OpenShortcut(ChromeShortcutType::kRecentTabs);
  handler_->OpenShortcut(ChromeShortcutType::kHistory);
  handler_->OpenShortcut(ChromeShortcutType::kDownloads);
  handler_->OpenShortcut(ChromeShortcutType::kPasswords);
}

}  // namespace
