// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/settings/import_data_handler.h"

#include <memory>
#include <string>
#include <vector>

#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/location.h"
#include "base/memory/weak_ptr.h"
#include "base/path_service.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "base/task/sequenced_task_runner.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "base/threading/thread_restrictions.h"
#include "base/time/default_clock.h"
#include "base/time/time.h"
#include "base/values.h"
#include "chrome/browser/autofill/personal_data_manager_factory.h"
#include "chrome/browser/bookmarks/bookmark_model_factory.h"
#include "chrome/browser/password_manager/factories/profile_password_store_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/reading_list/reading_list_model_factory.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/common/chrome_features.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chrome/test/base/ui_test_utils.h"
#include "components/autofill/core/browser/data_manager/payments/payments_data_manager.h"
#include "components/autofill/core/browser/data_manager/personal_data_manager.h"
#include "components/bookmarks/browser/bookmark_model.h"
#include "components/bookmarks/test/bookmark_test_helpers.h"
#include "components/keyed_service/core/service_access_type.h"
#include "components/password_manager/core/browser/password_store/password_store_interface.h"
#include "components/password_manager/core/browser/password_store/password_store_results_observer.h"
#include "components/reading_list/core/dual_reading_list_model.h"
#include "components/reading_list/core/fake_reading_list_model_storage.h"
#include "components/reading_list/core/reading_list_model.h"
#include "components/reading_list/core/reading_list_model_impl.h"
#include "components/reading_list/core/reading_list_test_utils.h"
#include "components/sync/base/storage_type.h"
#include "components/sync/model/wipe_model_upon_sync_disabled_behavior.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/test_web_ui.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/zlib/google/zip.h"
#include "ui/shell_dialogs/fake_select_file_dialog.h"
#include "url/gurl.h"

namespace settings {

namespace {

using testing::Contains;
using testing::IsSupersetOf;
using testing::Not;
using testing::UnorderedElementsAre;

// The id of the callback which the page passes with each message.
constexpr char kCallbackId[] = "callback-id";

// The Reading List of the file exported by Safari. The test data has an empty
// one, which the test replaces.
constexpr char kReadingListUrl1[] = "https://www.example.com/article1";
constexpr char kReadingListUrl2[] = "https://www.example.com/article2";
constexpr char kEmptyReadingList[] =
    R"(<DT><H3 id="com.apple.ReadingList">Reading List</H3>
<DL><p>
</DL><p>)";
constexpr char kReadingList[] =
    R"(<DT><H3 id="com.apple.ReadingList">Reading List</H3>
<DL><p>
  <DT><A HREF="https://www.example.com/article1">Article 1</A>
  <DT><A HREF="https://www.example.com/article2">Article 2</A>
</DL><p>)";

// The history entries of the file exported by Safari. Their timestamp is added
// by the test, as history entries which are too old are not imported.
constexpr char kHistoryUrl1[] = "https://www.example.com/first";
constexpr char kHistoryUrl2[] = "https://www.example.com/second";
constexpr char kHistoryTemplate[] = R"({
  "metadata" : {
    "browser_name" : "Safari",
    "browser_version" : "18.4",
    "data_type" : "history",
    "export_time_usec" : $1,
    "schema_version" : 1
  },
  "history" : [
    {
      "url" : "https://www.example.com/first",
      "time_usec" : $1,
      "visit_count" : 1,
      "title" : "First"
    },
    {
      "url" : "https://www.example.com/second",
      "time_usec" : $1,
      "visit_count" : 2,
      "title" : "Second"
    }
  ]
}
)";

// The history of another Safari profile, which a file exported from all Safari
// profiles also holds. It is not imported.
constexpr char kOtherProfileHistoryUrl[] =
    "https://www.example.com/other-profile";
constexpr char kOtherProfileHistoryTemplate[] = R"({
  "metadata" : {
    "browser_name" : "Safari",
    "browser_version" : "18.4",
    "data_type" : "history",
    "export_time_usec" : $1,
    "schema_version" : 1
  },
  "history" : [
    {
      "url" : "https://www.example.com/other-profile",
      "time_usec" : $1,
      "visit_count" : 1,
      "title" : "Other profile"
    }
  ]
}
)";

// Exposes the members of the handler which the test needs.
class TestImportDataHandler : public ImportDataHandler {
 public:
  using ImportDataHandler::set_web_ui;
};

