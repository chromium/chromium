// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/settings/safari_export_importer.h"

#include <stddef.h>

#include <memory>
#include <optional>

#include "base/files/file_path.h"
#include "base/functional/bind.h"
#include "base/location.h"
#include "base/task/sequenced_task_runner.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "base/types/expected.h"
#include "base/values.h"
#include "chrome/browser/ui/webui/settings/test/fake_safari_export_backend.h"
#include "chrome/common/pref_names.h"
#include "components/password_manager/core/browser/import/import_results.h"
#include "components/prefs/pref_registry_simple.h"
#include "components/prefs/testing_pref_service.h"
#include "components/user_data_importer/utility/safari_data_import_client.h"
#include "components/user_data_importer/utility/safari_data_importer.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace settings {

namespace {

using user_data_importer::ImportPreparationError;

constexpr base::FilePath::CharType kExportPath[] =
    FILE_PATH_LITERAL("/tmp/export.zip");

// Returns the passwords found in a file: `to_import` passwords which can be
// imported, and `conflicts` passwords which conflict with a saved password.
password_manager::ImportResults MakePasswordResults(size_t to_import,
                                                    size_t conflicts) {
  password_manager::ImportResults results;
  results.status = password_manager::ImportResults::CONFLICTS;
  results.number_to_import = to_import;
  results.displayed_entries.resize(conflicts);
  return results;
}

class SafariExportImporterTest : public testing::Test {
 protected:
  using PreparedFuture =
      base::test::TestFuture<std::optional<SafariExportImporter::PreparedData>>;
  using ImportedFuture =
      base::test::TestFuture<const SafariExportImporter::ImportedData&>;

  SafariExportImporterTest() {
    pref_service_.registry()->RegisterBooleanPref(prefs::kImportDialogBookmarks,
                                                  true);
    pref_service_.registry()->RegisterBooleanPref(prefs::kImportDialogHistory,
                                                  true);
    pref_service_.registry()->RegisterBooleanPref(
        prefs::kImportDialogSavedPasswords, true);
  }

  // Creates the importer under test. Done by each test, so that policies can
  // be set beforehand.
  void CreateImporter() {
    importer_ = std::make_unique<SafariExportImporter>(
        &pref_service_, FakeSafariExportBackend::MakeFactory(&calls_));
  }

  // Creates an importer whose profile lacks a service which the import needs,
  // so that it has no backend.
  void CreateImporterWithoutBackend() {
    importer_ = std::make_unique<SafariExportImporter>(
        &pref_service_,
        base::BindOnce([](user_data_importer::SafariDataImportClient*)
                           -> std::unique_ptr<SafariExportImporter::Backend> {
          return nullptr;
        }));
  }

  // Runs the tasks which were posted so far.
  void RunPostedTasks() {
    base::test::TestFuture<void> done;
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, done.GetCallback());
    ASSERT_TRUE(done.Wait());
  }

  user_data_importer::SafariDataImportClient* client() { return calls_.client; }

  // Makes the backend report a file holding 5 bookmarks, 6 Reading List
  // entries, about 13 history entries, 3 passwords plus 2 conflicting ones,
  // and 4 payment cards.
  void ReportDataReady() {
    client()->OnBookmarksReady(5u);
    client()->OnReadingListReady(6u);
    client()->OnHistoryReady(13u);
    client()->OnPasswordsReady(MakePasswordResults(3u, 2u));
    client()->OnPaymentCardsReady(4u);
  }

  // Prepares the import of such a file.
  void PrepareImport() {
    PreparedFuture prepared;
    importer_->Prepare(base::FilePath(kExportPath), prepared.GetCallback());
    ReportDataReady();
    ASSERT_TRUE(prepared.Get().has_value());
  }

  base::test::SingleThreadTaskEnvironment task_environment_;
  TestingPrefServiceSimple pref_service_;
  FakeSafariExportBackend::Calls calls_;
  std::unique_ptr<SafariExportImporter> importer_;
};

