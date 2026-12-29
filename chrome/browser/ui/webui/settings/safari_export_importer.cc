// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/settings/safari_export_importer.h"

#include <stddef.h>

#include <memory>
#include <optional>
#include <utility>

#include "base/check.h"
#include "base/check_deref.h"
#include "base/check_op.h"
#include "base/files/file_path.h"
#include "base/functional/bind.h"
#include "base/location.h"
#include "base/memory/raw_ref.h"
#include "base/memory/weak_ptr.h"
#include "base/task/sequenced_task_runner.h"
#include "base/types/expected.h"
#include "chrome/browser/affiliations/affiliation_service_factory.h"
#include "chrome/browser/autofill/personal_data_manager_factory.h"
#include "chrome/browser/bookmarks/bookmark_model_factory.h"
#include "chrome/browser/history/history_service_factory.h"
#include "chrome/browser/password_manager/factories/account_password_store_factory.h"
#include "chrome/browser/password_manager/factories/profile_password_store_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/reading_list/reading_list_model_factory.h"
#include "chrome/browser/sync/sync_service_factory.h"
#include "chrome/browser/ui/webui/settings/safari_import_model_waiter.h"
#include "chrome/common/pref_names.h"
#include "components/autofill/core/browser/data_manager/payments/payments_data_manager.h"
#include "components/autofill/core/browser/data_manager/personal_data_manager.h"
#include "components/keyed_service/core/service_access_type.h"
#include "components/password_manager/core/browser/import/import_results.h"
#include "components/password_manager/core/browser/password_store/password_store_interface.h"
#include "components/password_manager/core/browser/ui/saved_passwords_presenter.h"
#include "components/prefs/pref_service.h"
#include "components/user_data_importer/content/content_bookmark_parser.h"
#include "components/user_data_importer/utility/safari_data_import_client.h"
#include "components/user_data_importer/utility/safari_data_importer.h"

namespace settings {

namespace {

using user_data_importer::CountOrError;
using user_data_importer::ImportPreparationError;
using user_data_importer::SafariDataImportClient;
using user_data_importer::SafariDataImporter;

// Imports into a profile with a `SafariDataImporter`.
class SafariDataImporterBackend : public SafariExportImporter::Backend {
 public:
  SafariDataImporterBackend(
      SafariDataImportClient* client,
      Profile* profile,
      autofill::PaymentsDataManager* payments_data_manager,
      history::HistoryService* history_service,
      bookmarks::BookmarkModel* bookmark_model,
      ReadingListModel* reading_list_model)
      : presenter_(AffiliationServiceFactory::GetForProfile(profile),
                   ProfilePasswordStoreFactory::GetForProfile(
                       profile,
                       ServiceAccessType::EXPLICIT_ACCESS),
                   AccountPasswordStoreFactory::GetForProfile(
                       profile,
                       ServiceAccessType::EXPLICIT_ACCESS)),
        importer_(client,
                  &presenter_,
                  payments_data_manager,
                  history_service,
                  bookmark_model,
                  reading_list_model,
                  SyncServiceFactory::GetForProfile(profile),
                  profile->GetPrefs(),
                  std::make_unique<user_data_importer::ContentBookmarkParser>(
                      user_data_importer::ContentBookmarkParser::
                          SafariReadingList::kSeparate),
                  payments_data_manager->app_locale()),
        bookmark_model_(CHECK_DEREF(bookmark_model)),
        reading_list_model_(CHECK_DEREF(reading_list_model)) {
    // The passwords saved in the profile are needed to find the passwords of
    // the file which conflict with them.
    presenter_.Init(
        base::BindOnce(&SafariDataImporterBackend::OnPresenterInitialized,
                       weak_ptr_factory_.GetWeakPtr()));
  }

  ~SafariDataImporterBackend() override = default;

  // SafariExportImporter::Backend:
  void PrepareImport(const base::FilePath& path) override {
    if (!presenter_initialized_) {
      pending_path_ = path;
      return;
    }
    PrepareImportOfDefaultProfile(path);
  }

  void CompleteImport(
      const SafariExportImporter::ImportSelection& selection) override {
    CHECK(!model_waiter_);
    // `model_waiter_` is owned by `this`.
    model_waiter_ = std::make_unique<SafariImportModelWaiter>(
        selection.bookmarks ? &*bookmark_model_ : nullptr,
        selection.reading_list ? &*reading_list_model_ : nullptr,
        base::BindOnce(&SafariDataImporterBackend::CompleteImportWhenReady,
                       base::Unretained(this), selection));
  }

  void CancelImport() override {
    pending_path_.reset();
    model_waiter_.reset();
    importer_.CancelImport();
  }

