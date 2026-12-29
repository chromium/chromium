// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_WEBUI_SETTINGS_IMPORT_DATA_HANDLER_H_
#define CHROME_BROWSER_UI_WEBUI_SETTINGS_IMPORT_DATA_HANDLER_H_

#include <stdint.h>

#include <memory>
#include <string>

#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "build/build_config.h"
#include "chrome/browser/importer/importer_progress_observer.h"
#include "chrome/browser/ui/webui/settings/settings_page_ui_handler.h"
#include "components/user_data_importer/common/importer_data_types.h"
#include "ui/shell_dialogs/select_file_dialog.h"

#if BUILDFLAG(IS_MAC)
#include <optional>
#include <vector>

#include "base/files/file_path.h"
#include "base/functional/callback.h"
#include "chrome/browser/ui/webui/settings/safari_export_importer.h"
#include "chrome/common/importer/safari_importer_utils.h"
#endif  // BUILDFLAG(IS_MAC)

class ExternalProcessImporterHost;
class ImporterList;
class Profile;

namespace settings {

// Chrome personal stuff import data overlay UI handler.
class ImportDataHandler : public SettingsPageUIHandler,
                          public importer::ImporterProgressObserver,
                          public ui::SelectFileDialog::Listener {
 public:
  ImportDataHandler();

  ImportDataHandler(const ImportDataHandler&) = delete;
  ImportDataHandler& operator=(const ImportDataHandler&) = delete;

  ~ImportDataHandler() override;

  // SettingsPageUIHandler
  void RegisterMessages() override;
  void OnJavascriptAllowed() override {}
  void OnJavascriptDisallowed() override;

#if BUILDFLAG(IS_MAC)
  // Creates the object which imports a file exported by Safari into a profile.
  using SafariExportImporterFactory =
      base::RepeatingCallback<std::unique_ptr<SafariExportImporter>(Profile*)>;

  // Replaces the importer used to import a file exported by Safari.
  void SetSafariExportImporterFactoryForTesting(
      SafariExportImporterFactory factory);

  // Replaces ~/Library, which holds the folders where Safari stores its data.
  void SetSafariLibraryDirForTesting(const base::FilePath& library_dir);
#endif  // BUILDFLAG(IS_MAC)

 private:
  // What the file being selected in `select_file_dialog_` is used for.
  enum class FileDialogPurpose {
    // Importing bookmarks from an HTML file.
    kBookmarksFile,
    // Importing user data from a file exported by Safari.
    kSafariExport,
    // Getting access to a folder where Safari stores its data.
    kSafariFolder,
  };

  void StartImport(const user_data_importer::SourceProfile& source_profile,
                   uint16_t imported_items);

  // Handler for the "importData" message. First argument is the selected
  // browser index, and second argument is the types of data to import.
  void HandleImportData(const base::ListValue& args);

  // Handler for the "initializeImportDialog" message. First argument is a
  // callback id.
  void HandleInitializeImportDialog(const base::ListValue& args);

  // Handler for the "importFromBookmarksFile" message. Opens a file selection
  // dialog to choose the bookmarks HTML file.
  void HandleImportFromBookmarksFile(const base::ListValue& args);

  void SendBrowserProfileData(const std::string& callback_id);

#if BUILDFLAG(IS_MAC)
  // The progress of the import of a file exported by Safari.
  enum class SafariExportState {
    // No import is in progress: no file was selected yet, the import was
    // abandoned, or the selected file could not be read.
    kNone,
    // The selected file is being read.
    kPreparing,
    // The selected file was read, and its data can be imported.
    kPrepared,
    // The data of the selected file is being written to the profile.
    kImporting,
    // The data of the selected file was written to the profile.
    kImported,
  };

  // Handlers for the messages about importing from Safari. `args` is the list
  // of values which the page sent with the message. If the page expects a
  // reply, `args[0]` is the callback id: a string which identifies the request
  // on the page. The handler replies by passing it to
  // `ResolveJavascriptCallback()` or `RejectJavascriptCallback()`.

  // Handles "chooseSafariExportFile". Opens a file selection dialog to choose a
  // file exported by Safari, then reads it.
  //
  // `args` holds only the callback id. The reply is a dictionary whose "status"
  // is:
  // - "prepared" if the file was read. The dictionary then holds, for each of
  //   "bookmarks", "readingList", "history", "passwords" and "paymentCards",
  //   the number of items found and whether importing them is blocked by
  //   policy.
  // - "failed" if the file could not be read.
  // - "canceled" if no file was selected, if a dialog is already open, or if
  //   the import was abandoned before the file was read.
  void HandleChooseSafariExportFile(const base::ListValue& args);

  // Handles "importSafariExport". Imports the data of the file which was
  // selected through "chooseSafariExportFile".
  //
  // `args` holds the callback id, then a dictionary with a boolean for each of
  // "bookmarks", "readingList", "history", "passwords" and "paymentCards":
  // whether to import it. The reply is a dictionary with the number of items
  // imported for each of them. The request is rejected if no file is ready to
  // be imported, or if the import is abandoned before it completes.
  void HandleImportSafariExport(const base::ListValue& args);

  // Handles "cancelSafariExport". Abandons the import of the file which was
  // selected through "chooseSafariExportFile". `args` is empty, and there is no
  // reply.
  void HandleCancelSafariExport(const base::ListValue& args);

  // Handles "deleteSafariExportFile". Deletes the file whose data was imported
  // through "importSafariExport", as it holds passwords and payment cards in
  // clear text.
  //
  // `args` holds only the callback id. The reply is a boolean: whether the file
  // was deleted.
  void HandleDeleteSafariExportFile(const base::ListValue& args);

  // Reads the file exported by Safari at `path`. Called once the user has
  // selected that file in the dialog which `HandleChooseSafariExportFile()`
  // opened.
  void PrepareSafariExport(const base::FilePath& path);

  void OnSafariExportPrepared(
      std::optional<SafariExportImporter::PreparedData> prepared_data);
  void OnSafariExportImported(
      const SafariExportImporter::ImportedData& imported_data);
  void OnSafariExportFileDeleted(const std::string& callback_id, bool deleted);

  // Abandons the import of a file exported by Safari, if any.
  void ResetSafariExport();

  // Handles "getSafariFolderAccess". Reports which folders hold Safari's data,
  // and whether Chrome can read the data in them. Each kind of data is reported
  // under the smallest folder to which access is needed to read it.
  //
  // `args` holds only the callback id. The reply is a list with one dictionary
  // per folder:
  // - "folder": the identifier of the folder, which "chooseSafariFolder" takes.
  // - "path": the path of the folder.
  // - "dataTypes": a list with one dictionary per kind of data in the folder.
  //   Its "dataType" is the kind of data, for instance "history". Its "state"
  //   is "readable", "blocked" if the data can't be read, or "missing" if
  //   there is none.
  void HandleGetSafariFolderAccess(const base::ListValue& args);

  // Handles "chooseSafariFolder". Opens a folder selection dialog on one of the
  // folders which hold Safari's data. macOS lets Chrome read the folder once
  // the user has selected it in the dialog. The dialog is not opened if it
  // isn't needed, for instance because the user gave access to the folder
  // during a previous import, or because Chrome has Full Disk Access.
  //
  // `args` holds the callback id, then the identifier of the folder, as
  // reported by "getSafariFolderAccess". The reply is a dictionary whose
  // "status" is:
  // - "selected" if the user selected that folder. The dictionary then also
  //   holds "folders": the same list as the reply to "getSafariFolderAccess",
  //   updated after the selection.
  // - "notNeeded" if no dialog was opened, as no data in that folder is
  //   "blocked". The dictionary then also holds "folders", as above.
  // - "wrongFolder" if the user selected another folder.
  // - "canceled" if no folder was selected, or if another selection is still in
  //   progress.
  // The request is rejected if the identifier of the folder is unknown.
  void HandleChooseSafariFolder(const base::ListValue& args);

  // Called when the user selected `path` in a dialog opened by
  // "chooseSafariFolder".
  void OnSafariFolderSelected(const base::FilePath& path);

  // Resolves the pending "chooseSafariFolder" message, if any, with `reply`.
  void ResolveChooseSafariFolder(base::DictValue reply);

  void OnSafariFolderAccessRead(const std::string& callback_id,
                                std::vector<SafariDataStore> stores);

  // Called with where Safari stores its data before a dialog is opened for
  // "chooseSafariFolder". Opens the dialog if it is needed.
  void OnSafariFolderAccessReadBeforeSelection(
      std::vector<SafariDataStore> stores);

  // Called with where Safari stores its data after the user selected a folder
  // in a dialog opened by "chooseSafariFolder", or with nullopt if the user
  // selected another folder than the one which the dialog was opened for.
  void OnSafariFolderAccessReadAfterSelection(
      std::optional<std::vector<SafariDataStore>> stores);

  // Returns the path of ~/Library.
  base::FilePath GetSafariLibraryDir() const;
#endif  // BUILDFLAG(IS_MAC)

  // importer::ImporterProgressObserver:
  void ImportStarted() override;
  void ImportItemStarted(user_data_importer::ImportItem item) override;
  void ImportItemEnded(user_data_importer::ImportItem item) override;
  void ImportEnded() override;

  // ui::SelectFileDialog::Listener:
  void FileSelected(const ui::SelectedFileInfo& file, int index) override;
  void FileSelectionCanceled() override;

  std::unique_ptr<ImporterList> importer_list_;

  // If non-null it means importing is in progress. ImporterHost takes care
  // of deleting itself when import is complete.
  raw_ptr<ExternalProcessImporterHost> importer_host_;  // weak

  bool import_did_succeed_{false};
  bool importer_list_loaded_{false};

  scoped_refptr<ui::SelectFileDialog> select_file_dialog_;
  FileDialogPurpose file_dialog_purpose_ = FileDialogPurpose::kBookmarksFile;

#if BUILDFLAG(IS_MAC)
  SafariExportImporterFactory safari_export_importer_factory_for_testing_;

  SafariExportState safari_export_state_ = SafariExportState::kNone;

  // The callback id of the pending "chooseSafariExportFile" message, if any.
  std::optional<std::string> choose_safari_export_file_callback_id_;

  // The callback id of the pending "importSafariExport" message, if any.
  std::optional<std::string> import_safari_export_callback_id_;

  // The file exported by Safari which was selected. Only ever set to a file
  // which the user selected in `select_file_dialog_`.
  base::FilePath safari_export_path_;

  // Imports `safari_export_path_`. Null unless a file was selected.
  std::unique_ptr<SafariExportImporter> safari_export_importer_;

  std::optional<base::FilePath> safari_library_dir_for_testing_;

  // The callback id of the pending "chooseSafariFolder" message, if any, and
  // the folder which it is about.
  std::optional<std::string> choose_safari_folder_callback_id_;
  SafariProtectedFolder choose_safari_folder_ = SafariProtectedFolder::kSafari;
#endif  // BUILDFLAG(IS_MAC)

#if BUILDFLAG(IS_MAC)
  // For the checks made on behalf of the pending "chooseSafariFolder" message.
  // Invalidated along with `choose_safari_folder_callback_id_` when the page
  // goes away, so that they don't reply to a message from the next page.
  base::WeakPtrFactory<ImportDataHandler> choose_safari_folder_weak_factory_{
      this};
#endif  // BUILDFLAG(IS_MAC)
  base::WeakPtrFactory<ImportDataHandler> weak_ptr_factory_{this};
};

}  // namespace settings

#endif  // CHROME_BROWSER_UI_WEBUI_SETTINGS_IMPORT_DATA_HANDLER_H_
