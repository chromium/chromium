// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/devtools/devtools_file_helper.h"

#include <algorithm>
#include <set>
#include <string_view>
#include <vector>

#include "base/base64.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/json/string_escape.h"
#include "base/json/values_util.h"
#include "base/no_destructor.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversion_utils.h"
#include "base/strings/utf_string_conversions.h"
#include "base/task/bind_post_task.h"
#include "base/task/sequenced_task_runner.h"
#include "base/task/thread_pool.h"
#include "build/build_config.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/devtools/devtools_file_watcher.h"
#include "chrome/browser/download/download_prefs.h"
#include "chrome/browser/file_system_access/chrome_file_system_access_permission_context.h"  // nogncheck
#include "chrome/browser/file_system_access/file_system_access_permission_context_factory.h"  // nogncheck
#include "chrome/browser/profiles/profile.h"
#include "chrome/common/pref_names.h"
#include "chrome/grit/generated_resources.h"
#include "components/prefs/pref_service.h"
#include "components/prefs/scoped_user_pref_update.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/browser_task_traits.h"
#include "content/public/browser/browser_thread.h"
#include "content/public/browser/child_process_security_policy.h"
#include "content/public/browser/download_manager.h"
#include "content/public/common/content_client.h"
#include "crypto/obsolete/md5.h"
#include "net/base/filename_util.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/shell_dialogs/selected_file_info.h"
#include "url/gurl.h"
#include "url/origin.h"

#if BUILDFLAG(IS_ANDROID)
#include "base/files/file_android.h"
#endif

using content::BrowserThread;
using std::set;

namespace devtools {
std::string Md5OfUrlAsHexForDevTools(std::string_view url) {
  return base::HexEncodeLower(crypto::obsolete::Md5::Hash(url));
}
}  // namespace devtools

