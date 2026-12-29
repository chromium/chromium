// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/settings/import_data_handler.h"

#include <stddef.h>

#include <string>
#include <utility>

#include "base/check.h"
#include "base/check_op.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/logging.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "base/threading/thread_restrictions.h"
#include "base/values.h"
#include "build/build_config.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/importer/external_process_importer_host.h"
#include "chrome/browser/importer/importer_list.h"
#include "chrome/browser/importer/importer_uma.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_window.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/global_browser_collection.h"
#include "chrome/browser/ui/select_file_policy/chrome_select_file_policy.h"
#include "chrome/common/pref_names.h"
#include "content/public/browser/browser_thread.h"
#include "content/public/browser/web_ui.h"
#include "ui/shell_dialogs/selected_file_info.h"

#if BUILDFLAG(IS_MAC)
#include <algorithm>
#include <optional>
#include <string_view>
#include <vector>

#include "base/apple/foundation_util.h"
#include "base/feature_list.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/location.h"
#include "base/notreached.h"
#include "base/numerics/safe_conversions.h"
#include "base/path_service.h"
#include "base/task/task_traits.h"
#include "base/task/thread_pool.h"
#include "chrome/browser/ui/webui/settings/safari_export_importer.h"
#include "chrome/common/chrome_features.h"
#include "chrome/common/chrome_paths.h"
#include "chrome/common/importer/safari_importer_utils.h"
#include "components/user_data_importer/common/importer_type.h"
#include "components/user_data_importer/utility/safari_data_importer.h"
#include "content/public/browser/web_contents.h"
#endif  // BUILDFLAG(IS_MAC)

using content::BrowserThread;

