// Copyright 2013 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/importer/profile_writer.h"

#include <stddef.h>

#include <string>
#include <vector>

#include "base/functional/bind.h"
#include "base/run_loop.h"
#include "base/scoped_observation.h"
#include "base/strings/utf_string_conversions.h"
#include "base/test/bind.h"
#include "base/test/test_future.h"
#include "base/time/time.h"
#include "chrome/browser/bookmarks/bookmark_model_factory.h"
#include "chrome/browser/history/history_service_factory.h"
#include "chrome/browser/password_manager/password_manager_test_util.h"
#include "chrome/browser/search_engines/template_url_service_factory.h"
#include "chrome/test/base/testing_profile.h"
#include "components/bookmarks/browser/bookmark_model.h"
#include "components/bookmarks/browser/bookmark_node.h"
#include "components/bookmarks/browser/bookmark_utils.h"
#include "components/bookmarks/browser/titled_url_match.h"
#include "components/bookmarks/browser/url_and_title.h"
#include "components/bookmarks/test/bookmark_test_helpers.h"
#include "components/bookmarks/test/mock_bookmark_model_observer.h"
#include "components/history/core/browser/history_service.h"
#include "components/history/core/browser/history_types.h"
#include "components/password_manager/core/browser/password_manager_test_utils.h"
#include "components/password_manager/core/browser/password_store/test_password_store.h"
#include "components/password_manager/core/browser/password_string.h"
#include "components/password_manager/core/common/password_manager_pref_names.h"
#include "components/prefs/pref_service.h"
#include "components/query_parser/query_parser.h"
#include "components/signin/public/base/signin_switches.h"
#include "components/user_data_importer/common/imported_bookmark_entry.h"
#include "content/public/test/browser_task_environment.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

namespace {
using bookmarks::BookmarkModel;
using bookmarks::BookmarkNode;
using bookmarks::TitledUrlMatch;
using bookmarks::UrlAndTitle;
using password_manager::PasswordForm;
using password_manager::PasswordString;
using password_manager::TestPasswordStore;
using testing::ElementsAre;
using testing::IsEmpty;
using user_data_importer::ImportedBookmarkEntry;

constexpr char16_t kCloudTabsFolderName[] = u"iCloud Tabs";

PasswordForm MakePasswordForm() {
  PasswordForm form;
  form.url = GURL("https://example.com/");
  form.signon_realm = form.url.DeprecatedGetOriginAsURL().spec();
  form.username_value = u"user@gmail.com";
  form.password_value = PasswordString(u"s3cre3t");
  form.in_store = PasswordForm::Store::kProfileStore;
  return form;
}

// Returns a tab which is open on the device named `device`. The tab isn't
// attributed to a device if `device` is empty.
ImportedBookmarkEntry MakeCloudTab(const std::u16string& device,
                                   const std::string& url,
                                   const std::u16string& title) {
  ImportedBookmarkEntry tab;
  tab.in_toolbar = false;
  tab.is_folder = false;
  tab.url = GURL(url);
  if (!device.empty()) {
    tab.path = {device};
  }
  tab.title = title;
  return tab;
}

// Returns the titles of the children of `node`, in order.
std::vector<std::u16string> GetChildTitles(const BookmarkNode* node) {
  std::vector<std::u16string> titles;
  for (const auto& child : node->children()) {
    titles.push_back(child->GetTitle());
  }
  return titles;
}

}  // namespace

class TestProfileWriter : public ProfileWriter {
 public:
  explicit TestProfileWriter(Profile* profile) : ProfileWriter(profile) {}
 protected:
  ~TestProfileWriter() override = default;
};

class ProfileWriterTest : public testing::Test {
 public:
  ProfileWriterTest() = default;

  ProfileWriterTest(const ProfileWriterTest&) = delete;
  ProfileWriterTest& operator=(const ProfileWriterTest&) = delete;

  ~ProfileWriterTest() override = default;