namespace {

static const char kAutomaticFileSystemType[] = "automatic";
static const char kDefaultFileSystemType[] = "";

static const char kIllegalPath[] = "<illegal path>";
static const char kIllegalType[] = "<illegal type>";
static const char kPermissionDenied[] = "<permission denied>";
static const char kSelectionCancelled[] = "<selection cancelled>";

void RejectDisallowedAutomaticFileSystem(
    const std::string& file_system_path,
    const base::Uuid& file_system_uuid,
    DevToolsFileHelper::ConnectCallback connect_callback) {
  DVLOG(1) << "Rejected automatic file system "
           << base::GetQuotedJSONString(file_system_path) << " with UUID "
           << file_system_uuid << " (session is not allowed to connect).";
  std::move(connect_callback).Run(false);
}

base::FilePath& GetLastSavePath() {
  static base::NoDestructor<base::FilePath> last_save_path;
  return *last_save_path;
}

void WriteToFile(const base::FilePath& path,
                 const std::string& content,
                 bool is_base64) {
  CHECK(!path.empty(), base::NotFatalUntil::M161);

  std::optional<std::vector<uint8_t>> decoded_content;
  if (is_base64) {
    decoded_content = base::Base64Decode(content);
    if (!decoded_content) {
      LOG(ERROR) << "Invalid base64. Not writing " << path;
      return;
    }
  }
  base::span<const uint8_t> content_span =
      decoded_content ? *decoded_content : base::as_byte_span(content);

  base::File file(path,
                  base::File::FLAG_CREATE_ALWAYS | base::File::FLAG_WRITE);
  if (!file.IsValid()) {
    LOG(ERROR) << "Failed to open file: " << path.value();
    return;
  }
  if (!file.WriteAndCheck(0, content_span)) {
    LOG(ERROR) << "Failed to write: " << path.value();
    return;
  }
}

void AppendToFile(const base::FilePath& path, const std::string& content) {
  CHECK(!path.empty(), base::NotFatalUntil::M161);

#if BUILDFLAG(IS_ANDROID)
  // Save() has already created the document, so no create-if-absent is
  // needed, and providers cannot honor OPEN_ALWAYS by name.
  base::File file = path.IsContentUri()
                        ? base::OpenAndroidDocument(
                              path, base::AndroidDocumentAccessMode::kAppend)
                        : base::File(path, base::File::FLAG_OPEN_ALWAYS |
                                               base::File::FLAG_APPEND);
#else
  base::File file(path, base::File::FLAG_OPEN_ALWAYS | base::File::FLAG_APPEND);
#endif
  if (!file.IsValid()) {
    LOG(ERROR) << "Failed to open file: " << path.value();
    return;
  }
  if (!file.WriteAtCurrentPosAndCheck(base::as_byte_span(content))) {
    LOG(ERROR) << "Failed to append: " << path.value();
    return;
  }
}

constexpr bool IsBidiControlCharacter(base_icu::UChar32 code_point) {
  return code_point == 0x061C ||
         (code_point >= 0x200E && code_point <= 0x200F) ||
         (code_point >= 0x202A && code_point <= 0x202E) ||
         (code_point >= 0x2066 && code_point <= 0x2069);
}

constexpr bool IsDisallowedUnicodeFormatOrSeparator(
    base_icu::UChar32 code_point) {
  // Reject zero-width space, line/paragraph separators, word joiner, and
  // BOM/ZWNBSP, while preserving U+200C (ZWNJ) and U+200D (ZWJ) for valid
  // orthography and emoji sequences.
  return code_point == 0x200B || code_point == 0x2028 || code_point == 0x2029 ||
         code_point == 0x2060 || code_point == 0xFEFF;
}

bool IsValidLocalAbsoluteDirectoryPath(std::string_view file_system_path) {
  if (file_system_path.empty()) {
    return false;
  }
  for (size_t index = 0; index < file_system_path.size(); ++index) {
    base_icu::UChar32 code_point = 0;
    if (!base::ReadUnicodeCharacter(file_system_path, &index, &code_point) ||
        base::IsUnicodeControl(code_point) ||
        IsBidiControlCharacter(code_point) ||
        IsDisallowedUnicodeFormatOrSeparator(code_point)) {
      return false;
    }
  }

  std::u16string trimmed;
  if (base::TrimWhitespace(base::UTF8ToUTF16(file_system_path), base::TRIM_ALL,
                           &trimmed) != base::TRIM_NONE ||
      trimmed.empty()) {
    return false;
  }

  base::FilePath path = base::FilePath::FromUTF8Unsafe(file_system_path);
  if (!path.IsAbsolute() || path.IsNetwork() || path.ReferencesParent() ||
      path.StripTrailingSeparators() == path.DirName()) {
    return false;
  }

  const std::vector<base::FilePath::StringType> components =
      path.GetComponents();
  if (std::ranges::contains(
          components,
          base::FilePath::StringViewType(base::FilePath::kCurrentDirectory))) {
    return false;
  }
#if BUILDFLAG(IS_WIN)
  if (file_system_path.find(':', 2) != std::string_view::npos ||
      std::ranges::any_of(
          components, [](const base::FilePath::StringType& component) {
            return !component.empty() &&
                   (component.back() == FILE_PATH_LITERAL('.') ||
                    component.back() == FILE_PATH_LITERAL(' '));
          })) {
    return false;
  }
#endif
  return true;
}

}  // namespace

DevToolsFileHelper::FileSystem::FileSystem() = default;

DevToolsFileHelper::FileSystem::~FileSystem() = default;

DevToolsFileHelper::FileSystem::FileSystem(const FileSystem& other) = default;

DevToolsFileHelper::FileSystem::FileSystem(const std::string& type,
                                           const std::string& file_system_name,
                                           const std::string& root_url,
                                           const std::string& file_system_path)
    : type(type),
      file_system_name(file_system_name),
      root_url(root_url),
      file_system_path(file_system_path) {}

DevToolsFileHelper::Storage::~Storage() = default;