namespace settings {

namespace {
const char kImportStatusInProgress[] = "inProgress";
const char kImportStatusSucceeded[] = "succeeded";
const char kImportStatusFailed[] = "failed";

#if BUILDFLAG(IS_MAC)
// The values of "status" in the reply to the "chooseSafariExportFile" message.
constexpr char kSafariExportStatusPrepared[] = "prepared";
constexpr char kSafariExportStatusFailed[] = "failed";
constexpr char kSafariExportStatusCanceled[] = "canceled";

// The keys of the data types in the messages about a file exported by Safari.
constexpr char kSafariExportBookmarks[] = "bookmarks";
constexpr char kSafariExportReadingList[] = "readingList";
constexpr char kSafariExportHistory[] = "history";
constexpr char kSafariExportPasswords[] = "passwords";
constexpr char kSafariExportPaymentCards[] = "paymentCards";

// Whether user data can be imported from a file exported by Safari.
bool IsSafariExportImportEnabled() {
  if (!base::FeatureList::IsEnabled(features::kSafariMigrationAssistant)) {
    return false;
  }
  switch (features::kSafariMigrationAssistantArm.Get()) {
    case features::SafariMigrationAssistantArm::kZipOnly:
      return true;
  }
  NOTREACHED();
}

base::DictValue SafariExportStatusToValue(const char* status) {
  return base::DictValue().Set("status", status);
}

base::DictValue PreparedTypeToValue(
    const SafariExportImporter::PreparedType& prepared_type) {
  return base::DictValue()
      .Set("count", base::saturated_cast<int>(prepared_type.count))
      .Set("blockedByPolicy", prepared_type.blocked_by_policy);
}

base::DictValue PreparedDataToValue(
    const SafariExportImporter::PreparedData& prepared_data) {
  return SafariExportStatusToValue(kSafariExportStatusPrepared)
      .Set(kSafariExportBookmarks, PreparedTypeToValue(prepared_data.bookmarks))
      .Set(kSafariExportReadingList,
           PreparedTypeToValue(prepared_data.reading_list))
      .Set(kSafariExportHistory, PreparedTypeToValue(prepared_data.history))
      .Set(kSafariExportPasswords,
           PreparedTypeToValue(prepared_data.passwords)
               .Set("conflicts", base::saturated_cast<int>(
                                     prepared_data.password_conflicts)))
      .Set(kSafariExportPaymentCards,
           PreparedTypeToValue(prepared_data.payment_cards));
}

// The values of "status" in the reply to the "chooseSafariFolder" message,
// along with `kSafariExportStatusCanceled`.
constexpr char kSafariFolderStatusSelected[] = "selected";
constexpr char kSafariFolderStatusNotNeeded[] = "notNeeded";
constexpr char kSafariFolderStatusWrongFolder[] = "wrongFolder";

// Whether Chrome can ask the user for access to the folders where Safari
// stores its data.
bool IsSafariFolderAccessEnabled() {
  return base::FeatureList::IsEnabled(features::kSafariMigrationAssistant) &&
         features::kSafariMigrationAssistantFolderPickersForTesting.Get();
}

// The folders where Safari stores its data, in the order in which they are
// reported to the page. `kContainer` comes before `kTabs`, which is a part of
// it, so that a page which asks for access in this order doesn't have to ask
// for `kTabs` once the user has given access to `kContainer`.
constexpr SafariProtectedFolder kSafariProtectedFolders[] = {
    SafariProtectedFolder::kSafari,
    SafariProtectedFolder::kContainer,
    SafariProtectedFolder::kTabs,
    SafariProtectedFolder::kCookies,
};

const char* SafariProtectedFolderToString(SafariProtectedFolder folder) {
  switch (folder) {
    case SafariProtectedFolder::kSafari:
      return "safari";
    case SafariProtectedFolder::kContainer:
      return "container";
    case SafariProtectedFolder::kTabs:
      return "tabs";
    case SafariProtectedFolder::kCookies:
      return "cookies";
  }
  NOTREACHED();
}

std::optional<SafariProtectedFolder> SafariProtectedFolderFromString(
    std::string_view name) {
  for (SafariProtectedFolder folder : kSafariProtectedFolders) {
    if (name == SafariProtectedFolderToString(folder)) {
      return folder;
    }
  }
  return std::nullopt;
}

const char* SafariDataTypeToString(SafariDataType data_type) {
  switch (data_type) {
    case SafariDataType::kBookmarksAndReadingList:
      return "bookmarksAndReadingList";
    case SafariDataType::kHistory:
      return "history";
    case SafariDataType::kOpenTabs:
      return "openTabs";
    case SafariDataType::kCloudTabs:
      return "cloudTabs";
    case SafariDataType::kCookies:
      return "cookies";
  }
  NOTREACHED();
}

const char* SafariStoreStateToString(SafariStoreState state) {
  switch (state) {
    case SafariStoreState::kReadable:
      return "readable";
    case SafariStoreState::kBlocked:
      return "blocked";
    case SafariStoreState::kMissing:
      return "missing";
  }
  NOTREACHED();
}

// Returns the folders which hold `stores`, with the data stored in each.
base::ListValue SafariDataStoresToValue(
    const base::FilePath& library_dir,
    const std::vector<SafariDataStore>& stores) {
  base::ListValue folders;
  for (SafariProtectedFolder folder : kSafariProtectedFolders) {
    base::ListValue data_types;
    for (const SafariDataStore& store : stores) {
      if (store.folder == folder) {
        data_types.Append(
            base::DictValue()
                .Set("dataType", SafariDataTypeToString(store.data_type))
                .Set("state", SafariStoreStateToString(store.state)));
      }
    }
    if (data_types.empty()) {
      continue;
    }
    folders.Append(
        base::DictValue()
            .Set("folder", SafariProtectedFolderToString(folder))
            .Set("path", GetSafariProtectedFolderPath(library_dir, folder)
                             .AsUTF8Unsafe())
            .Set("dataTypes", std::move(data_types)));
  }
  return folders;
}

// Returns where Safari stores its data if `selected_path` is the path of
// `folder`, and nullopt otherwise. Must be called where blocking is allowed.
std::optional<std::vector<SafariDataStore>> GetSafariDataStoresIfFolderSelected(
    const base::FilePath& library_dir,
    SafariProtectedFolder folder,
    const base::FilePath& selected_path) {
  const base::FilePath folder_path =
      GetSafariProtectedFolderPath(library_dir, folder);
  if (selected_path.StripTrailingSeparators() !=
      folder_path.StripTrailingSeparators()) {
    // The same folder can be reached through different paths.
    const base::FilePath absolute_selected_path =
        base::MakeAbsoluteFilePath(selected_path);
    if (absolute_selected_path.empty() ||
        absolute_selected_path != base::MakeAbsoluteFilePath(folder_path)) {
      return std::nullopt;
    }
  }
  return GetSafariDataStores(library_dir);
}

base::DictValue ImportedDataToValue(
    const SafariExportImporter::ImportedData& imported_data) {
  return base::DictValue()
      .Set(kSafariExportBookmarks,
           base::saturated_cast<int>(imported_data.bookmarks))
      .Set(kSafariExportReadingList,
           base::saturated_cast<int>(imported_data.reading_list))
      .Set(kSafariExportHistory,
           base::saturated_cast<int>(imported_data.history))
      .Set(kSafariExportPasswords,
           base::saturated_cast<int>(imported_data.passwords))
      .Set(kSafariExportPaymentCards,
           base::saturated_cast<int>(imported_data.payment_cards));
}
#endif  // BUILDFLAG(IS_MAC)

}  // namespace

ImportDataHandler::ImportDataHandler() : importer_host_(nullptr) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M162);
}

