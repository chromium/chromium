// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/user_data_importer/utility/safari_data_importer.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <string_view>

#include "base/containers/span.h"
#include "base/files/file.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/i18n/language_tag.h"
#include "base/numerics/byte_conversions.h"
#include "base/path_service.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/utf_string_conversions.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/mock_callback.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/scoped_mock_clock_override.h"
#include "base/test/task_environment.h"
#include "base/time/default_clock.h"
#include "base/values.h"
#include "build/blink_buildflags.h"
#include "components/affiliations/core/browser/fake_affiliation_service.h"
#include "components/autofill/core/browser/foundations/test_autofill_client.h"
#include "components/autofill/core/common/autofill_features.h"
#include "components/autofill/core/common/autofill_prefs.h"
#include "components/bookmarks/browser/bookmark_model.h"
#include "components/bookmarks/browser/bookmark_node.h"
#include "components/bookmarks/common/bookmark_pref_names.h"
#include "components/bookmarks/test/bookmark_test_helpers.h"
#include "components/bookmarks/test/test_bookmark_client.h"
#include "components/bookmarks/test/test_matchers.h"
#include "components/history/core/browser/history_service.h"
#include "components/history/core/common/pref_names.h"
#include "components/history/core/test/history_service_test_util.h"
#include "components/password_manager/core/browser/features/password_manager_features_util.h"
#include "components/password_manager/core/browser/import/import_results.h"
#include "components/password_manager/core/browser/import/password_importer.h"
#include "components/password_manager/core/browser/password_store/test_password_store.h"
#include "components/password_manager/core/browser/ui/credential_ui_entry.h"
#include "components/password_manager/core/browser/ui/saved_passwords_presenter.h"
#include "components/password_manager/core/common/password_manager_constants.h"
#include "components/password_manager/core/common/password_manager_pref_names.h"
#include "components/password_manager/services/csv_password/fake_password_parser_service.h"
#include "components/prefs/testing_pref_service.h"
#include "components/reading_list/core/fake_reading_list_model_storage.h"
#include "components/reading_list/core/reading_list_model.h"
#include "components/reading_list/core/reading_list_model_impl.h"
#include "components/sync/service/sync_service.h"
#include "components/sync/test/test_sync_service.h"
#include "components/user_data_importer/utility/bookmark_parser.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/zlib/google/zip.h"
#if !BUILDFLAG(IS_IOS)
#include "components/user_data_importer/content/content_bookmark_parser.h"
#include "components/user_data_importer/content/fake_bookmark_html_parser.h"
#include "components/user_data_importer/mojom/bookmark_html_parser.mojom.h"
#endif  // !BUILDFLAG(IS_IOS)

#if BUILDFLAG(USE_BLINK)
#include "content/public/test/browser_task_environment.h"  // nogncheck
#else
#include "ios/web/public/test/web_task_environment.h"
#endif  // BUILDFLAG(USE_BLINK)

using bookmarks::test::IsFolder;
using bookmarks::test::IsUrlBookmark;

using password_manager::ImportEntry;
using password_manager::ImportResults;

using testing::_;
using testing::AllOf;
using testing::AnyNumber;
using testing::Assign;
using testing::ElementsAre;
using testing::Field;
using testing::IsEmpty;
using testing::Property;
using testing::SizeIs;

namespace user_data_importer {

MATCHER_P(IsOkAndHolds, value, "") {
  return arg.has_value() && arg.value() == value;
}

MATCHER_P(IsError, error, "") {
  return !arg.has_value() && arg.error() == error;
}

class MockSafariDataImportClient : public SafariDataImportClient {
 public:
  MockSafariDataImportClient() = default;
  ~MockSafariDataImportClient() override = default;

  MOCK_METHOD(void, OnTotalFailure, (), (override));
  MOCK_METHOD(void, OnBookmarksReady, (CountOrError), (override));
  MOCK_METHOD(void, OnReadingListReady, (CountOrError), (override));
  MOCK_METHOD(void, OnHistoryReady, (CountOrError), (override));
  MOCK_METHOD(void,
              OnPasswordsReady,
              ((base::expected<password_manager::ImportResults,
                               ImportPreparationError>)),
              (override));
  MOCK_METHOD(void, OnPaymentCardsReady, (CountOrError), (override));
  MOCK_METHOD(void, OnBookmarksImported, (size_t count), (override));
  MOCK_METHOD(void, OnReadingListImported, (size_t count), (override));
  MOCK_METHOD(void, OnHistoryImported, (size_t count), (override));
  MOCK_METHOD(void,
              OnPasswordsImported,
              (const ImportResults& results),
              (override));
  MOCK_METHOD(void, OnPaymentCardsImported, (size_t count), (override));

  base::WeakPtr<SafariDataImportClient> AsWeakPtr() override {
    return weak_ptr_factory_.GetWeakPtr();
  }

 private:
  base::WeakPtrFactory<MockSafariDataImportClient> weak_ptr_factory_{this};
};

class SafariDataImporterTest : public testing::Test {
 public:
#if BUILDFLAG(IS_IOS)
  SafariDataImporterTest() : receiver_{&service_} {}
#else
  SafariDataImporterTest()
      : html_parser_receiver_{&fake_utility_parser_}, receiver_{&service_} {}
#endif  // BUILDFLAG(IS_IOS)

  ~SafariDataImporterTest() override = default;

  SafariDataImporterTest(const SafariDataImporterTest&) = delete;
  SafariDataImporterTest& operator=(const SafariDataImporterTest&) = delete;

  syncer::TestSyncService sync_service_;
  TestingPrefServiceSimple pref_service_;

 protected:
#if BUILDFLAG(USE_BLINK)
  content::BrowserTaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
#else
  web::WebTaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
#endif  // BUILDFLAG(USE_BLINK)

  // Whether the history service is backed by a database. Without a database,
  // imported history entries are not stored and can't be queried.
  virtual bool ShouldCreateHistoryDatabase() const { return false; }

  void SetUp() override {
    CHECK(history_dir_.CreateUniqueTempDir());
    history_service_ = history::CreateHistoryService(
        history_dir_.GetPath(), /*create_db=*/ShouldCreateHistoryDatabase());

    auto bookmark_client = std::make_unique<bookmarks::TestBookmarkClient>();

    bookmark_model_ = bookmarks::TestBookmarkClient::CreateModelWithClient(
        std::move(bookmark_client));

    auto storage = std::make_unique<FakeReadingListModelStorage>();

    base::WeakPtr<FakeReadingListModelStorage> storage_ptr =
        storage->AsWeakPtr();

    reading_list_model_ = std::make_unique<ReadingListModelImpl>(
        std::move(storage), syncer::StorageType::kUnspecified,
        syncer::WipeModelUponSyncDisabledBehavior::kNever,
        base::DefaultClock::GetInstance());

    storage_ptr->TriggerLoadCompletion();

    pref_service_.registry()->RegisterBooleanPref(
        password_manager::prefs::kCredentialsEnableService, true);
    pref_service_.registry()->RegisterBooleanPref(
        prefs::kSavingBrowserHistoryDisabled, false);
    pref_service_.registry()->RegisterBooleanPref(
        bookmarks::prefs::kEditBookmarksEnabled, true);
    pref_service_.registry()->RegisterBooleanPref(
        autofill::prefs::kAutofillCreditCardEnabled, true);
    pref_service_.registry()->RegisterListPref(
        autofill::prefs::kAutofillTypesBlocked);

#if BUILDFLAG(IS_IOS)
    auto parser = MakeBookmarkParser();
#else
    auto parser = std::make_unique<ContentBookmarkParser>(
        ContentBookmarkParser::SafariReadingList::kSeparate);
    parser->SetServiceForTesting(
        html_parser_receiver_.BindNewPipeAndPassRemote());
#endif  // BUILDFLAG(IS_IOS)

    importer_ = std::make_unique<SafariDataImporter>(
        &client_, &presenter_,
        &autofill_client_.GetPersonalDataManager().payments_data_manager(),
        history_service_.get(), bookmark_model_.get(),
        reading_list_model_.get(), &sync_service_, &pref_service_,
        std::move(parser), base::i18n::GetKnownLanguageTag("en-US"));

    mojo::PendingRemote<password_manager::mojom::CSVPasswordParser>
        pending_remote{receiver_.BindNewPipeAndPassRemote()};
    importer_->password_importer_->SetServiceForTesting(
        std::move(pending_remote));
    importer_->password_importer_->SetDeleteFileForTesting(
        mock_delete_file_.Get());

    profile_store_->Init();
    account_store_->Init();
    // Use of Unretained below is safe because the RunUntil loop below
    // guarantees this outlives the tasks.
    presenter_.Init(base::BindOnce(&SafariDataImporterTest::OnPresenterReady,
                                   base::Unretained(this)));
    WaitUntilPresenterIsReady();

    // Most tests have no Reading List entry. The client may be informed of
    // that any number of times, so that only the tests which have Reading List
    // entries, or in which their import is blocked, need to expect it.
    EXPECT_CALL(client_, OnReadingListReady(IsOkAndHolds(0u)))
        .Times(AnyNumber());
    EXPECT_CALL(client_, OnReadingListImported(0)).Times(AnyNumber());
  }

  void TearDown() override {
    account_store_->ShutdownOnUIThread();
    profile_store_->ShutdownOnUIThread();
    history_service_->Shutdown();
    Synchronize();
    task_tracker_.TryCancelAll();
  }

  const std::vector<ImportedBookmarkEntry>& GetPendingBookmarks() const {
    return importer_->pending_bookmarks_;
  }

  const std::vector<ImportedBookmarkEntry>& GetPendingReadingList() const {
    return importer_->pending_reading_list_;
  }

  void PrepareBookmarks(std::string html_data) {
    bookmarks_idle_ = false;
    base::ScopedTempDir dir;
    ASSERT_TRUE(dir.CreateUniqueTempDir());
    base::FilePath path = dir.GetPath().AppendASCII("bookmarks.html");
    ASSERT_TRUE(base::WriteFile(path, html_data));

    importer_->PrepareBookmarks(
        SafariDataImporter::BlockingWorker::BookmarkUnzipResult(
            std::move(path), html_data.length()));
    Synchronize();
  }

  // Provides the importer with `parsed_bookmarks`, as the bookmark parser
  // does once it has parsed the bookmarks file.
  void PrepareParsedBookmarks(
      BookmarkParser::ParsedBookmarks parsed_bookmarks) {
    importer_->OnBookmarksParsed(std::move(parsed_bookmarks));
    Synchronize();
  }

  // Provides the importer with two parsed bookmarks and three parsed Reading
  // List entries.
  void PrepareTwoBookmarksAndThreeReadingListEntries() {
    auto make_entry = [](const char* url, const char16_t* title) {
      ImportedBookmarkEntry entry;
      entry.in_toolbar = false;
      entry.is_folder = false;
      entry.url = GURL(url);
      entry.title = title;
      entry.creation_time = base::Time::Now();
      return entry;
    };
    BookmarkParser::ParsedBookmarks parsed_bookmarks;
    parsed_bookmarks.bookmarks = {
        make_entry("https://www.example.com/bookmark1", u"Bookmark 1"),
        make_entry("https://www.example.com/bookmark2", u"Bookmark 2")};
    parsed_bookmarks.reading_list = {
        make_entry("https://www.example.com/article1", u"Article 1"),
        make_entry("https://www.example.com/article2", u"Article 2"),
        make_entry("https://www.example.com/article3", u"Article 3")};
    PrepareParsedBookmarks(std::move(parsed_bookmarks));
  }

  void PreparePasswords(std::string csv_data) {
    importer_->PreparePasswords(std::move(csv_data));
    Synchronize();
  }

  // Executes the import, using selected_ids to resolve password conflicts.
  // Only the data types in `selection` are imported.
  void CompleteImport(const std::vector<int>& selected_ids,
                      const ImportSelection& selection = {}) {
    StartCompleteImport(selected_ids, selection);
    WaitForCompleteImport();
  }

  // The two steps of `CompleteImport()`, for tests which need to know what
  // happens before the importer returns.
  void StartCompleteImport(const std::vector<int>& selected_ids,
                           const ImportSelection& selection = {}) {
    importer_->CompleteImport(selected_ids, selection);
  }
  void WaitForCompleteImport() { Synchronize(); }

  void DestroyImporter() { importer_.reset(); }

  // Returns the passwords which are saved, as the password importer sees them.
  std::vector<password_manager::CredentialUIEntry> GetSavedCredentials() const {
    return presenter_.GetSavedCredentials();
  }

  void PreparePaymentCards(std::vector<PaymentCardEntry> payment_cards) {
    importer_->PreparePaymentCards(
        SafariDataImporter::BlockingWorker::PaymentCardParseResult(
            std::move(payment_cards), /*size=*/0));
    Synchronize();
  }

  void PrepareInvalidFile() {
    PrepareFile(base::FilePath(FILE_PATH_LITERAL("/invalid/path/to/zip/file")));
  }

  void PrepareImportFromFile(
      SafariDataImporter::HistoryProfileScope history_scope =
          SafariDataImporter::HistoryProfileScope::kAllProfiles) {
    base::FilePath zip_archive_path;
    ASSERT_TRUE(base::PathService::Get(base::DIR_ASSETS, &zip_archive_path));
    PrepareFile(
        zip_archive_path.Append(FILE_PATH_LITERAL("valid_test_archive.zip")),
        history_scope);
  }