DevToolsFileHelper::DevToolsFileHelper(Profile* profile,
                                       Delegate* delegate,
                                       Storage* storage)
    : profile_(profile),
      delegate_(delegate),
      storage_(storage),
      file_task_runner_(
          base::ThreadPool::CreateSequencedTaskRunner({base::MayBlock()})) {
  pref_change_registrar_.Init(profile_->GetPrefs());
}

DevToolsFileHelper::~DevToolsFileHelper() = default;

void DevToolsFileHelper::Save(const std::string& url,
                              const std::string& content,
                              bool save_as,
                              bool is_base64,
                              SelectFileCallback select_file_callback,
                              SaveCallback save_callback,
                              CanceledCallback canceled_callback) {
  if (user_mediated_saves_only_) {
    save_as = true;
  }
  auto it = saved_files_.find(url);
  if (it != saved_files_.end() && !save_as) {
    SaveToFileSelected(url, content, is_base64,
                       /*expected_user_mediated_saves_only=*/false,
                       std::move(save_callback), base::DoNothing(),
                       ui::SelectedFileInfo(it->second));
    return;
  }

  base::FilePath initial_path;
  if (!user_mediated_saves_only_) {
    const base::DictValue& file_map =
        profile_->GetPrefs()->GetDict(prefs::kDevToolsEditedFiles);
    if (const base::Value* path_value =
            file_map.Find(devtools::Md5OfUrlAsHexForDevTools(url))) {
      std::optional<base::FilePath> path = base::ValueToFilePath(*path_value);
      if (path) {
        initial_path = std::move(*path);
      }
    }
  }

  if (initial_path.empty()) {
    // SECURITY: |url| is page-controlled and may be either a valid URL or a
    // raw filename (e.g. "Trace-20261019T154233.json.gz"). Derive the
    // suggested filename via net::GenerateFileName(), which strips path
    // separators, "..", BiDi control characters and shell-integrated
    // extensions - the same sanitization the download stack applies. This
    // prevents %2F / %5C traversal out of the default Save-As folder and
    // U+202E filename spoofing.
    GURL gurl(url);
    base::FilePath suggested_file_name = net::GenerateFileName(
        gurl, /*content_disposition=*/std::string(),
        /*referrer_charset=*/std::string(),
        /*suggested_name=*/gurl.is_valid() ? std::string() : url,
        /*mime_type=*/std::string(), /*default_name=*/"download");

    if (!GetLastSavePath().empty()) {
      initial_path = GetLastSavePath().DirName().Append(suggested_file_name);
    } else {
      base::FilePath download_path =
          DownloadPrefs::FromDownloadManager(profile_->GetDownloadManager())
              ->DownloadPath();
      initial_path = download_path.Append(suggested_file_name);
    }
  }

  auto [cancel_on_dialog, cancel_on_stale] =
      base::SplitOnceCallback(std::move(canceled_callback));
  std::move(select_file_callback)
      .Run(base::BindOnce(&DevToolsFileHelper::SaveToFileSelected,
                          weak_factory_.GetWeakPtr(), url, content, is_base64,
                          user_mediated_saves_only_, std::move(save_callback),
                          std::move(cancel_on_stale)),
           std::move(cancel_on_dialog), initial_path);
}

void DevToolsFileHelper::Append(const std::string& url,
                                const std::string& content,
                                base::OnceClosure callback) {
  auto it = saved_files_.find(url);
  if (it == saved_files_.end()) {
    return;
  }
  file_task_runner_->PostTaskAndReply(
      FROM_HERE, BindOnce(&AppendToFile, it->second.path(), content),
      std::move(callback));
}

void DevToolsFileHelper::RestrictToUserMediatedSaves() {
  if (user_mediated_saves_only_) {
    return;
  }
  user_mediated_saves_only_ = true;
  saved_files_.clear();
}