TEST_F(SafariExportImporterTest, PrepareReportsWhatTheFileHolds) {
  CreateImporter();

  PreparedFuture prepared;
  importer_->Prepare(base::FilePath(kExportPath), prepared.GetCallback());
  EXPECT_EQ(calls_.prepared_path, base::FilePath(kExportPath));

  // The result is only reported once every data type is known.
  client()->OnBookmarksReady(5u);
  client()->OnReadingListReady(6u);
  client()->OnHistoryReady(13u);
  client()->OnPasswordsReady(MakePasswordResults(3u, 2u));
  EXPECT_FALSE(prepared.IsReady());
  client()->OnPaymentCardsReady(4u);
  ASSERT_TRUE(prepared.IsReady());

  ASSERT_TRUE(prepared.Get().has_value());
  const SafariExportImporter::PreparedData& data = *prepared.Get();
  EXPECT_EQ(data.bookmarks.count, 5u);
  EXPECT_FALSE(data.bookmarks.blocked_by_policy);
  EXPECT_EQ(data.reading_list.count, 6u);
  EXPECT_FALSE(data.reading_list.blocked_by_policy);
  EXPECT_EQ(data.history.count, 13u);
  EXPECT_FALSE(data.history.blocked_by_policy);
  EXPECT_EQ(data.passwords.count, 3u);
  EXPECT_FALSE(data.passwords.blocked_by_policy);
  EXPECT_EQ(data.password_conflicts, 2u);
  EXPECT_EQ(data.payment_cards.count, 4u);
  EXPECT_FALSE(data.payment_cards.blocked_by_policy);
}

TEST_F(SafariExportImporterTest, PrepareFailsIfTheFileCannotBeRead) {
  CreateImporter();

  PreparedFuture prepared;
  importer_->Prepare(base::FilePath(kExportPath), prepared.GetCallback());
  client()->OnTotalFailure();

  EXPECT_FALSE(prepared.Get().has_value());
}

TEST_F(SafariExportImporterTest, PrepareFailsWithoutBackend) {
  CreateImporterWithoutBackend();

  PreparedFuture prepared;
  importer_->Prepare(base::FilePath(kExportPath), prepared.GetCallback());

  EXPECT_FALSE(prepared.Get().has_value());
}

// Tests that the failure to prepare an import without a backend, which is
// reported asynchronously, is not reported once the import is cancelled.
TEST_F(SafariExportImporterTest, CancelWithoutBackend) {
  CreateImporterWithoutBackend();

  PreparedFuture prepared;
  importer_->Prepare(base::FilePath(kExportPath), prepared.GetCallback());
  importer_->Cancel();

  RunPostedTasks();
  EXPECT_FALSE(prepared.IsReady());
}

// Same as above, when the importer is destroyed.
TEST_F(SafariExportImporterTest, DestroyedWithoutBackend) {
  CreateImporterWithoutBackend();

  PreparedFuture prepared;
  importer_->Prepare(base::FilePath(kExportPath), prepared.GetCallback());
  importer_.reset();

  RunPostedTasks();
  EXPECT_FALSE(prepared.IsReady());
}