  // Prepares an import from an archive whose only file is the history of a
  // non-default Safari profile.
  void PrepareImportFromNonDefaultProfileHistoryFile(
      SafariDataImporter::HistoryProfileScope history_scope) {
    base::FilePath zip_archive_path;
    ASSERT_TRUE(base::PathService::Get(base::DIR_ASSETS, &zip_archive_path));
    PrepareFile(zip_archive_path.Append(FILE_PATH_LITERAL(
                    "non_default_profile_history_test_archive.zip")),
                history_scope);
  }

  // Returns the URLs stored by the history service.
  std::vector<GURL> GetHistoryUrls() {
    history::QueryResults results;
    history_service()->QueryHistory(
        u"", history::QueryOptions(),
        base::BindLambdaForTesting(
            [&](history::QueryResults r) { results = std::move(r); }),
        &task_tracker_);
    history::BlockUntilHistoryProcessesPendingRequests(history_service());

    std::vector<GURL> urls;
    for (const history::URLResult& result : results) {
      urls.push_back(result.url());
    }
    return urls;
  }

  void PrepareImportFromGarbageFile() {
    base::FilePath zip_archive_path;
    ASSERT_TRUE(base::PathService::Get(base::DIR_ASSETS, &zip_archive_path));
    PrepareFile(
        zip_archive_path.Append(FILE_PATH_LITERAL("garbage_test_archive.zip")));
  }

  void PrepareImportFromNonASCIIFile() {
    base::FilePath zip_archive_path;
    ASSERT_TRUE(base::PathService::Get(base::DIR_ASSETS, &zip_archive_path));
    PrepareFile(zip_archive_path.Append(
        base::FilePath(FILE_PATH_LITERAL("non_ascii测试文件.zip"))));
  }

  // Creates a deflated ZIP archive in `temp_dir` containing `entries`
  // (filename -> uncompressed contents) and returns its path.
  base::FilePath CreateZipArchive(
      base::ScopedTempDir& temp_dir,
      const std::vector<std::pair<std::string, std::string>>& entries) {
    CHECK(temp_dir.CreateUniqueTempDir());
    base::FilePath staging_dir = temp_dir.GetPath().AppendASCII("staging");
    CHECK(base::CreateDirectory(staging_dir));
    for (const auto& [filename, content] : entries) {
      CHECK(base::WriteFile(staging_dir.AppendASCII(filename), content));
    }
    base::FilePath zip_path = temp_dir.GetPath().AppendASCII("crafted.zip");
    CHECK(zip::Zip(staging_dir, zip_path, /*include_hidden_files=*/false));
    return zip_path;
  }

  void PrepareImportFromCustomZip(const base::FilePath& zip_path) {
    PrepareFile(zip_path);
  }

  void CancelImport() { importer_->CancelImport(); }

  void SetHistorySizeThreshold(size_t history_size_threshold) {
    importer_->history_size_threshold_ = history_size_threshold;
  }

  // Sets an expectation of a call to `OnTotalFailure`, and adds the side
  // effect of setting the `bookmarks_idle_` bit.
  void ExpectTotalFailure() {
    EXPECT_CALL(client_, OnTotalFailure())
        .WillOnce(Assign(&bookmarks_idle_, true));
  }

  // Sets an expectation of a call to `OnBookmarksReady`, and adds the side
  // effect of setting the `bookmarks_idle_` bit.
  void ExpectBookmarksReady(auto result, int times = 1) {
    EXPECT_CALL(client_, OnBookmarksReady(result))
        .Times(times)
        .WillRepeatedly(Assign(&bookmarks_idle_, true));
  }

  // Sets an expectation of a call to `OnReadingListReady`.
  void ExpectReadingListReady(auto result, int times = 1) {
    EXPECT_CALL(client_, OnReadingListReady(result)).Times(times);
  }

  void MarkBookmarksIdle() { bookmarks_idle_ = true; }

  const bookmarks::BookmarkNode* GetOtherBookmarkNode() {
    return bookmark_model_->other_node();
  }

  // Helper function for the "sync enabled" test.
  void PasswordsImportToAccountStore() {
    sync_service_.SetSignedIn(signin::ConsentLevel::kSignin);
    ASSERT_TRUE(password_manager::features_util::IsAccountStorageActive(
        &sync_service_));

    constexpr char kTestCSVInput[] =
        "Url,Username,Password,Note\n"
        "https://account.example.com,user1,pass1,note1\n";

    EXPECT_CALL(
        client_,
        OnPasswordsReady(Property(
            &base::expected<ImportResults, ImportPreparationError>::value,
            AllOf(Field(&ImportResults::number_imported, 0u),
                  Field(&ImportResults::number_to_import, 1u)))));
    PreparePasswords(kTestCSVInput);

    EXPECT_CALL(client_, OnPasswordsImported(AllOf(
                             Field(&ImportResults::number_imported, 1u),
                             Field(&ImportResults::number_to_import, 0u))));
    EXPECT_CALL(client_, OnBookmarksImported(0));
    EXPECT_CALL(client_, OnHistoryImported(0));
    EXPECT_CALL(client_, OnPaymentCardsImported(0));

    CompleteImport({});

    EXPECT_THAT(GetAllLoginsSync(account_store()), SizeIs(1));
    EXPECT_THAT(GetAllLoginsSync(profile_store()), IsEmpty());
  }

  // Helper function for the "sync disabled" test.
  void PasswordsImportToProfileStore() {
    sync_service_.SetSignedOut();
    ASSERT_FALSE(password_manager::features_util::IsAccountStorageActive(
        &sync_service_));

    constexpr char kTestCSVInput[] =
        "Url,Username,Password,Note\n"
        "https://profile.example.com,user2,pass2,note2\n";

    EXPECT_CALL(
        client_,
        OnPasswordsReady(Property(
            &base::expected<ImportResults, ImportPreparationError>::value,
            AllOf(Field(&ImportResults::number_imported, 0u),
                  Field(&ImportResults::number_to_import, 1u)))));
    PreparePasswords(kTestCSVInput);

    EXPECT_CALL(client_, OnPasswordsImported(AllOf(
                             Field(&ImportResults::number_imported, 1u),
                             Field(&ImportResults::number_to_import, 0u))));
    EXPECT_CALL(client_, OnBookmarksImported(0));
    EXPECT_CALL(client_, OnHistoryImported(0));
    EXPECT_CALL(client_, OnPaymentCardsImported(0));

    CompleteImport({});

    EXPECT_THAT(GetAllLoginsSync(profile_store()), SizeIs(1));
    EXPECT_THAT(GetAllLoginsSync(account_store()), IsEmpty());
  }

  // Helper to set up common expectations for the "Ready" phase of an
  // end-to-end file import.
  void SetUpEndToEndPrepareExpectations() {
    EXPECT_CALL(
        client_,
        OnPasswordsReady(Property(
            &base::expected<ImportResults, ImportPreparationError>::value,
            AllOf(Field(&ImportResults::number_imported, 0u),
                  Field(&ImportResults::number_to_import, 3u)))));

    ExpectBookmarksReady(IsOkAndHolds(5u));
#if BUILDFLAG(IS_IOS)
    // The Reading List of the archive is empty, but the iOS parser counts the
    // folder which holds it.
    ExpectReadingListReady(IsOkAndHolds(1u));
#endif

    EXPECT_CALL(client_, OnPaymentCardsReady(IsOkAndHolds(3u)));
    EXPECT_CALL(client_,
                OnHistoryReady(IsOkAndHolds(13u)));  // Approximation.
  }

  // Helper to set up common expectations for the "Imported" phase of an
  // end-to-end file import, in which only the data types in `selection` are
  // imported.
  void SetUpEndToEndCompleteExpectations(
      const ImportSelection& selection = {}) {
    EXPECT_CALL(client_, OnPasswordsImported(AllOf(
                             Field(&ImportResults::number_imported,
                                   selection.passwords ? 3u : 0u),
                             Field(&ImportResults::number_to_import, 0u))));

    EXPECT_CALL(client_, OnBookmarksImported(selection.bookmarks ? 5u : 0u));
    EXPECT_CALL(client_,
                OnPaymentCardsImported(selection.payment_cards ? 3u : 0u));
    EXPECT_CALL(client_,
                OnHistoryImported(selection.history ? 7u : 0u));  // Actual.
  }

  // Helper to set up the expectations for completing an import a second time,
  // without preparing it again. Any number of items may be imported, other
  // than for the data types which have their own expectation.
  void ExpectAnyNumberOfImportedItems() {
    testing::Mock::VerifyAndClearExpectations(&client_);
    EXPECT_CALL(client_, OnPasswordsImported(_)).Times(testing::AnyNumber());
    EXPECT_CALL(client_, OnBookmarksImported(_)).Times(testing::AnyNumber());
    EXPECT_CALL(client_, OnReadingListImported(_)).Times(testing::AnyNumber());
    EXPECT_CALL(client_, OnPaymentCardsImported(_)).Times(testing::AnyNumber());
    EXPECT_CALL(client_, OnHistoryImported(_)).Times(testing::AnyNumber());
  }

  // Returns the number of passwords saved in both stores. Logins are grouped
  // by sign-on realm, so the individual logins are counted.
  size_t GetStoredPasswordCount() {
    size_t password_count = 0;
    for (password_manager::TestPasswordStore* store :
         {profile_store(), account_store()}) {
      for (const auto& [realm, logins] : GetAllLoginsSync(store)) {
        password_count += logins.size();
      }
    }
    return password_count;
  }

  // Returns the payment cards which are stored.
  std::vector<const autofill::CreditCard*> GetStoredPaymentCards() {
    return autofill_client()
        ->GetPersonalDataManager()
        .payments_data_manager()
        .GetCreditCards();
  }

  ReadingListModel* GetReadingListModel() { return reading_list_model_.get(); }

  password_manager::TestPasswordStore* profile_store() {
    return profile_store_.get();
  }
  password_manager::TestPasswordStore* account_store() {
    return account_store_.get();
  }

  autofill::TestAutofillClient* autofill_client() { return &autofill_client_; }

  history::HistoryService* history_service() { return history_service_.get(); }

  testing::StrictMock<MockSafariDataImportClient> client_;

  base::CancelableTaskTracker task_tracker_;

 private:
  void WaitUntilPresenterIsReady() {
    ASSERT_TRUE(base::test::RunUntil([&]() { return presenter_ready_; }));
  }

  void OnPresenterReady() { presenter_ready_ = true; }

  void PrepareFile(const base::FilePath& file,
                   SafariDataImporter::HistoryProfileScope history_scope =
                       SafariDataImporter::HistoryProfileScope::kAllProfiles) {
    bookmarks_idle_ = false;
    importer_->PrepareImport(file, history_scope);
    Synchronize();
  }

  void Synchronize() {
    task_environment_.RunUntilIdle();
#if BUILDFLAG(IS_IOS)
    // TODO(crbug.com/407587751): This hangs forever if not satisfied, probably
    // because of `clock_`. We should instead fail with a timeout, but this will
    // require refactoring how we mock time in this suite.
    ASSERT_TRUE(base::test::RunUntil([&]() { return bookmarks_idle_; }));
#endif  // BUILDFLAG(IS_IOS)
  }

#if !BUILDFLAG(IS_IOS)
  FakeBookmarkHtmlParser fake_utility_parser_;
  mojo::Receiver<user_data_importer::mojom::BookmarkHtmlParser>
      html_parser_receiver_;
#endif  // !BUILDFLAG(IS_IOS)

  password_manager::FakePasswordParserService service_;
  mojo::Receiver<password_manager::mojom::CSVPasswordParser> receiver_;
  autofill::TestAutofillClient autofill_client_;
  base::ScopedTempDir history_dir_;
  std::unique_ptr<history::HistoryService> history_service_;
  std::unique_ptr<bookmarks::BookmarkModel> bookmark_model_;
  std::unique_ptr<ReadingListModel> reading_list_model_;
  bool presenter_ready_ = false;

  // On iOS, bookmark processing happens in WebKit, so running until idle isn't
  // sufficient; we need to manually track when the parser becomes idle. This is
  // managed by the combination of `ExpectBookmarksReady` and `Synchronize`.
  bool bookmarks_idle_ = true;

  scoped_refptr<password_manager::TestPasswordStore> profile_store_ =
      base::MakeRefCounted<password_manager::TestPasswordStore>(
          password_manager::IsAccountStore(false));
  scoped_refptr<password_manager::TestPasswordStore> account_store_ =
      base::MakeRefCounted<password_manager::TestPasswordStore>(
          password_manager::IsAccountStore(true));
  affiliations::FakeAffiliationService affiliation_service_;
  password_manager::SavedPasswordsPresenter presenter_{
      &affiliation_service_, profile_store_, account_store_};

  std::unique_ptr<SafariDataImporter> importer_;