void DevToolsFileHelper::SaveToFileSelected(
    const std::string& url,
    std::string content,
    bool is_base64,
    bool expected_user_mediated_saves_only,
    SaveCallback callback,
    CanceledCallback canceled_callback,
    const ui::SelectedFileInfo& file_info) {
  if (expected_user_mediated_saves_only != user_mediated_saves_only_) {
    std::move(canceled_callback).Run();
    return;
  }
  GetLastSavePath() = file_info.path();
  saved_files_[url] = file_info;

  if (!user_mediated_saves_only_) {
    ScopedDictPrefUpdate update(profile_->GetPrefs(),
                                prefs::kDevToolsEditedFiles);
    base::DictValue& files_map = update.Get();

#if BUILDFLAG(IS_ANDROID)
    // On Android, the selected file path can be a content URL that isn't
    // supposed to be shown to the user. In that case, store the display name
    // instead.
    base::FilePath path_in_prefs = file_info.display_name.empty()
                                       ? file_info.path()
                                       : base::FilePath(file_info.display_name);
#else
    base::FilePath path_in_prefs = file_info.path();
#endif  // BUILDFLAG(IS_ANDROID)
    files_map.Set(devtools::Md5OfUrlAsHexForDevTools(url),
                  base::FilePathToValue(path_in_prefs));
  }

  std::string file_system_path = file_info.path().AsUTF8Unsafe();
  // Run 'SaveCallback' only once we have actually written the file, but
  // run it on the current task runner.
  scoped_refptr<base::SequencedTaskRunner> current_task_runner =
      base::SequencedTaskRunner::GetCurrentDefault();
  file_task_runner_->PostTask(
      FROM_HERE,
      BindOnce(&WriteToFile, file_info.path(), std::move(content), is_base64)
          .Then(base::BindPostTask(
              current_task_runner,
              BindOnce(std::move(callback), std::move(file_system_path)))));
}

void DevToolsFileHelper::AddFileSystem(
    const std::string& type,
    SelectFileCallback select_file_callback,
    const HandlePermissionsCallback& handle_permissions_callback) {
  // Make sure the |type| is not a valid UUID. These are reserved for automatic
  // file systems.
  if (type == kAutomaticFileSystemType ||
      base::Uuid::ParseCaseInsensitive(type).is_valid()) {
    FailedToAddFileSystem(kIllegalType);
    return;
  }

  std::move(select_file_callback)
      .Run(base::BindOnce(&DevToolsFileHelper::InnerAddFileSystem,
                          weak_factory_.GetWeakPtr(),
                          handle_permissions_callback, type),
           base::BindOnce(&DevToolsFileHelper::FailedToAddFileSystem,
                          weak_factory_.GetWeakPtr(), kSelectionCancelled),
           base::FilePath());
}

void DevToolsFileHelper::UpgradeDraggedFileSystemPermissions(
    const std::string& file_system_url,
    const HandlePermissionsCallback& handle_permissions_callback) {
  auto file_system_paths =
      storage_->GetDraggedFileSystemPaths(GURL(file_system_url));
  for (const auto& file_system_path : file_system_paths) {
    InnerAddFileSystem(handle_permissions_callback, kDefaultFileSystemType,
                       ui::SelectedFileInfo(file_system_path));
  }
}