  void SetUp() override {
    TestingProfile::Builder profile_builder;
    profile_builder.AddTestingFactory(
        BookmarkModelFactory::GetInstance(),
        BookmarkModelFactory::GetDefaultFactory());
    profile_builder.AddTestingFactory(
        HistoryServiceFactory::GetInstance(),
        HistoryServiceFactory::GetDefaultFactory());
    profile_ = profile_builder.Build();

    TestingProfile::Builder second_profile_builder;
    second_profile_builder.AddTestingFactory(
        BookmarkModelFactory::GetInstance(),
        BookmarkModelFactory::GetDefaultFactory());
    second_profile_builder.AddTestingFactory(
        HistoryServiceFactory::GetInstance(),
        HistoryServiceFactory::GetDefaultFactory());
    second_profile_ = second_profile_builder.Build();
  }

  TestingProfile* profile() { return profile_.get(); }

  TestingProfile* second_profile() { return second_profile_.get(); }

  // Create test bookmark entries to be added to ProfileWriter to
  // simulate bookmark importing.
  void CreateImportedBookmarksEntries() {
    AddImportedBookmarkEntry(GURL("http://www.google.com"), u"Google");
    AddImportedBookmarkEntry(GURL("http://www.yahoo.com"), u"Yahoo");
  }

  // Helper function to create history entries.
  history::URLRow MakeURLRow(const char* url,
                             std::u16string title,
                             int visit_count,
                             int days_since_last_visit,
                             int typed_count) {
    history::URLRow row(GURL(url), 0);
    row.set_title(title);
    row.set_visit_count(visit_count);
    row.set_typed_count(typed_count);
    row.set_last_visit(base::Time::NowFromSystemTime() -
                       base::Days(days_since_last_visit));
    return row;
  }

  // Create test history entries to be added to ProfileWriter to
  // simulate history importing.
  void CreateHistoryPageEntries() {
    history::URLRow row1(
        MakeURLRow("http://www.google.com", u"Google", 3, 10, 1));
    history::URLRow row2(
        MakeURLRow("http://www.yahoo.com", u"Yahoo", 3, 30, 10));
    pages_.push_back(row1);
    pages_.push_back(row2);
  }

  void VerifyBookmarksCount(const std::vector<UrlAndTitle>& bookmarks_record,
                            BookmarkModel* bookmark_model,
                            size_t expected) {
    for (auto bookmark : bookmarks_record) {
      std::vector<TitledUrlMatch> matches =
          bookmark_model->GetBookmarksMatching(
              bookmark.title, 10, query_parser::MatchingAlgorithm::DEFAULT);
      EXPECT_EQ(expected, matches.size());
    }
  }

  void VerifyHistoryCount(Profile* profile) {
    history::HistoryService* history_service =
        HistoryServiceFactory::GetForProfile(
            profile, ServiceAccessType::EXPLICIT_ACCESS);
    history::QueryOptions options;
    base::CancelableTaskTracker history_task_tracker;
    base::test::TestFuture<history::QueryResults> query_results_future;
    history_service->QueryHistory(std::u16string(), options,
                                  query_results_future.GetCallback(),
                                  &history_task_tracker);
    history_count_ = query_results_future.Get().size();
  }

  // Creates a TemplateURL from the provided data.
  std::unique_ptr<TemplateURL> CreateTemplateURL(const std::string& keyword,
                                                 const std::string& url,
                                                 const std::string& short_name);

 protected:
  std::vector<user_data_importer::ImportedBookmarkEntry> bookmarks_;
  history::URLRows pages_;
  size_t history_count_;

 private:
  void AddImportedBookmarkEntry(const GURL& url, const std::u16string& title) {
    base::Time date;
    user_data_importer::ImportedBookmarkEntry entry;
    entry.creation_time = date;
    entry.url = url;
    entry.title = title;
    entry.in_toolbar = true;
    entry.is_folder = false;
    bookmarks_.push_back(entry);
  }

  content::BrowserTaskEnvironment task_environment_;
  base::test::ScopedFeatureList scoped_feature_list_{
      switches::kSyncEnableBookmarksInTransportMode};
  std::unique_ptr<TestingProfile> profile_;
  std::unique_ptr<TestingProfile> second_profile_;
};