  testing::StrictMock<base::MockCallback<
      password_manager::PasswordImporter::DeleteFileCallback>>
      mock_delete_file_;
};

TEST_F(SafariDataImporterTest, Bookmarks_Basic) {
  ExpectBookmarksReady(IsOkAndHolds(2u));

  PrepareBookmarks(R"(
      <!DOCTYPE NETSCAPE-Bookmark-file-1>
      <!--This is an automatically generated file.
      It will be read and overwritten.
      Do Not Edit! -->
      <DL>
      <DT><A HREF="https://www.google.com/" ADD_DATE="904914000">Google</A>
      <DT><A HREF="https://www.chromium.org/">Chromium</A>
      </DL>)");

  ASSERT_EQ(GetPendingBookmarks().size(), 2u);
  ImportedBookmarkEntry entry = GetPendingBookmarks()[0];
  EXPECT_FALSE(entry.is_folder);
  EXPECT_EQ(entry.title, u"Google");
  EXPECT_EQ(entry.creation_time,
            base::Time::FromSecondsSinceUnixEpoch(904914000));
  EXPECT_EQ(entry.url, GURL("https://www.google.com/"));
  EXPECT_THAT(entry.path, IsEmpty());

  entry = GetPendingBookmarks()[1];
  EXPECT_FALSE(entry.is_folder);
  EXPECT_EQ(entry.title, u"Chromium");
  // No timestamp maps to current time.
  EXPECT_EQ(entry.creation_time, base::Time::Now());
  EXPECT_EQ(entry.url, GURL("https://www.chromium.org/"));
  EXPECT_THAT(entry.path, IsEmpty());

  EXPECT_EQ(GetPendingReadingList().size(), 0u);
}

// Identical to the above test, but without the top-level <DL> tag enclosing it.
// It's documented as part of the format, but real-world Safari exports don't
// use it, so we have to support both with and without.
TEST_F(SafariDataImporterTest, Bookmarks_NoTopLevelDL) {
  ExpectBookmarksReady(IsOkAndHolds(2u));

  PrepareBookmarks(
      R"(<!DOCTYPE NETSCAPE-Bookmark-file-1>
      <!--This is an automatically generated file.
      It will be read and overwritten.
      Do Not Edit! -->
      <DT><A HREF="https://www.google.com/" ADD_DATE="904914000">Google</A>
      <DT><A HREF="https://www.chromium.org/">Chromium</A>)");

  ASSERT_EQ(GetPendingBookmarks().size(), 2u);
  ImportedBookmarkEntry entry = GetPendingBookmarks()[0];
  EXPECT_FALSE(entry.is_folder);
  EXPECT_EQ(entry.title, u"Google");
  EXPECT_EQ(entry.creation_time,
            base::Time::FromSecondsSinceUnixEpoch(904914000));
  EXPECT_EQ(entry.url, GURL("https://www.google.com/"));
  EXPECT_THAT(entry.path, IsEmpty());

  entry = GetPendingBookmarks()[1];
  EXPECT_FALSE(entry.is_folder);
  EXPECT_EQ(entry.title, u"Chromium");
  // No timestamp maps to current time.
  EXPECT_EQ(entry.creation_time, base::Time::Now());
  EXPECT_EQ(entry.url, GURL("https://www.chromium.org/"));
  EXPECT_THAT(entry.path, IsEmpty());

  EXPECT_EQ(GetPendingReadingList().size(), 0u);
}

TEST_F(SafariDataImporterTest, Bookmarks_Folders) {
  ExpectBookmarksReady(IsOkAndHolds(3u));

  PrepareBookmarks(
      R"(<!DOCTYPE NETSCAPE-Bookmark-file-1>
      <!--This is an automatically generated file.
      It will be read and overwritten.
      Do Not Edit! -->
      <DL>
      <DT><A HREF="https://www.google.com/" ADD_DATE="904914000">Google</A>
      <DT><H3>Folder 1</H3>
      <DL><p>
        <DT><A HREF="https://www.example.com/" ADD_DATE="915181200">Example</A>
        <DT><H3 ADD_DATE="1145523600">Folder 1.1</H3>
        <DL><p>
          <DT><A HREF="https://en.wikipedia.org/wiki/Kitsune" ADD_DATE="1674205200">Kitsune</A>
        </DL><p>
      </DL><p>
      <DT><H3>Empty Folder</H3>
      <DL><p>
      </DL>
      </DL>)");

#if BUILDFLAG(IS_IOS)
  ASSERT_EQ(GetPendingBookmarks().size(), 6u);

  ImportedBookmarkEntry entry = GetPendingBookmarks()[0];
  EXPECT_FALSE(entry.is_folder);
  EXPECT_EQ(entry.title, u"Google");
  EXPECT_EQ(entry.creation_time,
            base::Time::FromSecondsSinceUnixEpoch(904914000));
  EXPECT_EQ(entry.url, GURL("https://www.google.com/"));
  EXPECT_THAT(entry.path, IsEmpty());

  entry = GetPendingBookmarks()[1];
  EXPECT_TRUE(entry.is_folder);
  EXPECT_EQ(entry.title, u"Folder 1");
  // No timestamp maps to current time.
  EXPECT_EQ(entry.creation_time, base::Time::Now());
  EXPECT_TRUE(entry.url.is_empty());
  EXPECT_THAT(entry.path, IsEmpty());

  entry = GetPendingBookmarks()[2];
  EXPECT_FALSE(entry.is_folder);
  EXPECT_EQ(entry.title, u"Example");
  EXPECT_EQ(entry.creation_time,
            base::Time::FromSecondsSinceUnixEpoch(915181200));
  EXPECT_EQ(entry.url, GURL("https://www.example.com/"));
  EXPECT_THAT(entry.path, ElementsAre(u"Folder 1"));

  entry = GetPendingBookmarks()[3];
  EXPECT_TRUE(entry.is_folder);
  EXPECT_EQ(entry.title, u"Folder 1.1");
  EXPECT_EQ(entry.creation_time,
            base::Time::FromSecondsSinceUnixEpoch(1145523600));
  EXPECT_TRUE(entry.url.is_empty());
  EXPECT_THAT(entry.path, ElementsAre(u"Folder 1"));

  entry = GetPendingBookmarks()[4];
  EXPECT_FALSE(entry.is_folder);
  EXPECT_EQ(entry.title, u"Kitsune");
  EXPECT_EQ(entry.creation_time,
            base::Time::FromSecondsSinceUnixEpoch(1674205200));
  EXPECT_EQ(entry.url, GURL("https://en.wikipedia.org/wiki/Kitsune"));
  EXPECT_THAT(entry.path, ElementsAre(u"Folder 1", u"Folder 1.1"));

  entry = GetPendingBookmarks()[5];
  EXPECT_TRUE(entry.is_folder);
  EXPECT_EQ(entry.title, u"Empty Folder");
  // No timestamp maps to current time.
  EXPECT_EQ(entry.creation_time, base::Time::Now());
  EXPECT_TRUE(entry.url.is_empty());
  EXPECT_THAT(entry.path, IsEmpty());

  EXPECT_EQ(GetPendingReadingList().size(), 0u);
#else
  ASSERT_EQ(GetPendingBookmarks().size(), 4u);

  ImportedBookmarkEntry entry = GetPendingBookmarks()[0];
  EXPECT_FALSE(entry.is_folder);
  EXPECT_EQ(entry.title, u"Google");
  EXPECT_EQ(entry.creation_time,
            base::Time::FromSecondsSinceUnixEpoch(904914000));
  EXPECT_EQ(entry.url, GURL("https://www.google.com/"));
  EXPECT_THAT(entry.path, IsEmpty());

  entry = GetPendingBookmarks()[1];
  EXPECT_FALSE(entry.is_folder);
  EXPECT_EQ(entry.title, u"Example");
  EXPECT_EQ(entry.creation_time,
            base::Time::FromSecondsSinceUnixEpoch(915181200));
  EXPECT_EQ(entry.url, GURL("https://www.example.com/"));
  EXPECT_THAT(entry.path, ElementsAre(u"Folder 1"));

  entry = GetPendingBookmarks()[2];
  EXPECT_FALSE(entry.is_folder);
  EXPECT_EQ(entry.title, u"Kitsune");
  EXPECT_EQ(entry.creation_time,
            base::Time::FromSecondsSinceUnixEpoch(1674205200));
  EXPECT_EQ(entry.url, GURL("https://en.wikipedia.org/wiki/Kitsune"));
  EXPECT_THAT(entry.path, ElementsAre(u"Folder 1", u"Folder 1.1"));

  entry = GetPendingBookmarks()[3];
  EXPECT_TRUE(entry.is_folder);
  EXPECT_EQ(entry.title, u"Empty Folder");
  // No timestamp maps to current time.
  EXPECT_EQ(entry.creation_time, base::Time::Now());
  EXPECT_TRUE(entry.url.is_empty());
  EXPECT_THAT(entry.path, IsEmpty());

  EXPECT_EQ(GetPendingReadingList().size(), 0u);
#endif  // BUILDFLAG(IS_IOS)
}

TEST_F(SafariDataImporterTest, Bookmarks_ReadingList) {
  ExpectBookmarksReady(IsOkAndHolds(1u));
  // Unlike the content parser, the iOS parser also provides the folder which
  // holds the Reading List.
#if BUILDFLAG(IS_IOS)
  ExpectReadingListReady(IsOkAndHolds(3u));
#else
  ExpectReadingListReady(IsOkAndHolds(2u));
#endif  // BUILDFLAG(IS_IOS)

  PrepareBookmarks(
      R"(<!DOCTYPE NETSCAPE-Bookmark-file-1>
      <!--This is an automatically generated file.
      It will be read and overwritten.
      Do Not Edit! -->
      <DL>
      <DT><A HREF="https://www.google.com/" ADD_DATE="904914000">Google</A>
      <DT><H3 id="com.apple.ReadingList">Reading List</H3>
      <DL><p>
      <DT><A HREF="https://en.wikipedia.org/wiki/The_Beach_Boys">The Beach Boys</A>
      <DT><A HREF="https://en.wikipedia.org/wiki/Brian_Wilson" ADD_DATE="-868878000">Brian Wilson</A>
      </DL><p>
      </DL>)");

  EXPECT_EQ(GetPendingBookmarks().size(), 1u);

  std::vector<ImportedBookmarkEntry> reading_list = GetPendingReadingList();
#if BUILDFLAG(IS_IOS)
  ASSERT_EQ(reading_list.size(), 3u);

  ImportedBookmarkEntry folder = reading_list[0];
  EXPECT_TRUE(folder.is_folder);
  EXPECT_EQ(folder.title, u"Reading List");
  EXPECT_EQ(folder.creation_time, base::Time::Now());
  EXPECT_TRUE(folder.url.is_empty());
  EXPECT_THAT(folder.path, IsEmpty());

  reading_list.erase(reading_list.begin());
#endif  // BUILDFLAG(IS_IOS)
  ASSERT_EQ(reading_list.size(), 2u);

  ImportedBookmarkEntry entry = reading_list[0];
  EXPECT_FALSE(entry.is_folder);
  EXPECT_EQ(entry.title, u"The Beach Boys");
  // No timestamp maps to current time.
  EXPECT_EQ(entry.creation_time, base::Time::Now());
  EXPECT_EQ(entry.url, GURL("https://en.wikipedia.org/wiki/The_Beach_Boys"));
  EXPECT_THAT(entry.path, ElementsAre(u"Reading List"));

  entry = reading_list[1];
  EXPECT_FALSE(entry.is_folder);
  EXPECT_EQ(entry.title, u"Brian Wilson");
#if BUILDFLAG(IS_IOS)
  EXPECT_EQ(entry.creation_time,
            base::Time::FromSecondsSinceUnixEpoch(-868878000));
#else
  // The content parser maps a timestamp before 1970 to current time.
  EXPECT_EQ(entry.creation_time, base::Time::Now());
#endif  // BUILDFLAG(IS_IOS)
  EXPECT_EQ(entry.url, GURL("https://en.wikipedia.org/wiki/Brian_Wilson"));
  EXPECT_THAT(entry.path, ElementsAre(u"Reading List"));
}

TEST_F(SafariDataImporterTest, Bookmarks_MiscJunk) {
  ExpectBookmarksReady(IsOkAndHolds(2u));

  PrepareBookmarks(R"(
      <!DOCTYPE NETSCAPE-Bookmark-file-1>
      <!--This is an automatically generated file.
      It will be read and overwritten.
      Do Not Edit! -->
      <DL>
      <DT><A>Google</A>
      <DT><H3>Folder 1</H3>
      <DL><p>
        <DT><A HREF="https://www.chromium.org/">Chromium</A>
        ICON_URI="https://www.chromium.org/favicon.ico"
        <DT><A HREF="https://www.example.org/" ADD_DATE="Last Tuesday">Example</A>
        <DT><A>Google Reader</A>
      </DL><p>
      <!-- Various unsupported types below -->
      FEED="true"
      FEEDURL="https://www.example.com"
      WEBSLICE="true"
      ISLIVEPREVIEW="true"
      PREVIEWSIZE="100 x 100"
      </DL>)");

#if BUILDFLAG(IS_IOS)
  ASSERT_EQ(GetPendingBookmarks().size(), 3u);

  // <A>Google</A> was skipped for lack of URL.

  ImportedBookmarkEntry entry = GetPendingBookmarks()[0];
  EXPECT_TRUE(entry.is_folder);
  EXPECT_EQ(entry.title, u"Folder 1");
  // No timestamp maps to current time.
  EXPECT_EQ(entry.creation_time, base::Time::Now());
  EXPECT_TRUE(entry.url.is_empty());
  EXPECT_THAT(entry.path, IsEmpty());

  // The folder contains a mix of invalid and valid entries. Ensure the valid
  // ones are preserved.
  entry = GetPendingBookmarks()[1];
  EXPECT_FALSE(entry.is_folder);
  EXPECT_EQ(entry.title, u"Chromium");
  // No timestamp maps to current time.
  EXPECT_EQ(entry.creation_time, base::Time::Now());
  EXPECT_EQ(entry.url, GURL("https://www.chromium.org/"));
  EXPECT_THAT(entry.path, ElementsAre(u"Folder 1"));

  entry = GetPendingBookmarks()[2];
  EXPECT_FALSE(entry.is_folder);
  EXPECT_EQ(entry.title, u"Example");
  // Invalid timestamp maps to current time.
  EXPECT_EQ(entry.creation_time, base::Time::Now());
  EXPECT_EQ(entry.url, GURL("https://www.example.org/"));
  EXPECT_THAT(entry.path, ElementsAre(u"Folder 1"));

  // <A>Google Reader</A> was skipped for lack of URL.
#else
  ASSERT_EQ(GetPendingBookmarks().size(), 2u);

  // <A>Google</A> was skipped for lack of URL.

  // The folder contains a mix of invalid and valid entries. Ensure the valid
  // ones are preserved.
  ImportedBookmarkEntry entry = GetPendingBookmarks()[0];
  EXPECT_FALSE(entry.is_folder);
  EXPECT_EQ(entry.title, u"Chromium");
  // No timestamp maps to current time.
  EXPECT_EQ(entry.creation_time, base::Time::Now());
  EXPECT_EQ(entry.url, GURL("https://www.chromium.org/"));
  EXPECT_THAT(entry.path, ElementsAre(u"Folder 1"));

  entry = GetPendingBookmarks()[1];
  EXPECT_FALSE(entry.is_folder);
  EXPECT_EQ(entry.title, u"Example");
  // Invalid timestamp maps to current time.
  EXPECT_EQ(entry.creation_time, base::Time::Now());
  EXPECT_EQ(entry.url, GURL("https://www.example.org/"));
  EXPECT_THAT(entry.path, ElementsAre(u"Folder 1"));

  // <A>Google Reader</A> was skipped for lack of URL.
#endif  // BUILDFLAG(IS_IOS)
}

TEST_F(SafariDataImporterTest, NoPassword) {
  EXPECT_CALL(client_,
              OnPasswordsReady(Property(
                  &base::expected<ImportResults, ImportPreparationError>::value,
                  Field(&ImportResults::number_to_import, 0u))));

  PreparePasswords("");
}

TEST_F(SafariDataImporterTest, NoPaymentCard) {
  EXPECT_CALL(client_, OnPaymentCardsReady(IsOkAndHolds(0u)));

  PreparePaymentCards(std::vector<PaymentCardEntry>());
}

TEST_F(SafariDataImporterTest, PasswordImport) {
  constexpr char kTestCSVInput[] =
      "Url,Username,Password,Note\n"
      "http://example1.com,username1,password1,note1\n"
      "http://example1.com,username2,password2,note2\n"
      "http://example2.com,username1,password3,note3\n";

  EXPECT_CALL(client_,
              OnPasswordsReady(Property(
                  &base::expected<ImportResults, ImportPreparationError>::value,
                  AllOf(Field(&ImportResults::number_imported, 0u),
                        Field(&ImportResults::number_to_import, 3u)))));
  PreparePasswords(kTestCSVInput);

  EXPECT_CALL(client_, OnPasswordsImported(
                           AllOf(Field(&ImportResults::number_imported, 3u),
                                 Field(&ImportResults::number_to_import, 0u))));

  EXPECT_CALL(client_, OnBookmarksImported(_));
  EXPECT_CALL(client_, OnHistoryImported(_));
  EXPECT_CALL(client_, OnPaymentCardsImported(_));

  CompleteImport({});
}

TEST_F(SafariDataImporterTest, PasswordImportConflicts) {
  constexpr char kTestCSVInput[] =
      "Url,Username,Password,Note\n"
      "http://example1.com,username1,password1,note1\n"
      "http://example1.com,username2,password2,note2\n"
      "http://example2.com,username1,password3,note3\n";

  constexpr char kTestCSVConflicts[] =
      "Url,Username,Password,Note\n"
      "http://example1.com,username2,password4,note2\n"
      "http://example2.com,username1,password5,note3\n";

  // Import 3 passwords.
  EXPECT_CALL(client_,
              OnPasswordsReady(Property(
                  &base::expected<ImportResults, ImportPreparationError>::value,
                  AllOf(Field(&ImportResults::number_imported, 0u),
                        Field(&ImportResults::number_to_import, 3u)))));
  PreparePasswords(kTestCSVInput);

  // Confirm password import.
  EXPECT_CALL(client_, OnPasswordsImported(
                           AllOf(Field(&ImportResults::number_imported, 3u),
                                 Field(&ImportResults::number_to_import, 0u))));

  EXPECT_CALL(client_, OnBookmarksImported(_));
  EXPECT_CALL(client_, OnHistoryImported(_));
  EXPECT_CALL(client_, OnPaymentCardsImported(_));

  CompleteImport({});

  // Attempt to import 2 conflicting passwords, which should return conflicts.
  EXPECT_CALL(
      client_,
      OnPasswordsReady(Property(
          &base::expected<ImportResults, ImportPreparationError>::value,
          AllOf(Field(&ImportResults::number_imported, 0u),
                Field(&ImportResults::number_to_import, 0u),
                Field(&ImportResults::displayed_entries,
                      Property(&std::vector<ImportEntry>::size, 2u))))));

  PreparePasswords(kTestCSVConflicts);

  // Resolve the 2 conflicts.
  EXPECT_CALL(client_, OnPasswordsImported(
                           AllOf(Field(&ImportResults::number_imported, 2u),
                                 Field(&ImportResults::number_to_import, 0u))));

  EXPECT_CALL(client_, OnBookmarksImported(_));
  EXPECT_CALL(client_, OnHistoryImported(_));
  EXPECT_CALL(client_, OnPaymentCardsImported(_));

  CompleteImport({0, 1});
}

TEST_F(SafariDataImporterTest, TotalFailure) {
  ExpectTotalFailure();
  PrepareInvalidFile();
}

TEST_F(SafariDataImporterTest, HandleGarbageFile) {
  ExpectBookmarksReady(IsOkAndHolds(0u));
  // History is an approximate count based on the filesize, so we don't know
  // it's garbage yet.
  EXPECT_CALL(client_, OnHistoryReady(IsOkAndHolds(2u)));
  EXPECT_CALL(client_,
              OnPasswordsReady(Property(
                  &base::expected<ImportResults, ImportPreparationError>::value,
                  Field(&ImportResults::status, ImportResults::Status::NONE))));
  EXPECT_CALL(client_, OnPaymentCardsReady(IsOkAndHolds(0u)));

  PrepareImportFromGarbageFile();

  EXPECT_CALL(client_, OnPasswordsImported(Field(&ImportResults::status,
                                                 ImportResults::Status::NONE)));
  EXPECT_CALL(client_, OnBookmarksImported(0));
  EXPECT_CALL(client_, OnPaymentCardsImported(0));
  EXPECT_CALL(client_, OnHistoryImported(0));  // Actual.

  CompleteImport({});
}

#if BUILDFLAG(IS_IOS)
TEST_F(SafariDataImporterTest, HandleNonASCIIFile) {
  SetUpEndToEndPrepareExpectations();
  SetUpEndToEndCompleteExpectations();
  PrepareImportFromNonASCIIFile();
  CompleteImport({});
}
#endif

TEST_F(SafariDataImporterTest, CancelImport) {
  ExpectBookmarksReady(_);
  EXPECT_CALL(client_, OnReadingListReady(_));
  EXPECT_CALL(client_, OnHistoryReady(_));
  EXPECT_CALL(client_, OnPasswordsReady(_));
  EXPECT_CALL(client_, OnPaymentCardsReady(_));

  PrepareImportFromFile();

  // No additional calls to the client are made after a cancellation, since
  // nothing is ultimately imported.
  CancelImport();
}

TEST_F(SafariDataImporterTest, ImportFileEndToEnd) {
  SetUpEndToEndPrepareExpectations();
  SetUpEndToEndCompleteExpectations();

  PrepareImportFromFile();

  // Use a small history size threshold so that ParseHistoryCallback gets called
  // multiple times internally.
  SetHistorySizeThreshold(3u);
  CompleteImport({});
}

TEST_F(SafariDataImporterTest, ImportFileEndToEndWithDefaultThreshold) {
  SetUpEndToEndPrepareExpectations();
  SetUpEndToEndCompleteExpectations();

  PrepareImportFromFile();
  CompleteImport({});
}

// Test fixture whose history service is backed by a database, so that tests
// can verify which history entries were stored.
class SafariDataImporterWithHistoryDatabaseTest
    : public SafariDataImporterTest {
 protected:
  bool ShouldCreateHistoryDatabase() const override { return true; }
};

// Tests that the history of every Safari profile is imported by default.
TEST_F(SafariDataImporterWithHistoryDatabaseTest,
       ImportHistoryFromAllProfiles) {
  SetUpEndToEndPrepareExpectations();
  SetUpEndToEndCompleteExpectations();

  PrepareImportFromFile(SafariDataImporter::HistoryProfileScope::kAllProfiles);
  CompleteImport({});

  EXPECT_THAT(GetHistoryUrls(),
              testing::IsSupersetOf({GURL("https://sebsg.github.io/"),
                                     GURL("https://www.whatsmydns.net/")}));
}

// Tests that only the history of the default Safari profile is imported when
// requested, and that the other data types are unaffected. The archive holds
// "History.json" and "History - Profile 2.json".
TEST_F(SafariDataImporterWithHistoryDatabaseTest,
       ImportHistoryFromDefaultProfileOnly) {
  EXPECT_CALL(client_,
              OnPasswordsReady(Property(
                  &base::expected<ImportResults, ImportPreparationError>::value,
                  Field(&ImportResults::number_to_import, 3u))));
  ExpectBookmarksReady(IsOkAndHolds(5u));
#if BUILDFLAG(IS_IOS)
  // The Reading List of the archive is empty, but the iOS parser counts the
  // folder which holds it.
  ExpectReadingListReady(IsOkAndHolds(1u));
#endif
  EXPECT_CALL(client_, OnPaymentCardsReady(IsOkAndHolds(3u)));
  // The estimate only accounts for the default profile's file.
  EXPECT_CALL(client_, OnHistoryReady(IsOkAndHolds(10u)));

  PrepareImportFromFile(
      SafariDataImporter::HistoryProfileScope::kDefaultProfileOnly);

  EXPECT_CALL(client_,
              OnPasswordsImported(Field(&ImportResults::number_imported, 3u)));
  EXPECT_CALL(client_, OnBookmarksImported(5u));
  EXPECT_CALL(client_, OnPaymentCardsImported(3u));
  EXPECT_CALL(client_, OnHistoryImported(5u));

  CompleteImport({});

  std::vector<GURL> urls = GetHistoryUrls();
  EXPECT_THAT(urls, testing::Contains(GURL("https://sebsg.github.io/")));
  EXPECT_THAT(
      urls,
      testing::Not(testing::Contains(GURL("https://www.whatsmydns.net/"))));
  EXPECT_THAT(urls, testing::Not(testing::Contains(GURL(
                        "https://www.whatsmydns.net/example-multi-redirect"))));
}

// Tests that a history file is imported when it is the only one in the
// archive, even if it is named like the history of a non-default profile.
// Without another history file to compare it to, it can't be told apart from
// the default profile's history.
TEST_F(SafariDataImporterWithHistoryDatabaseTest,
       ImportHistoryFromDefaultProfileOnlySingleFile) {
  EXPECT_CALL(client_, OnPasswordsReady(_));
  ExpectBookmarksReady(IsOkAndHolds(0u));
  EXPECT_CALL(client_, OnPaymentCardsReady(IsOkAndHolds(0u)));
  EXPECT_CALL(client_, OnHistoryReady(IsOkAndHolds(4u)));

  PrepareImportFromNonDefaultProfileHistoryFile(
      SafariDataImporter::HistoryProfileScope::kDefaultProfileOnly);

  EXPECT_CALL(client_, OnPasswordsImported(_));
  EXPECT_CALL(client_, OnBookmarksImported(0));
  EXPECT_CALL(client_, OnPaymentCardsImported(0));
  EXPECT_CALL(client_, OnHistoryImported(2u));

  CompleteImport({});

  EXPECT_THAT(GetHistoryUrls(),
              testing::Contains(GURL("https://www.whatsmydns.net/")));
}

// Tests that a default-constructed selection imports every data type. Also
// verifies that imported bookmarks, history, passwords and payment cards are
// observable through the accessors which the tests below use to check that
// deselected data types are not imported.
TEST_F(SafariDataImporterWithHistoryDatabaseTest,
       ImportSelectionDefaultImportsEverything) {
  SetUpEndToEndPrepareExpectations();
  SetUpEndToEndCompleteExpectations();

  PrepareImportFromFile();
  CompleteImport({}, ImportSelection());

  EXPECT_THAT(GetOtherBookmarkNode()->children(), testing::Not(IsEmpty()));
  EXPECT_THAT(GetHistoryUrls(), SizeIs(7));
  // Which store the passwords are imported to depends on the sync state.
  EXPECT_EQ(GetStoredPasswordCount(), 3u);
  EXPECT_THAT(GetStoredPaymentCards(), SizeIs(3));
}

// Tests that bookmarks are not imported when they are not selected, and that
// the other data types are unaffected.
TEST_F(SafariDataImporterTest, ImportSelectionWithoutBookmarks) {
  SetUpEndToEndPrepareExpectations();
  PrepareImportFromFile();

  const ImportSelection selection{.bookmarks = false};
  SetUpEndToEndCompleteExpectations(selection);
  CompleteImport({}, selection);

  EXPECT_THAT(GetOtherBookmarkNode()->children(), IsEmpty());
  EXPECT_THAT(GetPendingBookmarks(), IsEmpty());

  // The bookmarks were discarded, rather than kept for a later import.
  ExpectAnyNumberOfImportedItems();
  EXPECT_CALL(client_, OnBookmarksImported(0));
  CompleteImport({});
  EXPECT_THAT(GetOtherBookmarkNode()->children(), IsEmpty());
}

// Tests that Reading List entries are imported when bookmarks, which are
// parsed from the same file, are not selected.
TEST_F(SafariDataImporterTest, ImportSelectionWithoutBookmarksButReadingList) {
  base::HistogramTester histogram_tester;

  ExpectBookmarksReady(IsOkAndHolds(2u));
  ExpectReadingListReady(IsOkAndHolds(3u));
  PrepareTwoBookmarksAndThreeReadingListEntries();

  EXPECT_CALL(client_, OnPasswordsImported(_));
  EXPECT_CALL(client_, OnHistoryImported(0));
  EXPECT_CALL(client_, OnPaymentCardsImported(0));
  EXPECT_CALL(client_, OnBookmarksImported(0));
  EXPECT_CALL(client_, OnReadingListImported(3u));
  CompleteImport({}, {.bookmarks = false});

  EXPECT_THAT(GetOtherBookmarkNode()->children(), IsEmpty());
  EXPECT_EQ(GetReadingListModel()->GetKeys().size(), 3u);
  histogram_tester.ExpectTotalCount("UserDataImporter.Safari.Bookmarks.Outcome",
                                    0);
  histogram_tester.ExpectTotalCount(
      "UserDataImporter.Safari.ReadingList.Outcome", 1);

  // The bookmarks were discarded, rather than kept for a later import.
  ExpectAnyNumberOfImportedItems();
  EXPECT_CALL(client_, OnBookmarksImported(0));
  CompleteImport({});
  EXPECT_THAT(GetOtherBookmarkNode()->children(), IsEmpty());
}

// Tests that Reading List entries are not imported when they are not selected,
// and that bookmarks, which are parsed from the same file, still are.
TEST_F(SafariDataImporterTest, ImportSelectionWithoutReadingList) {
  base::HistogramTester histogram_tester;

  ExpectBookmarksReady(IsOkAndHolds(2u));
  ExpectReadingListReady(IsOkAndHolds(3u));
  PrepareTwoBookmarksAndThreeReadingListEntries();

  EXPECT_CALL(client_, OnPasswordsImported(_));
  EXPECT_CALL(client_, OnHistoryImported(0));
  EXPECT_CALL(client_, OnPaymentCardsImported(0));
  EXPECT_CALL(client_, OnBookmarksImported(2u));
  EXPECT_CALL(client_, OnReadingListImported(0));
  CompleteImport({}, {.reading_list = false});

  ASSERT_EQ(GetOtherBookmarkNode()->children().size(), 1u);
  EXPECT_EQ(GetOtherBookmarkNode()->children()[0]->children().size(), 2u);
  EXPECT_TRUE(GetReadingListModel()->GetKeys().empty());
  EXPECT_THAT(GetPendingReadingList(), IsEmpty());
  histogram_tester.ExpectTotalCount("UserDataImporter.Safari.Bookmarks.Outcome",
                                    1);
  histogram_tester.ExpectTotalCount(
      "UserDataImporter.Safari.ReadingList.Outcome", 0);

  // The Reading List entries were discarded, rather than kept for a later
  // import.
  ExpectAnyNumberOfImportedItems();
  EXPECT_CALL(client_, OnReadingListImported(0));
  CompleteImport({});
  EXPECT_TRUE(GetReadingListModel()->GetKeys().empty());
}

// Tests that history is not imported when it is not selected, and that the
// other data types are unaffected.
TEST_F(SafariDataImporterWithHistoryDatabaseTest,
       ImportSelectionWithoutHistory) {
  SetUpEndToEndPrepareExpectations();
  PrepareImportFromFile();

  const ImportSelection selection{.history = false};
  SetUpEndToEndCompleteExpectations(selection);
  CompleteImport({}, selection);

  EXPECT_THAT(GetHistoryUrls(), IsEmpty());

  // The history was discarded, rather than kept for a later import.
  ExpectAnyNumberOfImportedItems();
  EXPECT_CALL(client_, OnHistoryImported(0));
  CompleteImport({});
  EXPECT_THAT(GetHistoryUrls(), IsEmpty());
}

// Tests that passwords are not imported when they are not selected, and that
// the other data types are unaffected.
TEST_F(SafariDataImporterTest, ImportSelectionWithoutPasswords) {
  SetUpEndToEndPrepareExpectations();
  PrepareImportFromFile();

  const ImportSelection selection{.passwords = false};
  SetUpEndToEndCompleteExpectations(selection);
  CompleteImport({}, selection);

  EXPECT_EQ(GetStoredPasswordCount(), 0u);

  // The passwords were discarded, rather than kept for a later import.
  ExpectAnyNumberOfImportedItems();
  EXPECT_CALL(client_, OnPasswordsImported(
                           AllOf(Field(&ImportResults::number_imported, 0u),
                                 Field(&ImportResults::number_to_import, 0u))));
  CompleteImport({});
  EXPECT_EQ(GetStoredPasswordCount(), 0u);
}

// Tests that passwords which conflict with a saved password are not imported
// when passwords are not selected, even if the conflicts are selected.
TEST_F(SafariDataImporterTest, ImportSelectionWithoutPasswordsWithConflicts) {
  constexpr char kTestCSVInput[] =
      "Url,Username,Password,Note\n"
      "http://example1.com,username1,password1,note1\n"
      "http://example2.com,username1,password2,note2\n";

  constexpr char kTestCSVConflicts[] =
      "Url,Username,Password,Note\n"
      "http://example1.com,username1,password3,note1\n"
      "http://example2.com,username1,password4,note2\n";

  // Import 2 passwords.
  EXPECT_CALL(client_, OnPasswordsReady(_));
  PreparePasswords(kTestCSVInput);
  EXPECT_CALL(client_,
              OnPasswordsImported(Field(&ImportResults::number_imported, 2u)));
  EXPECT_CALL(client_, OnBookmarksImported(_));
  EXPECT_CALL(client_, OnHistoryImported(_));
  EXPECT_CALL(client_, OnPaymentCardsImported(_));
  CompleteImport({});
  ASSERT_EQ(GetStoredPasswordCount(), 2u);
  const auto saved_passwords = GetSavedCredentials();

  // Attempt to import 2 conflicting passwords, which should return conflicts.
  EXPECT_CALL(client_,
              OnPasswordsReady(Property(
                  &base::expected<ImportResults, ImportPreparationError>::value,
                  Field(&ImportResults::displayed_entries,
                        Property(&std::vector<ImportEntry>::size, 2u)))));
  PreparePasswords(kTestCSVConflicts);

  // Both conflicts are selected, but passwords are not.
  EXPECT_CALL(client_, OnPasswordsImported(
                           AllOf(Field(&ImportResults::number_imported, 0u),
                                 Field(&ImportResults::number_to_import, 0u))));
  EXPECT_CALL(client_, OnBookmarksImported(_));
  EXPECT_CALL(client_, OnHistoryImported(_));
  EXPECT_CALL(client_, OnPaymentCardsImported(_));
  CompleteImport({0, 1}, {.passwords = false});

  // The saved passwords were not replaced.
  EXPECT_EQ(GetSavedCredentials(), saved_passwords);

  // The conflicting passwords were discarded, rather than kept for a later
  // import in which the conflicts are selected.
  ExpectAnyNumberOfImportedItems();
  EXPECT_CALL(client_,
              OnPasswordsImported(Field(&ImportResults::number_imported, 0u)));
  CompleteImport({0, 1});
  EXPECT_EQ(GetSavedCredentials(), saved_passwords);
}

// Tests that payment cards are not imported when they are not selected, and
// that the other data types are unaffected.
TEST_F(SafariDataImporterTest, ImportSelectionWithoutPaymentCards) {
  SetUpEndToEndPrepareExpectations();
  PrepareImportFromFile();

  const ImportSelection selection{.payment_cards = false};
  SetUpEndToEndCompleteExpectations(selection);
  CompleteImport({}, selection);

  EXPECT_THAT(GetStoredPaymentCards(), IsEmpty());

  // The payment cards were discarded, rather than kept for a later import.
  ExpectAnyNumberOfImportedItems();
  EXPECT_CALL(client_, OnPaymentCardsImported(0));
  CompleteImport({});
  EXPECT_THAT(GetStoredPaymentCards(), IsEmpty());
}

// Tests that nothing is imported when no data type is selected, and that the
// import flow still completes exactly once.
TEST_F(SafariDataImporterWithHistoryDatabaseTest,
       ImportSelectionWithNothingSelected) {
  base::HistogramTester histogram_tester;

  SetUpEndToEndPrepareExpectations();
  PrepareImportFromFile();

  const ImportSelection selection{.bookmarks = false,
                                  .reading_list = false,
                                  .history = false,
                                  .passwords = false,
                                  .payment_cards = false};
  SetUpEndToEndCompleteExpectations(selection);
  CompleteImport({}, selection);

  EXPECT_THAT(GetOtherBookmarkNode()->children(), IsEmpty());
  EXPECT_TRUE(GetReadingListModel()->GetKeys().empty());
  EXPECT_THAT(GetHistoryUrls(), IsEmpty());
  EXPECT_EQ(GetStoredPasswordCount(), 0u);
  EXPECT_THAT(GetStoredPaymentCards(), IsEmpty());

  histogram_tester.ExpectTotalCount("UserDataImporter.Safari.FlowDuration", 1);
  // A data type which is not selected is not attempted, so neither an outcome
  // nor a duration is recorded for its import.
  for (const char* data_type :
       {"Bookmarks", "ReadingList", "History", "Passwords", "PaymentCards"}) {
    SCOPED_TRACE(data_type);
    histogram_tester.ExpectTotalCount(
        base::StrCat({"UserDataImporter.Safari.", data_type, ".Outcome"}), 0);
    histogram_tester.ExpectTotalCount(
        base::StrCat(
            {"UserDataImporter.Safari.", data_type, ".ImportDuration"}),
        0);
  }
}

// Tests that the client is only informed about the data types which are not
// selected once `CompleteImport()` has returned, like it is for the data types
// which are imported.
TEST_F(SafariDataImporterTest, ImportSelectionInformsClientAsynchronously) {
  SetUpEndToEndPrepareExpectations();
  PrepareImportFromFile();

  bool complete_import_returned = false;
  EXPECT_CALL(client_, OnPasswordsImported(_));
  EXPECT_CALL(client_, OnHistoryImported(0));
  EXPECT_CALL(client_, OnBookmarksImported(0)).WillOnce([&]() {
    EXPECT_TRUE(complete_import_returned);
  });
  EXPECT_CALL(client_, OnReadingListImported(0)).WillOnce([&]() {
    EXPECT_TRUE(complete_import_returned);
  });
  EXPECT_CALL(client_, OnPaymentCardsImported(0)).WillOnce([&]() {
    EXPECT_TRUE(complete_import_returned);
  });

  StartCompleteImport({}, {.bookmarks = false,
                           .reading_list = false,
                           .history = false,
                           .passwords = false,
                           .payment_cards = false});
  complete_import_returned = true;
  WaitForCompleteImport();
}

// Tests that the client can destroy the importer when it is informed about
// the last data type, and that the end of the import is still recorded.
TEST_F(SafariDataImporterTest, ImportSelectionClientCanDestroyImporter) {
  SetUpEndToEndPrepareExpectations();
  PrepareImportFromFile();

  base::HistogramTester histogram_tester;

  EXPECT_CALL(client_, OnPasswordsImported(_));
  EXPECT_CALL(client_, OnHistoryImported(0));
  EXPECT_CALL(client_, OnBookmarksImported(0));
  bool importer_destroyed = false;
  EXPECT_CALL(client_, OnPaymentCardsImported(0)).WillOnce([&]() {
    DestroyImporter();
    importer_destroyed = true;
  });

  StartCompleteImport({}, {.bookmarks = false,
                           .reading_list = false,
                           .history = false,
                           .passwords = false,
                           .payment_cards = false});
  WaitForCompleteImport();

  EXPECT_TRUE(importer_destroyed);
  histogram_tester.ExpectTotalCount("UserDataImporter.Safari.FlowDuration", 1);
}

// Smoke test to make sure that PrepareImport is idempotent(ish).
TEST_F(SafariDataImporterTest, PrepareImportFileTwice) {
  // Despite running twice, the results should be identical both times.
  EXPECT_CALL(client_,
              OnPasswordsReady(Property(
                  &base::expected<ImportResults, ImportPreparationError>::value,
                  AllOf(Field(&ImportResults::number_imported, 0u),
                        Field(&ImportResults::number_to_import, 3u)))))
      .Times(2);

  ExpectBookmarksReady(IsOkAndHolds(5u), /*times=*/2);
#if BUILDFLAG(IS_IOS)
  // The Reading List of the archive is empty, but the iOS parser counts the
  // folder which holds it.
  ExpectReadingListReady(IsOkAndHolds(1u), /*times=*/2);
#endif

  EXPECT_CALL(client_, OnPaymentCardsReady(IsOkAndHolds(3u))).Times(2);
  EXPECT_CALL(client_, OnHistoryReady(IsOkAndHolds(13u))).Times(2);

  PrepareImportFromFile();
  PrepareImportFromFile();
}

// Tests importing a single bookmark into the "Imported from Safari" folder.
TEST_F(SafariDataImporterTest, ImportSingleBookmark) {
  ExpectBookmarksReady(IsOkAndHolds(1u));
  PrepareBookmarks(
      R"(<!DOCTYPE NETSCAPE-Bookmark-file-1>
          <DT><A HREF="https://www.example.com/">Single Bookmark</A>)");

  EXPECT_CALL(client_, OnBookmarksImported(1u));
  EXPECT_CALL(client_, OnHistoryImported(0));
  EXPECT_CALL(client_, OnPaymentCardsImported(0u));
  EXPECT_CALL(client_, OnPasswordsImported(
                           AllOf(Field(&ImportResults::number_imported, 0u),
                                 Field(&ImportResults::number_to_import, 0u))));

  CompleteImport({});

  const bookmarks::BookmarkNode* other_node = GetOtherBookmarkNode();
  EXPECT_THAT(other_node->children(),
              ElementsAre(IsFolder(
                  u"Imported from Safari",
                  ElementsAre(IsUrlBookmark(
                      u"Single Bookmark", GURL("https://www.example.com/"))))));
}

// Tests importing multiple bookmarks into the "Imported from Safari" folder.
TEST_F(SafariDataImporterTest, ImportsMultipleBookmarks) {
  ExpectBookmarksReady(IsOkAndHolds(2u));
  PrepareBookmarks(
      R"(<!DOCTYPE NETSCAPE-Bookmark-file-1>
          <DL>
            <DT><A HREF="https://www.one.com/">First Bookmark</A>
            <DT><A HREF="https://www.two.com/">Second Bookmark</A>
          </DL>)");

  EXPECT_CALL(client_, OnBookmarksImported(2u));
  EXPECT_CALL(client_, OnHistoryImported(0));
  EXPECT_CALL(client_, OnPaymentCardsImported(0));
  EXPECT_CALL(client_, OnPasswordsImported(
                           AllOf(Field(&ImportResults::number_imported, 0u),
                                 Field(&ImportResults::number_to_import, 0u))));
  CompleteImport({});

  const bookmarks::BookmarkNode* other_node = GetOtherBookmarkNode();
  EXPECT_THAT(other_node->children(),
              ElementsAre(IsFolder(
                  u"Imported from Safari",
                  ElementsAre(IsUrlBookmark(u"First Bookmark",
                                            GURL("https://www.one.com/")),
                              IsUrlBookmark(u"Second Bookmark",
                                            GURL("https://www.two.com/"))))));
}

// Tests that the folder hierarchy is preserved when importing a nested
// bookmark.
TEST_F(SafariDataImporterTest, ImportsNestedBookmark) {
  ExpectBookmarksReady(IsOkAndHolds(1u));
  PrepareBookmarks(
      R"(<!DOCTYPE NETSCAPE-Bookmark-file-1>
          <DL>
            <DT><H3>Top Folder</H3>
            <DL>
              <DT><H3>Second Folder</H3>
                <DL>
                  <DT><A HREF="https://www.nested.com/">Nested Bookmark</A>
                </DL>
            </DL>
          </DL>)");

  EXPECT_CALL(client_, OnBookmarksImported(1u));
  EXPECT_CALL(client_, OnHistoryImported(0));
  EXPECT_CALL(client_, OnPaymentCardsImported(0));
  EXPECT_CALL(client_, OnPasswordsImported(
                           AllOf(Field(&ImportResults::number_imported, 0u),
                                 Field(&ImportResults::number_to_import, 0u))));
  CompleteImport({});

  const bookmarks::BookmarkNode* other_node = GetOtherBookmarkNode();
  EXPECT_THAT(
      other_node->children(),
      ElementsAre(IsFolder(
          u"Imported from Safari",
          ElementsAre(IsFolder(
              u"Top Folder",
              ElementsAre(IsFolder(u"Second Folder",
                                   ElementsAre(IsUrlBookmark(
                                       u"Nested Bookmark",
                                       GURL("https://www.nested.com/"))))))))));
}

// Tests that an empty bookmark folder is imported correctly.
TEST_F(SafariDataImporterTest, ImportsEmptyFolder) {
  ExpectBookmarksReady(IsOkAndHolds(0u));
  PrepareBookmarks(
      R"(<!DOCTYPE NETSCAPE-Bookmark-file-1>
          <DL>
            <DT><H3>Empty Folder</H3>
            <DL></DL>
          </DL>)");

  EXPECT_CALL(client_, OnBookmarksImported(0u));
  EXPECT_CALL(client_, OnHistoryImported(0));
  EXPECT_CALL(client_, OnPaymentCardsImported(0));
  EXPECT_CALL(client_, OnPasswordsImported(
                           AllOf(Field(&ImportResults::number_imported, 0u),
                                 Field(&ImportResults::number_to_import, 0u))));
  CompleteImport({});

  const bookmarks::BookmarkNode* other_node = GetOtherBookmarkNode();
  EXPECT_THAT(
      other_node->children(),
      ElementsAre(IsFolder(u"Imported from Safari",
                           ElementsAre(IsFolder(u"Empty Folder", IsEmpty())))));
}

// Tests that the reading lists are imported into the Reading List model.
TEST_F(SafariDataImporterTest, ImportsMultipleReadingListItems) {
  ExpectBookmarksReady(IsOkAndHolds(0u));
#if BUILDFLAG(IS_IOS)
  // The iOS parser also counts the Reading List folder.
  ExpectReadingListReady(IsOkAndHolds(5u));
#else
  ExpectReadingListReady(IsOkAndHolds(4u));
#endif
  PrepareBookmarks(
      R"(<!DOCTYPE NETSCAPE-Bookmark-file-1>
                          <DL>
                            <DT><H3 id="com.apple.ReadingList">Reading List</H3>
                            <DL>
                              <DT><A HREF="https://www.item1.com/">First Item</A>
                              <DT><A HREF="https://www.item2.com/">Second Item</A>
                              <DT>Third Item No URL</DT>
                              <DT><A HREF="invalid_url">Invalid URL</A>
                              <DT><A HREF="https://www.item3.com/">Third Item</A>
                            </DL>
                          </DL>)");

  EXPECT_CALL(client_, OnBookmarksImported(0u));
  EXPECT_CALL(client_, OnReadingListImported(3u));
  EXPECT_CALL(client_, OnHistoryImported(0));
  EXPECT_CALL(client_, OnPaymentCardsImported(0));
  EXPECT_CALL(client_, OnPasswordsImported(
                           AllOf(Field(&ImportResults::number_imported, 0u),
                                 Field(&ImportResults::number_to_import, 0u))));
  CompleteImport({});

  const ReadingListModel* model = GetReadingListModel();

  const auto& reading_list_entries = model->GetKeys();
  ASSERT_EQ(reading_list_entries.size(), 3u);

  const ReadingListEntry* entry1 =
      model->GetEntryByURL(GURL("https://www.item1.com/")).get();
  ASSERT_TRUE(entry1);
  EXPECT_EQ(entry1->Title(), "First Item");

  const ReadingListEntry* entry2 =
      model->GetEntryByURL(GURL("https://www.item2.com/")).get();
  ASSERT_TRUE(entry2);
  EXPECT_EQ(entry2->Title(), "Second Item");

  const ReadingListEntry* entry3 =
      model->GetEntryByURL(GURL("https://www.item3.com/")).get();
  ASSERT_TRUE(entry3);
  EXPECT_EQ(entry3->Title(), "Third Item");

#if !BUILDFLAG(IS_IOS)
  // The Reading List entries are not imported as bookmarks.
  EXPECT_THAT(GetOtherBookmarkNode()->children(), IsEmpty());
#endif  // !BUILDFLAG(IS_IOS)
}

// Tests that the client is informed of the bookmarks and of the Reading List
// entries separately, when they are ready and when they are imported.
TEST_F(SafariDataImporterTest, ReportsReadingListSeparatelyFromBookmarks) {
  ExpectBookmarksReady(IsOkAndHolds(2u));
  ExpectReadingListReady(IsOkAndHolds(3u));
  PrepareTwoBookmarksAndThreeReadingListEntries();

  EXPECT_CALL(client_, OnPasswordsImported(_));
  EXPECT_CALL(client_, OnHistoryImported(0));
  EXPECT_CALL(client_, OnPaymentCardsImported(0));
  EXPECT_CALL(client_, OnBookmarksImported(2u));
  EXPECT_CALL(client_, OnReadingListImported(3u));
  CompleteImport({});

  EXPECT_EQ(GetReadingListModel()->GetKeys().size(), 3u);
  ASSERT_EQ(GetOtherBookmarkNode()->children().size(), 1u);
  EXPECT_EQ(GetOtherBookmarkNode()->children()[0]->children().size(), 2u);
}

TEST_F(SafariDataImporterTest, DuplicateBookmarkFolders) {
// TODO(crbug.com/407587751): Align behaviour of ContentBookmarkParser and
// IOSBookmarkParser.
#if BUILDFLAG(IS_IOS)
  ExpectBookmarksReady(IsOkAndHolds(3u));
#else
  ExpectBookmarksReady(IsOkAndHolds(2u));
#endif

  PrepareBookmarks(
      R"(<!DOCTYPE NETSCAPE-Bookmark-file-1>
          <DL>
            <DT><H3>Folder A</H3>
            <DL>
              <DT><A HREF="https://www.example1.com/">Bookmark 1</A>
            </DL>
            <DT><H3>Folder A</H3> <DL>
              <DT><H3>Folder B</H3>
              <DL>
                <DT><A HREF="https://www.example2.com/">Bookmark 2</A>
              </DL>
            </DL>
            <DT><H3>Folder A</H3> <DL>
              <DT><A HREF="https://www.example3.com/">Bookmark 3</A>
            </DL>
          </DL>)");

// TODO(crbug.com/407587751): Align behaviour of ContentBookmarkParser and
// IOSBookmarkParser.
#if BUILDFLAG(IS_IOS)
  EXPECT_CALL(client_, OnBookmarksImported(3u));
#else
  EXPECT_CALL(client_, OnBookmarksImported(2u));
#endif

  EXPECT_CALL(client_, OnHistoryImported(0));
  EXPECT_CALL(client_, OnPaymentCardsImported(0));
  EXPECT_CALL(client_, OnPasswordsImported(
                           AllOf(Field(&ImportResults::number_imported, 0u),
                                 Field(&ImportResults::number_to_import, 0u))));
  CompleteImport({});

  const bookmarks::BookmarkNode* import_folder =
      GetOtherBookmarkNode()->children().at(0);

#if BUILDFLAG(IS_IOS)
  EXPECT_THAT(
      import_folder->children(),
      ElementsAre(
          IsFolder(u"Folder A",
                   ElementsAre(IsUrlBookmark(
                       u"Bookmark 1", GURL("https://www.example1.com/")))),
          IsFolder(u"Folder A",
                   ElementsAre(IsFolder(
                       u"Folder B", ElementsAre(IsUrlBookmark(
                                        u"Bookmark 2",
                                        GURL("https://www.example2.com/")))))),
          IsFolder(u"Folder A",
                   ElementsAre(IsUrlBookmark(
                       u"Bookmark 3", GURL("https://www.example3.com/"))))));
#else
  EXPECT_THAT(
      import_folder->children(),
      ElementsAre(
          IsFolder(u"Folder A",
                   ElementsAre(IsUrlBookmark(
                       u"Bookmark 1", GURL("https://www.example1.com/")))),
          IsFolder(u"Folder B",
                   ElementsAre(IsUrlBookmark(
                       u"Bookmark 2", GURL("https://www.example2.com/"))))));
#endif
}

// Tests that an empty "Imported from Safari" folder is not created when there
// are no bookmarks to import.
TEST_F(SafariDataImporterTest, ImportWithNoBookmarks) {
  ExpectBookmarksReady(IsOkAndHolds(0u));
  PrepareBookmarks("");

  EXPECT_CALL(client_, OnBookmarksImported(0u));
  EXPECT_CALL(client_, OnHistoryImported(0));
  EXPECT_CALL(client_, OnPaymentCardsImported(0));
  EXPECT_CALL(client_, OnPasswordsImported(
                           AllOf(Field(&ImportResults::number_imported, 0u),
                                 Field(&ImportResults::number_to_import, 0u))));
  CompleteImport({});

  EXPECT_THAT(GetOtherBookmarkNode()->children(), IsEmpty());
}

// Tests that passwords are imported to the account store when sync is on.
TEST_F(SafariDataImporterTest,
       PasswordsImportedToAccountStoreWhenSyncIsEnabled) {
  PasswordsImportToAccountStore();
}

// Tests that passwords are imported to the profile store when sync is off.
TEST_F(SafariDataImporterTest,
       PasswordsImportedToProfileStoreWhenSyncIsDisabled) {
  PasswordsImportToProfileStore();
}

// Tests both password import scenarios (account and profile) sequentially.
TEST_F(SafariDataImporterTest, ImportToBothStoresSequentially) {
  PasswordsImportToAccountStore();

  // Clear the account store before the next import since
  // `PasswordsImportToProfileStore` expects account store to be empty.
  account_store()->RemoveLoginsCreatedBetween(FROM_HERE, base::Time(),
                                              base::Time::Max());

  PasswordsImportToProfileStore();
}

// Tests that password import is blocked when disabled by enterprise policy.
TEST_F(SafariDataImporterTest, ImportPasswordsBlockedByPolicy) {
  pref_service_.SetManagedPref(
      password_manager::prefs::kCredentialsEnableService,
      std::make_unique<base::Value>(false));

  constexpr char kTestCSVInput[] =
      "Url,Username,Password,Note\n"
      "https://account.example.com,user1,pass1,note1\n";

  EXPECT_CALL(client_, OnPasswordsReady(
                           IsError(ImportPreparationError::kBlockedByPolicy)));
  PreparePasswords(kTestCSVInput);

  EXPECT_CALL(client_, OnPasswordsImported(
                           AllOf(Field(&ImportResults::number_imported, 0u),
                                 Field(&ImportResults::number_to_import, 0u))));
  EXPECT_CALL(client_, OnBookmarksImported(0));
  EXPECT_CALL(client_, OnHistoryImported(0));
  EXPECT_CALL(client_, OnPaymentCardsImported(0));

  CompleteImport({});

  EXPECT_THAT(GetAllLoginsSync(profile_store()), IsEmpty());
  EXPECT_THAT(GetAllLoginsSync(account_store()), IsEmpty());
}

// Tests that password import is directed to the local store when password sync
// is disabled by the SyncTypesListDisabled policy.
TEST_F(SafariDataImporterTest,
       PasswordsImportLocallyWithSyncTypesListDisabled) {
  sync_service_.SetSignedIn(signin::ConsentLevel::kSignin);
  ASSERT_TRUE(
      password_manager::features_util::IsAccountStorageActive(&sync_service_));

  syncer::UserSelectableTypeSet types =
      sync_service_.GetUserSettings()->GetRegisteredSelectableTypes();
  types.Remove(syncer::UserSelectableType::kPasswords);
  sync_service_.GetUserSettings()->SetSelectedTypes(/*sync_everything=*/false,
                                                    types);

  constexpr char kTestCSVInput[] =
      "Url,Username,Password,Note\n"
      "https://local.example.com,user1,pass1,note1\n";

  EXPECT_CALL(client_,
              OnPasswordsReady(Property(
                  &base::expected<ImportResults, ImportPreparationError>::value,
                  AllOf(Field(&ImportResults::number_imported, 0u),
                        Field(&ImportResults::number_to_import, 1u)))));
  PreparePasswords(kTestCSVInput);

  EXPECT_CALL(client_, OnPasswordsImported(
                           AllOf(Field(&ImportResults::number_imported, 1u),
                                 Field(&ImportResults::number_to_import, 0u))));
  EXPECT_CALL(client_, OnBookmarksImported(0));
  EXPECT_CALL(client_, OnHistoryImported(0));
  EXPECT_CALL(client_, OnPaymentCardsImported(0));

  CompleteImport({});

  EXPECT_THAT(GetAllLoginsSync(profile_store()), SizeIs(1));
  EXPECT_THAT(GetAllLoginsSync(account_store()), IsEmpty());
}

// Tests that history import is blocked when disabled by enterprise policy.
TEST_F(SafariDataImporterTest, ImportHistoryBlockedByPolicy) {
  pref_service_.SetManagedPref(prefs::kSavingBrowserHistoryDisabled,
                               std::make_unique<base::Value>(true));

  EXPECT_CALL(client_,
              OnPasswordsReady(Property(
                  &base::expected<ImportResults, ImportPreparationError>::value,
                  AllOf(Field(&ImportResults::number_imported, 0u),
                        Field(&ImportResults::number_to_import, 3u)))));
  ExpectBookmarksReady(IsOkAndHolds(5u));
#if BUILDFLAG(IS_IOS)
  // The Reading List of the archive is empty, but the iOS parser counts the
  // folder which holds it.
  ExpectReadingListReady(IsOkAndHolds(1u));
#endif
  EXPECT_CALL(client_, OnPaymentCardsReady(IsOkAndHolds(3u)));
  EXPECT_CALL(client_, OnHistoryReady(
                           IsError(ImportPreparationError::kBlockedByPolicy)));

  PrepareImportFromFile();

  EXPECT_CALL(client_, OnPasswordsImported(
                           AllOf(Field(&ImportResults::number_imported, 3u),
                                 Field(&ImportResults::number_to_import, 0u))));
  EXPECT_CALL(client_, OnBookmarksImported(5u));
  EXPECT_CALL(client_, OnPaymentCardsImported(3u));
  EXPECT_CALL(client_, OnHistoryImported(0));

  CompleteImport({});

  // TODO(crbug.com/407587751): Move this into a helper method to be
  // reused by other tests.
  history::QueryResults results;
  history_service()->QueryHistory(
      u"", history::QueryOptions(),
      base::BindLambdaForTesting(
          [&](history::QueryResults r) { results = std::move(r); }),
      &task_tracker_);
  history::BlockUntilHistoryProcessesPendingRequests(history_service());

  EXPECT_TRUE(results.empty());
}

// Tests that bookmark import is blocked when disabled by enterprise policy.
TEST_F(SafariDataImporterTest, ImportBookmarksBlockedByPolicy) {
  pref_service_.SetManagedPref(bookmarks::prefs::kEditBookmarksEnabled,
                               std::make_unique<base::Value>(false));

  ExpectBookmarksReady(IsError(ImportPreparationError::kBlockedByPolicy));
  ExpectReadingListReady(IsError(ImportPreparationError::kBlockedByPolicy));
  PrepareBookmarks(R"(
      <!DOCTYPE NETSCAPE-Bookmark-file-1>
      <DL><DT><A HREF="https://www.google.com/">Google</A></DL>)");

  EXPECT_CALL(client_, OnPasswordsImported(_));
  EXPECT_CALL(client_, OnBookmarksImported(0));
  EXPECT_CALL(client_, OnHistoryImported(0));
  EXPECT_CALL(client_, OnPaymentCardsImported(0));

  CompleteImport({});

  EXPECT_THAT(GetOtherBookmarkNode()->children(), IsEmpty());
}

// Tests that reading list import is blocked when disabled by enterprise policy.
TEST_F(SafariDataImporterTest, ImportReadingListBlockedByPolicy) {
  pref_service_.SetManagedPref(bookmarks::prefs::kEditBookmarksEnabled,
                               std::make_unique<base::Value>(false));

  ExpectBookmarksReady(IsError(ImportPreparationError::kBlockedByPolicy));
  ExpectReadingListReady(IsError(ImportPreparationError::kBlockedByPolicy));
  PrepareBookmarks(
      R"(<!DOCTYPE NETSCAPE-Bookmark-file-1>
          <DL>
            <DT><H3 id="com.apple.ReadingList">Reading List</H3>
            <DL>
              <DT><A HREF="https://www.item1.com/">First Item</A>
            </DL>
          </DL>)");

  EXPECT_CALL(client_, OnPasswordsImported(_));
  EXPECT_CALL(client_, OnBookmarksImported(0));
  EXPECT_CALL(client_, OnHistoryImported(0));
  EXPECT_CALL(client_, OnPaymentCardsImported(0));

  CompleteImport({});

  EXPECT_TRUE(GetReadingListModel()->GetKeys().empty());
}

// Tests that payment card import is blocked when disabled by enterprise policy.
TEST_F(SafariDataImporterTest, ImportPaymentCardsBlockedByPolicy) {
  pref_service_.SetManagedPref(autofill::prefs::kAutofillCreditCardEnabled,
                               std::make_unique<base::Value>(false));

  EXPECT_CALL(client_, OnPaymentCardsReady(
                           IsError(ImportPreparationError::kBlockedByPolicy)));
  PreparePaymentCards({PaymentCardEntry{.card_number = u"1234567812345678",
                                        .card_name = u"Test Card",
                                        .cardholder_name = "Test Name",
                                        .card_expiration_month = 12,
                                        .card_expiration_year = 2025}});

  EXPECT_CALL(client_, OnPasswordsImported(_));
  EXPECT_CALL(client_, OnBookmarksImported(0));
  EXPECT_CALL(client_, OnHistoryImported(0));
  EXPECT_CALL(client_, OnPaymentCardsImported(0));

  CompleteImport({});

  EXPECT_TRUE(autofill_client()
                  ->GetPersonalDataManager()
                  .payments_data_manager()
                  .GetCreditCards()
                  .empty());
}

// Test fixture which enables the AutofillSettings enterprise policy, which
// replaces the AutofillCreditCardEnabled policy.
class SafariDataImporterAutofillSettingsPolicyTest
    : public SafariDataImporterTest {
 protected:
  // Sets the AutofillSettings policy to block `blocked_type` on the websites
  // which match `url_pattern`.
  void SetAutofillSettingsPolicy(std::string_view url_pattern,
                                 std::string_view blocked_type) {
    pref_service_.SetManagedPref(
        autofill::prefs::kAutofillTypesBlocked,
        base::ListValue().Append(
            base::DictValue()
                .Set(autofill::prefs::kAutofillBlockedTypesUrlPatternKey,
                     url_pattern)
                .Set(autofill::prefs::kAutofillBlockedTypesBlockedTypesKey,
                     base::ListValue().Append(blocked_type))));
  }

  // Prepares the import of a single valid payment card.
  void PrepareValidPaymentCard() {
    PreparePaymentCards({PaymentCardEntry{.card_number = "4417123456789113",
                                          .card_name = "Test Card",
                                          .cardholder_name = "Test Name",
                                          .card_expiration_month = 12,
                                          .card_expiration_year = 2032}});
  }

  // Completes the import and expects `imported_cards` payment cards to be
  // reported to the client and stored.
  void CompleteImportAndExpectPaymentCards(size_t imported_cards) {
    EXPECT_CALL(client_, OnPasswordsImported(_));
    EXPECT_CALL(client_, OnBookmarksImported(0));
    EXPECT_CALL(client_, OnHistoryImported(0));
    EXPECT_CALL(client_, OnPaymentCardsImported(imported_cards));

    CompleteImport({});

    EXPECT_THAT(autofill_client()
                    ->GetPersonalDataManager()
                    .payments_data_manager()
                    .GetCreditCards(),
                SizeIs(imported_cards));
  }

 private:
  base::test::ScopedFeatureList feature_list_{
      autofill::features::kAutofillEnableAutofillSettingsEnterprisePolicy};
};

// Tests that payment card import is blocked when the AutofillSettings policy
// blocks payment methods on every website.
TEST_F(SafariDataImporterAutofillSettingsPolicyTest,
       PaymentCardsBlockedOnAllWebsites) {
  SetAutofillSettingsPolicy(
      "*", autofill::prefs::kAutofillBlockedTypesPaymentsValue);

  EXPECT_CALL(client_, OnPaymentCardsReady(
                           IsError(ImportPreparationError::kBlockedByPolicy)));
  PrepareValidPaymentCard();

  CompleteImportAndExpectPaymentCards(0u);
}

// Tests that payment card import is blocked when the AutofillSettings policy
// blocks every data type on every website.
TEST_F(SafariDataImporterAutofillSettingsPolicyTest,
       AllTypesBlockedOnAllWebsites) {
  SetAutofillSettingsPolicy("*",
                            autofill::prefs::kAutofillBlockedTypesAllValue);

  EXPECT_CALL(client_, OnPaymentCardsReady(
                           IsError(ImportPreparationError::kBlockedByPolicy)));
  PrepareValidPaymentCard();

  CompleteImportAndExpectPaymentCards(0u);
}

// Tests that payment cards are imported when the AutofillSettings policy only
// blocks payment methods on some websites, since imported cards are not tied
// to a website.
TEST_F(SafariDataImporterAutofillSettingsPolicyTest,
       PaymentCardsBlockedOnSomeWebsites) {
  SetAutofillSettingsPolicy(
      "[*.]example.com", autofill::prefs::kAutofillBlockedTypesPaymentsValue);

  EXPECT_CALL(client_, OnPaymentCardsReady(IsOkAndHolds(1u)));
  PrepareValidPaymentCard();

  CompleteImportAndExpectPaymentCards(1u);
}

// Tests that payment cards are imported when the AutofillSettings policy
// blocks a data type other than payment methods.
TEST_F(SafariDataImporterAutofillSettingsPolicyTest,
       OtherTypeBlockedOnAllWebsites) {
  SetAutofillSettingsPolicy(
      "*", autofill::prefs::kAutofillBlockedTypesContactInfoValue);

  EXPECT_CALL(client_, OnPaymentCardsReady(IsOkAndHolds(1u)));
  PrepareValidPaymentCard();

  CompleteImportAndExpectPaymentCards(1u);
}

// Tests that the deprecated AutofillCreditCardEnabled policy still blocks
// payment card import when the AutofillSettings policy is supported.
TEST_F(SafariDataImporterAutofillSettingsPolicyTest,
       PaymentCardsBlockedByDeprecatedPolicy) {
  pref_service_.SetManagedPref(autofill::prefs::kAutofillCreditCardEnabled,
                               base::Value(false));

  EXPECT_CALL(client_, OnPaymentCardsReady(
                           IsError(ImportPreparationError::kBlockedByPolicy)));
  PrepareValidPaymentCard();

  CompleteImportAndExpectPaymentCards(0u);
}

// Tests that a small high-compression-ratio ZIP containing an oversized
// `Bookmarks.html` entry is rejected with `BookmarksImportError::kTooBig`
// instead of decompressing the full entry into memory and parsing it.
TEST_F(SafariDataImporterTest, ZipBomb_RejectsOversizedBookmarks) {
  constexpr size_t kOversizedBookmarksBytes = 26 * 1024 * 1024;  // 26 MB
  std::string bookmarks_html = "<!DOCTYPE NETSCAPE-Bookmark-file-1>\n<!--";
  bookmarks_html.append(kOversizedBookmarksBytes, ' ');
  bookmarks_html.append(
      "-->\n<DL><DT><A HREF=\"https://www.example.com/\">Example</A></DL>\n");

  base::ScopedTempDir temp_dir;
  base::FilePath zip_path =
      CreateZipArchive(temp_dir, {{"Bookmarks.html", bookmarks_html}});

  std::optional<int64_t> compressed_size = base::GetFileSize(zip_path);
  ASSERT_TRUE(compressed_size.has_value());
  // Confirm high compression ratio: >26 MB uncompressed fits in <100 KB on
  // disk.
  ASSERT_LT(*compressed_size, 100 * 1024);

  base::HistogramTester histogram_tester;
  std::optional<CountOrError> bookmarks_result;
  // Always mark bookmarks idle on callback so a failing assertion never hangs
  // `Synchronize()`.
  EXPECT_CALL(client_, OnBookmarksReady(_)).WillOnce([&](CountOrError result) {
    bookmarks_result = std::move(result);
    MarkBookmarksIdle();
  });
  EXPECT_CALL(client_, OnPasswordsReady(_));
  EXPECT_CALL(client_, OnPaymentCardsReady(IsOkAndHolds(0u)));
  EXPECT_CALL(client_, OnHistoryReady(IsOkAndHolds(0u)));

  PrepareImportFromCustomZip(zip_path);

  ASSERT_TRUE(bookmarks_result.has_value());
  ASSERT_TRUE(bookmarks_result->has_value());
  EXPECT_EQ(bookmarks_result->value(), 0u);
  histogram_tester.ExpectUniqueSample("UserDataImporter.Safari.Bookmarks.Error",
                                      BookmarksImportError::kTooBig, 1);
  histogram_tester.ExpectTotalCount(
      "UserDataImporter.Safari.Bookmarks.FileSize", 0);
}

// Tests that a small high-compression-ratio ZIP containing an oversized
// `Passwords.csv` entry is rejected during bounded decompression rather than
// inflating the full payload into Rust and C++ memory before
// `PasswordImporter` checks the size limit.
TEST_F(SafariDataImporterTest,
       ZipBomb_RejectsOversizedPasswordsBeforeFullDecompression) {
  constexpr size_t kOversizedPasswordsBytes = 5 * 1024 * 1024;  // 5 MB
  std::string passwords_csv = "Url,Username,Password,Note\n";
  passwords_csv.append(kOversizedPasswordsBytes, ' ');

  base::ScopedTempDir temp_dir;
  base::FilePath zip_path =
      CreateZipArchive(temp_dir, {{"Passwords.csv", passwords_csv}});

  std::optional<int64_t> compressed_size = base::GetFileSize(zip_path);
  ASSERT_TRUE(compressed_size.has_value());
  // Confirm high compression ratio: >5 MB uncompressed fits in <50 KB on disk.
  ASSERT_LT(*compressed_size, 50 * 1024);

  base::HistogramTester histogram_tester;
  ExpectBookmarksReady(IsOkAndHolds(0u));
  EXPECT_CALL(client_,
              OnPasswordsReady(Property(
                  &base::expected<ImportResults, ImportPreparationError>::value,
                  Field(&ImportResults::status, ImportResults::Status::NONE))));
  EXPECT_CALL(client_, OnPaymentCardsReady(IsOkAndHolds(0u)));
  EXPECT_CALL(client_, OnHistoryReady(IsOkAndHolds(0u)));

  PrepareImportFromCustomZip(zip_path);

  histogram_tester.ExpectUniqueSample("UserDataImporter.Safari.Passwords.Error",
                                      PasswordsImportError::kTooBig, 1);
  // Bounded decompression should stop at the cap and never pass the full 5 MB
  // CSV string to `PreparePasswords` to log its uncompressed size.
  histogram_tester.ExpectTotalCount(
      "UserDataImporter.Safari.Passwords.FileSize", 0);
}

// Tests that a small high-compression-ratio ZIP containing oversized
// `PaymentCards.json` and `History.json` entries (padded with ignored fields)
// is rejected by bounded JSON streaming rather than decompressing the full
// entries during archive preparation.
TEST_F(SafariDataImporterTest, ZipBomb_RejectsOversizedJsonEntries) {
  constexpr size_t kOversizedJsonPaddingBytes = 10 * 1024 * 1024;  // 10 MB

  std::string payment_cards_json =
      R"({"metadata":{"data_type":"payment_cards"},"padding":")";
  payment_cards_json.append(kOversizedJsonPaddingBytes, ' ');
  payment_cards_json.append(
      R"(","payment_cards":[{"card_number":"4111111111111111",)"
      R"("card_name":"Card","cardholder_name":"User",)"
      R"("card_expiration_month":12,"card_expiration_year":2030}]})");

  std::string history_json = R"({"padding":")";
  history_json.append(kOversizedJsonPaddingBytes, ' ');
  history_json.append(
      R"(","metadata":{"data_type":"history"},"history":[)"
      R"({"url":"https://www.example.com/","time_usec":1700000000000000,)"
      R"("visit_count":1}]})");