void DevToolsFileHelper::ConnectAutomaticFileSystem(
    const std::string& file_system_path,
    const base::Uuid& file_system_uuid,
    bool add_if_missing,
    const HandlePermissionsCallback& handle_permissions_callback,
    CanConnectCallback can_connect_callback,
    ConnectCallback connect_callback) {
  CHECK(file_system_uuid.is_valid(), base::NotFatalUntil::M161);
  CHECK(can_connect_callback);
  if (!can_connect_callback.Run()) {
    RejectDisallowedAutomaticFileSystem(file_system_path, file_system_uuid,
                                        std::move(connect_callback));
    return;
  }

  // Reject invalid, root, network, relative, or dot-referencing paths
  // synchronously to avoid performing any filesystem existence/presence checks.
  if (!IsValidLocalAbsoluteDirectoryPath(file_system_path)) {
    LOG(ERROR) << "Rejected automatic file system "
               << base::GetQuotedJSONString(file_system_path) << " with UUID "
               << file_system_uuid << " (not a safe local absolute path).";
    std::move(connect_callback).Run(false);
    FailedToAddFileSystem(kIllegalPath);
    return;
  }
  base::FilePath path = base::FilePath::FromUTF8Unsafe(file_system_path);

  auto* permission_context =
      FileSystemAccessPermissionContextFactory::GetForProfile(profile_);
  if (permission_context) {
    content::PathInfo path_info(path);
    permission_context->ConfirmSensitiveEntryAccess(
        url::Origin(), path_info,
        content::FileSystemAccessPermissionContext::HandleType::kDirectory,
        content::FileSystemAccessPermissionContext::AccessTrigger::
            kProgrammaticWrite,
        content::GlobalRenderFrameHostId(),
        base::BindOnce(
            &DevToolsFileHelper::CheckBlocklistAndConnectAutomaticFileSystem,
            weak_factory_.GetWeakPtr(), file_system_path, file_system_uuid,
            add_if_missing, handle_permissions_callback,
            std::move(can_connect_callback), std::move(connect_callback)));
    return;
  }

  // If there is no permission context to check the path against a blocklist,
  // deny access.
  CheckBlocklistAndConnectAutomaticFileSystem(
      file_system_path, file_system_uuid, add_if_missing,
      handle_permissions_callback, std::move(can_connect_callback),
      std::move(connect_callback),
      content::FileSystemAccessPermissionContext::SensitiveEntryResult::kAbort);
}

void DevToolsFileHelper::CheckBlocklistAndConnectAutomaticFileSystem(
    const std::string& file_system_path,
    const base::Uuid& file_system_uuid,
    bool add_if_missing,
    const HandlePermissionsCallback& handle_permissions_callback,
    CanConnectCallback can_connect_callback,
    ConnectCallback connect_callback,
    content::FileSystemAccessPermissionContext::SensitiveEntryResult result) {
  if (!can_connect_callback.Run()) {
    RejectDisallowedAutomaticFileSystem(file_system_path, file_system_uuid,
                                        std::move(connect_callback));
    return;
  }
  if (result != content::FileSystemAccessPermissionContext::
                    SensitiveEntryResult::kAllowed) {
    LOG(ERROR) << "Rejected automatic file system " << file_system_path
               << " with UUID " << file_system_uuid << " (sensitive path).";
    std::move(connect_callback).Run(false);
    FailedToAddFileSystem(kIllegalPath);
    return;
  }

  // Check if the automatic file system is already known, and potentially
  // already connected (in this session).
  if (IsUserConfirmedAutomaticFileSystem(file_system_path, file_system_uuid)) {
    if (connected_automatic_file_systems_.emplace(file_system_path).second) {
      // The |file_system_path| is known, but was just connected now
      // (within this session).
      VLOG(1) << "Automatic file system " << file_system_path << " with UUID "
              << file_system_uuid << " was found in the profile, and will be "
              << "automatically connected now.";
      connected_automatic_file_systems_.emplace(file_system_path);
      UpdateFileSystemPathsOnUI();
    } else {
      // The |file_system_path| was already connected.
      VLOG(1) << "Automatic file system " << file_system_path << " with UUID "
              << file_system_uuid << " was already connected.";
    }
    std::move(connect_callback).Run(true);
    return;
  }

  if (!add_if_missing) {
    VLOG(1) << "Not adding automatic file system " << file_system_path
            << " with UUID " << file_system_uuid << ".";
    std::move(connect_callback).Run(false);
    return;
  }

  // Ensure that the |path| refers to an existing directory first (since this
  // is a blocking call, we need to perform this operation asynchronously).
  base::FilePath path = base::FilePath::FromUTF8Unsafe(file_system_path);
  file_task_runner_->PostTaskAndReplyWithResult(
      FROM_HERE, BindOnce(&base::DirectoryExists, path),
      BindOnce(&DevToolsFileHelper::ConnectMissingAutomaticFileSystem,
               weak_factory_.GetWeakPtr(), std::move(file_system_path),
               std::move(file_system_uuid),
               std::move(handle_permissions_callback),
               std::move(can_connect_callback), std::move(connect_callback)));
}