// Tests importing a file exported by Safari into a profile, with the services
// of the profile and the utility processes which parse the file.
class ImportDataHandlerSafariExportBrowserTest : public InProcessBrowserTest {
 protected:
  // Creates a file exported by Safari, and returns its path. It holds the
  // bookmarks, passwords and payment cards of the test data, two Reading List
  // entries, two history entries of the default Safari profile, and one history
  // entry of another Safari profile. Sets `history_size` to the size of the
  // history of the default Safari profile, in bytes.
  base::FilePath CreateExportFile(size_t& history_size) {
    base::ScopedAllowBlockingForTesting allow_blocking;
    EXPECT_TRUE(temp_dir_.CreateUniqueTempDir());

    base::FilePath test_data_dir;
    EXPECT_TRUE(
        base::PathService::Get(base::DIR_SRC_TEST_DATA_ROOT, &test_data_dir));
    test_data_dir = test_data_dir.AppendASCII("components")
                        .AppendASCII("test")
                        .AppendASCII("data")
                        .AppendASCII("user_data_importer")
                        .AppendASCII("valid");

    const base::FilePath content_dir =
        temp_dir_.GetPath().AppendASCII("content");
    EXPECT_TRUE(base::CreateDirectory(content_dir));
    for (const char* file_name : {"Passwords.csv", "PaymentCards.json"}) {
      EXPECT_TRUE(base::CopyFile(test_data_dir.AppendASCII(file_name),
                                 content_dir.AppendASCII(file_name)));
    }

    std::string bookmarks;
    EXPECT_TRUE(base::ReadFileToString(
        test_data_dir.AppendASCII("Bookmarks.html"), &bookmarks));
    EXPECT_TRUE(bookmarks.contains(kEmptyReadingList));
    base::ReplaceFirstSubstringAfterOffset(&bookmarks, /*start_offset=*/0,
                                           kEmptyReadingList, kReadingList);
    EXPECT_TRUE(
        base::WriteFile(content_dir.AppendASCII("Bookmarks.html"), bookmarks));

    const std::string now_usec = base::NumberToString(
        (base::Time::Now() - base::Time::UnixEpoch()).InMicroseconds());
    const std::string history = base::ReplaceStringPlaceholders(
        kHistoryTemplate, {now_usec}, /*offsets=*/nullptr);
    history_size = history.size();
    EXPECT_TRUE(
        base::WriteFile(content_dir.AppendASCII("History.json"), history));
    // Safari names the history file of another profile after the profile.
    EXPECT_TRUE(base::WriteFile(
        content_dir.AppendASCII("History - Work.json"),
        base::ReplaceStringPlaceholders(kOtherProfileHistoryTemplate,
                                        {now_usec}, /*offsets=*/nullptr)));

    const base::FilePath export_path =
        temp_dir_.GetPath().AppendASCII("Safari Browsing Data.zip");
    EXPECT_TRUE(
        zip::Zip(content_dir, export_path, /*include_hidden_files=*/false));
    return export_path;
  }

  // Sends `message` to the handler with the callback id followed by `args`.
  void SendWebUIMessage(const std::string& message,
                        base::ListValue args = base::ListValue()) {
    args.Insert(args.begin(), base::Value(kCallbackId));
    web_ui_.HandleReceivedMessage(message, args);
  }

  // Waits for the handler to resolve the callback, and returns the value it
  // resolved it with.
  base::Value WaitForResolvedValue() {
    EXPECT_TRUE(
        base::test::RunUntil([&]() { return !web_ui_.call_data().empty(); }));
    const content::TestWebUI::CallData& call = *web_ui_.call_data().back();
    EXPECT_EQ(call.function_name(), "cr.webUIResponse");
    EXPECT_EQ(call.arg1()->GetString(), kCallbackId);
    EXPECT_TRUE(call.arg2()->GetBool());
    base::Value value = call.arg3()->Clone();
    web_ui_.ClearTrackedCalls();
    return value;
  }

  Profile* profile() { return browser()->GetProfile(); }

  base::test::ScopedFeatureList feature_list_{
      features::kSafariMigrationAssistant};
  base::ScopedTempDir temp_dir_;
  content::TestWebUI web_ui_;
};

