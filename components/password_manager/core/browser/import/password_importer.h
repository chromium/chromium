// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_PASSWORD_MANAGER_CORE_BROWSER_IMPORT_PASSWORD_IMPORTER_H_
#define COMPONENTS_PASSWORD_MANAGER_CORE_BROWSER_IMPORT_PASSWORD_IMPORTER_H_

#include <vector>

#include "base/files/file_path.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ref.h"
#include "base/types/expected.h"
#include "components/password_manager/core/browser/import/import_results.h"
#include "components/password_manager/core/browser/password_form.h"
#include "components/password_manager/core/browser/password_store/stored_credential.h"
#include "components/password_manager/core/browser/ui/credential_ui_entry.h"
#include "components/password_manager/services/csv_password/csv_password_parser_service.h"
#include "components/password_manager/services/csv_password/public/mojom/csv_password_parser.mojom.h"

namespace password_manager {

struct NotesImportMetrics {
  // Number of valid non-empty notes (note's length is not greater than 1000
  // characters).
  size_t notes_per_file_count = 0;
  // Number of imported notes that are duplicates of local notes of the same
  // credential.
  size_t notes_duplicates_per_file_count = 0;
  // Number of imported notes that are substrings of local notes of the same
  // credential.
  size_t notes_substrings_per_file_count = 0;
  // Number of imported notes that were concatenated with local notes of the
  // same credential.
  size_t notes_concatenations_per_file_count = 0;
};

struct IncomingPasswords {
  IncomingPasswords();
  IncomingPasswords(IncomingPasswords&& other);
  ~IncomingPasswords();

  IncomingPasswords& operator=(IncomingPasswords&& other);

  // Passwords that should be added to the store.
  std::vector<CredentialUIEntry> add_credentials;
  // Passwords that should be updated in the store.
  std::vector<StoredCredential> edit_credentials;
};

struct ConflictsResolutionCache;

class SavedPasswordsPresenter;

// Exposes an API for importing passwords from a file. Parsing of CSV will be
// performed using a utility SandBox process.
class PasswordImporter {
 public:
  enum State {
    // The object has just been created, but the import process has not been
    // launched yet. Or the import has finished with some errors and the object
    // has switched to the initial state.
    kNotStarted = 0,
    // PasswordImporter is busy, while the user is waiting for a response from
    // it. In case of new import requests, the user should receive an
    // IMPORT_ALREADY_ACTIVE error.
    kInProgress = 1,
    // Either user confirmation was requested or conflicts were found in the
    // selected file. PasswordImporter is waiting for the user to confirm the
    // import and/or select which passwords to replace or to cancel the import.
    // In case of new import requests the current state should be returned.
    kUserInteractionRequired = 2,
    // Import has successufly finished with no errors. PasswordImporter is
    // waiting for the user to decide if they want to delete the file.
    kFinished = 3,
  };

  // ConsumePasswordsCallback is the type of the processing function for parsed
  // passwords.
  using ConsumePasswordsCallback = mojom::CSVPasswordParser::ParseCSVCallback;

  using ImportResultsCallback = base::OnceCallback<void(const ImportResults&)>;

  using DeleteFileCallback =
      base::RepeatingCallback<bool(const base::FilePath&)>;

  explicit PasswordImporter(SavedPasswordsPresenter& presenter,
                            bool user_confirmation_required = false);
  PasswordImporter(const PasswordImporter&) = delete;
  PasswordImporter& operator=(const PasswordImporter&) = delete;
  ~PasswordImporter();

  // Imports passwords from the |csv_data| string into the |to_store|.
  // |results_callback| is used to return import summary back to the user.
  // The only supported data format is CSV.
  void Import(std::string csv_data,
              PasswordForm::Store to_store,
              ImportResultsCallback results_callback);

  // Imports passwords from the file at |path| into the |to_store|.
  // |results_callback| is used to return import summary back to the user.
  // The only supported file format is CSV.
  void Import(const base::FilePath& path,
              PasswordForm::Store to_store,
              ImportResultsCallback results_callback);

  // Imports `passwords` into the `to_store`.
  // `results_callback` is used to return import summary back to the user.
  // This function should be used when there is no need to parse passwords in a
  // sandbox process.
  void Import(const std::vector<CSVPassword>& csv_passwords,
              PasswordForm::Store to_store,
              ImportResultsCallback results_callback);