// Tests that a data type is blocked when the backend reports that the policy
// which disables the corresponding feature applies.
TEST_F(SafariExportImporterTest, DataTypeBlockedByFeaturePolicy) {
  CreateImporter();

  PreparedFuture prepared;
  importer_->Prepare(base::FilePath(kExportPath), prepared.GetCallback());
  client()->OnBookmarksReady(5u);
  client()->OnReadingListReady(
      base::unexpected(ImportPreparationError::kBlockedByPolicy));
  client()->OnHistoryReady(
      base::unexpected(ImportPreparationError::kBlockedByPolicy));
  client()->OnPasswordsReady(
      base::unexpected(ImportPreparationError::kBlockedByPolicy));
  client()->OnPaymentCardsReady(
      base::unexpected(ImportPreparationError::kBlockedByPolicy));

  ASSERT_TRUE(prepared.Get().has_value());
  const SafariExportImporter::PreparedData& data = *prepared.Get();
  EXPECT_FALSE(data.bookmarks.blocked_by_policy);
  EXPECT_EQ(data.bookmarks.count, 5u);
  EXPECT_TRUE(data.reading_list.blocked_by_policy);
  EXPECT_EQ(data.reading_list.count, 0u);
  EXPECT_TRUE(data.history.blocked_by_policy);
  EXPECT_EQ(data.history.count, 0u);
  EXPECT_TRUE(data.passwords.blocked_by_policy);
  EXPECT_EQ(data.passwords.count, 0u);
  EXPECT_EQ(data.password_conflicts, 0u);
  EXPECT_TRUE(data.payment_cards.blocked_by_policy);
  EXPECT_EQ(data.payment_cards.count, 0u);
}

// Tests that a data type is blocked when the policy which disables importing
// it from other browsers applies, even though the backend found data.
TEST_F(SafariExportImporterTest, DataTypeBlockedByImportPolicy) {
  pref_service_.SetManagedPref(prefs::kImportDialogBookmarks,
                               base::Value(false));
  pref_service_.SetManagedPref(prefs::kImportDialogHistory, base::Value(false));
  pref_service_.SetManagedPref(prefs::kImportDialogSavedPasswords,
                               base::Value(false));
  CreateImporter();

  PreparedFuture prepared;
  importer_->Prepare(base::FilePath(kExportPath), prepared.GetCallback());
  ReportDataReady();

  ASSERT_TRUE(prepared.Get().has_value());
  const SafariExportImporter::PreparedData& data = *prepared.Get();
  EXPECT_TRUE(data.bookmarks.blocked_by_policy);
  EXPECT_EQ(data.bookmarks.count, 0u);
  // The policy for bookmarks also applies to the Reading List.
  EXPECT_TRUE(data.reading_list.blocked_by_policy);
  EXPECT_EQ(data.reading_list.count, 0u);
  EXPECT_TRUE(data.history.blocked_by_policy);
  EXPECT_EQ(data.history.count, 0u);
  EXPECT_TRUE(data.passwords.blocked_by_policy);
  EXPECT_EQ(data.passwords.count, 0u);
  EXPECT_EQ(data.password_conflicts, 0u);
  // No such policy exists for payment cards.
  EXPECT_FALSE(data.payment_cards.blocked_by_policy);
  EXPECT_EQ(data.payment_cards.count, 4u);
}

// Tests that the import policies only block a data type when they are set by
// an administrator. The same prefs also remember what the user last chose to
// import, which must not be mistaken for a policy.
TEST_F(SafariExportImporterTest, DataTypeNotBlockedByUserPref) {
  pref_service_.SetUserPref(prefs::kImportDialogBookmarks, base::Value(false));
  pref_service_.SetUserPref(prefs::kImportDialogHistory, base::Value(false));
  pref_service_.SetUserPref(prefs::kImportDialogSavedPasswords,
                            base::Value(false));
  // An administrator can also force a data type to be importable.
  pref_service_.SetManagedPref(prefs::kImportDialogHistory, base::Value(true));
  CreateImporter();

  PreparedFuture prepared;
  importer_->Prepare(base::FilePath(kExportPath), prepared.GetCallback());
  ReportDataReady();

  ASSERT_TRUE(prepared.Get().has_value());
  const SafariExportImporter::PreparedData& data = *prepared.Get();
  EXPECT_FALSE(data.bookmarks.blocked_by_policy);
  EXPECT_EQ(data.bookmarks.count, 5u);
  EXPECT_FALSE(data.reading_list.blocked_by_policy);
  EXPECT_EQ(data.reading_list.count, 6u);
  EXPECT_FALSE(data.history.blocked_by_policy);
  EXPECT_EQ(data.history.count, 13u);
  EXPECT_FALSE(data.passwords.blocked_by_policy);
  EXPECT_EQ(data.passwords.count, 3u);
}