ImportDataHandler::~ImportDataHandler() {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M162);

  if (importer_host_) {
    importer_host_->set_observer(nullptr);
  }

  if (select_file_dialog_.get()) {
    select_file_dialog_->ListenerDestroyed();
  }
}

void ImportDataHandler::RegisterMessages() {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M162);

  web_ui()->RegisterMessageCallback(
      "initializeImportDialog",
      base::BindRepeating(&ImportDataHandler::HandleInitializeImportDialog,
                          base::Unretained(this)));
  web_ui()->RegisterMessageCallback(
      "importData", base::BindRepeating(&ImportDataHandler::HandleImportData,
                                        base::Unretained(this)));
  web_ui()->RegisterMessageCallback(
      "importFromBookmarksFile",
      base::BindRepeating(&ImportDataHandler::HandleImportFromBookmarksFile,
                          base::Unretained(this)));

#if BUILDFLAG(IS_MAC)
  // Data is imported into the profile's own storage, which a guest session
  // doesn't keep.
  if (IsSafariExportImportEnabled() &&
      !Profile::FromWebUI(web_ui())->IsGuestSession()) {
    web_ui()->RegisterMessageCallback(
        "chooseSafariExportFile",
        base::BindRepeating(&ImportDataHandler::HandleChooseSafariExportFile,
                            base::Unretained(this)));
    web_ui()->RegisterMessageCallback(
        "importSafariExport",
        base::BindRepeating(&ImportDataHandler::HandleImportSafariExport,
                            base::Unretained(this)));
    web_ui()->RegisterMessageCallback(
        "cancelSafariExport",
        base::BindRepeating(&ImportDataHandler::HandleCancelSafariExport,
                            base::Unretained(this)));
    web_ui()->RegisterMessageCallback(
        "deleteSafariExportFile",
        base::BindRepeating(&ImportDataHandler::HandleDeleteSafariExportFile,
                            base::Unretained(this)));
  }

  if (IsSafariFolderAccessEnabled() &&
      !Profile::FromWebUI(web_ui())->IsGuestSession()) {
    web_ui()->RegisterMessageCallback(
        "getSafariFolderAccess",
        base::BindRepeating(&ImportDataHandler::HandleGetSafariFolderAccess,
                            base::Unretained(this)));
    web_ui()->RegisterMessageCallback(
        "chooseSafariFolder",
        base::BindRepeating(&ImportDataHandler::HandleChooseSafariFolder,
                            base::Unretained(this)));
  }
#endif  // BUILDFLAG(IS_MAC)
}

void ImportDataHandler::OnJavascriptDisallowed() {
  // Cancels outstanding profile list detections.
  importer_list_.reset();

  // When the WebUI is unloading, we ignore all further updates from the host.
  // Because we're no longer listening to the `ImportEnded` callback, we must
  // also clear our pointer, as otherwise this can lead to a use-after-free
  // in the destructor. https://crbug.com/40058962.
  if (importer_host_) {
    importer_host_->set_observer(nullptr);
    importer_host_ = nullptr;
  }

#if BUILDFLAG(IS_MAC)
  // The page can no longer be told about the import of a file exported by
  // Safari, nor about the folder being selected.
  ResetSafariExport();
  choose_safari_folder_callback_id_.reset();
  choose_safari_folder_weak_factory_.InvalidateWeakPtrs();
#endif  // BUILDFLAG(IS_MAC)
}

#if BUILDFLAG(IS_MAC)
void ImportDataHandler::SetSafariExportImporterFactoryForTesting(
    SafariExportImporterFactory factory) {
  safari_export_importer_factory_for_testing_ = std::move(factory);
}