 private:
  void OnPresenterInitialized() {
    presenter_initialized_ = true;
    if (pending_path_) {
      PrepareImportOfDefaultProfile(
          *std::exchange(pending_path_, std::nullopt));
    }
  }

  // Writes the data types in `selection` to the profile. The Reading List is
  // left out if it can't be modified, in which case the client is told that
  // none of its entries were imported.
  void CompleteImportWhenReady(SafariExportImporter::ImportSelection selection,
                               bool reading_list_ready) {
    selection.reading_list = selection.reading_list && reading_list_ready;
    // No conflicting password is selected, so that the passwords saved in the
    // profile are kept.
    importer_.CompleteImport(/*selected_password_ids=*/{}, selection);
  }

  // Bookmarks, passwords and payment cards are shared by every Safari profile.
  // History is not, and a file exported from all of them holds the history of
  // each one. Only the history of the default Safari profile is imported.
  void PrepareImportOfDefaultProfile(const base::FilePath& path) {
    importer_.PrepareImport(
        path, SafariDataImporter::HistoryProfileScope::kDefaultProfileOnly);
  }

  password_manager::SavedPasswordsPresenter presenter_;
  SafariDataImporter importer_;

  const raw_ref<bookmarks::BookmarkModel> bookmark_model_;
  const raw_ref<ReadingListModel> reading_list_model_;

  // Waits for the models above before data is written to them. Null until the
  // import is completed.
  std::unique_ptr<SafariImportModelWaiter> model_waiter_;

  bool presenter_initialized_ = false;

  // The file to prepare the import of once `presenter_` is initialized.
  std::optional<base::FilePath> pending_path_;

  base::WeakPtrFactory<SafariDataImporterBackend> weak_ptr_factory_{this};
};

// Returns a backend which imports into `profile`, or null if `profile` lacks
// a service which the import needs.
std::unique_ptr<SafariExportImporter::Backend> CreateBackendForProfile(
    Profile* profile,
    SafariDataImportClient* client) {
  autofill::PersonalDataManager* personal_data_manager =
      autofill::PersonalDataManagerFactory::GetForBrowserContext(profile);
  history::HistoryService* history_service =
      HistoryServiceFactory::GetForProfile(profile,
                                           ServiceAccessType::EXPLICIT_ACCESS);
  bookmarks::BookmarkModel* bookmark_model =
      BookmarkModelFactory::GetForBrowserContext(profile);
  ReadingListModel* reading_list_model =
      ReadingListModelFactory::GetForBrowserContext(profile);
  if (!personal_data_manager || !history_service || !bookmark_model ||
      !reading_list_model) {
    return nullptr;
  }

  // Without the password store of the profile, `SavedPasswordsPresenter` never
  // reports that it is initialized, and the backend would wait for it forever.
  if (!ProfilePasswordStoreFactory::GetForProfile(
          profile, ServiceAccessType::EXPLICIT_ACCESS)) {
    return nullptr;
  }

  return std::make_unique<SafariDataImporterBackend>(
      client, profile, &personal_data_manager->payments_data_manager(),
      history_service, bookmark_model, reading_list_model);
}

}  // namespace

SafariExportImporter::Backend::~Backend() = default;

SafariExportImporter::SafariExportImporter(Profile* profile)
    : SafariExportImporter(profile->GetPrefs(),
                           base::BindOnce(&CreateBackendForProfile, profile)) {}

SafariExportImporter::SafariExportImporter(PrefService* pref_service,
                                           BackendFactory backend_factory)
    : pref_service_(CHECK_DEREF(pref_service)) {
  backend_ = std::move(backend_factory).Run(this);
}

SafariExportImporter::~SafariExportImporter() = default;

void SafariExportImporter::Prepare(const base::FilePath& path,
                                   PreparedCallback callback) {
  CHECK(!prepared_callback_);
  CHECK(!prepared_);

  prepared_callback_ = std::move(callback);

  if (!backend_) {
    // Fail like a backend which can't read the file does: asynchronously, and
    // not at all if the import is cancelled or this object is destroyed first.
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, base::BindOnce(&SafariExportImporter::OnTotalFailure,
                                  weak_ptr_factory_.GetWeakPtr()));
    return;
  }

  prepared_data_ = PreparedData();
  pending_data_types_ = kDataTypeCount;
  backend_->PrepareImport(path);
}

void SafariExportImporter::Import(const ImportSelection& selection,
                                  ImportedCallback callback) {
  CHECK(prepared_);
  CHECK(!imported_callback_);

  imported_callback_ = std::move(callback);
  imported_data_ = ImportedData();
  pending_data_types_ = kDataTypeCount;

  backend_->CompleteImport({
      .bookmarks =
          selection.bookmarks && !prepared_data_.bookmarks.blocked_by_policy,
      .reading_list = selection.reading_list &&
                      !prepared_data_.reading_list.blocked_by_policy,
      .history = selection.history && !prepared_data_.history.blocked_by_policy,
      .passwords =
          selection.passwords && !prepared_data_.passwords.blocked_by_policy,
      .payment_cards = selection.payment_cards &&
                       !prepared_data_.payment_cards.blocked_by_policy,
  });
}