void DevToolsFileHelper::ConnectMissingAutomaticFileSystem(
    const std::string& file_system_path,
    const base::Uuid& file_system_uuid,
    const HandlePermissionsCallback& handle_permissions_callback,
    CanConnectCallback can_connect_callback,
    ConnectCallback connect_callback,
    bool directory_exists) {
  if (!can_connect_callback.Run()) {
    RejectDisallowedAutomaticFileSystem(file_system_path, file_system_uuid,
                                        std::move(connect_callback));
    return;
  }
  if (!directory_exists) {
    LOG(ERROR) << "Rejected automatic file system " << file_system_path
               << " with UUID " << file_system_uuid << " because that"
               << "directory does not exist.";
    std::move(connect_callback).Run(false);
    FailedToAddFileSystem(kIllegalPath);
    return;
  }

  if (IsFileSystemAdded(file_system_path)) {
    RemoveFileSystem(file_system_path);
  }

  std::u16string message =
      l10n_util::GetStringFUTF16(IDS_DEV_TOOLS_CONFIRM_ADD_FILE_SYSTEM_MESSAGE,
                                 base::UTF8ToUTF16(file_system_path));
  handle_permissions_callback.Run(
      file_system_path, message,
      BindOnce(&DevToolsFileHelper::ConnectUserConfirmedAutomaticFileSystem,
               weak_factory_.GetWeakPtr(), file_system_path, file_system_uuid,
               std::move(can_connect_callback), std::move(connect_callback)));
}

void DevToolsFileHelper::ConnectUserConfirmedAutomaticFileSystem(
    const std::string& file_system_path,
    const base::Uuid& file_system_uuid,
    CanConnectCallback can_connect_callback,
    ConnectCallback connect_callback,
    bool allowed) {
  if (!can_connect_callback.Run()) {
    RejectDisallowedAutomaticFileSystem(file_system_path, file_system_uuid,
                                        std::move(connect_callback));
    return;
  }
  VLOG(1) << "User " << (allowed ? "allowed" : "denied")
          << " adding automatic file system " << file_system_path
          << " with UUID " << file_system_uuid << ".";
  if (allowed) {
    connected_automatic_file_systems_.emplace(file_system_path);
  }

  auto path = base::FilePath::FromUTF8Unsafe(file_system_path);
  auto type = file_system_uuid.AsLowercaseString();
  AddUserConfirmedFileSystem(type, path, allowed);
  if (allowed && file_watcher_) {
    // Register synchronously while `can_connect_callback` is still valid,
    // instead of waiting for the posted pref-change task.
    UpdateFileSystemPathsOnUI();
  }

  std::move(connect_callback).Run(allowed);
}

bool DevToolsFileHelper::IsUserConfirmedAutomaticFileSystem(
    const std::string& file_system_path,
    const base::Uuid& file_system_uuid) const {
  CHECK(file_system_uuid.is_valid(), base::NotFatalUntil::M161);
  const base::DictValue& file_system_paths_value =
      profile_->GetPrefs()->GetDict(prefs::kDevToolsFileSystemPaths);
  const base::Value* value = file_system_paths_value.Find(file_system_path);
  if (value == nullptr || !value->is_string()) {
    return false;
  }
  return value->GetString() == file_system_uuid.AsLowercaseString();
}