// Add bookmarks via ProfileWriter to profile1 when profile2 also exists.
TEST_F(ProfileWriterTest, CheckBookmarksWithMultiProfile) {
  BookmarkModel* bookmark_model2 =
      BookmarkModelFactory::GetForBrowserContext(second_profile());
  bookmarks::test::WaitForBookmarkModelToLoad(bookmark_model2);
  bookmarks::AddIfNotBookmarked(bookmark_model2, GURL("http://www.bing.com"),
                                u"Bing");

  CreateImportedBookmarksEntries();
  BookmarkModel* bookmark_model1 =
      BookmarkModelFactory::GetForBrowserContext(profile());
  bookmarks::test::WaitForBookmarkModelToLoad(bookmark_model1);

  scoped_refptr<TestProfileWriter> profile_writer(
      new TestProfileWriter(profile()));
  profile_writer->AddBookmarks(bookmarks_, u"Imported from Firefox");

  std::vector<UrlAndTitle> url_record1 = bookmark_model1->GetUniqueUrls();
  EXPECT_EQ(2u, url_record1.size());

  std::vector<UrlAndTitle> url_record2 = bookmark_model2->GetUniqueUrls();
  EXPECT_EQ(1u, url_record2.size());
}

// Verify that bookmarks are duplicated when added twice.
TEST_F(ProfileWriterTest, CheckBookmarksAfterWritingDataTwice) {
  CreateImportedBookmarksEntries();
  BookmarkModel* bookmark_model =
      BookmarkModelFactory::GetForBrowserContext(profile());
  bookmarks::test::WaitForBookmarkModelToLoad(bookmark_model);

  scoped_refptr<TestProfileWriter> profile_writer(
      new TestProfileWriter(profile()));
  profile_writer->AddBookmarks(bookmarks_, u"Imported from Firefox");
  std::vector<UrlAndTitle> bookmarks_record = bookmark_model->GetUniqueUrls();
  EXPECT_EQ(2u, bookmarks_record.size());

  VerifyBookmarksCount(bookmarks_record, bookmark_model, 1);

  profile_writer->AddBookmarks(bookmarks_, u"Imported from Firefox");
  // Verify that duplicate bookmarks exist.
  VerifyBookmarksCount(bookmarks_record, bookmark_model, 2);
}

TEST_F(ProfileWriterTest, CheckBookmarksWrittenToAccountStorageIfPresent) {
  CreateImportedBookmarksEntries();
  BookmarkModel* bookmark_model =
      BookmarkModelFactory::GetForBrowserContext(profile());
  bookmarks::test::WaitForBookmarkModelToLoad(bookmark_model);
  bookmark_model->CreateAccountPermanentFolders();

  scoped_refptr<TestProfileWriter> profile_writer(
      new TestProfileWriter(profile()));
  profile_writer->AddBookmarks(bookmarks_, u"Imported from Firefox");

  // Check that bookmarks have been imported only to account storage.
  EXPECT_EQ(bookmark_model->bookmark_bar_node()->children().size(), 0u);
  EXPECT_EQ(bookmark_model->account_bookmark_bar_node()->children().size(), 2u);
}