  base::ScopedTempDir temp_dir;
  base::FilePath zip_path =
      CreateZipArchive(temp_dir, {{"PaymentCards.json", payment_cards_json},
                                  {"History.json", history_json}});

  std::optional<int64_t> compressed_size = base::GetFileSize(zip_path);
  ASSERT_TRUE(compressed_size.has_value());
  // Confirm high compression ratio: >20 MB uncompressed fits in <100 KB on
  // disk.
  ASSERT_LT(*compressed_size, 100 * 1024);

  std::optional<CountOrError> payment_cards_result;
  std::optional<CountOrError> history_result;
  ExpectBookmarksReady(IsOkAndHolds(0u));
  EXPECT_CALL(client_, OnPasswordsReady(_));
  EXPECT_CALL(client_, OnPaymentCardsReady(_))
      .WillOnce([&](CountOrError result) {
        payment_cards_result = std::move(result);
      });
  EXPECT_CALL(client_, OnHistoryReady(_)).WillOnce([&](CountOrError result) {
    history_result = std::move(result);
  });

  PrepareImportFromCustomZip(zip_path);

  ASSERT_TRUE(payment_cards_result.has_value());
  ASSERT_TRUE(payment_cards_result->has_value());
  EXPECT_EQ(payment_cards_result->value(), 0u);
  ASSERT_TRUE(history_result.has_value());
  ASSERT_TRUE(history_result->has_value());
  EXPECT_EQ(history_result->value(), 0u);
}