  // Resumes the import process when user has selected which passwords to
  // replace. The caller earlier received an array with conflicting
  // ImportEntry's that are displayed to the user, the ids of the selected items
  // correspond to indices of credentials in `conflicts_cache_->conflicts`.
  // |selected_ids|: The indices of passwords that need to be replaced.
  // |results_callback| is used to return import summary back to the user.
  void ContinueImport(const std::vector<int>& selected_ids,
                      ImportResultsCallback results_callback);

  // Abandons the import, discarding the passwords which were parsed and are
  // waiting for the user in the kUserInteractionRequired state. The importer
  // returns to the kNotStarted state and can be used for another import. Must
  // not be called in the kInProgress state.
  void Reset();

  // Triggers the deletion of the imported file at `file_path_` when the
  // importer is in the kFinished state.
  void DeleteFile(base::OnceClosure completion = base::DoNothing());

  bool IsState(PasswordImporter::State state) const { return state_ == state; }
  State GetState() const { return state_; }

  // Returns the file extensions corresponding to supported formats.
  static std::vector<std::vector<base::FilePath::StringType>>
  GetSupportedFileExtensions();

  // Overrides the csv password parser service for testing.
  void SetServiceForTesting(
      mojo::PendingRemote<mojom::CSVPasswordParser> parser);

  void SetDeleteFileForTesting(DeleteFileCallback delete_callback) {
    delete_function_ = std::move(delete_callback);
  }

 private:
  // Parses passwords from |input| using a mojo sandbox process and
  // asynchronously calls |completion| with the results.
  void ParseCSVPasswordsInSandbox(
      PasswordForm::Store to_store,
      ImportResultsCallback results_callback,
      base::expected<std::string, ImportResults::Status> result);

  // Verifies the `seq` returned from `ParseCSVPasswordsInSandbox`. If there
  // are no errors, proceeds to consuming the passwords. Otherwise, invokes
  // `results_callback` to inform the user about the error and resets the
  // importer to the initial state.
  void OnCSVPasswordsParsed(PasswordForm::Store to_store,
                            ImportResultsCallback results_callback,
                            mojom::CSVPasswordSequencePtr seq);

  // Processes `csv_passwords` by identifying errors and conflicts with the
  // existing password in the store. If there are no errors or user interaction
  // is not required, proceeds to execute import. Otherwise, runs
  // `results_callback` informing the user about the status of import.
  void ConsumePasswords(PasswordForm::Store to_store,
                        const std::vector<CSVPassword>& csv_passwords,
                        ImportResultsCallback results_callback);

  // Caches the import results and triggers the user interaction flow to resolve
  // conflicts or confirm the import.
  void ShowImportConflicts(
      ImportResultsCallback results_callback,
      ImportResults results,
      IncomingPasswords incoming_passwords,
      std::vector<std::vector<StoredCredential>> conflicts);

  // Triggers the processes for adding and updating `incoming_passwords`.
  void ExecuteImport(ImportResultsCallback results_callback,
                     ImportResults results,
                     IncomingPasswords incoming_passwords,
                     size_t conflicts_count);

  // Runs `results_callback` with aggregate results `results_` after all
  // imported passwords were added and updated.
  // Also, reports import results metrics.
  void ImportFinished(ImportResultsCallback results_callback,
                      ImportResults results,
                      size_t conflicts_count);

  const mojo::Remote<mojom::CSVPasswordParser>& GetParser();

  mojo::Remote<mojom::CSVPasswordParser> parser_;

  PasswordImporter::State state_ = kNotStarted;

  // Path of the imported file.
  base::FilePath file_path_;

  // Used to cache intermediate results of the import during
  // kUserInteractionRequired state.
  std::unique_ptr<ConflictsResolutionCache> conflicts_cache_;

  // The function which does the actual deleting of a file. It should wrap
  // base::DeleteFile, unless it's changed for testing purposes.
  DeleteFileCallback delete_function_;

  const raw_ref<SavedPasswordsPresenter> presenter_;

  // Whether the user must confirm before the imported passwords are added to
  // the store.
  const bool user_confirmation_required_;

  base::WeakPtrFactory<PasswordImporter> weak_ptr_factory_{this};
};

}  // namespace password_manager

#endif  // COMPONENTS_PASSWORD_MANAGER_CORE_BROWSER_IMPORT_PASSWORD_IMPORTER_H_