// Tabs are added to one folder per device, inside of a folder among the other
// bookmarks.
TEST_F(ProfileWriterTest, AddCloudTabsAddsOneFolderPerDevice) {
  BookmarkModel* bookmark_model =
      BookmarkModelFactory::GetForBrowserContext(profile());
  bookmarks::test::WaitForBookmarkModelToLoad(bookmark_model);

  const base::Time creation_time = base::Time::Now() - base::Days(3);
  std::vector<ImportedBookmarkEntry> tabs = {
      MakeCloudTab(u"iPhone", "https://www.google.com/", u"Google"),
      MakeCloudTab(u"iPad", "http://www.yahoo.com/", u"Yahoo"),
      MakeCloudTab(u"iPhone", "https://www.bing.com/", u"Bing")};
  tabs[0].creation_time = creation_time;

  const base::Time time_before_adding = base::Time::Now();
  auto profile_writer = base::MakeRefCounted<TestProfileWriter>(profile());
  profile_writer->AddCloudTabs(tabs, kCloudTabsFolderName);

  EXPECT_THAT(GetChildTitles(bookmark_model->bookmark_bar_node()), IsEmpty());
  ASSERT_THAT(GetChildTitles(bookmark_model->other_node()),
              ElementsAre(kCloudTabsFolderName));
  const BookmarkNode* top_level_folder =
      bookmark_model->other_node()->children()[0].get();
  ASSERT_TRUE(top_level_folder->is_folder());
  ASSERT_THAT(GetChildTitles(top_level_folder),
              ElementsAre(u"iPhone", u"iPad"));

  const BookmarkNode* phone_folder = top_level_folder->children()[0].get();
  ASSERT_TRUE(phone_folder->is_folder());
  ASSERT_THAT(GetChildTitles(phone_folder), ElementsAre(u"Google", u"Bing"));
  EXPECT_EQ(phone_folder->children()[0]->url(),
            GURL("https://www.google.com/"));
  EXPECT_EQ(phone_folder->children()[0]->date_added(), creation_time);
  EXPECT_EQ(phone_folder->children()[1]->url(), GURL("https://www.bing.com/"));
  // A tab without a creation time is added as of now.
  EXPECT_GE(phone_folder->children()[1]->date_added(), time_before_adding);

  const BookmarkNode* tablet_folder = top_level_folder->children()[1].get();
  ASSERT_TRUE(tablet_folder->is_folder());
  ASSERT_THAT(GetChildTitles(tablet_folder), ElementsAre(u"Yahoo"));
  EXPECT_EQ(tablet_folder->children()[0]->url(), GURL("http://www.yahoo.com/"));
}

// No folder is created when there is no tab to add.
TEST_F(ProfileWriterTest, AddCloudTabsWithoutTabsAddsNothing) {
  BookmarkModel* bookmark_model =
      BookmarkModelFactory::GetForBrowserContext(profile());
  bookmarks::test::WaitForBookmarkModelToLoad(bookmark_model);

  // The observers of the model aren't told about changes either.
  testing::NiceMock<bookmarks::MockBookmarkModelObserver> observer;
  base::ScopedObservation<BookmarkModel, bookmarks::BookmarkModelObserver>
      observation(&observer);
  observation.Observe(bookmark_model);
  EXPECT_CALL(observer, ExtensiveBookmarkChangesBeginning()).Times(0);
  EXPECT_CALL(observer, ExtensiveBookmarkChangesEnded()).Times(0);

  auto profile_writer = base::MakeRefCounted<TestProfileWriter>(profile());
  profile_writer->AddCloudTabs({}, kCloudTabsFolderName);

  EXPECT_THAT(GetChildTitles(bookmark_model->bookmark_bar_node()), IsEmpty());
  EXPECT_THAT(GetChildTitles(bookmark_model->other_node()), IsEmpty());
  testing::Mock::VerifyAndClearExpectations(&observer);

  // The same call does create the folder once there is a tab.
  EXPECT_CALL(observer, ExtensiveBookmarkChangesBeginning());
  EXPECT_CALL(observer, ExtensiveBookmarkChangesEnded());
  profile_writer->AddCloudTabs(
      {MakeCloudTab(u"iPhone", "https://www.google.com/", u"Google")},
      kCloudTabsFolderName);
  EXPECT_THAT(GetChildTitles(bookmark_model->other_node()),
              ElementsAre(kCloudTabsFolderName));
}