namespace {

// Must match `TotalFailureError` in `safari_data_importer.cc`.
constexpr char kTotalFailureErrorHistogram[] =
    "UserDataImporter.Safari.TotalFailureError";
constexpr int kTotalFailureErrorFileTooBig = 1;
constexpr int kTotalFailureErrorUnzipFailed = 2;

size_t FindSignatureOffset(base::span<const uint8_t> bytes,
                           std::array<uint8_t, 4> signature) {
  auto found = std::ranges::search(bytes, signature);
  CHECK(!found.empty());
  return static_cast<size_t>(std::distance(bytes.begin(), found.begin()));
}

}  // namespace

// Tests that a ZIP file larger than `MAX_ZIP_ARCHIVE_FILE_SIZE_BYTES` (50 MB)
// is rejected on open with `TotalFailureError::kFileTooBig`.
TEST_F(SafariDataImporterTest, ZipBomb_RejectsOversizedArchiveFile) {
  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());
  base::FilePath zip_path = temp_dir.GetPath().AppendASCII("oversized.zip");
  base::File file(zip_path, base::File::FLAG_CREATE | base::File::FLAG_WRITE);
  ASSERT_TRUE(file.IsValid());
  ASSERT_TRUE(file.SetLength(50 * 1024 * 1024 + 1));
  file.Close();

  base::HistogramTester histogram_tester;
  ExpectTotalFailure();
  PrepareImportFromCustomZip(zip_path);

  histogram_tester.ExpectUniqueSample(kTotalFailureErrorHistogram,
                                      kTotalFailureErrorFileTooBig, 1);
}