TEST_F(SafariExportImporterTest, ImportWritesTheSelectedDataTypes) {
  CreateImporter();
  PrepareImport();

  ImportedFuture imported;
  importer_->Import(
      {.reading_list = false, .history = false, .payment_cards = false},
      imported.GetCallback());

  ASSERT_TRUE(calls_.completed_selection.has_value());
  EXPECT_TRUE(calls_.completed_selection->bookmarks);
  EXPECT_FALSE(calls_.completed_selection->reading_list);
  EXPECT_FALSE(calls_.completed_selection->history);
  EXPECT_TRUE(calls_.completed_selection->passwords);
  EXPECT_FALSE(calls_.completed_selection->payment_cards);

  // The result is only reported once every data type was handled.
  client()->OnBookmarksImported(5u);
  client()->OnReadingListImported(0u);
  client()->OnHistoryImported(0u);
  password_manager::ImportResults password_results;
  password_results.number_imported = 3u;
  client()->OnPasswordsImported(password_results);
  EXPECT_FALSE(imported.IsReady());
  client()->OnPaymentCardsImported(0u);
  ASSERT_TRUE(imported.IsReady());

  const SafariExportImporter::ImportedData& data = imported.Get();
  EXPECT_EQ(data.bookmarks, 5u);
  EXPECT_EQ(data.reading_list, 0u);
  EXPECT_EQ(data.history, 0u);
  EXPECT_EQ(data.passwords, 3u);
  EXPECT_EQ(data.payment_cards, 0u);
}

// Tests that a data type which is blocked by policy is not imported, even if
// it is selected.
TEST_F(SafariExportImporterTest, ImportSkipsDataTypesBlockedByPolicy) {
  pref_service_.SetManagedPref(prefs::kImportDialogBookmarks,
                               base::Value(false));
  CreateImporter();

  PreparedFuture prepared;
  importer_->Prepare(base::FilePath(kExportPath), prepared.GetCallback());
  client()->OnBookmarksReady(5u);
  client()->OnReadingListReady(6u);
  client()->OnHistoryReady(13u);
  client()->OnPasswordsReady(MakePasswordResults(3u, 0u));
  client()->OnPaymentCardsReady(
      base::unexpected(ImportPreparationError::kBlockedByPolicy));
  ASSERT_TRUE(prepared.Get().has_value());

  ImportedFuture imported;
  importer_->Import({}, imported.GetCallback());

  ASSERT_TRUE(calls_.completed_selection.has_value());
  EXPECT_FALSE(calls_.completed_selection->bookmarks);
  EXPECT_FALSE(calls_.completed_selection->reading_list);
  EXPECT_TRUE(calls_.completed_selection->history);
  EXPECT_TRUE(calls_.completed_selection->passwords);
  EXPECT_FALSE(calls_.completed_selection->payment_cards);
}

TEST_F(SafariExportImporterTest, CancelDuringPreparation) {
  CreateImporter();

  PreparedFuture prepared;
  importer_->Prepare(base::FilePath(kExportPath), prepared.GetCallback());
  importer_->Cancel();
  EXPECT_TRUE(calls_.cancelled);

  // The backend may still report data which it had already read.
  ReportDataReady();
  EXPECT_FALSE(prepared.IsReady());
}

TEST_F(SafariExportImporterTest, CancelDuringImport) {
  CreateImporter();
  PrepareImport();

  ImportedFuture imported;
  importer_->Import({}, imported.GetCallback());
  importer_->Cancel();
  EXPECT_TRUE(calls_.cancelled);

  client()->OnBookmarksImported(5u);
  client()->OnReadingListImported(6u);
  client()->OnHistoryImported(13u);
  client()->OnPasswordsImported(password_manager::ImportResults());
  client()->OnPaymentCardsImported(4u);
  EXPECT_FALSE(imported.IsReady());
}

}  // namespace

}  // namespace settings