void ImportDataHandler::SetSafariLibraryDirForTesting(
    const base::FilePath& library_dir) {
  safari_library_dir_for_testing_ = library_dir;
}
#endif  // BUILDFLAG(IS_MAC)

void ImportDataHandler::StartImport(
    const user_data_importer::SourceProfile& source_profile,
    uint16_t imported_items) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M162);

  if (!imported_items) {
    return;
  }

  // If another import is already ongoing, let it finish silently.
  if (importer_host_) {
    importer_host_->set_observer(nullptr);
  }

  FireWebUIListener("import-data-status-changed",
                    base::Value(kImportStatusInProgress));
  import_did_succeed_ = false;

  importer_host_ = new ExternalProcessImporterHost();
  importer_host_->set_observer(this);
  Profile* profile = Profile::FromWebUI(web_ui());
  importer_host_->StartImportSettings(source_profile, profile, imported_items,
                                      new ProfileWriter(profile));

  importer::LogImporterUseToMetrics("ImportDataHandler",
                                    source_profile.importer_type);
}

void ImportDataHandler::HandleImportData(const base::ListValue& args) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M162);
  const auto& list = args;
  CHECK_GE(list.size(), 2u);

  int browser_index = list[0].GetInt();

  const base::Value& types = list[1];
  CHECK(types.is_dict());

  if (!importer_list_loaded_ || browser_index < 0 ||
      browser_index >= static_cast<int>(importer_list_->count())) {
    // Prevent out-of-bounds access.
    return;
  }

  const base::DictValue& type_dict = types.GetDict();
  uint16_t selected_items = user_data_importer::NONE;
  if (*type_dict.FindBool(prefs::kImportDialogAutofillFormData)) {
    selected_items |= user_data_importer::AUTOFILL_FORM_DATA;
  }
  if (*type_dict.FindBool(prefs::kImportDialogBookmarks)) {
    selected_items |= user_data_importer::FAVORITES;
  }
  if (*type_dict.FindBool(prefs::kImportDialogHistory)) {
    selected_items |= user_data_importer::HISTORY;
  }
  if (*type_dict.FindBool(prefs::kImportDialogSavedPasswords)) {
    selected_items |= user_data_importer::PASSWORDS;
  }
  if (*type_dict.FindBool(prefs::kImportDialogSearchEngine)) {
    selected_items |= user_data_importer::SEARCH_ENGINES;
  }

  const user_data_importer::SourceProfile& source_profile =
      importer_list_->GetSourceProfileAt(browser_index);
  uint16_t supported_items = source_profile.services_supported;

  uint16_t imported_items = (selected_items & supported_items);
  if (imported_items) {
    StartImport(source_profile, imported_items);
  } else {
    LOG(WARNING) << "There were no settings to import from '"
                 << source_profile.importer_name << "'.";
  }
}

void ImportDataHandler::HandleInitializeImportDialog(
    const base::ListValue& args) {
  AllowJavascript();

  CHECK_EQ(1U, args.size());
  const std::string& callback_id = args[0].GetString();

  importer_list_ = std::make_unique<ImporterList>();
  importer_list_->DetectSourceProfiles(
      g_browser_process->GetApplicationLocale(),
      true,  // include_interactive_profiles
      base::BindOnce(&ImportDataHandler::SendBrowserProfileData,
                     base::Unretained(this), callback_id));
}

void ImportDataHandler::HandleImportFromBookmarksFile(
    const base::ListValue& args) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M162);

  if (select_file_dialog_) {
    return;
  }

  CHECK(args.empty(), base::NotFatalUntil::M162);
  file_dialog_purpose_ = FileDialogPurpose::kBookmarksFile;
  select_file_dialog_ = ui::SelectFileDialog::Create(
      this,
      std::make_unique<ChromeSelectFilePolicy>(web_ui()->GetWebContents()));

  ui::SelectFileDialog::FileTypeInfo file_type_info;
  file_type_info.extensions.resize(1);
  file_type_info.extensions[0].push_back(FILE_PATH_LITERAL("html"));

  BrowserWindowInterface* browser =
      GlobalBrowserCollection::GetInstance()->FindBrowserWithTab(
          web_ui()->GetWebContents());

  select_file_dialog_->SelectFile(
      ui::SelectFileDialog::SELECT_OPEN_FILE, std::u16string(),
      base::FilePath(), &file_type_info, 0, base::FilePath::StringType(),
      browser->GetWindow()->GetNativeWindow(), nullptr);
}

