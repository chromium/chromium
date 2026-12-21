// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_WEBUI_SETTINGS_SAFARI_EXPORT_IMPORTER_H_
#define CHROME_BROWSER_UI_WEBUI_SETTINGS_SAFARI_EXPORT_IMPORTER_H_

#include <stddef.h>

#include <memory>
#include <optional>

#include "base/functional/callback.h"
#include "base/memory/raw_ref.h"
#include "base/memory/weak_ptr.h"
#include "base/types/expected.h"
#include "components/password_manager/core/browser/import/import_results.h"
#include "components/user_data_importer/utility/safari_data_import_client.h"

class PrefService;
class Profile;

namespace base {
class FilePath;
}  // namespace base

namespace user_data_importer {
struct ImportSelection;
}  // namespace user_data_importer

namespace settings {

// Imports the user data held in a file exported by Safari into a profile, on
// behalf of the settings page.
//
// An import has two phases. `Prepare()` reads the file and reports how many
// items of each data type it holds. `Import()` then writes the data types
// chosen by the user to the profile. A data type whose import is blocked by
// enterprise policy is reported as such by `Prepare()`, and is never imported.
//
// A file exported from all Safari profiles holds the history of each one. Only
// the history of the default Safari profile is counted and imported.
class SafariExportImporter : public user_data_importer::SafariDataImportClient {
 public:
  // The data types to import. This is, and stays, the type which
  // `user_data_importer::SafariDataImporter` takes. It is defined in
  // components/user_data_importer/utility/safari_data_importer.h, which
  // callers that create one include.
  using ImportSelection = user_data_importer::ImportSelection;

  // What `Prepare()` found for one data type.
  struct PreparedType {
    // The number of items which can be imported. For history, this is an
    // estimate.
    size_t count = 0;
    // Whether enterprise policy blocks the import of this data type.
    bool blocked_by_policy = false;
  };

  // What `Prepare()` found in the file.
  struct PreparedData {
    PreparedType bookmarks;
    PreparedType reading_list;
    PreparedType history;
    // Passwords which don't conflict with a password saved in the profile.
    PreparedType passwords;
    PreparedType payment_cards;
    // The number of passwords which differ from the password saved in the
    // profile for the same website and username. They are not imported.
    size_t password_conflicts = 0;
  };

  // The number of items of each data type which `Import()` wrote to the
  // profile.
  struct ImportedData {
    size_t bookmarks = 0;
    size_t reading_list = 0;
    size_t history = 0;
    size_t passwords = 0;
    size_t payment_cards = 0;
  };

  // Called with what the file holds, or with nullopt if the file could not be
  // read.
  using PreparedCallback =
      base::OnceCallback<void(std::optional<PreparedData>)>;
  using ImportedCallback = base::OnceCallback<void(const ImportedData&)>;

  // The object which reads the file and writes its data to the profile. It
  // reports its progress to a `SafariDataImportClient`. Tests replace it.
  class Backend {
   public:
    virtual ~Backend();

    // Reads the file at `path`, and reports what it holds to the client.
    virtual void PrepareImport(const base::FilePath& path) = 0;

    // Writes the data types in `selection` to the profile, and reports what
    // was written to the client. Called once the client knows what the file
    // holds.
    virtual void CompleteImport(const ImportSelection& selection) = 0;

    // Abandons the import.
    virtual void CancelImport() = 0;
  };

  // Creates a `Backend` which reports to `client`. `client` outlives it.
  using BackendFactory = base::OnceCallback<std::unique_ptr<Backend>(
      user_data_importer::SafariDataImportClient* client)>;

  // Imports into `profile`, which must be non-null and outlive this object.
  explicit SafariExportImporter(Profile* profile);

  // Uses the backend created by `backend_factory`. `pref_service` holds the
  // policies which apply to the import. It must be non-null and outlive this
  // object.
  SafariExportImporter(PrefService* pref_service,
                       BackendFactory backend_factory);

  SafariExportImporter(const SafariExportImporter&) = delete;
  SafariExportImporter& operator=(const SafariExportImporter&) = delete;

  ~SafariExportImporter() override;

  // Reads the file at `path`. Must be called at most once.
  void Prepare(const base::FilePath& path, PreparedCallback callback);

  // Writes the data types in `selection` to the profile, except for those
  // whose import is blocked by policy. Must be called at most once, after the
  // callback of `Prepare()` was called with a value.
  void Import(const ImportSelection& selection, ImportedCallback callback);

  // Abandons the import. No callback is called afterwards.
  void Cancel();

  // user_data_importer::SafariDataImportClient:
  void OnTotalFailure() override;
  void OnBookmarksReady(user_data_importer::CountOrError result) override;
  void OnReadingListReady(user_data_importer::CountOrError result) override;
  void OnHistoryReady(
      user_data_importer::CountOrError estimated_count) override;
  void OnPasswordsReady(
      base::expected<password_manager::ImportResults,
                     user_data_importer::ImportPreparationError> results)
      override;
  void OnPaymentCardsReady(user_data_importer::CountOrError result) override;
  void OnBookmarksImported(size_t count) override;
  void OnReadingListImported(size_t count) override;
  void OnHistoryImported(size_t count) override;
  void OnPasswordsImported(
      const password_manager::ImportResults& results) override;
  void OnPaymentCardsImported(size_t count) override;
  base::WeakPtr<user_data_importer::SafariDataImportClient> AsWeakPtr()
      override;

 private:
  // The number of data types which the backend reports on, in each phase.
  static constexpr int kDataTypeCount = 5;

  // Records what the backend found for a data type whose count is `result`.
  // `import_policy_pref` is the pref of the policy which disables importing
  // this data type from other browsers, or null if there is no such policy.
  PreparedType ToPreparedType(user_data_importer::CountOrError result,
                              const char* import_policy_pref) const;

  // Called each time the backend has reported on a data type during the
  // preparation phase. Runs `prepared_callback_` once all of them are known.
  void OnDataTypeReady();

  // Same as above, for the import phase and `imported_callback_`.
  void OnDataTypeImported();

  const raw_ref<PrefService> pref_service_;

  PreparedCallback prepared_callback_;
  ImportedCallback imported_callback_;

  PreparedData prepared_data_;
  ImportedData imported_data_;

  // The number of data types which the backend has yet to report on, in the
  // current phase.
  int pending_data_types_ = 0;

  // Whether the preparation phase completed successfully.
  bool prepared_ = false;

  // Null if the profile lacks a service which the import needs. Declared
  // after the state which it reports to, so that it is destroyed first.
  std::unique_ptr<Backend> backend_;

  base::WeakPtrFactory<SafariExportImporter> weak_ptr_factory_{this};
};

}  // namespace settings

#endif  // CHROME_BROWSER_UI_WEBUI_SETTINGS_SAFARI_EXPORT_IMPORTER_H_