IN_PROC_BROWSER_TEST_F(ImportDataHandlerSafariExportBrowserTest,
                       ImportsFileExportedBySafari) {
  size_t history_size = 0;
  const base::FilePath export_path = CreateExportFile(history_size);

  bookmarks::BookmarkModel* bookmark_model =
      BookmarkModelFactory::GetForBrowserContext(profile());
  bookmarks::test::WaitForBookmarkModelToLoad(bookmark_model);
  ReadingListModel* reading_list_model =
      ReadingListModelFactory::GetForBrowserContext(profile());
  ReadingListLoadObserver(reading_list_model).Wait();
  autofill::PaymentsDataManager& payments_data_manager =
      autofill::PersonalDataManagerFactory::GetForBrowserContext(profile())
          ->payments_data_manager();
  ASSERT_TRUE(payments_data_manager.GetCreditCards().empty());

  // The fake dialog requires a callback to run when it opens.
  ui::FakeSelectFileDialog::ScopedFactory dialog_factory;
  dialog_factory.SetOpenCallback(base::DoNothing());
  web_ui_.set_web_contents(
      browser()->GetTabStripModel()->GetActiveWebContents());
  TestImportDataHandler handler;
  handler.set_web_ui(&web_ui_);
  handler.RegisterMessages();

  // Select the file, and wait for it to be read.
  SendWebUIMessage("chooseSafariExportFile");
  ASSERT_TRUE(dialog_factory.GetLastDialog());
  ASSERT_TRUE(
      dialog_factory.GetLastDialog()->CallFileSelected(export_path, "zip"));

  // The number of history entries is estimated from the size of the history
  // of the default Safari profile. The history of the other profile is left
  // out.
  const int estimated_history_count = static_cast<int>(history_size / 250 + 1);
  EXPECT_EQ(
      WaitForResolvedValue(),
      base::DictValue()
          .Set("status", "prepared")
          .Set("bookmarks",
               base::DictValue().Set("count", 5).Set("blockedByPolicy", false))
          .Set("readingList",
               base::DictValue().Set("count", 2).Set("blockedByPolicy", false))
          .Set("history", base::DictValue()
                              .Set("count", estimated_history_count)
                              .Set("blockedByPolicy", false))
          .Set("passwords", base::DictValue()
                                .Set("count", 3)
                                .Set("blockedByPolicy", false)
                                .Set("conflicts", 0))
          .Set(
              "paymentCards",
              base::DictValue().Set("count", 3).Set("blockedByPolicy", false)));

  // Import everything.
  SendWebUIMessage("importSafariExport",
                   base::ListValue().Append(base::DictValue()
                                                .Set("bookmarks", true)
                                                .Set("readingList", true)
                                                .Set("history", true)
                                                .Set("passwords", true)
                                                .Set("paymentCards", true)));
  EXPECT_EQ(WaitForResolvedValue(), base::DictValue()
                                        .Set("bookmarks", 5)
                                        .Set("readingList", 2)
                                        .Set("history", 2)
                                        .Set("passwords", 3)
                                        .Set("paymentCards", 3));

  // The data is stored in the profile.
  EXPECT_TRUE(bookmark_model->IsBookmarked(GURL("https://www.apple.com/ca/")));
  EXPECT_TRUE(bookmark_model->IsBookmarked(
      GURL("https://support.apple.com/guide/iphone/")));

  // Reading List entries are not imported as bookmarks.
  EXPECT_THAT(
      reading_list_model->GetKeys(),
      UnorderedElementsAre(GURL(kReadingListUrl1), GURL(kReadingListUrl2)));
  EXPECT_FALSE(bookmark_model->IsBookmarked(GURL(kReadingListUrl1)));
  EXPECT_FALSE(bookmark_model->IsBookmarked(GURL(kReadingListUrl2)));

  const std::vector<GURL> history_urls =
      ui_test_utils::HistoryEnumerator(profile()).urls();
  EXPECT_THAT(history_urls,
              IsSupersetOf({GURL(kHistoryUrl1), GURL(kHistoryUrl2)}));
  EXPECT_THAT(history_urls, Not(Contains(GURL(kOtherProfileHistoryUrl))));

  password_manager::PasswordStoreResultsObserver passwords_observer;
  ProfilePasswordStoreFactory::GetForProfile(profile(),
                                             ServiceAccessType::EXPLICIT_ACCESS)
      ->GetAllLogins(passwords_observer.GetWeakPtr());
  EXPECT_EQ(passwords_observer.WaitForResults().size(), 3u);

  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return payments_data_manager.GetCreditCards().size() == 3u; }));

  // Delete the file, which holds passwords and payment cards in clear text.
  SendWebUIMessage("deleteSafariExportFile");
  EXPECT_EQ(WaitForResolvedValue(), base::Value(true));
  {
    base::ScopedAllowBlockingForTesting allow_blocking;
    EXPECT_FALSE(base::PathExists(export_path));
  }
}