void ImportDataHandler::SendBrowserProfileData(const std::string& callback_id) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M162);
  importer_list_loaded_ = true;

  base::ListValue browser_profiles;
  for (size_t i = 0; i < importer_list_->count(); ++i) {
    const user_data_importer::SourceProfile& source_profile =
        importer_list_->GetSourceProfileAt(i);
    uint16_t browser_services = source_profile.services_supported;

    base::DictValue browser_profile;
    browser_profile.Set("name", source_profile.importer_name);
    browser_profile.Set("index", static_cast<int>(i));
    browser_profile.Set("profileName", source_profile.profile);
    browser_profile.Set("history",
                        (browser_services & user_data_importer::HISTORY) != 0);
    browser_profile.Set(
        "favorites", (browser_services & user_data_importer::FAVORITES) != 0);
    browser_profile.Set(
        "passwords", (browser_services & user_data_importer::PASSWORDS) != 0);
    browser_profile.Set(
        "search", (browser_services & user_data_importer::SEARCH_ENGINES) != 0);
    browser_profile.Set(
        "autofillFormData",
        (browser_services & user_data_importer::AUTOFILL_FORM_DATA) != 0);

    browser_profiles.Append(std::move(browser_profile));
  }

  ResolveJavascriptCallback(base::Value(callback_id), browser_profiles);
}

void ImportDataHandler::ImportStarted() {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M162);
}

void ImportDataHandler::ImportItemStarted(user_data_importer::ImportItem item) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M162);

  // TODO(csilv): show progress detail in the web view.
}

void ImportDataHandler::ImportItemEnded(user_data_importer::ImportItem item) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M162);

  // TODO(csilv): show progress detail in the web view.
  import_did_succeed_ = true;
}

void ImportDataHandler::ImportEnded() {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M162);

  importer_host_->set_observer(nullptr);
  importer_host_ = nullptr;

  FireWebUIListener("import-data-status-changed",
                    base::Value(import_did_succeed_ ? kImportStatusSucceeded
                                                    : kImportStatusFailed));
}

void ImportDataHandler::FileSelected(const ui::SelectedFileInfo& file,
                                     int /*index*/) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M162);

  select_file_dialog_ = nullptr;

#if BUILDFLAG(IS_MAC)
  if (file_dialog_purpose_ == FileDialogPurpose::kSafariExport) {
    // The selection is ignored if the import was abandoned while the dialog
    // was open.
    if (choose_safari_export_file_callback_id_) {
      PrepareSafariExport(file.path());
    }
    return;
  }
  if (file_dialog_purpose_ == FileDialogPurpose::kSafariFolder) {
    OnSafariFolderSelected(file.path());
    return;
  }
#endif  // BUILDFLAG(IS_MAC)

  user_data_importer::SourceProfile source_profile;
  source_profile.importer_type = user_data_importer::TYPE_BOOKMARKS_FILE;
  source_profile.source_path = file.path();

  StartImport(source_profile, user_data_importer::FAVORITES);
}

void ImportDataHandler::FileSelectionCanceled() {
  select_file_dialog_ = nullptr;

#if BUILDFLAG(IS_MAC)
  if (file_dialog_purpose_ == FileDialogPurpose::kSafariExport) {
    ResetSafariExport();
  } else if (file_dialog_purpose_ == FileDialogPurpose::kSafariFolder) {
    ResolveChooseSafariFolder(
        SafariExportStatusToValue(kSafariExportStatusCanceled));
  }
#endif  // BUILDFLAG(IS_MAC)
}