// A folder which already has the name of the top level folder is added to,
// rather than a second folder being created next to it.
TEST_F(ProfileWriterTest, AddCloudTabsReusesExistingTopLevelFolder) {
  BookmarkModel* bookmark_model =
      BookmarkModelFactory::GetForBrowserContext(profile());
  bookmarks::test::WaitForBookmarkModelToLoad(bookmark_model);

  const BookmarkNode* other_node = bookmark_model->other_node();
  // A bookmark with the name of the folder is not a folder to add to.
  bookmark_model->AddURL(other_node, 0, kCloudTabsFolderName,
                         GURL("https://www.icloud.com/"));
  const BookmarkNode* existing_folder =
      bookmark_model->AddFolder(other_node, 1, kCloudTabsFolderName);
  bookmark_model->AddURL(existing_folder, 0, u"Existing",
                         GURL("https://www.example.com/"));

  auto profile_writer = base::MakeRefCounted<TestProfileWriter>(profile());
  profile_writer->AddCloudTabs(
      {MakeCloudTab(u"iPhone", "https://www.google.com/", u"Google")},
      kCloudTabsFolderName);

  EXPECT_THAT(GetChildTitles(other_node),
              ElementsAre(kCloudTabsFolderName, kCloudTabsFolderName));
  EXPECT_EQ(other_node->children()[1].get(), existing_folder);
  ASSERT_THAT(GetChildTitles(existing_folder),
              ElementsAre(u"Existing", u"iPhone"));
  EXPECT_THAT(GetChildTitles(existing_folder->children()[1].get()),
              ElementsAre(u"Google"));
}

// Adding the tabs of a device a second time adds a second folder for this
// device, rather than mixing its tabs with the ones added before.
TEST_F(ProfileWriterTest, AddCloudTabsTwiceAddsNewDeviceFolders) {
  BookmarkModel* bookmark_model =
      BookmarkModelFactory::GetForBrowserContext(profile());
  bookmarks::test::WaitForBookmarkModelToLoad(bookmark_model);

  auto profile_writer = base::MakeRefCounted<TestProfileWriter>(profile());
  profile_writer->AddCloudTabs(
      {MakeCloudTab(u"iPhone", "https://www.google.com/", u"Google")},
      kCloudTabsFolderName);
  profile_writer->AddCloudTabs(
      {MakeCloudTab(u"iPhone", "https://www.bing.com/", u"Bing")},
      kCloudTabsFolderName);

  ASSERT_THAT(GetChildTitles(bookmark_model->other_node()),
              ElementsAre(kCloudTabsFolderName));
  const BookmarkNode* top_level_folder =
      bookmark_model->other_node()->children()[0].get();
  ASSERT_THAT(GetChildTitles(top_level_folder),
              ElementsAre(u"iPhone", u"iPhone"));
  EXPECT_THAT(GetChildTitles(top_level_folder->children()[0].get()),
              ElementsAre(u"Google"));
  EXPECT_THAT(GetChildTitles(top_level_folder->children()[1].get()),
              ElementsAre(u"Bing"));
}

// Only tabs with an HTTP or HTTPS URL are added, and no folder is created for
// a device none of whose tabs are added.
TEST_F(ProfileWriterTest, AddCloudTabsIgnoresFoldersAndUnsupportedUrls) {
  BookmarkModel* bookmark_model =
      BookmarkModelFactory::GetForBrowserContext(profile());
  bookmarks::test::WaitForBookmarkModelToLoad(bookmark_model);

  ImportedBookmarkEntry folder =
      MakeCloudTab(u"Folder device", "https://www.example.com/", u"Folder");
  folder.is_folder = true;
  const std::vector<ImportedBookmarkEntry> ignored_tabs = {
      folder,
      MakeCloudTab(u"Invalid device", "not a url", u"Invalid"),
      MakeCloudTab(u"Empty device", "", u"Empty"),
      MakeCloudTab(u"File device", "file:///etc/passwd", u"File"),
      MakeCloudTab(u"Script device", "javascript:alert(1)", u"Script"),
      MakeCloudTab(u"WebUI device", "chrome://settings/", u"WebUI"),
      MakeCloudTab(u"Data device", "data:text/html,<p>Hello</p>", u"Data")};

  testing::NiceMock<bookmarks::MockBookmarkModelObserver> observer;
  base::ScopedObservation<BookmarkModel, bookmarks::BookmarkModelObserver>
      observation(&observer);
  observation.Observe(bookmark_model);
  EXPECT_CALL(observer, ExtensiveBookmarkChangesBeginning()).Times(0);
  EXPECT_CALL(observer, ExtensiveBookmarkChangesEnded()).Times(0);

  auto profile_writer = base::MakeRefCounted<TestProfileWriter>(profile());
  profile_writer->AddCloudTabs(ignored_tabs, kCloudTabsFolderName);

  EXPECT_THAT(GetChildTitles(bookmark_model->bookmark_bar_node()), IsEmpty());
  EXPECT_THAT(GetChildTitles(bookmark_model->other_node()), IsEmpty());
  testing::Mock::VerifyAndClearExpectations(&observer);
  observation.Reset();

  // The same tabs are still ignored when they come with a tab which is added.
  std::vector<ImportedBookmarkEntry> tabs = ignored_tabs;
  tabs.push_back(
      MakeCloudTab(u"File device", "https://www.google.com/", u"Google"));
  profile_writer->AddCloudTabs(tabs, kCloudTabsFolderName);

  ASSERT_THAT(GetChildTitles(bookmark_model->other_node()),
              ElementsAre(kCloudTabsFolderName));
  const BookmarkNode* top_level_folder =
      bookmark_model->other_node()->children()[0].get();
  ASSERT_THAT(GetChildTitles(top_level_folder), ElementsAre(u"File device"));
  EXPECT_THAT(GetChildTitles(top_level_folder->children()[0].get()),
              ElementsAre(u"Google"));
}