// Tests that a ZIP archive with more than `MAX_ARCHIVE_ENTRIES` (128) entries
// is rejected on open with `TotalFailureError::kFileTooBig`.
TEST_F(SafariDataImporterTest, ZipBomb_RejectsExcessiveEntryCount) {
  std::vector<std::pair<std::string, std::string>> entries;
  entries.reserve(129);
  for (int i = 0; i < 129; ++i) {
    entries.emplace_back("entry_" + base::NumberToString(i) + ".txt", "x");
  }

  base::ScopedTempDir temp_dir;
  base::FilePath zip_path = CreateZipArchive(temp_dir, entries);

  base::HistogramTester histogram_tester;
  ExpectTotalFailure();
  PrepareImportFromCustomZip(zip_path);

  histogram_tester.ExpectUniqueSample(kTotalFailureErrorHistogram,
                                      kTotalFailureErrorFileTooBig, 1);
}

// Tests that a ZIP archive whose central directory contains overlapping entry
// data ranges is rejected on open with `TotalFailureError::kUnzipFailed`.
TEST_F(SafariDataImporterTest, ZipBomb_RejectsOverlappingEntries) {
  base::ScopedTempDir temp_dir;
  base::FilePath zip_path =
      CreateZipArchive(temp_dir, {{"a.txt", "hello world"}});

  std::optional<std::vector<uint8_t>> maybe_bytes =
      base::ReadFileToBytes(zip_path);
  ASSERT_TRUE(maybe_bytes.has_value());
  std::vector<uint8_t> bytes = std::move(*maybe_bytes);

  // Duplicate the single central directory entry under a second name pointing
  // at the same local header offset, creating an overlapping compressed range.
  const size_t cd_pos = FindSignatureOffset(bytes, {0x50, 0x4b, 0x01, 0x02});
  const size_t eocd_pos = FindSignatureOffset(bytes, {0x50, 0x4b, 0x05, 0x06});
  std::vector<uint8_t> dup_cd(bytes.begin() + static_cast<ptrdiff_t>(cd_pos),
                              bytes.begin() + static_cast<ptrdiff_t>(eocd_pos));
  ASSERT_GT(dup_cd.size(), 46u);
  ASSERT_EQ(dup_cd[46], 'a');
  dup_cd[46] = 'b';
  bytes.insert(bytes.begin() + static_cast<ptrdiff_t>(eocd_pos), dup_cd.begin(),
               dup_cd.end());

  const size_t new_eocd_pos = eocd_pos + dup_cd.size();
  auto eocd = base::span(bytes).subspan(new_eocd_pos);
  eocd.subspan(8u, 2u).copy_from(base::U16ToLittleEndian(2));
  eocd.subspan(10u, 2u).copy_from(base::U16ToLittleEndian(2));
  eocd.subspan(12u, 4u).copy_from(
      base::U32ToLittleEndian(static_cast<uint32_t>(dup_cd.size() * 2)));
  ASSERT_TRUE(base::WriteFile(zip_path, bytes));

  base::HistogramTester histogram_tester;
  ExpectTotalFailure();
  PrepareImportFromCustomZip(zip_path);

  histogram_tester.ExpectUniqueSample(kTotalFailureErrorHistogram,
                                      kTotalFailureErrorUnzipFailed, 1);
}