#if BUILDFLAG(IS_MAC)
void ImportDataHandler::HandleChooseSafariExportFile(
    const base::ListValue& args) {
  CHECK_CURRENTLY_ON(BrowserThread::UI);
  CHECK_EQ(1u, args.size());
  const std::string& callback_id = args[0].GetString();
  AllowJavascript();

  if (select_file_dialog_) {
    // A file is already being selected.
    ResolveJavascriptCallback(
        base::Value(callback_id),
        SafariExportStatusToValue(kSafariExportStatusCanceled));
    return;
  }

  // Selecting a file starts a new import, and abandons the previous one.
  ResetSafariExport();
  choose_safari_export_file_callback_id_ = callback_id;

  file_dialog_purpose_ = FileDialogPurpose::kSafariExport;
  select_file_dialog_ = ui::SelectFileDialog::Create(
      this,
      std::make_unique<ChromeSelectFilePolicy>(web_ui()->GetWebContents()));

  ui::SelectFileDialog::FileTypeInfo file_type_info;
  file_type_info.extensions.resize(1);
  file_type_info.extensions[0].push_back(FILE_PATH_LITERAL("zip"));

  // Safari saves the file to the Documents folder unless the user chooses
  // another one. If that folder can't be found, the dialog opens on its
  // default folder.
  base::FilePath documents_dir;
  base::PathService::Get(chrome::DIR_USER_DOCUMENTS, &documents_dir);

  select_file_dialog_->SelectFile(
      ui::SelectFileDialog::SELECT_OPEN_FILE, std::u16string(), documents_dir,
      &file_type_info, 0, base::FilePath::StringType(),
      web_ui()->GetWebContents()->GetTopLevelNativeWindow(), nullptr);
}

void ImportDataHandler::HandleImportSafariExport(const base::ListValue& args) {
  CHECK_CURRENTLY_ON(BrowserThread::UI);
  CHECK_EQ(2u, args.size());
  const std::string& callback_id = args[0].GetString();
  const base::DictValue& types = args[1].GetDict();
  AllowJavascript();

  if (safari_export_state_ != SafariExportState::kPrepared) {
    RejectJavascriptCallback(base::Value(callback_id), base::Value());
    return;
  }
  safari_export_state_ = SafariExportState::kImporting;
  import_safari_export_callback_id_ = callback_id;

  // A data type which is missing from `types` is not imported.
  safari_export_importer_->Import(
      {
          .bookmarks = types.FindBool(kSafariExportBookmarks).value_or(false),
          .reading_list =
              types.FindBool(kSafariExportReadingList).value_or(false),
          .history = types.FindBool(kSafariExportHistory).value_or(false),
          .passwords = types.FindBool(kSafariExportPasswords).value_or(false),
          .payment_cards =
              types.FindBool(kSafariExportPaymentCards).value_or(false),
      },
      // `safari_export_importer_` is owned by `this`.
      base::BindOnce(&ImportDataHandler::OnSafariExportImported,
                     base::Unretained(this)));

  importer::LogImporterUseToMetrics("ImportDataHandler",
                                    user_data_importer::TYPE_SAFARI);
}

void ImportDataHandler::HandleCancelSafariExport(const base::ListValue& args) {
  CHECK_CURRENTLY_ON(BrowserThread::UI);
  ResetSafariExport();
}

void ImportDataHandler::HandleDeleteSafariExportFile(
    const base::ListValue& args) {
  CHECK_CURRENTLY_ON(BrowserThread::UI);
  CHECK_EQ(1u, args.size());
  const std::string& callback_id = args[0].GetString();
  AllowJavascript();

  // Only the file whose data was imported is deleted.
  if (safari_export_state_ != SafariExportState::kImported) {
    ResolveJavascriptCallback(base::Value(callback_id), base::Value(false));
    return;
  }

  base::FilePath path = safari_export_path_;
  ResetSafariExport();
  base::ThreadPool::PostTaskAndReplyWithResult(
      FROM_HERE, {base::MayBlock(), base::TaskPriority::USER_VISIBLE},
      base::BindOnce(&base::DeleteFile, std::move(path)),
      base::BindOnce(&ImportDataHandler::OnSafariExportFileDeleted,
                     weak_ptr_factory_.GetWeakPtr(), callback_id));
}

void ImportDataHandler::PrepareSafariExport(const base::FilePath& path) {
  CHECK(choose_safari_export_file_callback_id_);
  CHECK_EQ(safari_export_state_, SafariExportState::kNone);

  // Import into the profile's own storage, even from an Incognito window.
  Profile* profile = Profile::FromWebUI(web_ui())->GetOriginalProfile();
  safari_export_importer_ =
      safari_export_importer_factory_for_testing_
          ? safari_export_importer_factory_for_testing_.Run(profile)
          : std::make_unique<SafariExportImporter>(profile);
  safari_export_path_ = path;
  safari_export_state_ = SafariExportState::kPreparing;

  // `safari_export_importer_` is owned by `this`.
  safari_export_importer_->Prepare(
      path, base::BindOnce(&ImportDataHandler::OnSafariExportPrepared,
                           base::Unretained(this)));
}