void DevToolsFileHelper::DisconnectAutomaticFileSystem(
    const std::string& file_system_path) {
  if (connected_automatic_file_systems_.erase(file_system_path) == 1) {
    VLOG(1) << "Disconnected automatic file system " << file_system_path << ".";
    UpdateFileSystemPathsOnUI();
  }
}

void DevToolsFileHelper::InnerAddFileSystem(
    const HandlePermissionsCallback& handle_permissions_callback,
    const std::string& type,
    const ui::SelectedFileInfo& file_info) {
  base::FilePath path = file_info.path();
  std::string file_system_path = path.AsUTF8Unsafe();

  if (IsFileSystemAdded(file_system_path)) {
    RemoveFileSystem(file_system_path);
  }

  std::string path_display_name = path.AsEndingWithSeparator().AsUTF8Unsafe();
  std::u16string message =
      l10n_util::GetStringFUTF16(IDS_DEV_TOOLS_CONFIRM_ADD_FILE_SYSTEM_MESSAGE,
                                 base::UTF8ToUTF16(path_display_name));
  handle_permissions_callback.Run(
      file_system_path, message,
      BindOnce(&DevToolsFileHelper::AddUserConfirmedFileSystem,
               weak_factory_.GetWeakPtr(), type, path));
}

void DevToolsFileHelper::AddUserConfirmedFileSystem(const std::string& type,
                                                    const base::FilePath& path,
                                                    bool allowed) {
  if (!allowed) {
    FailedToAddFileSystem(kPermissionDenied);
    return;
  }

  ScopedDictPrefUpdate update(profile_->GetPrefs(),
                              prefs::kDevToolsFileSystemPaths);
  base::DictValue& file_systems_paths_value = update.Get();
  file_systems_paths_value.Set(path.AsUTF8Unsafe(), type);
}

void DevToolsFileHelper::FailedToAddFileSystem(const std::string& error) {
  delegate_->FileSystemAdded(error, nullptr);
}

namespace {

void RunOnUIThread(base::OnceClosure callback) {
  content::GetUIThreadTaskRunner({})->PostTask(FROM_HERE, std::move(callback));
}

}  // namespace

std::vector<DevToolsFileHelper::FileSystem>
DevToolsFileHelper::GetFileSystems() {
  file_system_paths_ = GetActiveFileSystemPaths();
  std::vector<FileSystem> file_systems;
  if (!file_watcher_) {
    file_watcher_.reset(new DevToolsFileWatcher(
        base::BindRepeating(&DevToolsFileHelper::FilePathsChanged,
                            weak_factory_.GetWeakPtr()),
        base::SequencedTaskRunner::GetCurrentDefault()));
    auto change_handler_on_ui =
        base::BindRepeating(&DevToolsFileHelper::UpdateFileSystemPathsOnUI,
                            weak_factory_.GetWeakPtr());
    pref_change_registrar_.Add(
        prefs::kDevToolsFileSystemPaths,
        base::BindRepeating(RunOnUIThread, change_handler_on_ui));
  }
  for (const auto& file_system_path : file_system_paths_) {
    auto path = base::FilePath::FromUTF8Unsafe(file_system_path.first);
    auto file_system =
        storage_->RegisterFileSystem(path, file_system_path.second);
    file_systems.push_back(file_system);
    file_watcher_->AddWatch(std::move(path));
  }
  return file_systems;
}

void DevToolsFileHelper::RemoveFileSystem(const std::string& file_system_path) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M161);
  auto path = base::FilePath::FromUTF8Unsafe(file_system_path);

  if (connected_automatic_file_systems_.erase(file_system_path) == 1) {
    VLOG(1) << "Disconnected automatic file system " << file_system_path
            << " (prior to removal).";
  }

  ScopedDictPrefUpdate update(profile_->GetPrefs(),
                              prefs::kDevToolsFileSystemPaths);
  base::DictValue& file_systems_paths_value = update.Get();
  file_systems_paths_value.Remove(file_system_path);
}