// Tests that a Safari history entry exceeding `MAX_HISTORY_FILE_SIZE_BYTES`
// (100 MB) records `HistoryImportError::kTooBig` and `ImportOutcome::kFailure`
// (not `kNotPresent`), and that `CompleteImport` skips importing it without
// double-logging `History.Outcome`.
TEST_F(SafariDataImporterTest, ZipBomb_OversizedHistoryRecordsFailureOutcome) {
  const int64_t recent_time_usec =
      (base::Time::Now() - base::Time::UnixEpoch()).InMicroseconds();
  const std::string history_json =
      R"({"metadata":{"data_type":"history"},"history":[)"
      R"({"url":"https://www.example.com/","title":"Example","time_usec":)" +
      base::NumberToString(recent_time_usec) + R"(,"visit_count":1}]})";
  base::ScopedTempDir temp_dir;
  base::FilePath zip_path =
      CreateZipArchive(temp_dir, {{"History.json", history_json}});

  std::optional<std::vector<uint8_t>> maybe_bytes =
      base::ReadFileToBytes(zip_path);
  ASSERT_TRUE(maybe_bytes.has_value());
  std::vector<uint8_t> bytes = std::move(*maybe_bytes);

  // Forge the entry's declared uncompressed size in both the local and central
  // headers so `get_file_size_bytes` sees >100 MB while metadata probing
  // succeeds within the first 64 KB.
  constexpr uint32_t kOversizedHistoryBytes = 101 * 1024 * 1024;
  const auto oversized_le = base::U32ToLittleEndian(kOversizedHistoryBytes);
  const size_t lfh_pos = FindSignatureOffset(bytes, {0x50, 0x4b, 0x03, 0x04});
  const size_t cd_pos = FindSignatureOffset(bytes, {0x50, 0x4b, 0x01, 0x02});
  base::span(bytes).subspan(lfh_pos + 22, 4u).copy_from(oversized_le);
  base::span(bytes).subspan(cd_pos + 24, 4u).copy_from(oversized_le);
  ASSERT_TRUE(base::WriteFile(zip_path, bytes));

  base::HistogramTester histogram_tester;
  ExpectBookmarksReady(IsOkAndHolds(0u));
  EXPECT_CALL(client_, OnPasswordsReady(_));
  EXPECT_CALL(client_, OnPaymentCardsReady(IsOkAndHolds(0u)));
  EXPECT_CALL(client_, OnHistoryReady(IsOkAndHolds(0u)));

  PrepareImportFromCustomZip(zip_path);

  EXPECT_CALL(client_, OnBookmarksImported(0));
  EXPECT_CALL(client_, OnPasswordsImported(_));
  EXPECT_CALL(client_, OnPaymentCardsImported(0));
  EXPECT_CALL(client_, OnHistoryImported(0));

  CompleteImport({});

  histogram_tester.ExpectUniqueSample("UserDataImporter.Safari.History.Error",
                                      HistoryImportError::kTooBig, 1);
  histogram_tester.ExpectUniqueSample("UserDataImporter.Safari.History.Outcome",
                                      DataTypeMetrics::ImportOutcome::kFailure,
                                      1);
}

}  // namespace user_data_importer