// Same as above, with a Reading List which only loads when the test says so.
class ImportDataHandlerSafariExportSlowReadingListBrowserTest
    : public ImportDataHandlerSafariExportBrowserTest {
 protected:
  // InProcessBrowserTest:
  void SetUpBrowserContextKeyedServices(
      content::BrowserContext* context) override {
    ReadingListModelFactory::GetInstance()->SetTestingFactory(
        context, base::BindRepeating(
                     &ImportDataHandlerSafariExportSlowReadingListBrowserTest::
                         CreateReadingListModel,
                     base::Unretained(this)));
  }

  void LoadReadingList() {
    ASSERT_TRUE(local_storage_->TriggerLoadCompletion());
    ASSERT_TRUE(account_storage_->TriggerLoadCompletion());
  }

 private:
  std::unique_ptr<KeyedService> CreateReadingListModel(
      content::BrowserContext* context) {
    auto local_storage = std::make_unique<FakeReadingListModelStorage>();
    auto account_storage = std::make_unique<FakeReadingListModelStorage>();
    local_storage_ = local_storage->AsWeakPtr();
    account_storage_ = account_storage->AsWeakPtr();
    return std::make_unique<reading_list::DualReadingListModel>(
        std::make_unique<ReadingListModelImpl>(
            std::move(local_storage), syncer::StorageType::kUnspecified,
            syncer::WipeModelUponSyncDisabledBehavior::kNever,
            base::DefaultClock::GetInstance()),
        std::make_unique<ReadingListModelImpl>(
            std::move(account_storage), syncer::StorageType::kAccount,
            syncer::WipeModelUponSyncDisabledBehavior::kAlways,
            base::DefaultClock::GetInstance()));
  }

  base::WeakPtr<FakeReadingListModelStorage> local_storage_;
  base::WeakPtr<FakeReadingListModelStorage> account_storage_;
};

IN_PROC_BROWSER_TEST_F(ImportDataHandlerSafariExportSlowReadingListBrowserTest,
                       WaitsForReadingListToLoad) {
  size_t history_size = 0;
  const base::FilePath export_path = CreateExportFile(history_size);
  ReadingListModel* reading_list_model =
      ReadingListModelFactory::GetForBrowserContext(profile());

  ui::FakeSelectFileDialog::ScopedFactory dialog_factory;
  dialog_factory.SetOpenCallback(base::DoNothing());
  web_ui_.set_web_contents(
      browser()->GetTabStripModel()->GetActiveWebContents());
  TestImportDataHandler handler;
  handler.set_web_ui(&web_ui_);
  handler.RegisterMessages();

  SendWebUIMessage("chooseSafariExportFile");
  ASSERT_TRUE(dialog_factory.GetLastDialog());
  ASSERT_TRUE(
      dialog_factory.GetLastDialog()->CallFileSelected(export_path, "zip"));
  // The file can be read before the Reading List is loaded.
  const base::Value prepared = WaitForResolvedValue();
  EXPECT_EQ(prepared.GetDict().FindIntByDottedPath("readingList.count"), 2);

  SendWebUIMessage(
      "importSafariExport",
      base::ListValue().Append(base::DictValue().Set("readingList", true)));
  // Nothing is imported until the Reading List is loaded. Let the tasks which
  // are already posted run, as data is imported asynchronously.
  base::test::TestFuture<void> posted_tasks_run;
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, posted_tasks_run.GetCallback());
  ASSERT_TRUE(posted_tasks_run.Wait());
  ASSERT_FALSE(reading_list_model->loaded());
  EXPECT_TRUE(web_ui_.call_data().empty());

  LoadReadingList();
  const base::Value imported = WaitForResolvedValue();
  EXPECT_EQ(imported.GetDict().FindInt("readingList"), 2);
  EXPECT_THAT(
      reading_list_model->GetKeys(),
      UnorderedElementsAre(GURL(kReadingListUrl1), GURL(kReadingListUrl2)));
}

}  // namespace

}  // namespace settings