bool DevToolsFileHelper::IsFileSystemAdded(
    const std::string& file_system_path) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M161);
  return file_system_paths_.contains(file_system_path);
}

bool DevToolsFileHelper::IsFileInFileSystem(const std::string& file_path) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M161);
  base::FilePath path = base::FilePath::FromUTF8Unsafe(file_path);
  if (path.ReferencesParent()) {
    return false;
  }
  path = path.NormalizePathSeparators().StripTrailingSeparators();
  for (const auto& pair : file_system_paths_) {
    base::FilePath file_system_path = base::FilePath::FromUTF8Unsafe(pair.first)
                                          .NormalizePathSeparators()
                                          .StripTrailingSeparators();
    if (file_system_path == path || file_system_path.IsParent(path)) {
      return true;
    }
  }
  return false;
}

void DevToolsFileHelper::OnOpenItemComplete(
    const base::FilePath& path,
    platform_util::OpenOperationResult result) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M161);
  if (result == platform_util::OPEN_FAILED_INVALID_TYPE) {
    platform_util::ShowItemInFolder(profile_, path);
  }
}

void DevToolsFileHelper::ShowItemInFolder(const std::string& file_system_path) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M161);
  if (file_system_path.empty()) {
    return;
  }
  base::FilePath path = base::FilePath::FromUTF8Unsafe(file_system_path);
  platform_util::OpenItem(
      profile_, path, platform_util::OPEN_FOLDER,
      base::BindOnce(&DevToolsFileHelper::OnOpenItemComplete,
                     weak_factory_.GetWeakPtr(), path));
}

void DevToolsFileHelper::UpdateFileSystemPathsOnUI() {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M161);
  PathToType remaining;
  remaining.swap(file_system_paths_);
  CHECK(file_watcher_.get(), base::NotFatalUntil::M161);

  for (const auto& file_system_path : GetActiveFileSystemPaths()) {
    if (remaining.find(file_system_path.first) == remaining.end()) {
      auto path = base::FilePath::FromUTF8Unsafe(file_system_path.first);
      auto file_system =
          storage_->RegisterFileSystem(path, file_system_path.second);
      delegate_->FileSystemAdded(std::string(), &file_system);
      file_watcher_->AddWatch(std::move(path));
    } else {
      remaining.erase(file_system_path.first);
    }
    file_system_paths_[file_system_path.first] = file_system_path.second;
  }

  for (const auto& file_system : remaining) {
    delegate_->FileSystemRemoved(file_system.first);
    base::FilePath path = base::FilePath::FromUTF8Unsafe(file_system.first);
    storage_->UnregisterFileSystem(path);
    file_watcher_->RemoveWatch(std::move(path));
  }
}

void DevToolsFileHelper::FilePathsChanged(
    const std::vector<std::string>& changed_paths,
    const std::vector<std::string>& added_paths,
    const std::vector<std::string>& removed_paths) {
  delegate_->FilePathsChanged(changed_paths, added_paths, removed_paths);
}

DevToolsFileHelper::PathToType DevToolsFileHelper::GetActiveFileSystemPaths() {
  const base::DictValue& file_systems_paths_value =
      profile_->GetPrefs()->GetDict(prefs::kDevToolsFileSystemPaths);
  PathToType result;
  for (auto pair : file_systems_paths_value) {
    const std::string& path = pair.first;
    std::string type;
    if (pair.second.is_string()) {
      type = pair.second.GetString();
    }
    // If the |type| is a valid UUID, it signifies an automatic file
    // system. We only report the subset of automatic file systems that
    // are (currently) connected (within this session). And we report them
    // with type "automatic".
    if (base::Uuid::ParseLowercase(type).is_valid()) {
      if (!connected_automatic_file_systems_.contains(path)) {
        continue;
      }
      type = kAutomaticFileSystemType;
    }
    result[path] = type;
  }
  return result;
}