// A tab which isn't attributed to a device is added next to the folders of the
// devices.
TEST_F(ProfileWriterTest, AddCloudTabsWithoutDeviceAddsToTopLevelFolder) {
  BookmarkModel* bookmark_model =
      BookmarkModelFactory::GetForBrowserContext(profile());
  bookmarks::test::WaitForBookmarkModelToLoad(bookmark_model);

  auto profile_writer = base::MakeRefCounted<TestProfileWriter>(profile());
  profile_writer->AddCloudTabs(
      {MakeCloudTab(u"", "https://www.google.com/", u"Google"),
       MakeCloudTab(u"iPhone", "https://www.bing.com/", u"Bing"),
       MakeCloudTab(u"", "http://www.yahoo.com/", u"Yahoo")},
      kCloudTabsFolderName);

  ASSERT_THAT(GetChildTitles(bookmark_model->other_node()),
              ElementsAre(kCloudTabsFolderName));
  const BookmarkNode* top_level_folder =
      bookmark_model->other_node()->children()[0].get();
  ASSERT_THAT(GetChildTitles(top_level_folder),
              ElementsAre(u"Google", u"iPhone", u"Yahoo"));
  EXPECT_TRUE(top_level_folder->children()[0]->is_url());
  EXPECT_THAT(GetChildTitles(top_level_folder->children()[1].get()),
              ElementsAre(u"Bing"));
  EXPECT_TRUE(top_level_folder->children()[2]->is_url());
}

TEST_F(ProfileWriterTest, AddCloudTabsWritesToAccountStorageIfPresent) {
  BookmarkModel* bookmark_model =
      BookmarkModelFactory::GetForBrowserContext(profile());
  bookmarks::test::WaitForBookmarkModelToLoad(bookmark_model);
  bookmark_model->CreateAccountPermanentFolders();
  // A folder with the same name in the local storage is left alone.
  bookmark_model->AddFolder(bookmark_model->other_node(), 0,
                            kCloudTabsFolderName);

  auto profile_writer = base::MakeRefCounted<TestProfileWriter>(profile());
  profile_writer->AddCloudTabs(
      {MakeCloudTab(u"iPhone", "https://www.google.com/", u"Google")},
      kCloudTabsFolderName);

  // Check that the tabs have been added only to account storage.
  ASSERT_THAT(GetChildTitles(bookmark_model->other_node()),
              ElementsAre(kCloudTabsFolderName));
  EXPECT_THAT(GetChildTitles(bookmark_model->other_node()->children()[0].get()),
              IsEmpty());
  ASSERT_THAT(GetChildTitles(bookmark_model->account_other_node()),
              ElementsAre(kCloudTabsFolderName));
  EXPECT_THAT(
      GetChildTitles(bookmark_model->account_other_node()->children()[0].get()),
      ElementsAre(u"iPhone"));
  EXPECT_THAT(GetChildTitles(bookmark_model->bookmark_bar_node()), IsEmpty());
  EXPECT_THAT(GetChildTitles(bookmark_model->account_bookmark_bar_node()),
              IsEmpty());
}