void ImportDataHandler::OnSafariExportPrepared(
    std::optional<SafariExportImporter::PreparedData> prepared_data) {
  CHECK_EQ(safari_export_state_, SafariExportState::kPreparing);
  const std::string callback_id =
      *std::exchange(choose_safari_export_file_callback_id_, std::nullopt);

  if (!prepared_data) {
    ResolveJavascriptCallback(
        base::Value(callback_id),
        SafariExportStatusToValue(kSafariExportStatusFailed));
    ResetSafariExport();
    return;
  }

  safari_export_state_ = SafariExportState::kPrepared;
  ResolveJavascriptCallback(base::Value(callback_id),
                            PreparedDataToValue(*prepared_data));
}

void ImportDataHandler::OnSafariExportImported(
    const SafariExportImporter::ImportedData& imported_data) {
  CHECK_EQ(safari_export_state_, SafariExportState::kImporting);
  const std::string callback_id =
      *std::exchange(import_safari_export_callback_id_, std::nullopt);

  safari_export_state_ = SafariExportState::kImported;
  ResolveJavascriptCallback(base::Value(callback_id),
                            ImportedDataToValue(imported_data));
}

void ImportDataHandler::OnSafariExportFileDeleted(
    const std::string& callback_id,
    bool deleted) {
  if (IsJavascriptAllowed()) {
    ResolveJavascriptCallback(base::Value(callback_id), base::Value(deleted));
  }
}

void ImportDataHandler::ResetSafariExport() {
  if (safari_export_importer_) {
    safari_export_importer_->Cancel();
    safari_export_importer_.reset();
  }
  safari_export_path_.clear();
  safari_export_state_ = SafariExportState::kNone;

  // Tell the page that the file it was waiting for won't be read.
  if (choose_safari_export_file_callback_id_) {
    const std::string callback_id =
        *std::exchange(choose_safari_export_file_callback_id_, std::nullopt);
    if (IsJavascriptAllowed()) {
      ResolveJavascriptCallback(
          base::Value(callback_id),
          SafariExportStatusToValue(kSafariExportStatusCanceled));
    }
  }

  // Tell the page that the import it was waiting for won't complete.
  if (import_safari_export_callback_id_) {
    const std::string callback_id =
        *std::exchange(import_safari_export_callback_id_, std::nullopt);
    if (IsJavascriptAllowed()) {
      RejectJavascriptCallback(base::Value(callback_id), base::Value());
    }
  }
}
void ImportDataHandler::HandleGetSafariFolderAccess(
    const base::ListValue& args) {
  CHECK_CURRENTLY_ON(BrowserThread::UI);
  CHECK_EQ(1u, args.size());
  const std::string& callback_id = args[0].GetString();
  AllowJavascript();

  base::ThreadPool::PostTaskAndReplyWithResult(
      FROM_HERE, {base::MayBlock(), base::TaskPriority::USER_VISIBLE},
      base::BindOnce(&GetSafariDataStores, GetSafariLibraryDir()),
      base::BindOnce(&ImportDataHandler::OnSafariFolderAccessRead,
                     weak_ptr_factory_.GetWeakPtr(), callback_id));
}

void ImportDataHandler::HandleChooseSafariFolder(const base::ListValue& args) {
  CHECK_CURRENTLY_ON(BrowserThread::UI);
  CHECK_EQ(2u, args.size());
  const std::string& callback_id = args[0].GetString();
  const std::optional<SafariProtectedFolder> folder =
      SafariProtectedFolderFromString(args[1].GetString());
  AllowJavascript();

  if (!folder) {
    RejectJavascriptCallback(base::Value(callback_id), base::Value());
    return;
  }

  if (select_file_dialog_ || choose_safari_folder_callback_id_) {
    // A file or folder is already being selected, or what can be read before
    // or after the previous selection is still being checked. That check
    // replies to `choose_safari_folder_callback_id_`, which must not be
    // replaced.
    ResolveJavascriptCallback(
        base::Value(callback_id),
        SafariExportStatusToValue(kSafariExportStatusCanceled));
    return;
  }

  choose_safari_folder_callback_id_ = callback_id;
  choose_safari_folder_ = *folder;

  base::ThreadPool::PostTaskAndReplyWithResult(
      FROM_HERE, {base::MayBlock(), base::TaskPriority::USER_VISIBLE},
      base::BindOnce(&GetSafariDataStores, GetSafariLibraryDir()),
      base::BindOnce(
          &ImportDataHandler::OnSafariFolderAccessReadBeforeSelection,
          choose_safari_folder_weak_factory_.GetWeakPtr()));
}