void SafariExportImporter::Cancel() {
  prepared_callback_.Reset();
  imported_callback_.Reset();
  if (backend_) {
    backend_->CancelImport();
  }
}

void SafariExportImporter::OnTotalFailure() {
  if (prepared_callback_) {
    std::move(prepared_callback_).Run(std::nullopt);
  }
}

void SafariExportImporter::OnBookmarksReady(CountOrError result) {
  prepared_data_.bookmarks =
      ToPreparedType(std::move(result), prefs::kImportDialogBookmarks);
  OnDataTypeReady();
}

void SafariExportImporter::OnReadingListReady(CountOrError result) {
  // No policy applies to importing the Reading List in particular. Safari
  // stores it with the bookmarks, so the policy for bookmarks applies.
  prepared_data_.reading_list =
      ToPreparedType(std::move(result), prefs::kImportDialogBookmarks);
  OnDataTypeReady();
}

void SafariExportImporter::OnHistoryReady(CountOrError estimated_count) {
  prepared_data_.history =
      ToPreparedType(std::move(estimated_count), prefs::kImportDialogHistory);
  OnDataTypeReady();
}

void SafariExportImporter::OnPasswordsReady(
    base::expected<password_manager::ImportResults, ImportPreparationError>
        results) {
  // `number_to_import` counts the passwords which don't conflict with a saved
  // password. Those which do are listed in `displayed_entries`.
  CountOrError count = results.has_value()
                           ? CountOrError(results->number_to_import)
                           : CountOrError(base::unexpected(results.error()));
  prepared_data_.passwords =
      ToPreparedType(std::move(count), prefs::kImportDialogSavedPasswords);
  prepared_data_.password_conflicts =
      results.has_value() && !prepared_data_.passwords.blocked_by_policy
          ? results->displayed_entries.size()
          : 0;
  OnDataTypeReady();
}

void SafariExportImporter::OnPaymentCardsReady(CountOrError result) {
  // No policy applies to importing payment cards in particular.
  prepared_data_.payment_cards =
      ToPreparedType(std::move(result), /*import_policy_pref=*/nullptr);
  OnDataTypeReady();
}

void SafariExportImporter::OnBookmarksImported(size_t count) {
  imported_data_.bookmarks = count;
  OnDataTypeImported();
}

void SafariExportImporter::OnReadingListImported(size_t count) {
  imported_data_.reading_list = count;
  OnDataTypeImported();
}

void SafariExportImporter::OnHistoryImported(size_t count) {
  imported_data_.history = count;
  OnDataTypeImported();
}

void SafariExportImporter::OnPasswordsImported(
    const password_manager::ImportResults& results) {
  imported_data_.passwords = results.number_imported;
  OnDataTypeImported();
}

void SafariExportImporter::OnPaymentCardsImported(size_t count) {
  imported_data_.payment_cards = count;
  OnDataTypeImported();
}

base::WeakPtr<SafariDataImportClient> SafariExportImporter::AsWeakPtr() {
  return weak_ptr_factory_.GetWeakPtr();
}

SafariExportImporter::PreparedType SafariExportImporter::ToPreparedType(
    CountOrError result,
    const char* import_policy_pref) const {
  // Either the policy which disables the feature holding this data type, as
  // reported by the backend, or the policy which disables importing this data
  // type from other browsers, blocks the import.
  const bool blocked_by_policy =
      (!result.has_value() &&
       result.error() == ImportPreparationError::kBlockedByPolicy) ||
      (import_policy_pref &&
       pref_service_->IsManagedPreference(import_policy_pref) &&
       !pref_service_->GetBoolean(import_policy_pref));
  return {.count = blocked_by_policy ? 0 : result.value_or(0),
          .blocked_by_policy = blocked_by_policy};
}

void SafariExportImporter::OnDataTypeReady() {
  if (!prepared_callback_) {
    // The import was cancelled.
    return;
  }

  CHECK_GT(pending_data_types_, 0);
  if (--pending_data_types_ > 0) {
    return;
  }

  prepared_ = true;
  std::move(prepared_callback_).Run(prepared_data_);
}

void SafariExportImporter::OnDataTypeImported() {
  if (!imported_callback_) {
    // The import was cancelled.
    return;
  }

  CHECK_GT(pending_data_types_, 0);
  if (--pending_data_types_ > 0) {
    return;
  }

  std::move(imported_callback_).Run(imported_data_);
}

}  // namespace settings