std::unique_ptr<TemplateURL> ProfileWriterTest::CreateTemplateURL(
    const std::string& keyword,
    const std::string& url,
    const std::string& short_name) {
  TemplateURLData data;
  data.SetKeyword(base::ASCIIToUTF16(keyword));
  data.SetShortName(base::ASCIIToUTF16(short_name));
  data.SetURL(TemplateURLRef::DisplayURLToURLRef(base::ASCIIToUTF16(url)));
  return std::make_unique<TemplateURL>(data);
}

// Verify that history entries are not duplicated when added twice.
TEST_F(ProfileWriterTest, CheckHistoryAfterWritingDataTwice) {
  profile()->BlockUntilHistoryProcessesPendingRequests();

  CreateHistoryPageEntries();
  scoped_refptr<TestProfileWriter> profile_writer(
      new TestProfileWriter(profile()));
  profile_writer->AddHistoryPage(pages_, history::SOURCE_FIREFOX_IMPORTED);
  VerifyHistoryCount(profile());
  size_t original_history_count = history_count_;
  history_count_ = 0;

  profile_writer->AddHistoryPage(pages_, history::SOURCE_FIREFOX_IMPORTED);
  VerifyHistoryCount(profile());
  EXPECT_EQ(original_history_count, history_count_);
}

TEST_F(ProfileWriterTest, AddKeywords) {
  TemplateURLServiceFactory::GetInstance()->SetTestingFactoryAndUse(
      profile(),
      base::BindRepeating(&TemplateURLServiceFactory::BuildInstanceFor));

  TemplateURLService::OwnedTemplateURLVector keywords;
  keywords.push_back(CreateTemplateURL("key1", "http://key1.com", "n1"));
  // This entry will not be added since it has the same key as an existing
  // keyword.
  keywords.push_back(CreateTemplateURL("key1", "http://key1_1.com", "n1_1"));
  keywords.push_back(CreateTemplateURL("key2", "http://key2.com", "n2"));

  auto profile_writer = base::MakeRefCounted<TestProfileWriter>(profile());
  profile_writer->AddKeywords(std::move(keywords), false);

  TemplateURLService* turl_model =
      TemplateURLServiceFactory::GetForProfile(profile());
  auto turls = turl_model->GetTemplateURLs();
  EXPECT_EQ(turls.size(), 2u);

  EXPECT_EQ(turls[0]->keyword(), u"key1");
  EXPECT_EQ(turls[0]->url(), "http://key1.com");
  EXPECT_EQ(turls[0]->short_name(), u"n1");

  EXPECT_EQ(turls[1]->keyword(), u"key2");
  EXPECT_EQ(turls[1]->url(), "http://key2.com");
  EXPECT_EQ(turls[1]->short_name(), u"n2");
}

TEST_F(ProfileWriterTest, AddPassword) {
  scoped_refptr<TestPasswordStore> store =
      CreateAndUseTestPasswordStore(profile());
  PasswordForm form = MakePasswordForm();

  auto profile_writer = base::MakeRefCounted<TestProfileWriter>(profile());
  profile_writer->AddPasswordForm(form);

  base::RunLoop().RunUntilIdle();
  EXPECT_THAT(GetAllLoginsSync(store.get()).at(form.signon_realm),
              testing::ElementsAre(form));
}

TEST_F(ProfileWriterTest, AddPasswordDisabled) {
  scoped_refptr<TestPasswordStore> store =
      CreateAndUseTestPasswordStore(profile());
  profile()->GetPrefs()->SetBoolean(
      password_manager::prefs::kCredentialsEnableService, false);
  PasswordForm form = MakePasswordForm();

  auto profile_writer = base::MakeRefCounted<TestProfileWriter>(profile());
  profile_writer->AddPasswordForm(form);

  base::RunLoop().RunUntilIdle();
  EXPECT_THAT(GetAllLoginsSync(store.get()), testing::IsEmpty());
}