void ImportDataHandler::OnSafariFolderAccessReadBeforeSelection(
    std::vector<SafariDataStore> stores) {
  CHECK(choose_safari_folder_callback_id_);

  const bool is_blocked =
      std::ranges::any_of(stores, [this](const SafariDataStore& store) {
        return store.folder == choose_safari_folder_ &&
               store.state == SafariStoreState::kBlocked;
      });
  if (!is_blocked) {
    ResolveChooseSafariFolder(
        SafariExportStatusToValue(kSafariFolderStatusNotNeeded)
            .Set("folders",
                 SafariDataStoresToValue(GetSafariLibraryDir(), stores)));
    return;
  }

  if (select_file_dialog_) {
    // Another dialog was opened in the meantime.
    ResolveChooseSafariFolder(
        SafariExportStatusToValue(kSafariExportStatusCanceled));
    return;
  }

  file_dialog_purpose_ = FileDialogPurpose::kSafariFolder;
  select_file_dialog_ = ui::SelectFileDialog::Create(
      this,
      std::make_unique<ChromeSelectFilePolicy>(web_ui()->GetWebContents()));

  // Open the dialog on the folder, so that the user only has to confirm.
  select_file_dialog_->SelectFile(
      ui::SelectFileDialog::SELECT_FOLDER, std::u16string(),
      GetSafariProtectedFolderPath(GetSafariLibraryDir(),
                                   choose_safari_folder_),
      /*file_types=*/nullptr, 0, base::FilePath::StringType(),
      web_ui()->GetWebContents()->GetTopLevelNativeWindow(), nullptr);
}

void ImportDataHandler::OnSafariFolderSelected(const base::FilePath& path) {
  if (!choose_safari_folder_callback_id_) {
    // The page can no longer be told about the selection.
    return;
  }

  base::ThreadPool::PostTaskAndReplyWithResult(
      FROM_HERE, {base::MayBlock(), base::TaskPriority::USER_VISIBLE},
      base::BindOnce(&GetSafariDataStoresIfFolderSelected,
                     GetSafariLibraryDir(), choose_safari_folder_, path),
      base::BindOnce(&ImportDataHandler::OnSafariFolderAccessReadAfterSelection,
                     choose_safari_folder_weak_factory_.GetWeakPtr()));
}

void ImportDataHandler::ResolveChooseSafariFolder(base::DictValue reply) {
  if (!choose_safari_folder_callback_id_) {
    return;
  }
  const std::string callback_id =
      *std::exchange(choose_safari_folder_callback_id_, std::nullopt);
  if (IsJavascriptAllowed()) {
    ResolveJavascriptCallback(base::Value(callback_id), reply);
  }
}

void ImportDataHandler::OnSafariFolderAccessRead(
    const std::string& callback_id,
    std::vector<SafariDataStore> stores) {
  if (IsJavascriptAllowed()) {
    ResolveJavascriptCallback(
        base::Value(callback_id),
        SafariDataStoresToValue(GetSafariLibraryDir(), stores));
  }
}

void ImportDataHandler::OnSafariFolderAccessReadAfterSelection(
    std::optional<std::vector<SafariDataStore>> stores) {
  if (!stores) {
    ResolveChooseSafariFolder(
        SafariExportStatusToValue(kSafariFolderStatusWrongFolder));
    return;
  }
  ResolveChooseSafariFolder(
      SafariExportStatusToValue(kSafariFolderStatusSelected)
          .Set("folders",
               SafariDataStoresToValue(GetSafariLibraryDir(), *stores)));
}

base::FilePath ImportDataHandler::GetSafariLibraryDir() const {
  return safari_library_dir_for_testing_.value_or(
      base::apple::GetUserLibraryPath());
}
#endif  // BUILDFLAG(IS_MAC)

}  // namespace settings
